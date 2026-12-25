/**
 * @file
 * @brief Implémentation du moteur de rendu.
 */
#include "GlobeRenderer.h"
#include <QFile>
#include <algorithm>
#include <cstring>
#include <utility>

namespace gf {
namespace {

constexpr int kGrid = 64;                 ///< Mailles par côté de tuile
constexpr qsizetype kMaxTextures = 1400;     ///< Tuiles en cache GPU, toutes sources confondues
/** @brief Maillages en cache GPU. */
constexpr qsizetype kMaxMeshes = 1600;
/** @brief Dimensions de la texture de transmittance. */
constexpr int kLutW = 256, kLutH = 64;
constexpr double kRetryDelay = 15.0;      ///< S
/** @brief Mémoire graphique réservée aux bâtiments (octets). */
constexpr qsizetype kMaxBuildingBytes = qsizetype(512) << 20;

/** @brief Sommet d'une tuile : position relative, normale, coordonnée de texture, indicateur de jupe. */
struct Vertex { float pos[3], up[3], uv[2], skirt; };

/**
 * @brief Lit un shader et remplace ses lignes d'inclusion.
 *
 * @details Lit le fichier ligne par ligne. Une ligne de la forme //#include "fichier" est remplacée par le contenu
 * de ce fichier, lu de la même façon ; GLSL n'a pas d'inclusion standard.
 *
 * @param dir dossier des shaders
 * @param name nom du fichier
 * @param depth profondeur d'inclusion, limitée pour éviter une boucle
 * @return le source complet, ou un tableau vide si le fichier est illisible
 */
QByteArray readShader(const QString& dir, const QString& name, int depth = 0) {
    QFile file(QStringLiteral("%1/%2").arg(dir, name));
    if (depth > 4 || !file.open(QIODevice::ReadOnly)) return {};
    QByteArray out;
    const QList<QByteArray> lines = file.readAll().split('\n');
    for (const QByteArray& line : lines) {
        if (line.startsWith("//#include \"")) {
            const qsizetype a = line.indexOf('"') + 1;
            out += readShader(dir, QString::fromUtf8(line.mid(a, line.lastIndexOf('"') - a)), depth + 1);
        } else {
            out += line;
            out += '\n';
        }
    }
    return out;
}

} // namespace

/**
 * @brief Niveau le plus fin à charger pour une tuile.
 *
 * @details Part du niveau offert par la source mondiale, borné à son maximum, puis retient mieux si un fichier
 * local couvre la tuile. Rend -1 quand aucune source ne convient à ce niveau de zoom.
 *
 * @param id tuile
 * @return le niveau, ou -1 si la couche ne couvre pas la tuile
 */
int LayerDesc::servedLevel(const TileId& id) const {
    int level = world && id.z >= minLevel && area.intersects(id) ? qMin(id.z, maxLevel) : -1;
    for (const Coverage& c : local)
        if (id.z >= c.minLevel && qMin(id.z, c.maxLevel) > level && c.intersects(id)) level = qMin(id.z, c.maxLevel);
    return level;
}

/**
 * @brief Finesse maximale disponible dans la zone d'une tuile.
 *
 * @details Prend le maximum entre le niveau de la source mondiale et celui de chaque fichier local qui touche la
 * tuile. Sert à ne subdiviser que là où des données plus fines existent.
 *
 * @param id tuile
 * @return le niveau le plus fin
 */
int LayerDesc::finestLevel(const TileId& id) const {
    int level = world && area.intersects(id) ? maxLevel : 0;
    for (const Coverage& c : local)
        if (c.maxLevel > level && c.intersects(id)) level = c.maxLevel;
    return level;
}

// --- Shaders -------------------------------------------------------------------

/**
 * @brief Compile un shader.
 *
 * @details Lit le source avec ses inclusions, le compile et contrôle le résultat. En cas d'erreur, récupère le
 * journal du compilateur, y ajoute le nom du fichier et libère le shader.
 *
 * @param type étape OpenGL
 * @param file nom du fichier
 * @param[out] error message du compilateur
 * @return l'identifiant du shader, ou 0 en cas d'échec
 */
unsigned GlobeRenderer::compile(unsigned type, const QString& file, QString& error) {
    const QByteArray src = readShader(m_shaderDir, file);
    if (src.isEmpty()) { error = QStringLiteral("Shader introuvable ou vide : %1/%2").arg(m_shaderDir, file); return 0; }
    const unsigned s = gl.CreateShader(type);
    const char* p = src.constData();
    gl.ShaderSource(s, 1, &p, nullptr);
    gl.CompileShader(s);
    int ok = 0;
    gl.GetShaderiv(s, glc::COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096] = {};
        gl.GetShaderInfoLog(s, sizeof log, nullptr, log);
        error = QStringLiteral("%1 :\n%2").arg(file, QString::fromUtf8(log));
        gl.DeleteShader(s);
        return 0;
    }
    return s;
}

/**
 * @brief Compile et lie tous les programmes.
 *
 * @details Compile puis lie les programmes : terrain, composition, transmittance, ombre, les trois étapes de
 * la houle, les bâtiments et les trois effets de qualité d'image. Au premier
 * échec, détruit tout ce qui a été créé pour ne rien laisser à moitié prêt.
 *
 * @param[out] out tableau de @c kPrograms programmes
 * @param[out] error message d'erreur
 * @return faux si un programme est invalide ; rien n'est alors conservé
 */
bool GlobeRenderer::buildPrograms(Program* out, QString& error) {
    struct Stage { unsigned type; const char* file; };
    auto link = [&](std::initializer_list<Stage> stages, Program& dst) {
        dst.id = gl.CreateProgram();
        const char* name = "";
        for (const Stage& st : stages) {
            const unsigned s = compile(st.type, QString::fromLatin1(name = st.file), error);
            if (!s) { gl.DeleteProgram(dst.id); dst.id = 0; return false; }
            gl.AttachShader(dst.id, s);
            gl.DeleteShader(s);
        }
        gl.LinkProgram(dst.id);
        int ok = 0;
        gl.GetProgramiv(dst.id, glc::LINK_STATUS, &ok);
        if (!ok) {
            char log[4096] = {};
            gl.GetProgramInfoLog(dst.id, sizeof log, nullptr, log);
            error = QStringLiteral("Édition de liens (%1) :\n%2").arg(QString::fromLatin1(name), QString::fromUtf8(log));
            gl.DeleteProgram(dst.id);
            dst.id = 0;
        }
        return ok != 0;
    };
    const bool ok = link({{glc::VERTEX_SHADER, "terrain.vert"}, {glc::FRAGMENT_SHADER, "terrain.frag"}}, out[0]) &&
                    link({{glc::VERTEX_SHADER, "fullscreen.vert"}, {glc::FRAGMENT_SHADER, "composite.frag"}}, out[1]) &&
                    link({{glc::COMPUTE_SHADER, "transmittance.comp"}}, out[2]) &&
                    link({{glc::VERTEX_SHADER, "terrain.vert"}, {glc::FRAGMENT_SHADER, "shadow.frag"}}, out[3]) &&
                    link({{glc::COMPUTE_SHADER, "ocean_spectrum.comp"}}, out[4]) &&
                    link({{glc::COMPUTE_SHADER, "ocean_fft.comp"}}, out[5]) &&
                    link({{glc::COMPUTE_SHADER, "ocean_maps.comp"}}, out[6]) &&
                    link({{glc::VERTEX_SHADER, "building.vert"}, {glc::FRAGMENT_SHADER, "building.frag"}}, out[7]) &&
                    link({{glc::VERTEX_SHADER, "building.vert"}, {glc::FRAGMENT_SHADER, "shadow.frag"}}, out[8]) &&
                    link({{glc::VERTEX_SHADER, "fullscreen.vert"}, {glc::FRAGMENT_SHADER, "contact.frag"}}, out[9]) &&
                    link({{glc::VERTEX_SHADER, "fullscreen.vert"}, {glc::FRAGMENT_SHADER, "smooth.frag"}}, out[10]) &&
                    link({{glc::VERTEX_SHADER, "fullscreen.vert"}, {glc::FRAGMENT_SHADER, "sharpen.frag"}}, out[11]);
    if (!ok)
        for (int i = 0; i < kPrograms; ++i)
            if (out[i].id) { gl.DeleteProgram(out[i].id); out[i].id = 0; }
    return ok;
}

/**
 * @brief Recompile les shaders ; garde les anciens en cas d'erreur.
 *
 * @details Construit d'abord un jeu complet de nouveaux programmes. Ce n'est qu'en cas de succès qu'ils remplacent
 * les anciens : une faute de frappe dans un shader n'interrompt pas l'affichage. La table de transmittance est
 * recalculée, car elle dépend des shaders.
 *
 * @param[out] error message du compilateur
 * @return faux si un shader est invalide
 */
bool GlobeRenderer::reloadShaders(QString& error) {
    Program fresh[kPrograms];
    if (!buildPrograms(fresh, error)) return false;
    for (int i = 0; i < kPrograms; ++i) {
        if (m_programs[i].id) gl.DeleteProgram(m_programs[i].id);
        m_programs[i] = std::move(fresh[i]);
    }
    computeTransmittance();
    m_oceanTime = -1;
    return true;
}

/**
 * @brief Emplacement d'une variable uniforme, mis en cache.
 *
 * @details Cherche le nom dans la table du programme, sans allouer de mémoire. À la première demande, interroge
 * OpenGL et mémorise la réponse, même négative.
 *
 * @param p programme
 * @param name nom de la variable
 * @return l'emplacement, ou -1 si elle n'existe pas
 */
int GlobeRenderer::loc(Program& p, const char* name) {
    const auto it = p.locs.constFind(QByteArray::fromRawData(name, qsizetype(strlen(name))));   // recherche sans allocation
    if (it != p.locs.constEnd()) return it.value();
    const int location = gl.GetUniformLocation(p.id, name);
    p.locs.insert(QByteArray(name), location);
    return location;
}

/**
 * @brief Précalcule la transmittance de l'atmosphère dans une texture.
 *
 * @details Exécute un shader de calcul par groupes de 8 × 8 pixels, qui écrit dans une texture de 256 × 64. Une
 * barrière garantit ensuite que les shaders suivants lisent le résultat terminé.
 */
void GlobeRenderer::computeTransmittance() {
    gl.UseProgram(m_lutProg.id);
    gl.BindImageTexture(0, m_lut, 0, 0, 0, glc::WRITE_ONLY, glc::RGBA16F);
    gl.DispatchCompute(kLutW / 8, kLutH / 8, 1);
    gl.Barrier(glc::SHADER_IMAGE_ACCESS_BARRIER_BIT | glc::TEXTURE_FETCH_BARRIER_BIT);
    gl.UseProgram(0);
}

// --- Initialisation -------------------------------------------------------------

/**
 * @brief Charge OpenGL, les shaders et les ressources communes.
 *
 * @details Charge les fonctions OpenGL et vérifie la version. Construit ensuite ce qui est commun à toutes les
 * tuiles : les indices d'une grille de 64 × 64 mailles bordée de jupes, la description des sommets, un relief plat
 * de secours, les cartes d'ombre et les tampons. Compile enfin les shaders.
 *
 * @param loader résolution des fonctions OpenGL
 * @param shaderDir dossier des shaders
 * @param[out] error raison de l'échec
 * @return faux si OpenGL 4.6 est absent ou si un shader est invalide
 */
