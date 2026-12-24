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

/** @brief Sommet d'une tuile : position relative, normale, coordonnée de texture, indicateur de jupe. */
struct Vertex { float pos[3], up[3], uv[2], skirt; };

/**
 * @brief Lit un shader et remplace ses lignes d'inclusion.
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

int LayerDesc::servedLevel(const TileId& id) const {
    int level = world && id.z >= minLevel ? qMin(id.z, maxLevel) : -1;
    for (const Coverage& c : local)
        if (id.z >= c.minLevel && qMin(id.z, c.maxLevel) > level && c.intersects(id)) level = qMin(id.z, c.maxLevel);
    return level;
}

int LayerDesc::finestLevel(const TileId& id) const {
    int level = world ? maxLevel : 0;
    for (const Coverage& c : local)
        if (c.maxLevel > level && c.intersects(id)) level = c.maxLevel;
    return level;
}

// --- Shaders -------------------------------------------------------------------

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
                    link({{glc::VERTEX_SHADER, "terrain.vert"}, {glc::FRAGMENT_SHADER, "shadow.frag"}}, out[3]);
    if (!ok)
        for (int i = 0; i < kPrograms; ++i)
            if (out[i].id) { gl.DeleteProgram(out[i].id); out[i].id = 0; }
    return ok;
}

bool GlobeRenderer::reloadShaders(QString& error) {
    Program fresh[kPrograms];
    if (!buildPrograms(fresh, error)) return false;
    for (int i = 0; i < kPrograms; ++i) {
        if (m_programs[i].id) gl.DeleteProgram(m_programs[i].id);
        m_programs[i] = std::move(fresh[i]);
    }
    computeTransmittance();
    return true;
}

int GlobeRenderer::loc(Program& p, const char* name) {
    const auto it = p.locs.constFind(QByteArray::fromRawData(name, qsizetype(strlen(name))));   // recherche sans allocation
    if (it != p.locs.constEnd()) return it.value();
    const int location = gl.GetUniformLocation(p.id, name);
    p.locs.insert(QByteArray(name), location);
    return location;
}

void GlobeRenderer::computeTransmittance() {
    gl.UseProgram(m_lutProg.id);
    gl.BindImageTexture(0, m_lut, 0, 0, 0, glc::WRITE_ONLY, glc::RGBA16F);
    gl.DispatchCompute(kLutW / 8, kLutH / 8, 1);
    gl.Barrier(glc::SHADER_IMAGE_ACCESS_BARRIER_BIT | glc::TEXTURE_FETCH_BARRIER_BIT);
    gl.UseProgram(0);
}

// --- Initialisation -------------------------------------------------------------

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
    m_shaderDir = shaderDir;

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
    return reloadShaders(error);
}

QString GlobeRenderer::deviceInfo() const {
    if (!gl.GetString) return {};
    auto s = [&](unsigned e) { return QString::fromUtf8(reinterpret_cast<const char*>(gl.GetString(e))); };
    return QStringLiteral("%1 - OpenGL %2").arg(s(glc::RENDERER), s(glc::VERSION));
}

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
    for (unsigned* t : {&m_lut, &m_flatHeight, &m_flatDerived, &m_colorTex, &m_depthTex, &m_shadowTex})
        if (*t) { gl.DeleteTextures(1, t); *t = 0; }
    gl.DeleteFramebuffers(1, &m_fbo);
    gl.DeleteVertexArrays(1, &m_vao);
    gl.DeleteVertexArrays(1, &m_emptyVao);
    gl.DeleteBuffers(1, &m_ibo);
}

void GlobeRenderer::setLayers(QList<LayerDesc> layers) {
    for (Texture& t : m_textures) freeTexture(t);
    m_textures.clear();
    m_wanted.clear();
    { QMutexLocker g(&m_inboxLock); m_inbox.clear(); }
    m_layers = std::move(layers);
    m_elevation = -1;
    for (int i = 0; i < int(m_layers.size()); ++i)
        if (m_layers[i].type == LayerType::Elevation) { m_elevation = i; break; }
}

// --- Cache de tuiles ------------------------------------------------------------

void GlobeRenderer::submit(TilePayload&& p) {
    QMutexLocker g(&m_inboxLock);
    m_inbox.push_back(std::move(p));
}

bool GlobeRenderer::uploadsPending() {
    QMutexLocker g(&m_inboxLock);
    return !m_inbox.isEmpty();
}

void GlobeRenderer::freeTexture(Texture& t) {
    for (unsigned* id : {&t.color, &t.height, &t.derived})
        if (*id) { gl.DeleteTextures(1, id); *id = 0; }
}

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
    int levels = 1;
    while ((qMax(p.width, p.height) >> levels) > 0) ++levels;
    gl.PixelStorei(glc::UNPACK_ALIGNMENT, 4);
    if (!p.heights.isEmpty()) {
        t.height = make(glc::R32F, 1, glc::RED, glc::FLOAT_, p.heights.constData());
        t.derived = make(glc::RGBA16F, levels, glc::RGBA, glc::FLOAT_, p.derived.constData());
        t.heights = std::move(p.heights);
        t.lo = p.minHeight;
        t.hi = p.maxHeight;
    } else {
        t.color = make(glc::SRGB8_ALPHA8, levels, glc::RGBA, glc::UNSIGNED_BYTE, p.rgba.constData());
    }
    t.width = p.width;
    t.heightPx = p.height;
    t.ready = true;
    t.failed = false;
}

void GlobeRenderer::processUploads(int budget) {
    QList<TilePayload> batch;
    {
        QMutexLocker g(&m_inboxLock);
        for (int i = 0; i < budget && !m_inbox.isEmpty(); ++i) batch.append(m_inbox.takeFirst());
    }
    for (auto& p : batch) upload(p);
}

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

const GlobeRenderer::Texture* GlobeRenderer::bestHeights(const TileId& id, TileId& found) const {
    if (m_elevation < 0) return nullptr;
    for (int z = m_layers[m_elevation].servedLevel(id); z >= 0; --z) {
        const auto it = m_textures.find({m_elevation, id.ancestor(z)});
        if (it != m_textures.end() && it->ready) { found = it.key().id; return &it.value(); }
    }
    return nullptr;
}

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
}

// --- Géométrie -------------------------------------------------------------------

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

void GlobeRenderer::resizeTargets(int w, int h) {
    if (w == m_w && h == m_h) return;
    for (unsigned* t : {&m_colorTex, &m_depthTex})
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
    m_w = w;
    m_h = h;
}

// --- Capture ----------------------------------------------------------------------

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

void GlobeRenderer::bindHeights(Program& p, const TileId& tile) {
    TileId src;
    float uv[4] = {1, 1, 0, 0};
    const Texture* e = m_elevation >= 0 ? best(m_elevation, tile, m_layers[m_elevation].servedLevel(tile), src) : nullptr;
    if (e) uvTransform(tile, src, uv);
    gl.BindTextureUnit(0, e ? e->height : m_flatHeight);
    gl.BindTextureUnit(1, e ? e->derived : m_flatDerived);
    gl.ProgramUniform4f(p.id, loc(p, "uHeightUv"), uv[0], uv[1], uv[2], uv[3]);
    set(p, "uHasElevation", e ? 1 : 0);
}

void GlobeRenderer::renderShadows(const Camera& cam, const Vec3d& sun, const SelectParams& sp) {
    m_cascadeCount = 0;
    const Vec3d up = geodeticUp(cam.lat, cam.lon);
    const double sinEl = dot(sun, up);
    // Vu de trop loin, le relief ne projette rien de visible ; sous l'horizon, rien à projeter.
    if (!settings.shadows || settings.shadowStrength <= 0 || cam.range > 1.5e6 || sinEl < -0.03 || m_elevation < 0) return;

    Program& P = m_shadowProg;
    gl.UseProgram(P.id);
    gl.BindVertexArray(m_vao);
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
    }
    m_cascadeCount = kCascades;
}

// --- Rendu -------------------------------------------------------------------------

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
        if (l.opacity > 0) {
            if (l.world) top = qMax(top, l.maxLevel);
            for (const Coverage& c : l.local) top = qMax(top, c.maxLevel);
        }
    sp.maxLevel = qBound(sp.minLevel, top + 1, LocalLayer::kMaxLevel);
    sp.maxLevelAt = [&](const TileId& id) {
        int z = 0;
        for (const LayerDesc& l : m_layers)
            if (l.opacity > 0) z = qMax(z, l.finestLevel(id) + 1);
        return z;
    };
    sp.heights = [&](const TileId& id) {
        TileId f;
        const Texture* t = bestHeights(id, f);
        return t ? HeightRange{qMax(0.f, t->lo) * exag, qMax(0.f, t->hi) * exag} : HeightRange{};
    };
    const QList<VisibleTile> tiles = selectTiles(sp);

    // Demandes : la tuile voulue, plus un ancêtre lointain pour un affichage progressif.
    for (int s = 0; s < int(m_layers.size()); ++s) {
        const LayerDesc& l = m_layers[s];
        if (l.type == LayerType::Imagery ? l.opacity <= 0 : s != m_elevation) continue;
        if (l.servedLevel({0, 0, 0}) == 0) request(s, {0, 0, 0});
        for (const auto& t : tiles) {
            const int z = l.servedLevel(t.id);
            if (z < 0) continue;
            request(s, t.id.ancestor(z));
            if (z > 3 && l.servedLevel(t.id.ancestor(z - 3)) == z - 3) request(s, t.id.ancestor(z - 3));
        }
    }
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
    set(P, "uWater", settings.water ? 1 : 0);
    set(P, "uTime", float(std::fmod(timeSec, 3600.0)));
    set(P, "uHeightTex", 0);
    set(P, "uDerivedTex", 1);
    set(P, "uTransmittance", 2);
    gl.BindTextureUnit(2, m_lut);

    static const char* kLayer[] = {"uLayer[0]", "uLayer[1]", "uLayer[2]", "uLayer[3]", "uLayer[4]", "uLayer[5]"};
    static const char* kLayerUv[] = {"uLayerUv[0]", "uLayerUv[1]", "uLayerUv[2]", "uLayerUv[3]", "uLayerUv[4]", "uLayerUv[5]"};
    static const char* kLayerInfo[] = {"uLayerInfo[0]", "uLayerInfo[1]", "uLayerInfo[2]", "uLayerInfo[3]", "uLayerInfo[4]", "uLayerInfo[5]"};
    for (int i = 0; i < kMaxImagery; ++i) set(P, kLayer[i], 3 + i);

    static const char* kShadowMat[] = {"uShadowMat[0]", "uShadowMat[1]", "uShadowMat[2]"};
    static const char* kShadowBias[] = {"uShadowBias[0]", "uShadowBias[1]", "uShadowBias[2]"};
    for (int i = 0; i < m_cascadeCount; ++i) {
        gl.ProgramUniformMatrix4fv(P.id, loc(P, kShadowMat[i]), 1, 0, m_cascades[i].matrix);
        set(P, kShadowBias[i], m_cascades[i].bias);
    }
    set(P, "uShadowCount", m_cascadeCount);
    set(P, "uShadowTex", 9);
    set(P, "uShadowOffset", c.position - toEcef({cam.lat, cam.lon, cam.targetHeight}));
    // S'efface en s'éloignant plutôt que de disparaître d'un coup.
    set(P, "uShadowStrength", settings.shadowStrength * float(qBound(0.0, (1.5e6 - cam.range) / 7.0e5, 1.0)));
    set(P, "uShadowSoftness", settings.shadowSoftness);
    gl.BindTextureUnit(9, m_shadowTex);

    for (const auto& t : tiles) {
        const Mesh& m = meshFor(t.id);
        TileId src;
        bindHeights(P, t.id);
        int count = 0;
        for (int s = 0; s < int(m_layers.size()) && count < kMaxImagery; ++s) {
            const LayerDesc& l = m_layers[s];
            if (l.type != LayerType::Imagery || l.opacity <= 0) continue;
            const Texture* x = best(s, t.id, l.servedLevel(t.id), src);
            if (!x) continue;
            gl.BindTextureUnit(unsigned(3 + count), x->color);
            float uv[4];
            uvTransform(t.id, src, uv);
            gl.ProgramUniform4f(P.id, loc(P, kLayerUv[count]), uv[0], uv[1], uv[2], uv[3]);
            gl.ProgramUniform4f(P.id, loc(P, kLayerInfo[count]), l.opacity, float(int(l.blend)), l.heightMin, l.heightMax);
            ++count;
        }
        set(P, "uLayerCount", count);
        set(P, "uTileOffset", m.center - c.position);
        const double size = metersPerPixel(t.id.z, tileLat(t.id.y + 0.5, t.id.z), 1);
        set(P, "uSkirt", float(size * 0.03));
        gl.VertexArrayVertexBuffer(m_vao, 0, m.vbo, 0, int(sizeof(Vertex)));
        gl.DrawElements(glc::TRIANGLES, m_indexCount, glc::UNSIGNED_SHORT, nullptr);
        stats.deepestLevel = qMax(stats.deepestLevel, t.id.z);
    }
    stats.tiles = int(tiles.size());
    stats.wanted = int(m_wanted.size());

    // Atmosphère, étoiles et tonemapping, d'après la couleur HDR et la profondeur.
    gl.PolygonMode(glc::FRONT_AND_BACK, glc::FILL);
    gl.Disable(glc::DEPTH_TEST);
    gl.DepthMask(0);
    gl.BindFramebuffer(glc::FRAMEBUFFER, targetFbo);
    gl.Viewport(0, 0, width, height);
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
    set(Q, "uAtmosphere", settings.atmosphere ? 1 : 0);
    gl.BindVertexArray(m_emptyVao);
    gl.DrawArrays(glc::TRIANGLES, 0, 3);

    // Remet l'état attendu par le code appelant (Qt).
    gl.BindVertexArray(0);
    gl.UseProgram(0);
    for (unsigned i = 0; i < unsigned(4 + kMaxImagery); ++i) gl.BindTextureUnit(i, 0);
    gl.DepthMask(1);
    gl.DepthFunc(glc::LESS);
    gl.ClipControl(glc::LOWER_LEFT, glc::NEGATIVE_ONE_TO_ONE);

    evict();
    stats.textures = int(m_textures.size());
}

} // namespace gf