bool GlobeRenderer::init(GlApi::Loader loader, const QString& shaderDir, QString& error) {
    if (const char* missing = gl.load(loader)) {
        error = QStringLiteral("OpenGL 4.6 requis, fonction absente : %1").arg(QString::fromLatin1(missing));
        return false;
    }
    int major = 0, minor = 0;
    gl.GetIntegerv(glc::MAJOR_VERSION, &major);
    gl.GetIntegerv(glc::MINOR_VERSION, &minor);
    if (major * 10 + minor < 46) {
        error = QStringLiteral("OpenGL 4.6 requis, contexte obtenu : %1.%2").arg(major).arg(minor);
        return false;
    }
    int units = 0;
    gl.GetIntegerv(glc::MAX_TEXTURE_IMAGE_UNITS, &units);
    if (units < 4 + kPools + 2) {
        error = QStringLiteral("La carte doit lire %1 textures par shader, elle en offre %2").arg(4 + kPools + 2).arg(units);
        return false;
    }
    m_shaderDir = shaderDir;
    m_layerNames.clear();
    for (int i = 0; i < kMaxImagery; ++i)
        for (const char* name : {"uLayerTile", "uLayerUv", "uLayerInfo"}) m_layerNames.append(QStringLiteral("%1[%2]").arg(QString::fromLatin1(name)).arg(i).toLatin1());

    // Grille + jupes : la topologie est commune à toutes les tuiles.
    const int n = kGrid + 1;
    QList<quint16> idx;
    auto quad = [&](int a, int b, int c, int d) {
        for (int v : {a, b, c, b, d, c}) idx.push_back(quint16(v));
    };
    for (int y = 0; y < kGrid; ++y)
        for (int x = 0; x < kGrid; ++x) quad(y * n + x, y * n + x + 1, (y + 1) * n + x, (y + 1) * n + x + 1);
    const int base = n * n;
    auto edge = [&](int side, int i) {
        switch (side) {
            case 0: return i;
            case 1: return kGrid * n + i;
            case 2: return i * n;
            default: return i * n + kGrid;
        }
    };
    for (int s = 0; s < 4; ++s)
        for (int i = 0; i < kGrid; ++i) quad(edge(s, i), edge(s, i + 1), base + s * n + i, base + s * n + i + 1);
    m_indexCount = int(idx.size());

    gl.CreateBuffers(1, &m_ibo);
    gl.NamedBufferStorage(m_ibo, ptrdiff_t(idx.size() * sizeof(quint16)), idx.data(), 0);
    gl.CreateVertexArrays(1, &m_vao);
    gl.CreateVertexArrays(1, &m_emptyVao);
    gl.VertexArrayElementBuffer(m_vao, m_ibo);
    const struct { int count; size_t offset; } attrs[] = {
        {3, offsetof(Vertex, pos)}, {3, offsetof(Vertex, up)}, {2, offsetof(Vertex, uv)}, {1, offsetof(Vertex, skirt)}};
    for (unsigned a = 0; a < 4; ++a) {
        gl.EnableVertexArrayAttrib(m_vao, a);
        gl.VertexArrayAttribFormat(m_vao, a, attrs[a].count, glc::FLOAT_, 0, unsigned(attrs[a].offset));
        gl.VertexArrayAttribBinding(m_vao, a, 0);
    }
    gl.CreateVertexArrays(1, &m_buildingVao);
    const struct { int count; unsigned type; size_t offset; } parts[] = {
        {3, glc::FLOAT_, offsetof(BuildingVertex, pos)}, {3, glc::BYTE_, offsetof(BuildingVertex, normal)},
        {1, glc::FLOAT_, offsetof(BuildingVertex, height)}, {1, glc::FLOAT_, offsetof(BuildingVertex, index)},
        {2, glc::UNSIGNED_SHORT, offsetof(BuildingVertex, place)}};
    for (unsigned a = 0; a < 5; ++a) {
        gl.EnableVertexArrayAttrib(m_buildingVao, a);
        gl.VertexArrayAttribFormat(m_buildingVao, a, parts[a].count, parts[a].type, parts[a].type != glc::FLOAT_, unsigned(parts[a].offset));
        gl.VertexArrayAttribBinding(m_buildingVao, a, 0);
    }

    auto tex = [&](unsigned fmt, int w, int h) {
        unsigned t = 0;
        gl.CreateTextures(glc::TEXTURE_2D, 1, &t);
        gl.TextureStorage2D(t, 1, fmt, w, h);
        gl.TextureParameteri(t, glc::TEXTURE_MIN_FILTER, int(glc::LINEAR));
        gl.TextureParameteri(t, glc::TEXTURE_MAG_FILTER, int(glc::LINEAR));
        gl.TextureParameteri(t, glc::TEXTURE_WRAP_S, int(glc::CLAMP_TO_EDGE));
        gl.TextureParameteri(t, glc::TEXTURE_WRAP_T, int(glc::CLAMP_TO_EDGE));
        return t;
    };
    m_lut = tex(glc::RGBA16F, kLutW, kLutH);
    m_flatHeight = tex(glc::R32F, 1, 1);
    m_flatDerived = tex(glc::RGBA16F, 1, 1);
    const float one = 1.f, flat[4] = {0, 0, 1, 0};
    gl.TextureSubImage2D(m_flatHeight, 0, 0, 0, 1, 1, glc::RED, glc::FLOAT_, &one);
    gl.TextureSubImage2D(m_flatDerived, 0, 0, 0, 1, 1, glc::RGBA, glc::FLOAT_, flat);
    gl.CreateFramebuffers(1, &m_fbo);
    gl.CreateFramebuffers(1, &m_contactFbo);
    gl.CreateFramebuffers(2, m_screenFbo);
    m_photos = QList<Photo>(qsizetype(kPhotoSide) * kPhotoSide);
    m_sentPhotos = m_photos;
    gl.CreateBuffers(1, &m_photoBuffer);
    gl.NamedBufferStorage(m_photoBuffer, m_photos.size() * qsizetype(sizeof(Photo)), m_photos.constData(), glc::DYNAMIC_STORAGE_BIT);

    gl.CreateTextures(glc::TEXTURE_2D_ARRAY, 1, &m_shadowTex);
    gl.TextureStorage3D(m_shadowTex, 1, glc::DEPTH_COMPONENT32F, kShadowSize, kShadowSize, kCascades);
    for (unsigned f : {glc::TEXTURE_MIN_FILTER, glc::TEXTURE_MAG_FILTER}) gl.TextureParameteri(m_shadowTex, f, int(glc::LINEAR));
    for (unsigned w : {glc::TEXTURE_WRAP_S, glc::TEXTURE_WRAP_T}) gl.TextureParameteri(m_shadowTex, w, int(glc::CLAMP_TO_EDGE));
    gl.TextureParameteri(m_shadowTex, glc::TEXTURE_COMPARE_MODE, int(glc::COMPARE_REF_TO_TEXTURE));
    gl.TextureParameteri(m_shadowTex, glc::TEXTURE_COMPARE_FUNC, int(glc::LEQUAL));
    gl.CreateFramebuffers(kCascades, m_shadowFbo);
    for (int i = 0; i < kCascades; ++i) {
        gl.NamedFramebufferTextureLayer(m_shadowFbo[i], glc::DEPTH_ATTACHMENT, m_shadowTex, 0, i);
        gl.NamedFramebufferDrawBuffer(m_shadowFbo[i], glc::NONE);
        gl.NamedFramebufferReadBuffer(m_shadowFbo[i], glc::NONE);
    }

    // Houle : la répétition des bords est le mode par défaut des textures.
    auto ocean = [&](unsigned fmt, int levels) {
        unsigned t = 0;
        gl.CreateTextures(glc::TEXTURE_2D_ARRAY, 1, &t);
        gl.TextureStorage3D(t, levels, fmt, kOceanSize, kOceanSize, 3);
        gl.TextureParameteri(t, glc::TEXTURE_MAG_FILTER, int(glc::LINEAR));
        gl.TextureParameteri(t, glc::TEXTURE_MIN_FILTER, int(levels > 1 ? glc::LINEAR_MIPMAP_LINEAR : glc::LINEAR));
        if (levels > 1) gl.TextureParameterf(t, glc::TEXTURE_MAX_ANISOTROPY, 8.f);
        return t;
    };
    m_oceanField = ocean(glc::RGBA32F, 1);
    m_oceanWaves = ocean(glc::RGBA16F, kOceanLevels);
    m_oceanMoments = ocean(glc::RGBA16F, kOceanLevels);
    return reloadShaders(error);
}

/**
 * @brief Carte graphique et version d'OpenGL.
 *
 * @details Interroge OpenGL sur le nom de la carte et la version ; rend un texte vide avant init().
 *
 * @return un texte à afficher
 */
QString GlobeRenderer::deviceInfo() const {
    if (!gl.GetString) return {};
    auto s = [&](unsigned e) { return QString::fromUtf8(reinterpret_cast<const char*>(gl.GetString(e))); };
    return QStringLiteral("%1 - OpenGL %2").arg(s(glc::RENDERER), s(glc::VERSION));
}

/**
 * @brief Libère les ressources GPU ; contexte OpenGL courant requis.
 *
 * @details Libère les tuiles, les maillages, les programmes, les copies en cours, les textures et les tampons.
 * Sans effet si les fonctions OpenGL n'ont pas été chargées.
 */
void GlobeRenderer::shutdown() {
    if (!gl.DeleteTextures) return;
    setLayers({});
    for (Mesh& m : m_meshes) gl.DeleteBuffers(1, &m.vbo);
    m_meshes.clear();
    for (Program& p : m_programs)
        if (p.id) { gl.DeleteProgram(p.id); p.id = 0; }
    for (Copy& c : m_copies) {
        if (c.fence) gl.DeleteSync(c.fence);
        if (c.pbo) gl.DeleteBuffers(1, &c.pbo);
        c = {};
    }
    m_copyCount = 0;
    gl.DeleteFramebuffers(kCascades, m_shadowFbo);
    for (unsigned* t : {&m_lut, &m_flatHeight, &m_flatDerived, &m_colorTex, &m_depthTex, &m_shadowTex,
                        &m_oceanField, &m_oceanWaves, &m_oceanMoments,
                        &m_contactTex, &m_screenTex[0], &m_screenTex[1]})
        if (*t) { gl.DeleteTextures(1, t); *t = 0; }
    for (Pool& p : m_pools) {
        if (p.tex) gl.DeleteTextures(1, &p.tex);
        p = {};
    }
    gl.DeleteFramebuffers(1, &m_fbo);
    gl.DeleteFramebuffers(1, &m_contactFbo);
    gl.DeleteFramebuffers(2, m_screenFbo);
    gl.DeleteBuffers(1, &m_photoBuffer);
    gl.DeleteVertexArrays(1, &m_vao);
    gl.DeleteVertexArrays(1, &m_buildingVao);
    gl.DeleteVertexArrays(1, &m_emptyVao);
    gl.DeleteBuffers(1, &m_ibo);
}

/**
 * @brief Remplace les couches et vide le cache ; contexte OpenGL courant requis.
 *
 * @details Libère toutes les textures et la file d'attente, car les indices de couche changent de sens. Repère
 * ensuite la première couche de relief, seule utilisée.
 *
 * @param layers couches, de la plus basse à la plus haute
 */
void GlobeRenderer::setLayers(QList<LayerDesc> layers) {
    for (Texture& t : m_textures) freeTexture(t);
    m_textures.clear();
    m_wanted.clear();
    { QMutexLocker g(&m_inboxLock); m_inbox.clear(); }
    m_layers = std::move(layers);
    m_reliefs.clear();
    m_order.clear();
    m_blocks.clear();
    ++m_reliefEpoch;
    for (int i = 0; i < int(m_layers.size()); ++i) {
        if (isDrape(m_layers[i].type)) m_order.append(i);
        else if (m_layers[i].type == LayerType::Elevation) m_reliefs.append(i);
    }
}

/**
 * @brief Change l'ordre de dessin des images et de l'eau, sans vider le cache.
 *
 * @details L'indice d'une couche identifie ses tuiles en cache et ne change jamais : seul l'ordre de parcours est
 * modifié. Les indices invalides ou répétés sont ignorés, et une couche oubliée est ajoutée au-dessous des autres.
 *
 * @param order indices des couches, de la première dessinée (dessous) à la dernière (dessus)
 */
void GlobeRenderer::setOrder(const QList<int>& order) {
    QList<int> known;
    for (int i : order)
        if (i >= 0 && i < int(m_layers.size()) && isDrape(m_layers[i].type) && !known.contains(i)) known.append(i);
    QList<int> missing;
    for (int i : std::as_const(m_order))
        if (!known.contains(i)) missing.append(i);
    m_order = missing;
    m_order.append(known);
}

// --- Cache de tuiles ------------------------------------------------------------

/**
 * @brief Remet une tuile au moteur ; peut être appelé depuis tout thread.
 *
 * @details Ajoute la tuile à une file protégée par un verrou. Le transfert vers le GPU est fait plus tard par
 * processUploads(), dans le thread OpenGL.
 *
 * @param p tuile décodée ou en échec
 */
void GlobeRenderer::submit(TilePayload&& p) {
    QMutexLocker g(&m_inboxLock);
    m_inbox.push_back(std::move(p));
}

/**
 * @brief Indique si des tuiles reçues attendent leur transfert vers le GPU.
 *
 * @details Consulte la file sous verrou. Des bâtiments à poser sur le relief demandent aussi une nouvelle image.
 *
 * @return vrai s'il en reste
 */
bool GlobeRenderer::uploadsPending() {
    QMutexLocker g(&m_inboxLock);
    return m_unsettled || !m_inbox.isEmpty();
}

/**
 * @brief Recharge le relief sans toucher aux images ; contexte OpenGL courant requis.
 *
 * @details Copie les nouvelles emprises, puis libère les tuiles de relief, chargées ou en attente. Les images et les bâtiments
 * restent en cache ; ces derniers seront reposés sur le nouveau relief.
 *
 * @param layers mêmes couches, dont les emprises du relief fin ont changé
 */
void GlobeRenderer::resetRelief(const QList<LayerDesc>& layers) {
    if (layers.size() != m_layers.size()) return;
    for (qsizetype i = 0; i < layers.size(); ++i) m_layers[i].local = layers[i].local;
    const auto isRelief = [this](const TileKey& k) { return m_layers[k.source].type == LayerType::Elevation; };
    for (auto it = m_textures.begin(); it != m_textures.end();)
        if (isRelief(it.key())) { freeTexture(it.value()); it = m_textures.erase(it); } else ++it;
    m_wanted.clear();
    ++m_reliefEpoch;
    QMutexLocker g(&m_inboxLock);
    QList<TilePayload> kept;
    for (TilePayload& p : m_inbox)
        if (!isRelief(p.key)) kept.append(std::move(p));
    m_inbox = std::move(kept);
}

/**
 * @brief Libère les textures d'une tuile.
 *
 * @details Rend la place de l'image à sa réserve et supprime les textures de relief. Les identifiants sont remis à zéro,
 * ce qui rend un second appel sans effet.
 *
 * @param t tuile en cache
 */
void GlobeRenderer::freeTexture(Texture& t) {
    if (t.pool >= 0) { m_pools[t.pool].free.append(t.slice); t.pool = -1; }
    for (unsigned* id : {&t.height, &t.derived})
        if (*id) { gl.DeleteTextures(1, id); *id = 0; }
    for (unsigned* id : {&t.vertices, &t.bases})
        if (*id) { gl.DeleteBuffers(1, id); *id = 0; }
    t.mesh.reset();
    t.bytes = 0;
}

/**
 * @brief Réserve une place pour une image.
 *
 * @details Un shader ne peut lire que 32 textures sur les cartes courantes, bien moins que 100 couches. Les images sont
 * donc rangées par taille dans quelques textures en tableau : une couche n'est plus qu'un numéro de réserve et de place.
 * Cherche une place libre dans une réserve de la bonne taille. À défaut, crée une réserve, au besoin à la place d'une
 * réserve vide d'une autre taille.
 *
 * @param w largeur (pixels)
 * @param h hauteur (pixels)
 * @param[out] slice place obtenue
 * @return l'indice de la réserve, ou -1 si tout est plein
 */
int GlobeRenderer::takeSlice(int w, int h, int& slice) {
    int spare = -1;
    for (int i = 0; i < kPools; ++i) {
        Pool& p = m_pools[i];
        if (p.tex && p.width == w && p.height == h && !p.free.isEmpty()) {
            slice = p.free.takeLast();
            return i;
        }
        if (!p.tex) { if (spare < 0 || m_pools[spare].tex) spare = i; }
        else if (spare < 0 && p.free.size() == p.capacity) spare = i;
    }
    if (spare < 0) return -1;
    Pool& p = m_pools[spare];
    if (p.tex) gl.DeleteTextures(1, &p.tex);
    p = {};
    p.width = w;
    p.height = h;
    while ((qMax(w, h) >> p.levels) > 0) ++p.levels;
    p.capacity = int(qBound(qint64(4), qint64(128) * 65536 / (qint64(w) * h), qint64(512)));   // environ 45 Mo
    gl.CreateTextures(glc::TEXTURE_2D_ARRAY, 1, &p.tex);
    gl.TextureStorage3D(p.tex, p.levels, glc::SRGB8_ALPHA8, w, h, p.capacity);
    gl.TextureParameteri(p.tex, glc::TEXTURE_WRAP_S, int(glc::CLAMP_TO_EDGE));
    gl.TextureParameteri(p.tex, glc::TEXTURE_WRAP_T, int(glc::CLAMP_TO_EDGE));
    gl.TextureParameteri(p.tex, glc::TEXTURE_MAG_FILTER, int(glc::LINEAR));
    gl.TextureParameteri(p.tex, glc::TEXTURE_MIN_FILTER, int(p.levels > 1 ? glc::LINEAR_MIPMAP_LINEAR : glc::LINEAR));
    if (p.levels > 1) gl.TextureParameterf(p.tex, glc::TEXTURE_MAX_ANISOTROPY, 8.f);
    for (int k = p.capacity; k-- > 0;) p.free.append(k);
    slice = p.free.takeLast();
    return spare;
}

/**
 * @brief Transfère une tuile vers le GPU, ou note son échec.
 *
 * @details Ignore une tuile déjà chargée ou d'une source disparue. Pour un échec, note s'il est définitif ou la
 * date du prochain essai. Sinon, range l'image dans une réserve, ou crée deux textures pour un relief :
 * altitudes, et grandeurs dérivées. Les textures filtrées reçoivent leurs niveaux réduits et le filtrage anisotrope.
 *
 * @param p tuile reçue
 */
void GlobeRenderer::upload(TilePayload& p) {
    if (p.key.source < 0 || p.key.source >= int(m_layers.size())) return;
    Texture& t = m_textures[p.key];
    if (t.ready) return;
    t.lastUse = m_frame;
    if (!p.ok) {
        t.failed = true;
        t.permanent = p.permanentFailure;
        t.retryAt = m_time + kRetryDelay;
        return;
    }
    auto make = [&](unsigned fmt, int levels, unsigned ext, unsigned type, const void* data) {
        unsigned id = 0;
        gl.CreateTextures(glc::TEXTURE_2D, 1, &id);
        gl.TextureStorage2D(id, levels, fmt, p.width, p.height);
        gl.TextureSubImage2D(id, 0, 0, 0, p.width, p.height, ext, type, data);
        gl.TextureParameteri(id, glc::TEXTURE_WRAP_S, int(glc::CLAMP_TO_EDGE));
        gl.TextureParameteri(id, glc::TEXTURE_WRAP_T, int(glc::CLAMP_TO_EDGE));
        gl.TextureParameteri(id, glc::TEXTURE_MAG_FILTER, int(glc::LINEAR));
        gl.TextureParameteri(id, glc::TEXTURE_MIN_FILTER, int(levels > 1 ? glc::LINEAR_MIPMAP_LINEAR : glc::LINEAR));
        if (levels > 1) {
            gl.TextureParameterf(id, glc::TEXTURE_MAX_ANISOTROPY, 8.f);
            gl.GenerateTextureMipmap(id);
        }
        return id;
    };
    if (p.buildings) {
        t.mesh = p.buildings;
        BuildingMesh& m = *t.mesh;
        if (!m.vertices.isEmpty()) {
            t.bytes = m.vertices.size() * qsizetype(sizeof(BuildingVertex));
            gl.CreateBuffers(1, &t.vertices);
            gl.NamedBufferStorage(t.vertices, t.bytes, m.vertices.constData(), 0);
            gl.CreateBuffers(1, &t.bases);
            gl.NamedBufferStorage(t.bases, m.feet.size() * qsizetype(sizeof(float)), nullptr, glc::DYNAMIC_STORAGE_BIT);
            m.vertices = {};   // seuls les points au sol restent utiles
        }
        t.epoch = 0;
        t.ready = true;
        t.failed = false;
        return;
    }
    int levels = 1;
    while ((qMax(p.width, p.height) >> levels) > 0) ++levels;
    gl.PixelStorei(glc::UNPACK_ALIGNMENT, 4);
    if (!p.heights.isEmpty()) {
        t.height = make(glc::R32F, 1, glc::RED, glc::FLOAT_, p.heights.constData());
        t.derived = make(glc::RGBA16F, levels, glc::RGBA, glc::FLOAT_, p.derived.constData());
        t.heights = std::move(p.heights);
        t.lo = p.minHeight;
        t.hi = p.maxHeight;
        t.surface = p.surface;
        ++m_reliefEpoch;
    } else {
        t.pool = takeSlice(p.width, p.height, t.slice);
        if (t.pool < 0) {   // tout est occupé par les images affichées : nouvel essai plus tard
            t.failed = true;
            t.permanent = false;
            t.retryAt = m_time + kRetryDelay;
            return;
        }
        const Pool& pool = m_pools[t.pool];
        gl.TextureSubImage3D(pool.tex, 0, 0, 0, t.slice, p.width, p.height, 1, glc::RGBA, glc::UNSIGNED_BYTE, p.rgba.constData());
        if (pool.levels > 1) {
            // Une vue sur cette seule place évite de recalculer les niveaux réduits de toute la réserve.
            unsigned view = 0;
            gl.GenTextures(1, &view);
            gl.TextureView(view, glc::TEXTURE_2D, pool.tex, glc::SRGB8_ALPHA8, 0, unsigned(pool.levels), unsigned(t.slice), 1);
            gl.GenerateTextureMipmap(view);
            gl.DeleteTextures(1, &view);
        }
        t.opaque = true;
        for (qsizetype i = 3; i < p.rgba.size() && t.opaque; i += 4) t.opaque = uchar(p.rgba.constData()[i]) == 255;
    }
    t.width = p.width;
    t.heightPx = p.height;
    t.ready = true;
    t.failed = false;
}

/**
 * @brief Transfère les tuiles en attente.
 *
 * @details Retire quelques tuiles de la file sous verrou, puis les transfère hors verrou. Limiter leur nombre
 * évite une saccade quand beaucoup de tuiles arrivent ensemble.
 *
 * @param budget nombre maximal de tuiles par image
 */
void GlobeRenderer::processUploads(int budget) {
    QList<TilePayload> batch;
    {
        QMutexLocker g(&m_inboxLock);
        for (int i = 0; i < budget && !m_inbox.isEmpty(); ++i) batch.append(m_inbox.takeFirst());
    }
    for (auto& p : batch) upload(p);
}

/**
 * @brief Meilleure texture disponible pour une tuile, en remontant vers ses ancêtres.
 *
 * @details Cherche la tuile au niveau demandé, puis ses ancêtres un à un jusqu'au niveau 0. La première trouvée
 * est marquée comme utilisée. L'affichage reste ainsi complet pendant les chargements, en plus flou.
 *
 * @param source indice de la couche
 * @param id tuile
 * @param level niveau de départ
 * @param[out] found tuile trouvée
 * @return la texture, ou nullptr si rien n'est chargé
 */
GlobeRenderer::Texture* GlobeRenderer::best(int source, const TileId& id, int level, TileId& found) {
    for (int z = level; z >= 0; --z) {
        const auto it = m_textures.find({source, id.ancestor(z)});
        if (it != m_textures.end() && it->ready) {
            found = it.key().id;
            it->lastUse = m_frame;
            return &it.value();
        }
    }
    return nullptr;
}

/**
 * @brief Meilleur relief disponible pour une tuile, sans marquer son usage.
 *
 * @details Même recherche que best(), limitée à la couche de relief. Ne marque pas l'usage, ce qui permet de
 * l'appeler depuis des méthodes constantes.
 *
 * @param id tuile
 * @param[out] found tuile trouvée
 * @return la texture, ou nullptr si rien n'est chargé
 */
const GlobeRenderer::Texture* GlobeRenderer::bestHeights(const TileId& id, TileId& found) const {
    const int relief = reliefLayer();
    if (relief < 0) return nullptr;
    for (int z = m_layers[relief].servedLevel(id); z >= 0; --z) {
        const auto it = m_textures.find({relief, id.ancestor(z)});
        if (it != m_textures.end() && it->ready) { found = it.key().id; return &it.value(); }
    }
    return nullptr;
}

/**
 * @brief Ajoute une tuile à la liste des manquantes, sauf si elle est présente ou en échec récent.
 *
 * @details Écarte une tuile déjà prête, en échec définitif ou en attente d'un nouvel essai, puis l'ajoute si elle
 * n'est pas déjà dans l'ensemble des demandes.
 *
 * @param source indice de la couche
 * @param id tuile
 */
void GlobeRenderer::request(int source, const TileId& id) {
    const TileKey key{source, id};
    const auto it = m_textures.find(key);
    if (it != m_textures.end()) {
        Texture& t = it.value();
        t.lastUse = m_frame;
        if (t.ready || t.permanent || (t.failed && m_time < t.retryAt)) return;
    }
    if (m_wantedSet.contains(key)) return;
    m_wantedSet.insert(key);
    m_wanted.append(key);
}

/**
 * @brief Altitude du terrain, selon la meilleure tuile en cache.
 *
 * @details Convertit la position en coordonnées de tuile au niveau le plus fin, trouve la meilleure tuile en cache
 * et interpole entre les quatre altitudes voisines, gardées en mémoire centrale.
 *
 * @param lat latitude (rad)
 * @param lon longitude (rad)
 * @return l'altitude (m), sans exagération ; 0 si elle est inconnue
 */
double GlobeRenderer::groundHeight(double lat, double lon) const {
    constexpr int z = LocalLayer::kMaxLevel;
    const double tx = lonToTile(lon, z), ty = latToTile(lat, z);
    const int n = 1 << z;
    const TileId id{z, qBound(0, int(tx), n - 1), qBound(0, int(ty), n - 1)};
    TileId f;
    const Texture* t = bestHeights(id, f);
    if (!t) return 0;
    const double scale = qPow(2.0, f.z - z);
    const double u = qBound(0.0, (tx * scale - f.x) * t->width - 0.5, t->width - 1.0);
    const double v = qBound(0.0, (ty * scale - f.y) * t->heightPx - 0.5, t->heightPx - 1.0);
    const int x0 = int(u), y0 = int(v), x1 = qMin(x0 + 1, t->width - 1), y1 = qMin(y0 + 1, t->heightPx - 1);
    auto h = [&](int x, int y) { return double(t->heights[qsizetype(y) * qsizetype(t->width) + qsizetype(x)]); };
    const double a = u - x0, b = v - y0;
    return (h(x0, y0) * (1 - a) + h(x1, y0) * a) * (1 - b) + (h(x0, y1) * (1 - a) + h(x1, y1) * a) * b;
}

/**
 * @brief Libère les tuiles et maillages les moins récemment utilisés.
 *
 * @details Quand un cache dépasse sa limite, cherche par sélection partielle la date d'usage qui sépare les 90 %
 * les plus récents, puis libère le reste. Les éléments des deux dernières images sont toujours conservés.
 */
void GlobeRenderer::evict() {
    auto purge = [this](auto& map, qsizetype cap, auto freeFn) {
        if (map.size() <= cap) return;
        QList<quint64> ages;
        for (const auto& e : std::as_const(map)) ages.append(e.lastUse);
        const qsizetype drop = map.size() - cap * 9 / 10;
        std::nth_element(ages.begin(), ages.begin() + drop, ages.end());
        const quint64 limit = qMin(ages[drop], m_frame > 2 ? m_frame - 2 : quint64(0));
        for (auto it = map.begin(); it != map.end();)
            if (it->lastUse < limit) { freeFn(it.value()); it = map.erase(it); } else ++it;
    };
    purge(m_textures, kMaxTextures, [this](Texture& t) { freeTexture(t); });
    purge(m_meshes, kMaxMeshes, [this](Mesh& m) { gl.DeleteBuffers(1, &m.vbo); });
    // Les bâtiments d'une ville dense pèsent bien plus qu'une image : ils ont leur propre limite.
    qsizetype bytes = 0;
    for (const Texture& t : std::as_const(m_textures)) bytes += t.bytes;
    while (bytes > kMaxBuildingBytes) {
        auto oldest = m_textures.end();
        for (auto it = m_textures.begin(); it != m_textures.end(); ++it)
            if (it->bytes && it->lastUse + 2 < m_frame && (oldest == m_textures.end() || it->lastUse < oldest->lastUse)) oldest = it;
        if (oldest == m_textures.end()) break;
        bytes -= oldest->bytes;
        freeTexture(oldest.value());
        m_textures.erase(oldest);
    }
}

// --- Géométrie -------------------------------------------------------------------

/**
 * @brief Maillage d'une tuile, créé au besoin.
 *
 * @details Rend le maillage en cache ou le construit : une grille de 65 × 65 points sur l'ellipsoïde, à l'altitude
 * 0, le relief étant ajouté par le shader. Les positions sont relatives au centre de la tuile, donc précises en
 * simple précision. Des jupes verticales bordent la tuile pour masquer les fentes entre niveaux différents.
 *
 * @param id tuile
 * @return le maillage ; la référence est valable jusqu'à l'appel suivant
 */
const GlobeRenderer::Mesh& GlobeRenderer::meshFor(const TileId& id) {
    Mesh& m = m_meshes[id];
    m.lastUse = m_frame;
    if (m.vbo) return m;
    m.center = tileBounds(id, {}).center;
    const int n = kGrid + 1, last = (1 << id.z) - 1;
    QList<Vertex> vertices(n * n + 4 * n);
    Vertex* v = vertices.data();
    for (int y = 0; y < n; ++y) {
        double lat = tileLat(id.y + double(y) / kGrid, id.z);
        if (id.y == 0 && y == 0) lat = kPi / 2;            // calottes polaires :
        if (id.y == last && y == kGrid) lat = -kPi / 2;    // Mercator s'arrête à 85°
        for (int x = 0; x < n; ++x) {
            const double lon = tileLon(id.x + double(x) / kGrid, id.z);
            const Vec3d p = toEcef({lat, lon, 0}) - m.center, u = geodeticUp(lat, lon);
            v[qsizetype(y * n + x)] = {{float(p.x), float(p.y), float(p.z)}, {float(u.x), float(u.y), float(u.z)},
                                    {float(x) / kGrid, float(y) / kGrid}, 0.f};
        }
    }
    for (int i = 0; i < n; ++i) {
        const int src[4] = {i, kGrid * n + i, i * n, i * n + kGrid};
        for (int s = 0; s < 4; ++s) {
            Vertex& d = v[qsizetype(n * n + s * n + i)];
            d = v[qsizetype(src[s])];
            d.skirt = 1.f;
        }
    }
    gl.CreateBuffers(1, &m.vbo);
    gl.NamedBufferStorage(m.vbo, ptrdiff_t(vertices.size() * sizeof(Vertex)), vertices.constData(), 0);
    return m;
}

/**
 * @brief Recrée les tampons intermédiaires si la taille change.
 *
 * @details Sans effet si la taille n'a pas changé. Sinon, remplace la texture de couleur à grande dynamique et la
 * texture de profondeur, puis les attache au tampon intermédiaire.
 *
 * @param w largeur (pixels)
 * @param h hauteur (pixels)
 */
void GlobeRenderer::resizeTargets(int w, int h) {
    if (w == m_w && h == m_h) return;
    for (unsigned* t : {&m_colorTex, &m_depthTex, &m_contactTex, &m_screenTex[0], &m_screenTex[1]})
        if (*t) gl.DeleteTextures(1, t);
    auto make = [&](unsigned& t, unsigned fmt) {
        gl.CreateTextures(glc::TEXTURE_2D, 1, &t);
        gl.TextureStorage2D(t, 1, fmt, w, h);
        gl.TextureParameteri(t, glc::TEXTURE_MIN_FILTER, int(glc::NEAREST));
        gl.TextureParameteri(t, glc::TEXTURE_MAG_FILTER, int(glc::NEAREST));
        gl.TextureParameteri(t, glc::TEXTURE_WRAP_S, int(glc::CLAMP_TO_EDGE));
        gl.TextureParameteri(t, glc::TEXTURE_WRAP_T, int(glc::CLAMP_TO_EDGE));
    };
    make(m_colorTex, glc::RGBA16F);
    make(m_depthTex, glc::DEPTH_COMPONENT32F);
    gl.NamedFramebufferTexture(m_fbo, glc::COLOR_ATTACHMENT0, m_colorTex, 0);
    gl.NamedFramebufferTexture(m_fbo, glc::DEPTH_ATTACHMENT, m_depthTex, 0);
    make(m_contactTex, glc::R8);
    gl.NamedFramebufferTexture(m_contactFbo, glc::COLOR_ATTACHMENT0, m_contactTex, 0);
    for (int i = 0; i < 2; ++i) {
        make(m_screenTex[i], glc::RGBA8);
        for (unsigned f : {glc::TEXTURE_MIN_FILTER, glc::TEXTURE_MAG_FILTER}) gl.TextureParameteri(m_screenTex[i], f, int(glc::LINEAR));
        gl.NamedFramebufferTexture(m_screenFbo[i], glc::COLOR_ATTACHMENT0, m_screenTex[i], 0);
    }
    m_w = w;
    m_h = h;
}

// --- Capture ----------------------------------------------------------------------

/**
 * @brief Demande une copie asynchrone de l'image affichée.
 *
 * @details Prend un des quatre tampons d'une file circulaire et y lance une lecture d'image. glReadPixels vers un
 * tampon rend la main aussitôt ; une barrière de synchronisation permettra de savoir quand la copie est terminée.
 *
 * @param fbo tampon d'image à copier
 * @param w largeur (pixels)
 * @param h hauteur (pixels)
 * @param tag valeur libre, rendue avec l'image
 * @return faux si trop de copies sont déjà en cours
 */
bool GlobeRenderer::capture(unsigned fbo, int w, int h, int tag) {
    if (m_copyCount == kCopies || w < 1 || h < 1) return false;
    Copy& c = m_copies[(m_copyHead + m_copyCount) % kCopies];
    const ptrdiff_t size = ptrdiff_t(w) * h * 4;
    if (c.size != size) {
        if (c.pbo) gl.DeleteBuffers(1, &c.pbo);
        gl.CreateBuffers(1, &c.pbo);
        gl.NamedBufferStorage(c.pbo, size, nullptr, glc::MAP_READ_BIT);
        c.size = size;
    }
    gl.BindFramebuffer(glc::FRAMEBUFFER, fbo);
    gl.BindBuffer(glc::PIXEL_PACK_BUFFER, c.pbo);
    gl.PixelStorei(glc::PACK_ALIGNMENT, 4);
    gl.ReadPixels(0, 0, w, h, glc::RGBA, glc::UNSIGNED_BYTE, nullptr);
    gl.BindBuffer(glc::PIXEL_PACK_BUFFER, 0);
    c.fence = gl.FenceSync(glc::SYNC_GPU_COMMANDS_COMPLETE, 0);
    c.w = w; c.h = h; c.tag = tag;
    ++m_copyCount;
    return true;
}

/**
 * @brief Remet les copies prêtes, dans l'ordre des demandes.
 *
 * @details Examine les copies de la plus ancienne à la plus récente. Dès que la barrière d'une copie est franchie,
 * projette le tampon en mémoire et appelle la fonction fournie. S'arrête à la première copie inachevée, ce qui
 * conserve l'ordre, sauf si l'attente est demandée.
 *
 * @param sink fonction appelée avec les pixels RGBA (première ligne en bas), la largeur, la hauteur et le @c tag ;
 *        les pixels ne sont valables que pendant l'appel
 * @param wait vrai pour attendre toutes les copies en cours
 */
void GlobeRenderer::pollCaptures(const std::function<void(const quint8*, int, int, int)>& sink, bool wait) {
    while (m_copyCount) {
        Copy& c = m_copies[m_copyHead];
        const unsigned state = gl.ClientWaitSync(c.fence, glc::SYNC_FLUSH_COMMANDS_BIT, wait ? 1000000000ull : 0ull);
        if (state != glc::ALREADY_SIGNALED && state != glc::CONDITION_SATISFIED && !wait) return;
        gl.DeleteSync(c.fence);
        c.fence = nullptr;
        if (const void* p = gl.MapNamedBufferRange(c.pbo, 0, c.size, glc::MAP_READ_BIT)) {
            sink(static_cast<const quint8*>(p), c.w, c.h, c.tag);
            gl.UnmapNamedBuffer(c.pbo);
        }
        m_copyHead = (m_copyHead + 1) % kCopies;
        --m_copyCount;
    }
}

// --- Ombres portées -----------------------------------------------------------------

/**
 * @brief Passage des coordonnées d'une tuile à celles de sa tuile source.
 *
 * @details L'échelle vaut une puissance de deux négative, selon la différence de niveaux. Le décalage est la
 * position de la tuile dans son ancêtre. Le shader applique ensuite une simple multiplication et une addition.
 *
 * @param tile tuile affichée
 * @param src tuile source, elle-même ou un ancêtre
 * @param[out] out échelle en x et y, puis décalage en x et y
 */
static void uvTransform(const TileId& tile, const TileId& src, float out[4]) {
    const double s = qPow(2.0, src.z - tile.z);
    out[0] = out[1] = float(s);
    out[2] = float(tile.x * s - src.x);
    out[3] = float(tile.y * s - src.y);
}

/**
 * @brief Attache les textures de relief d'une tuile, ou un relief plat à défaut.
 *
 * @details Cherche la meilleure tuile de relief, calcule la transformation de ses coordonnées et l'attache avec
 * ses grandeurs dérivées. Un indicateur prévient le shader quand aucun relief n'est disponible.
 *
 * @param p programme actif
 * @param tile tuile à dessiner
 */
void GlobeRenderer::bindHeights(Program& p, const TileId& tile) {
    TileId src;
    float uv[4] = {1, 1, 0, 0};
    const int relief = reliefLayer();
    const Texture* e = relief >= 0 ? best(relief, tile, m_layers[relief].servedLevel(tile), src) : nullptr;
    if (e) uvTransform(tile, src, uv);
    gl.BindTextureUnit(0, e ? e->height : m_flatHeight);
    gl.BindTextureUnit(1, e ? e->derived : m_flatDerived);
    gl.ProgramUniform4f(p.id, loc(p, "uHeightUv"), uv[0], uv[1], uv[2], uv[3]);
    set(p, "uHasElevation", e ? 1 : 0);
}

/** @brief Côtés nominaux (m) des trois océans simulés, repris de ocean_common.glsl. */
static constexpr double kOceanPatch[3] = {1600.0, 173.0, 23.0};
/** @brief Côté nominal (m) du motif des rafales. */
constexpr double kGustPatch = 150000.0;

/**
 * @brief Couche d'eau à dessiner.
 *
 * @details Cherche la première couche d'eau visible. Sans relief, la mer n'est pas connue et l'eau n'est pas dessinée.
 *
 * @return son indice, ou -1 si elle est absente ou masquée
 */
int GlobeRenderer::waterLayer() const {
    if (reliefLayer() < 0) return -1;
    for (int i : m_order)
        if (m_layers[i].type == LayerType::Water && m_layers[i].active()) return i;
    return -1;
}

/**
 * @brief Images utiles pour une tuile, sans celles qui sont entièrement cachées.
 *
 * @details Parcourt les couches de haut en bas. Dès qu'une image chargée couvre toute la tuile sans transparence, ce qui
 * se trouve dessous est ignoré, sauf les lumières nocturnes, qui s'ajoutent toujours. Le coût dépend donc des images
 * visibles et non du nombre de couches cochées.
 *
 * @param id tuile
 * @param water indice de la couche d'eau, ou -1
 * @param[out] slot nombre d'images situées sous l'eau, -1 si l'eau est absente ou cachée
 * @param[out] missing couches utiles, chargées ou non
 * @return les images, de la première dessinée à la dernière
 */
QList<GlobeRenderer::Drape> GlobeRenderer::drapes(const TileId& id, int water, int& slot, QList<int>* missing) {
    QList<Drape> out;
    int above = -1;
    bool covered = false;
    for (qsizetype i = m_order.size(); i-- > 0;) {
        const int s = m_order.at(i);
        const LayerDesc& l = m_layers[s];
        if (!l.active() || (covered && l.blend != BlendMode::Night)) continue;
        if (l.type == LayerType::Water) {
            if (s == water && !covered) above = int(out.size());
            continue;
        }
        if (missing) missing->append(s);
        TileId source;
        const Texture* t = best(s, id, l.servedLevel(id), source);
        if (!t || out.size() == kMaxImagery) continue;
        out.append({s, t, source});
        covered |= t->opaque && l.blend == BlendMode::Normal && l.opacity >= 1 && l.heightMin <= -20000 && l.heightMax >= 20000;
    }
    std::reverse(out.begin(), out.end());
    slot = above < 0 ? -1 : int(out.size()) - above;
    return out;
}

/**
 * @brief Calcule la houle de l'image en cours.
 *
 * @details Trois shaders de calcul se suivent : le spectre des vagues à l'instant courant, sa transformée de Fourier
 * inverse par lignes puis par colonnes, et les textures lues par le terrain. Leurs niveaux réduits sont ensuite
 * recalculés. Rien n'est fait si ni l'heure ni les réglages n'ont changé. Le seuil d'écume est réglé pour que la part de
 * mer blanchie suive le vent, selon la loi de Monahan et O'Muircheartaigh.
 */
void GlobeRenderer::simulateOcean() {
    const double time = std::fmod(m_time, 3600.0);
    const bool changed = m_oceanKey[0] != settings.waveHeight || m_oceanKey[1] != settings.windDirection || m_oceanTime < 0;
    if (!changed && time == m_oceanTime) return;
    const double step = changed ? 1e3 : qBound(0.0, std::fmod(time - m_oceanTime + 3600.0, 3600.0), 1e3);
    m_oceanTime = time;
    m_oceanKey[0] = settings.waveHeight;
    m_oceanKey[1] = settings.windDirection;

    // Vent équivalent, part de mer couverte d'écume, puis seuil d'une loi normale qui laisse passer cette part.
    const double wind = qSqrt(qMax(0.03, double(settings.waveHeight)) * 9.81 / 0.21);
    const double cover = qBound(1e-7, 3.84e-6 * qPow(wind, 3.41), 0.2);
    const double tail = qSqrt(-2.0 * qLn(cover)), z = tail - (2.30753 + 0.27061 * tail) / (1.0 + 0.99229 * tail + 0.04481 * tail * tail);
    constexpr double kSteepness = 0.12;   // écart type du resserrement dans les deux premiers océans

    gl.UseProgram(m_oceanSpectrum.id);
    set(m_oceanSpectrum, "uTime", float(time));
    set(m_oceanSpectrum, "uWaveHeight", settings.waveHeight);
    // Le vent vient de l'azimut donné ; les vagues avancent à l'opposé.
    set(m_oceanSpectrum, "uWindAngle", float((270.0 - double(settings.windDirection)) * kDeg));
    gl.BindImageTexture(0, m_oceanField, 0, 1, 0, glc::READ_WRITE, glc::RGBA32F);
    gl.DispatchCompute(kOceanSize / 8, kOceanSize / 8, 3);
    gl.UseProgram(m_oceanFft.id);
    for (int columns = 0; columns < 2; ++columns) {
        gl.Barrier(glc::SHADER_IMAGE_ACCESS_BARRIER_BIT);
        set(m_oceanFft, "uColumns", columns);
        gl.DispatchCompute(1, kOceanSize, 3);
    }
    gl.Barrier(glc::SHADER_IMAGE_ACCESS_BARRIER_BIT);
    gl.UseProgram(m_oceanMaps.id);
    set(m_oceanMaps, "uFoamThreshold", float(z * kSteepness));
    set(m_oceanMaps, "uFoamKeep", float(qExp(-step / 1.5)));
    gl.BindImageTexture(1, m_oceanWaves, 0, 1, 0, glc::WRITE_ONLY, glc::RGBA16F);
    gl.BindImageTexture(2, m_oceanMoments, 0, 1, 0, glc::READ_WRITE, glc::RGBA16F);
    gl.DispatchCompute(kOceanSize / 8, kOceanSize / 8, 3);
    gl.Barrier(glc::SHADER_IMAGE_ACCESS_BARRIER_BIT | glc::TEXTURE_FETCH_BARRIER_BIT | glc::TEXTURE_UPDATE_BARRIER_BIT);
    gl.GenerateTextureMipmap(m_oceanWaves);
    gl.GenerateTextureMipmap(m_oceanMoments);
}

// --- Bâtiments ----------------------------------------------------------------------

/**
 * @brief Choisit la source de bâtiments d'une cellule.
 *
 * @details Parcourt les couches de bâtiments dans l'ordre du catalogue et retient la première qui a quelque chose ici. Une tuile
 * vide, absente ou en échec laisse la place à la source suivante, donc deux sources ne se superposent jamais. Une tuile en
 * route fait attendre, pour ne pas montrer une source puis l'autre.
 *
 * @param cell cellule, au niveau kBuildingCell
 * @param ask vrai pour demander les tuiles manquantes
 * @param[out] block bâtiments trouvés
 * @return faux s'il n'y a rien à dessiner
 */
bool GlobeRenderer::pickBlock(const TileId& cell, bool ask, Block& block) {
    for (int s = 0; s < int(m_layers.size()); ++s) {
        const LayerDesc& l = m_layers[s];
        if (l.type != LayerType::Buildings || !l.active() || !l.area.intersects(cell)) continue;
        block.key = {s, cell.ancestor(l.tileLevel)};
        if (ask) request(s, block.key.id);
        const auto it = m_textures.find(block.key);
        if (it == m_textures.end() || (!it->ready && !it->failed)) return false;
        if (!it->ready) continue;
        const int side = 1 << (kBuildingCell - block.key.id.z);
        const int i = (cell.y - block.key.id.y * side) * side + cell.x - block.key.id.x * side;
        if (!it->mesh || i + 1 >= it->mesh->first.size()) continue;
        block.first = it->mesh->first[i];
        block.count = it->mesh->first[i + 1] - block.first;
        if (block.count == 0) continue;
        it->lastUse = m_frame;
        return true;
    }
    return false;
}

/**
 * @brief Dresse la liste des bâtiments de l'image et demande ceux qui manquent.
 *
 * @details Une cellule est retenue dès qu'une de ses tuiles de terrain atteint le niveau d'activation : les bâtiments
 * apparaissent donc près de la caméra et pas à l'horizon. Rien n'est dessiné là où le relief affiché est un modèle de surface,
 * qui contient déjà les bâtiments. Les cellules voisines déjà chargées sont ajoutées pour leurs ombres,
 * si elles sont hors champ.
 *
 * @param tiles tuiles de terrain visibles
 */
void GlobeRenderer::collectBlocks(const QList<VisibleTile>& tiles) {
    m_blocks.clear();
    int level = 99;
    for (const LayerDesc& l : std::as_const(m_layers))
        if (l.type == LayerType::Buildings && l.active()) level = qMin(level, qMax(l.minLevel, kBuildingCell));
    if (level == 99) return;
    QList<TileId> cells;
    QSet<TileId> known, covered, distant;
    for (const VisibleTile& t : tiles) {   // de la plus proche à la plus lointaine
        if (t.id.z < level) { distant.insert(t.id.ancestor(kBuildingCell)); continue; }
        const TileId cell = t.id.ancestor(kBuildingCell);
        if (!known.contains(cell)) { known.insert(cell); cells.append(cell); }
        TileId source;
        const Texture* relief = bestHeights(t.id, source);
        if (relief && relief->surface) covered.insert(cell);
    }
    Block block;
    for (const TileId& c : std::as_const(cells))
        if (!covered.contains(c) && pickBlock(c, true, block)) m_blocks.append(block);
    if (!settings.shadows) return;
    block.visible = false;
    for (const TileId& c : std::as_const(cells))
        for (int k = 0; k < 9; ++k) {
            const TileId n{c.z, c.x + k % 3 - 1, c.y + k / 3 - 1};
            if (known.contains(n)) continue;
            known.insert(n);
            bool shown = false;   // à l'écran mais trop loin : une ombre sans son bâtiment surprendrait
            for (int z = 0; z <= n.z && !shown; ++z) shown = distant.contains(n.ancestor(z));
            if (shown) continue;
            if (pickBlock(n, false, block)) m_blocks.append(block);
        }
}

/**
 * @brief Pose les bâtiments sur le relief chargé, quelques-uns par image.
 *
 * @details L'altitude de la base est la plus basse de quatre points du contour. Elle dépend des tuiles de relief présentes, donc
 * elle est revue à chaque arrivée. Le travail est réparti sur plusieurs images, en commençant par les tuiles posées sur le
 * relief le plus ancien, pour que toutes finissent par passer.
 */
void GlobeRenderer::settleBlocks() {
    m_unsettled = false;
    QList<Texture*> stale;
    for (const Block& b : std::as_const(m_blocks)) {
        Texture* t = &m_textures[b.key];
        if (t->epoch != m_reliefEpoch && !stale.contains(t)) stale.append(t);
    }
    std::stable_sort(stale.begin(), stale.end(), [](const Texture* a, const Texture* b) { return a->epoch < b->epoch; });
    qsizetype budget = 3000;
    for (Texture* t : std::as_const(stale)) {
        if (budget <= 0) { m_unsettled = true; break; }
        const QList<BuildingFoot>& feet = t->mesh->feet;
        QList<float> bases(feet.size());
        for (qsizetype i = 0; i < feet.size(); ++i) {
            double low = 1e9;
            for (int k = 0; k < BuildingFoot::kPoints; ++k) low = qMin(low, groundHeight(feet[i].lat[k], feet[i].lon[k]));
            bases[i] = float(low);
        }
        gl.NamedBufferSubData(t->bases, 0, bases.size() * qsizetype(sizeof(float)), bases.constData());
        t->epoch = m_reliefEpoch;
        budget -= feet.size();
    }
}

/**
 * @brief Remplit la table qui associe à chaque endroit sa photo aérienne, puis l'envoie si elle a changé.
 *
 * @details Le terrain est dessiné tuile par tuile, avec ses images. Un bâtiment chevauche plusieurs de ces tuiles : son shader
 * cherche donc la bonne image dans une table, à raison d'une case par tuile du niveau 19. La photo retenue est l'image normale
 * la plus haute dans l'ordre des couches, assez opaque et au moins de niveau 15 : au-delà, un toit ne ferait que quelques
 * pixels. Chaque cellule reçoit d'abord sa photo d'ensemble, utile quand le sol est hors champ mais pas le toit, puis les
 * tuiles visibles la précisent, de la plus lointaine à la plus proche.
 *
 * @param tiles tuiles de terrain visibles
 */
void GlobeRenderer::updatePhotos(const QList<VisibleTile>& tiles) {
    m_photos.fill(Photo());
    const auto fill = [this](const TileId& wanted) {
        const TileId id = wanted.ancestor(kPhotoLevel);
        for (qsizetype i = m_order.size(); i-- > 0;) {
            const LayerDesc& l = m_layers[m_order.at(i)];
            if (l.type != LayerType::Imagery || l.blend != BlendMode::Normal || !l.active() || l.opacity < 0.5f) continue;
            TileId source;
            const Texture* t = best(m_order.at(i), id, l.servedLevel(id), source);
            if (!t || t->pool < 0 || source.z < 15) continue;
            const int down = kPhotoLevel - id.z, up = kPhotoLevel - source.z, side = 1 << down;
            const double scale = qPow(2.0, -up);
            for (int y = id.y << down, y1 = y + side; y < y1; ++y)
                for (int x = id.x << down, x1 = x + side; x < x1; ++x) {
                    Photo& p = m_photos[qsizetype(y & (kPhotoSide - 1)) * kPhotoSide + (x & (kPhotoSide - 1))];
                    p.tile = quint32(t->pool + 1) | quint32(t->slice) << 8;
                    p.key = quint32(up) | quint32(qRound(l.opacity * 255.f)) << 8 | quint32((x >> 8) & 255) << 16 | quint32((y >> 8) & 255) << 24;
                    p.offset[0] = float(x * scale - source.x);
                    p.offset[1] = float(y * scale - source.y);
                }
            return;
        }
    };
    QSet<TileId> done;
    for (qsizetype i = tiles.size(); i-- > 0;) {
        const TileId cell = tiles[i].id.ancestor(kBuildingCell);
        if (cell.z < kBuildingCell || done.contains(cell)) continue;
        done.insert(cell);
        fill(cell);
    }
    for (qsizetype i = tiles.size(); i-- > 0;)
        if (tiles[i].id.z > kBuildingCell) fill(tiles[i].id);
    const qsizetype bytes = m_photos.size() * qsizetype(sizeof(Photo));
    if (std::memcmp(m_photos.constData(), m_sentPhotos.constData(), size_t(bytes)) == 0) return;
    gl.NamedBufferSubData(m_photoBuffer, 0, bytes, m_photos.constData());
    m_sentPhotos = m_photos;
}

/**
 * @brief Dessine les bâtiments.
 *
 * @details Les bâtiments jamais posés sur un relief attendent l'image suivante. Pour une carte d'ombre, les cellules hors du
 * volume éclairé sont écartées.
 *
 * @param p programme actif
 * @param origin origine des coordonnées de rendu (m, ECEF)
 * @param box volume d'ombre, ou nullptr pour la vue
 */
void GlobeRenderer::drawBlocks(Program& p, const Vec3d& origin, const ShadowBox* box) {
    if (m_blocks.isEmpty()) return;
    gl.UseProgram(p.id);
    gl.BindVertexArray(m_buildingVao);
    set(p, "uExaggeration", settings.exaggeration);
    for (const Block& b : std::as_const(m_blocks)) {
        const auto it = m_textures.constFind(b.key);
        if (it == m_textures.constEnd() || !it->epoch || (!box && !b.visible)) continue;
        const BuildingMesh& m = *it->mesh;
        const Vec3d offset = m.center - origin;
        if (box) {
            const double reach = box->radius + metersPerPixel(b.key.id.z, tileLat(b.key.id.y + 0.5, b.key.id.z), 1) + 10000;
            if (qFabs(dot(offset, box->x)) > reach || qFabs(dot(offset, box->y)) > reach) continue;
        }
        const Vec3d east = normalize(Vec3d{-m.up.y, m.up.x, 0});
        set(p, "uTileOffset", offset);
        set(p, "uUp", m.up);
        set(p, "uEast", east);
        set(p, "uNorth", cross(m.up, east));
        const int cells = 1 << (kPhotoLevel - b.key.id.z);
        set(p, "uPhotoScale", float(cells));
        if (!box) gl.ProgramUniform2f(p.id, loc(p, "uPhotoBase"), float(b.key.id.x * cells), float(b.key.id.y * cells));
        gl.BindBufferBase(glc::SHADER_STORAGE_BUFFER, 0, it->bases);
        gl.VertexArrayVertexBuffer(m_buildingVao, 0, it->vertices, 0, int(sizeof(BuildingVertex)));
        gl.DrawArrays(glc::TRIANGLES, b.first, b.count);
        if (!box) ++stats.buildings;
    }
    gl.BindBufferBase(glc::SHADER_STORAGE_BUFFER, 0, 0);
}

/**
 * @brief Dessine les cascades d'ombre.
 *
 * @details Dessine le terrain vu depuis la lumière dans trois cartes de profondeur, de surfaces croissantes autour
 * du point visé. Leur rayon varie par paliers et leur centre est calé sur la grille des texels, pour que les
 * ombres ne scintillent pas en mouvement. Rien n'est dessiné si la vue est trop lointaine ou la lumière sous
 * l'horizon.
 *
 * @param cam caméra
 * @param sun direction vers la lumière
 * @param sp paramètres de sélection de l'image en cours
 */
void GlobeRenderer::renderShadows(const Camera& cam, const Vec3d& sun, const SelectParams& sp) {
    m_cascadeCount = 0;
    const Vec3d up = geodeticUp(cam.lat, cam.lon);
    const double sinEl = dot(sun, up);
    // Vu de trop loin, le relief ne projette rien de visible ; sous l'horizon, rien à projeter.
    if (!settings.shadows || settings.shadowStrength <= 0 || cam.range > 1.5e6 || sinEl < -0.03 || reliefLayer() < 0) return;

    Program& P = m_shadowProg;
    set(P, "uHeightTex", 0);
    set(P, "uExaggeration", settings.exaggeration);
    gl.DepthFunc(glc::LESS);
    gl.Viewport(0, 0, kShadowSize, kShadowSize);
    const float one = 1.f;
    static const double kReach[kCascades] = {0.5, 1.8, 7.0};
    for (int i = 0; i < kCascades; ++i) {
        ShadowBox b;
        b.center = toEcef({cam.lat, cam.lon, cam.targetHeight});
        b.z = sun;
        b.x = normalize(cross(qFabs(sun.z) < 0.9 ? Vec3d{0, 0, 1} : Vec3d{1, 0, 0}, sun));
        b.y = cross(b.z, b.x);
        // Rayon par paliers et centre calé sur les texels : l'ombre ne scintille pas en bougeant.
        b.radius = qPow(2.0, std::ceil(2.0 * std::log2(qMax(200.0, cam.range * kReach[i]))) / 2.0);
        const double texel = 2 * b.radius / kShadowSize;
        const double cx = dot(b.center, b.x), cy = dot(b.center, b.y);
        b.shiftX = cx - std::floor(cx / texel) * texel;
        b.shiftY = cy - std::floor(cy / texel) * texel;
        b.behind = 2 * b.radius;
        b.ahead = b.radius + qMin(150000.0, 9000.0 * settings.exaggeration / qMax(0.05, sinEl));
        b.cellSize = texel * 6;
        const Vec3d x = b.x * (1 / b.radius), y = b.y * (1 / b.radius), z = b.z * (-1 / (b.ahead + b.behind));
        const float m[16] = {float(x.x), float(y.x), float(z.x), 0, float(x.y), float(y.y), float(z.y), 0, float(x.z), float(y.z), float(z.z), 0,
                             float(b.shiftX / b.radius), float(b.shiftY / b.radius), float(b.ahead / (b.ahead + b.behind)), 1};
        std::copy(m, m + 16, m_cascades[i].matrix);
        m_cascades[i].bias = float(texel * 3.0);

        gl.BindFramebuffer(glc::FRAMEBUFFER, m_shadowFbo[i]);
        gl.ClearNamedFramebufferfv(m_shadowFbo[i], glc::DEPTH, 0, &one);
        gl.UseProgram(P.id);
        gl.BindVertexArray(m_vao);
        gl.ProgramUniformMatrix4fv(P.id, loc(P, "uViewProj"), 1, 0, m);
        for (const TileId& id : selectShadowTiles(b, sp)) {
            const Mesh& mesh = meshFor(id);
            bindHeights(P, id);
            set(P, "uTileOffset", mesh.center - b.center);
            set(P, "uSkirt", float(metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) * 0.03));
            gl.VertexArrayVertexBuffer(m_vao, 0, mesh.vbo, 0, int(sizeof(Vertex)));
            gl.DrawElements(glc::TRIANGLES, m_indexCount, glc::UNSIGNED_SHORT, nullptr);
            ++stats.shadowTiles;
        }
        gl.ProgramUniformMatrix4fv(m_buildingShadow.id, loc(m_buildingShadow, "uViewProj"), 1, 0, m);
        drawBlocks(m_buildingShadow, b.center, &b);
    }
    m_cascadeCount = kCascades;
}

// --- Rendu -------------------------------------------------------------------------

/**
 * @brief Dessine une image et met à jour wanted().
 *
 * @details Transfère quelques tuiles reçues, choisit les tuiles visibles et note celles qui manquent. Dessine
 * ensuite les ombres, puis le terrain dans un tampon à grande dynamique, avec une projection relative à la caméra
 * et une profondeur inversée qui reste précise du sol à l'orbite. Une passe plein écran ajoute l'atmosphère, les
 * étoiles et la correction des tons. L'état OpenGL attendu par Qt est enfin rétabli, et les caches sont purgés.
 *
 * @param targetFbo tampon d'image de destination
 * @param width largeur (pixels)
 * @param height hauteur (pixels)
 * @param cam caméra
 * @param sun direction unitaire vers la lumière, en repère terrestre
 * @param timeSec temps courant (s), pour les vagues et les nouveaux essais
 */
void GlobeRenderer::render(unsigned targetFbo, int width, int height, const Camera& cam, const Vec3d& sun, double timeSec) {
    if (width < 1 || height < 1 || !m_terrain.id) return;
    ++m_frame;
    m_time = timeSec;
    processUploads(24);
    resizeTargets(width, height);
    m_wanted.clear();
    m_wantedSet.clear();
    {   // Déjà décodées, en attente de transfert : ne pas les redemander.
        QMutexLocker g(&m_inboxLock);
        for (const auto& p : m_inbox) m_wantedSet.insert(p.key);
    }

    const float exag = settings.exaggeration;
    SelectParams sp;
    sp.cam = cam.frame(double(width) / height);
    sp.viewportH = height;
    sp.texelError = settings.texelError;
    int top = 0;
    for (const auto& l : m_layers)
        if (l.active() && (l.type == LayerType::Imagery || l.type == LayerType::Elevation)) {
            if (l.world) top = qMax(top, l.maxLevel);
            for (const Coverage& c : l.local) top = qMax(top, c.maxLevel);
        }
    sp.maxLevel = qBound(sp.minLevel, top + 1, LocalLayer::kMaxLevel);
    sp.maxLevelAt = [&](const TileId& id) {
        int z = 0;
        for (const LayerDesc& l : m_layers)
            if (l.active() && (l.type == LayerType::Imagery || l.type == LayerType::Elevation)) z = qMax(z, l.finestLevel(id) + 1);
        return z;
    };
    sp.heights = [&](const TileId& id) {
        TileId f;
        const Texture* t = bestHeights(id, f);
        return t ? HeightRange{qMax(0.f, t->lo) * exag, qMax(0.f, t->hi) * exag} : HeightRange{};
    };
    const QList<VisibleTile> tiles = selectTiles(sp);

    const int relief = reliefLayer();
    // Demandes : la tuile voulue, plus un ancêtre lointain pour un affichage progressif.
    const auto ask = [&](int layer, const TileId& id, int coarser) {
        const LayerDesc& l = m_layers[layer];
        const int z = l.servedLevel(id);
        if (z < 0) return;
        const int fine = l.servedLevel(id.ancestor(qMax(0, z - coarser))) == z - coarser ? z - coarser : z;
        request(layer, id.ancestor(fine));
        if (fine > 3 && l.servedLevel(id.ancestor(fine - 3)) == fine - 3) request(layer, id.ancestor(fine - 3));
    };
    for (int s = 0; s < int(m_layers.size()); ++s) {
        const LayerDesc& l = m_layers[s];
        const bool needed = l.type == LayerType::Imagery || s == relief;
        if (needed && l.active() && l.servedLevel({0, 0, 0}) == 0) request(s, {0, 0, 0});
    }
    if (relief >= 0)
        for (const auto& t : tiles) ask(relief, t.id, 0);
    int active = 0;
    for (const LayerDesc& l : std::as_const(m_layers)) active += l.type == LayerType::Imagery && l.active();
    // Peu de couches : toutes sont chargées, et changer leur ordre est immédiat. Au-delà, celles qui sont cachées
    // attendent, et la finesse baisse si les images restantes ne tiennent pas dans le cache.
    constexpr int kFewLayers = 12, kBudget = 2200;
    if (active <= kFewLayers) {
        for (int s : std::as_const(m_order))
            if (m_layers[s].active() && m_layers[s].type == LayerType::Imagery)
                for (const auto& t : tiles) ask(s, t.id, 0);
    } else {
        QList<TileKey> needed;
        for (const auto& t : tiles) {
            int slot = 0;
            QList<int> useful;
            drapes(t.id, -1, slot, &useful);
            for (int s : std::as_const(useful)) needed.append(TileKey{s, t.id});
        }
        int coarser = 0;
        while ((needed.size() >> (2 * coarser)) > kBudget && coarser < 4) ++coarser;
        for (const auto& n : std::as_const(needed)) ask(n.source, n.id, coarser);
    }
    if (relief != m_lastRelief) { m_lastRelief = relief; ++m_reliefEpoch; }
    collectBlocks(tiles);
    settleBlocks();
    std::stable_sort(m_wanted.begin(), m_wanted.end(),
                     [](const TileKey& a, const TileKey& b) { return a.id.z < b.id.z; });

    // Vue relative à la caméra : seuls les décalages, calculés en double, passent en float.
    const CameraFrame& c = sp.cam;
    const double f = 1.0 / c.tanHalfFov, nearPlane = qBound(0.05, cam.range * 0.001, 1000.0);
    const Vec3d r = c.right * (f / c.aspect), u = c.up * f, d = c.forward;
    // Z inversé, plan lointain à l'infini : profondeur = near / distance.
    const float vp[16] = {
        float(r.x), float(u.x), 0, float(d.x),
        float(r.y), float(u.y), 0, float(d.y),
        float(r.z), float(u.z), 0, float(d.z),
        0, 0, float(nearPlane), 0};

    const float black[4] = {0, 0, 0, 0}, zero = 0.f;
    gl.Disable(glc::BLEND);
    gl.Disable(glc::CULL_FACE);
    gl.Disable(glc::SCISSOR_TEST);
    gl.Disable(glc::FRAMEBUFFER_SRGB);
    gl.ClipControl(glc::LOWER_LEFT, glc::ZERO_TO_ONE);
    gl.Enable(glc::DEPTH_TEST);
    gl.DepthMask(1);
    stats = {};
    const int water = waterLayer();
    if (water >= 0) simulateOcean();
    renderShadows(cam, sun, sp);
    gl.DepthFunc(glc::GREATER);
    gl.BindFramebuffer(glc::FRAMEBUFFER, m_fbo);
    gl.Viewport(0, 0, width, height);
    gl.ClearNamedFramebufferfv(m_fbo, glc::COLOR, 0, black);
    gl.ClearNamedFramebufferfv(m_fbo, glc::DEPTH, 0, &zero);
    gl.PolygonMode(glc::FRONT_AND_BACK, settings.wireframe ? glc::LINE : glc::FILL);

    Program& P = m_terrain;
    gl.UseProgram(P.id);
    gl.BindVertexArray(m_vao);
    gl.ProgramUniformMatrix4fv(P.id, loc(P, "uViewProj"), 1, 0, vp);
    set(P, "uSunDir", sun);
    set(P, "uExaggeration", exag);
    set(P, "uReliefShading", settings.reliefShading);
    set(P, "uSkyOcclusion", settings.skyOcclusion);
    set(P, "uHypsometry", settings.hypsometry);
    set(P, "uSlopeOverlay", settings.slopeOverlay);
    set(P, "uContours", settings.contours);
    set(P, "uContourInterval", settings.contourInterval);
    // Eau. Ses deux textures suivent les réserves d'images : 30 unités en tout, contre 32 sur les cartes courantes.
    constexpr int kWaveUnit = 4 + kPools;
    set(P, "uWaves", kWaveUnit);
    set(P, "uMoments", kWaveUnit + 1);
    gl.BindTextureUnit(unsigned(kWaveUnit), m_oceanWaves);
    gl.BindTextureUnit(unsigned(kWaveUnit + 1), m_oceanMoments);
    set(P, "uWaterOpacity", water >= 0 ? m_layers[water].opacity : 0.f);
    set(P, "uWaveHeight", settings.waveHeight);
    set(P, "uFoam", settings.foam);
    set(P, "uClarity", qMax(1.f, settings.waterClarity));
    // Au-dessus de kWaveAltitude, le motif grandit avec l'altitude : il occupe toujours la même place à l'écran. Il grandit
    // aussi vers les pôles, où Mercator dilate les distances. L'altitude varie sans saut, même quand le regard se libère.
    constexpr double kWaveAltitude = 1200.0;
    const double zoomed = settings.wavesAtAnyZoom ? qMax(1.0, toGeodetic(c.position).h / kWaveAltitude) : 1.0;
    const double octave = std::log2(zoomed / qMax(0.05, qCos(cam.lat)));
    const double waveScale = qPow(2.0, std::floor(octave));
    set(P, "uWaveScale[0]", float(waveScale));
    set(P, "uWaveScale[1]", float(2 * waveScale));
    set(P, "uWaveBlend", float(octave - std::floor(octave)));
    set(P, "uHeightTex", 0);
    set(P, "uDerivedTex", 1);
    set(P, "uTransmittance", 2);
    gl.BindTextureUnit(2, m_lut);

    for (int i = 0; i < kPools; ++i) {
        set(P, QByteArray("uPool[").append(QByteArray::number(i)).append("]").constData(), 4 + i);
        gl.BindTextureUnit(unsigned(4 + i), m_pools[i].tex);
    }

    static const char* kShadowMat[] = {"uShadowMat[0]", "uShadowMat[1]", "uShadowMat[2]"};
    static const char* kShadowBias[] = {"uShadowBias[0]", "uShadowBias[1]", "uShadowBias[2]"};
    for (Program* p : {&m_terrain, &m_buildingProg}) {   // même lumière sur le sol et sur les bâtiments
        for (int i = 0; i < m_cascadeCount; ++i) {
            gl.ProgramUniformMatrix4fv(p->id, loc(*p, kShadowMat[i]), 1, 0, m_cascades[i].matrix);
            set(*p, kShadowBias[i], m_cascades[i].bias);
        }
        set(*p, "uShadowCount", m_cascadeCount);
        set(*p, "uShadowTex", 3);
        set(*p, "uShadowOffset", c.position - toEcef({cam.lat, cam.lon, cam.targetHeight}));
        // S'efface en s'éloignant plutôt que de disparaître d'un coup.
        set(*p, "uShadowStrength", settings.shadowStrength * float(qBound(0.0, (1.5e6 - cam.range) / 7.0e5, 1.0)));
        set(*p, "uShadowSoftness", settings.shadowSoftness);
    }
    gl.BindTextureUnit(3, m_shadowTex);

    for (const auto& t : tiles) {
        const Mesh& m = meshFor(t.id);
        bindHeights(P, t.id);
        int count = 0, slot = -1;
        const QList<Drape> images = drapes(t.id, water, slot);
        for (const Drape& d : images) {
            const LayerDesc& l = m_layers[d.layer];
            float uv[4];
            uvTransform(t.id, d.source, uv);
            gl.ProgramUniform4f(P.id, loc(P, m_layerNames[count * 3].constData()), float(d.texture->pool), float(d.texture->slice), 0.f, 0.f);
            gl.ProgramUniform4f(P.id, loc(P, m_layerNames[count * 3 + 1].constData()), uv[0], uv[1], uv[2], uv[3]);
            gl.ProgramUniform4f(P.id, loc(P, m_layerNames[count * 3 + 2].constData()), l.opacity, float(int(l.blend)), l.heightMin, l.heightMax);
            ++count;
        }
        set(P, "uLayerCount", count);
        set(P, "uWaterSlot", slot);
        if (slot >= 0) {
            // Position de la tuile dans chaque motif, calculée en double : les vagues restent fixées au globe. Le nombre
            // de motifs autour de la Terre est entier, donc sans raccord au 180e méridien.
            static const char* kNames[] = {"uWaveOrigin[0]", "uWaveOrigin[1]", "uWaveOrigin[2]", "uWaveOrigin[3]",
                                          "uWaveOrigin[4]", "uWaveOrigin[5]", "uWaveOrigin[6]"};
            const double span = qPow(2.0, -t.id.z);
            for (int i = 0; i < 7; ++i) {
                const double patch = i < 6 ? kOceanPatch[i % 3] * waveScale * (1 + i / 3) : kGustPatch;
                const double turns = qMax(1.0, std::floor(2 * kPi * kWgsA / patch + 0.5));
                const double x = t.id.x * span * turns, y = t.id.y * span * turns;
                set(P, kNames[i], Vec3d{x - std::floor(x), y - std::floor(y), span * turns});
            }
        }
        set(P, "uTileOffset", m.center - c.position);
        const double size = metersPerPixel(t.id.z, tileLat(t.id.y + 0.5, t.id.z), 1);
        set(P, "uSkirt", float(size * 0.03));
        gl.VertexArrayVertexBuffer(m_vao, 0, m.vbo, 0, int(sizeof(Vertex)));
        gl.DrawElements(glc::TRIANGLES, m_indexCount, glc::UNSIGNED_SHORT, nullptr);
        stats.deepestLevel = qMax(stats.deepestLevel, t.id.z);
    }
    Program& B = m_buildingProg;
    gl.ProgramUniformMatrix4fv(B.id, loc(B, "uViewProj"), 1, 0, vp);
    set(B, "uSunDir", sun);
    set(B, "uSkyOcclusion", settings.skyOcclusion);
    set(B, "uTransmittance", 2);
    for (int i = 0; i < kPools; ++i) set(B, QByteArray("uPool[").append(QByteArray::number(i)).append("]").constData(), 4 + i);
    const bool photos = settings.roofPhotos && !m_blocks.isEmpty();
    if (photos) updatePhotos(tiles);
    set(B, "uRoofPhoto", photos ? 1 : 0);
    gl.BindBufferBase(glc::SHADER_STORAGE_BUFFER, 1, m_photoBuffer);
    drawBlocks(B, c.position, nullptr);
    gl.BindBufferBase(glc::SHADER_STORAGE_BUFFER, 1, 0);
    stats.tiles = int(tiles.size());
    stats.wanted = int(m_wanted.size());

    // Atmosphère, étoiles et tonemapping, d'après la couleur HDR et la profondeur.
    gl.PolygonMode(glc::FRONT_AND_BACK, glc::FILL);
    gl.Disable(glc::DEPTH_TEST);
    gl.DepthMask(0);
    gl.Viewport(0, 0, width, height);
    gl.BindVertexArray(m_emptyVao);
    if (settings.contactShadows) {
        Program& C = m_contactProg;
        gl.BindFramebuffer(glc::FRAMEBUFFER, m_contactFbo);
        gl.UseProgram(C.id);
        gl.BindTextureUnit(1, m_depthTex);
        set(C, "uDepth", 1);
        set(C, "uNear", float(nearPlane));
        gl.ProgramUniform2f(C.id, loc(C, "uTan"), float(c.tanHalfFov * c.aspect), float(c.tanHalfFov));
        gl.DrawArrays(glc::TRIANGLES, 0, 3);
    }
    // Lissage et netteté travaillent sur l'image finie : la composition passe alors par une image intermédiaire.
    const bool sharpen = settings.sharpen && settings.sharpness > 0;
    gl.BindFramebuffer(glc::FRAMEBUFFER, settings.smoothEdges || sharpen ? m_screenFbo[0] : targetFbo);
    Program& Q = m_composite;
    gl.UseProgram(Q.id);
    gl.BindTextureUnit(0, m_colorTex);
    gl.BindTextureUnit(1, m_depthTex);
    set(Q, "uColor", 0);
    set(Q, "uDepth", 1);
    set(Q, "uTransmittance", 2);
    set(Q, "uCamKm", c.position * 0.001);
    set(Q, "uRight", c.right * (c.tanHalfFov * c.aspect));
    set(Q, "uUp", c.up * c.tanHalfFov);
    set(Q, "uForward", c.forward);
    set(Q, "uSunDir", sun);
    set(Q, "uNearKm", float(nearPlane * 0.001));
    set(Q, "uExposure", settings.exposure);
    set(Q, "uStars", settings.stars ? 1 : 0);
    set(Q, "uAtmosphere", settings.atmosphere ? 1 : 0);
    set(Q, "uContact", 3);
    set(Q, "uContactShadows", settings.contactShadows ? 1 : 0);
    gl.BindTextureUnit(3, m_contactTex);
    gl.DrawArrays(glc::TRIANGLES, 0, 3);

    // Le lissage d'abord : la netteté renforcerait sinon les marches d'escalier.
    if (settings.smoothEdges) {
        gl.BindFramebuffer(glc::FRAMEBUFFER, sharpen ? m_screenFbo[1] : targetFbo);
        gl.UseProgram(m_smoothProg.id);
        gl.BindTextureUnit(0, m_screenTex[0]);
        set(m_smoothProg, "uImage", 0);
        gl.DrawArrays(glc::TRIANGLES, 0, 3);
    }
    if (sharpen) {
        gl.BindFramebuffer(glc::FRAMEBUFFER, targetFbo);
        gl.UseProgram(m_sharpenProg.id);
        gl.BindTextureUnit(0, m_screenTex[settings.smoothEdges ? 1 : 0]);
        set(m_sharpenProg, "uImage", 0);
        set(m_sharpenProg, "uAmount", settings.sharpness);
        gl.DrawArrays(glc::TRIANGLES, 0, 3);
    }

    // Remet l'état attendu par le code appelant (Qt).
    gl.BindVertexArray(0);
    gl.UseProgram(0);
    for (unsigned i = 0; i < unsigned(4 + kPools + 2); ++i) gl.BindTextureUnit(i, 0);
    gl.DepthMask(1);
    gl.DepthFunc(glc::LESS);
    gl.ClipControl(glc::LOWER_LEFT, glc::NEGATIVE_ONE_TO_ONE);

    evict();
    stats.textures = int(m_textures.size());
}

} // namespace gf
