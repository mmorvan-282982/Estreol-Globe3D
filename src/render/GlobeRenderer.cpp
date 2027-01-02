/**
 * @file
 * @brief Implémentation du moteur de rendu Vulkan.
 */
#include "GlobeRenderer.h"
#include "data/HeightReply.h"
#include "data/OpenModels.h"
#include <QCoreApplication>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <algorithm>
#include <iterator>
#include <cstring>
#include <utility>

namespace gf {
namespace {

constexpr int kGrid = 64;                 ///< Mailles par côté de tuile
/** @brief Maillages en cache GPU. */
constexpr qsizetype kMaxMeshes = 1600;
/** @brief Dimensions de la texture de transmittance. */
constexpr int kLutW = 256, kLutH = 64;
constexpr double kRetryDelay = 15.0;      ///< S
/** @brief Mémoire graphique réservée aux bâtiments (octets). */
constexpr qsizetype kMaxBuildingBytes = qsizetype(512) << 20;
/** @brief Taille d'un morceau de mémoire de transfert, puis de données de dessin (octets). */
constexpr VkDeviceSize kStagingChunk = VkDeviceSize(16) << 20, kDrawChunk = VkDeviceSize(2) << 20;
/** @brief Usages d'une image remplie par transfert, avec niveaux réduits. */
constexpr VkImageUsageFlags kFilled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
constexpr int kFrameVariants = 5;   ///< Image, trois cascades, colonnes de la houle

/** @brief Sommet d'une tuile : position relative, normale, coordonnée de texture, indicateur de jupe. */
struct Vertex { float pos[3], up[3], uv[2], skirt; };

/**
 * @brief Convertit un nombre en demi-précision, format des grandeurs dérivées du relief.
 *
 * @details Arrondit au plus proche. Les valeurs trop grandes sont ramenées au maximum, les très petites à zéro : pentes et part de ciel
 * n'en ont jamais.
 *
 * @param v nombre
 * @return ses 16 bits
 */
quint16 toHalf(float v) {
    quint32 bits;
    std::memcpy(&bits, &v, 4);
    const quint32 sign = bits >> 16 & 0x8000u;
    const qint32 e = qint32(bits >> 23 & 255u) - 112;
    if (e <= 0) return quint16(sign);
    const quint32 h = (quint32(e) << 10 | (bits >> 13 & 1023u)) + (bits >> 12 & 1u);
    return quint16(sign | qMin(h, 0x7bffu));
}
/** @brief Copie trois composantes en simple précision. */
void put(float out[3], const Vec3d& v) { out[0] = float(v.x); out[1] = float(v.y); out[2] = float(v.z); }
/** @brief Nom de la variante d'un shader qui lance des rayons : « light.frag » devient « light.rays.frag ». */
QString rayVariant(const QString& name) { return name.left(name.size() - 5) + QStringLiteral(".rays.frag"); }
/** @brief Terme d'une suite de Halton : des décalages bien répartis dans le pixel. */
float halton(int i, int base) {
    float f = 1.f, r = 0.f;
    for (; i > 0; i /= base) { f /= float(base); r += f * float(i % base); }
    return r;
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

/**
 * @brief Finesse de l'image dans la zone d'une tuile.
 *
 * @details Compare des pixels au sol à la latitude de la tuile. La source mondiale annonce sa vraie finesse par @c resolution si elle
 * est connue : beaucoup de serveurs agrandissent leurs images aux derniers niveaux. Un fichier local plus fin l'emporte.
 */
double LayerDesc::groundResolution(const TileId& id) const {
    const double lat = tileLat(id.y + 0.5, id.z);
    double best = 1e9;
    if (world && area.intersects(id)) best = resolution > 0 ? double(resolution) : metersPerPixel(maxLevel, lat, 256);
    for (const Coverage& c : local)
        if (c.intersects(id)) best = qMin(best, metersPerPixel(c.maxLevel, lat, 256));
    return best;
}

// --- Shaders -------------------------------------------------------------------

/**
 * @brief Lit un shader compilé.
 *
 * @details Les fichiers .spv sont produits à la compilation du programme par glslc. Un contrôle de l'en-tête écarte un fichier abîmé.
 */
VkShaderModule GlobeRenderer::readModule(const QString& name, QString& error) {
    QFile file(QStringLiteral("%1/%2.spv").arg(m_shaderDir, name));
    const QByteArray code = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    quint32 magic = 0;
    if (code.size() >= 20) std::memcpy(&magic, code.constData(), 4);
    if (magic != 0x07230203u || code.size() % 4) { error = QCoreApplication::translate("Engine", "Shader compilé introuvable ou illisible : %1").arg(file.fileName()); return VK_NULL_HANDLE; }
    QList<quint32> words(code.size() / 4);   // copie alignée sur 4 octets
    std::memcpy(words.data(), code.constData(), size_t(code.size()));
    VkShaderModuleCreateInfo info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = size_t(code.size());
    info.pCode = words.constData();
    VkShaderModule m = VK_NULL_HANDLE;
    if (m_vk->CreateShaderModule(m_vk->device, &info, nullptr, &m) != VK_SUCCESS) error = QCoreApplication::translate("Engine", "Shader refusé par le pilote : %1").arg(name);
    return m;
}

/**
 * @brief Construit toutes les chaînes de traitement.
 *
 * @details Une chaîne Vulkan fige les shaders, le format des sommets et celui des images remplies. Au premier échec, détruit tout ce qui a
 * été créé pour ne rien laisser à moitié prêt.
 */
bool GlobeRenderer::buildPipelines(VkPipeline* out, QString& error) {
    const VkVertexInputAttributeDescription tileParts[] = {
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, quint32(offsetof(Vertex, pos))}, {1, 0, VK_FORMAT_R32G32B32_SFLOAT, quint32(offsetof(Vertex, up))},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, quint32(offsetof(Vertex, uv))}, {3, 0, VK_FORMAT_R32_SFLOAT, quint32(offsetof(Vertex, skirt))}};
    const VkVertexInputAttributeDescription buildingParts[] = {
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, quint32(offsetof(BuildingVertex, pos))}, {1, 0, VK_FORMAT_R8G8B8A8_SNORM, quint32(offsetof(BuildingVertex, normal))},
        {2, 0, VK_FORMAT_R32_SFLOAT, quint32(offsetof(BuildingVertex, height))}, {3, 0, VK_FORMAT_R32_SFLOAT, quint32(offsetof(BuildingVertex, index))},
        {4, 0, VK_FORMAT_R16G16_UNORM, quint32(offsetof(BuildingVertex, place))}, {5, 0, VK_FORMAT_R32G32B32_SFLOAT, quint32(offsetof(BuildingVertex, wall))},
        {6, 0, VK_FORMAT_R32G32_SFLOAT, quint32(offsetof(BuildingVertex, cell))}, {7, 0, VK_FORMAT_R8G8B8A8_UINT, quint32(offsetof(BuildingVertex, look))},
        {8, 0, VK_FORMAT_R8G8B8A8_UNORM, quint32(offsetof(BuildingVertex, tint))}};
    static_assert(sizeof(BuildingVertex) == 56);
    const VkVertexInputAttributeDescription treeParts[] = {
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, quint32(offsetof(TreeVertex, pos))}, {1, 0, VK_FORMAT_R8G8B8A8_SNORM, quint32(offsetof(TreeVertex, normal))},
        {2, 0, VK_FORMAT_R16G16_UNORM, quint32(offsetof(TreeVertex, uv))}, {3, 0, VK_FORMAT_R8G8B8A8_UNORM, quint32(offsetof(TreeVertex, part))},
        {4, 1, VK_FORMAT_R32G32B32_SFLOAT, quint32(offsetof(TreeInstance, pos))}, {5, 1, VK_FORMAT_R32G32B32_SFLOAT, quint32(offsetof(TreeInstance, height))},
        {6, 1, VK_FORMAT_R8G8B8A8_UNORM, quint32(offsetof(TreeInstance, tint))}, {7, 1, VK_FORMAT_R32G32_SFLOAT, quint32(offsetof(TreeInstance, slope))}};
    static_assert(offsetof(TreeInstance, turn) == offsetof(TreeInstance, height) + 8 && sizeof(TreeInstance) == 36 && sizeof(TreeVertex) == 24);
    constexpr VkFormat kColor = VK_FORMAT_R16G16B16A16_SFLOAT, kScreen = VK_FORMAT_R8G8B8A8_UNORM;
    const QList<VkFormat> kScene = {kColor, kScreen, VK_FORMAT_R16G16_SFLOAT};   // luminance, matière, orientation
    struct Recipe {
        const char *vertex, *fragment;
        Kind kind;
        int input;   ///< 0 = aucun sommet, 1 = tuile, 2 = bâtiment, 3 = arbre
        QList<VkFormat> colors;
        VkCompareOp depth;   ///< VK_COMPARE_OP_NEVER : pas de profondeur
        bool wire;
    };
    const Recipe recipes[] = {
        {"terrain.vert", "terrain.frag", TileKind, 1, kScene, VK_COMPARE_OP_GREATER, false},
        {"terrain.vert", "terrain.frag", TileKind, 1, kScene, VK_COMPARE_OP_GREATER, true},
        {"terrain.vert", "shadow.frag", TileKind, 1, {}, VK_COMPARE_OP_LESS, false},
        {"building.vert", "building.frag", BaseKind, 2, kScene, VK_COMPARE_OP_GREATER, false},
        {"building.vert", "building.frag", BaseKind, 2, kScene, VK_COMPARE_OP_GREATER, true},
        {"building.vert", "building_shadow.frag", BaseKind, 2, {}, VK_COMPARE_OP_LESS, false},
        {"tree.vert", "tree.frag", PostKind, 3, kScene, VK_COMPARE_OP_GREATER, false},
        {"tree.vert", "tree.frag", PostKind, 3, kScene, VK_COMPARE_OP_GREATER, true},
        {"tree.vert", "tree_shadow.frag", PostKind, 3, {}, VK_COMPARE_OP_LESS, false},
        {"fullscreen.vert", "contact.frag", PostKind, 0, {VK_FORMAT_R8_UNORM}, VK_COMPARE_OP_NEVER, false},
        {"fullscreen.vert", "light.frag", PostKind, 0, {kColor}, VK_COMPARE_OP_NEVER, false},
        {"fullscreen.vert", "haze.frag", PostKind, 0, {kColor}, VK_COMPARE_OP_NEVER, false},
        {"fullscreen.vert", "reflect.frag", PostKind, 0, {kColor}, VK_COMPARE_OP_NEVER, false},
        {"fullscreen.vert", "glow.frag", PostKind, 0, {kColor}, VK_COMPARE_OP_NEVER, false},
        {"fullscreen.vert", "composite.frag", PostKind, 0, {kScreen, VK_FORMAT_R16G16_SFLOAT}, VK_COMPARE_OP_NEVER, false},
        {"fullscreen.vert", "smooth.frag", PostKind, 0, {kScreen}, VK_COMPARE_OP_NEVER, false},
        {"fullscreen.vert", "sharpen.frag", PostKind, 0, {kScreen}, VK_COMPARE_OP_NEVER, false},
        {"fullscreen.vert", "temporal.frag", PostKind, 0, {kColor}, VK_COMPARE_OP_NEVER, false},
        {"terrain.vert", "terrain.rays.frag", TileKind, 1, kScene, VK_COMPARE_OP_GREATER, false},
        {"building.vert", "building.rays.frag", BaseKind, 2, kScene, VK_COMPARE_OP_GREATER, false},
        {"tree.vert", "tree.rays.frag", PostKind, 3, kScene, VK_COMPARE_OP_GREATER, false},
        {"fullscreen.vert", "light.rays.frag", PostKind, 0, {kColor}, VK_COMPARE_OP_NEVER, false},
        {"fullscreen.vert", "reflect.rays.frag", PostKind, 0, {kColor}, VK_COMPARE_OP_NEVER, false}};
    static_assert(sizeof recipes / sizeof *recipes == Transmittance);
    static const char* const computes[] = {"transmittance.comp", "ocean_spectrum.comp", "ocean_fft.comp", "ocean_maps.comp"};

    QHash<QByteArray, VkShaderModule> modules;
    const auto load = [&](const char* name) {
        const QByteArray key(name);
        if (!modules.contains(key)) modules.insert(key, readModule(QString::fromLatin1(name), error));
        return modules.value(key);
    };
    bool ok = true;
    for (int i = 0; ok && i < Transmittance; ++i) {
        const Recipe& r = recipes[i];
        if (i >= TerrainRays && !m_vk->rays) continue;
        VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = load(r.vertex);
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = load(r.fragment);
        stages[0].pName = stages[1].pName = "main";
        if (!(ok = stages[0].module && stages[1].module)) break;
        const VkVertexInputBindingDescription bindings[] = {
            {0, r.input == 1 ? quint32(sizeof(Vertex)) : r.input == 2 ? quint32(sizeof(BuildingVertex)) : quint32(sizeof(TreeVertex)), VK_VERTEX_INPUT_RATE_VERTEX},
            {1, quint32(sizeof(TreeInstance)), VK_VERTEX_INPUT_RATE_INSTANCE}};
        VkPipelineVertexInputStateCreateInfo input = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        input.vertexBindingDescriptionCount = r.input == 3 ? 2 : r.input ? 1 : 0;
        input.pVertexBindingDescriptions = bindings;
        input.vertexAttributeDescriptionCount = r.input == 1 ? quint32(std::size(tileParts)) : r.input == 2 ? quint32(std::size(buildingParts)) : r.input == 3 ? quint32(std::size(treeParts)) : 0;
        input.pVertexAttributeDescriptions = r.input == 1 ? tileParts : r.input == 2 ? buildingParts : treeParts;
        VkPipelineInputAssemblyStateCreateInfo assembly = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = r.wire && m_vk->canWireframe ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.lineWidth = 1.f;
        VkPipelineMultisampleStateCreateInfo samples = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth.depthTestEnable = depth.depthWriteEnable = r.depth != VK_COMPARE_OP_NEVER;
        depth.depthCompareOp = r.depth;
        QList<VkPipelineColorBlendAttachmentState> writes(r.colors.size());
        for (VkPipelineColorBlendAttachmentState& w : writes) w.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo blend = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount = quint32(writes.size());
        blend.pAttachments = writes.constData();
        const VkDynamicState moving[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamic.dynamicStateCount = 2;
        dynamic.pDynamicStates = moving;
        VkPipelineRenderingCreateInfo target = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        target.colorAttachmentCount = quint32(r.colors.size());
        target.pColorAttachmentFormats = r.colors.constData();
        target.depthAttachmentFormat = r.depth != VK_COMPARE_OP_NEVER ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_UNDEFINED;
        VkGraphicsPipelineCreateInfo info = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &target};
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &samples;
        info.pDepthStencilState = &depth;
        info.pColorBlendState = &blend;
        info.pDynamicState = &dynamic;
        info.layout = m_layouts[r.kind];
        ok = m_vk->CreateGraphicsPipelines(m_vk->device, VK_NULL_HANDLE, 1, &info, nullptr, &out[i]) == VK_SUCCESS;
        if (!ok && i >= TerrainRays) { out[i] = VK_NULL_HANDLE; ok = true; }   // pilote capricieux : on se passe des rayons, sans priver l'utilisateur d'image
        if (!ok) error = QCoreApplication::translate("Engine", "Chaîne de dessin refusée par le pilote : %1").arg(QString::fromLatin1(r.fragment));
    }
    for (int i = Transmittance; ok && i < kPipelines; ++i) {
        VkComputePipelineCreateInfo info = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        info.stage.module = load(computes[i - Transmittance]);
        info.stage.pName = "main";
        info.layout = m_layouts[ComputeKind];
        if (!(ok = info.stage.module != VK_NULL_HANDLE)) break;
        ok = m_vk->CreateComputePipelines(m_vk->device, VK_NULL_HANDLE, 1, &info, nullptr, &out[i]) == VK_SUCCESS;
        if (!ok) error = QCoreApplication::translate("Engine", "Chaîne de calcul refusée par le pilote : %1").arg(QString::fromLatin1(computes[i - Transmittance]));
    }
    for (VkShaderModule m : std::as_const(modules))
        if (m) m_vk->DestroyShaderModule(m_vk->device, m, nullptr);
    if (!ok)
        for (int i = 0; i < kPipelines; ++i)
            if (out[i]) { m_vk->DestroyPipeline(m_vk->device, out[i], nullptr); out[i] = VK_NULL_HANDLE; }
    return ok;
}

/**
 * @brief Recompile et relit les shaders ; garde les anciens en cas d'erreur.
 *
 * @details Si glslc, fourni avec le SDK Vulkan, est dans le PATH, recompile d'abord les sources du dossier : on peut ainsi mettre au point
 * un shader sans relancer le programme. Les nouvelles chaînes ne remplacent les anciennes qu'en cas de succès complet.
 *
 * @param[out] error message du compilateur
 * @return faux si un shader est invalide
 */
bool GlobeRenderer::reloadShaders(QString& error) {
    if (!m_vk) return false;
    const QString glslc = QStandardPaths::findExecutable(QStringLiteral("glslc"));
    if (!glslc.isEmpty() && m_pipelines[0])
        for (const char* name : {"terrain.vert", "terrain.frag", "building.vert", "building.frag", "building_shadow.frag", "shadow.frag", "tree.vert", "tree.frag", "tree_shadow.frag", "fullscreen.vert", "contact.frag", "light.frag", "haze.frag", "reflect.frag", "glow.frag", "composite.frag",
                                 "smooth.frag", "sharpen.frag", "temporal.frag", "transmittance.comp", "ocean_spectrum.comp", "ocean_fft.comp", "ocean_maps.comp"}) {
            const QString source = m_shaderDir + QStringLiteral("/") + QString::fromLatin1(name);
            if (!QFile::exists(source)) continue;
            QStringList targets{source + QStringLiteral(".spv")};
            const bool rays = m_vk->rays && QFile::exists(m_shaderDir + QStringLiteral("/") + rayVariant(QString::fromLatin1(name)) + QStringLiteral(".spv"));
            if (rays) targets << m_shaderDir + QStringLiteral("/") + rayVariant(QString::fromLatin1(name)) + QStringLiteral(".spv");
            for (qsizetype k = 0; k < targets.size(); ++k) {
                QStringList options{QStringLiteral("--target-env=vulkan1.3"), QStringLiteral("-O")};
                if (k) options << QStringLiteral("-DGF_RAYS=1");
                options << source << QStringLiteral("-o") << targets.at(k);
                QProcess run;
                run.start(glslc, options);
                if (!run.waitForStarted(5000) || !run.waitForFinished(30000) || run.exitCode() != 0) {
                    error = QStringLiteral("%1 :\n%2").arg(QString::fromLatin1(name), QString::fromUtf8(run.readAllStandardError()));
                    return false;
                }
            }
        }
    VkPipeline fresh[kPipelines] = {};
    if (!buildPipelines(fresh, error)) return false;
    for (int i = 0; i < kPipelines; ++i) {
        if (const VkPipeline old = m_pipelines[i]) m_vk->later([vk = m_vk, old] { vk->DestroyPipeline(vk->device, old, nullptr); });
        m_pipelines[i] = fresh[i];
    }
    m_rayPipelines = m_vk->rays;
    for (int i = TerrainRays; i <= MirrorRays; ++i) m_rayPipelines = m_rayPipelines && m_pipelines[i];
    m_lutReady = false;   // la table de l'atmosphère dépend des shaders
    m_oceanTime = -1;
    return true;
}

/**
 * @brief Précalcule la transmittance de l'atmosphère dans une texture.
 *
 * @details Exécute un shader de calcul par groupes de 8 × 8 pixels, qui écrit dans une texture de 256 × 64.
 */
void GlobeRenderer::computeTransmittance() {
    const VkCommandBuffer cmd = m_flight->draw;
    m_vk->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipelines[Transmittance]);
    const VkDescriptorSet set = storageSet({m_lut.view});
    m_vk->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_layouts[ComputeKind], 2, 1, &set, 0, nullptr);
    m_vk->CmdDispatch(cmd, kLutW / 8, kLutH / 8, 1);
    barrier(cmd);
    m_lutReady = true;
}

// --- Initialisation -------------------------------------------------------------

/**
 * @brief Prépare les shaders et les ressources communes.
 *
 * @details Construit ce qui est commun à toutes les tuiles : les indices d'une grille de 64 × 64 mailles bordée de jupes, un relief plat de
 * secours, les cartes d'ombre, les filtres et l'organisation des liaisons. Compile enfin les chaînes.
 */
bool GlobeRenderer::init(vk::Context& context, const QString& shaderDir, Upscaler* upscaler, QString& error) {
    m_vk = &context;
    m_upscaler = upscaler;
    m_shaderDir = shaderDir;
#ifdef GF_VERSION
    // Programme et shaders partagent des structures : dépareillés, ils donneraient une Terre toute bleue ou toute blanche, sans aucun message.
    QFile stamp(shaderDir + QStringLiteral("/version.txt"));
    const QString made = stamp.open(QIODevice::ReadOnly) ? QString::fromUtf8(stamp.readAll()).trimmed() : QStringLiteral("inconnue");
    if (made != QLatin1String(GF_VERSION)) {
        error = QCoreApplication::translate("Engine", "Les shaders (version %1) ne vont pas avec le programme (version %2). Supprimez le dossier de compilation, puis recompilez tout.").arg(made, QLatin1String(GF_VERSION));
        return false;
    }
#endif
    vk::Context& vk = context;
    if (!vk.supports(VK_FORMAT_R32_SFLOAT, VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) ||
        !vk.supports(VK_FORMAT_D32_SFLOAT, VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) ||
        !vk.supports(VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)) {
        error = QCoreApplication::translate("Engine", "La carte graphique ne filtre pas les formats d'image nécessaires");
        return false;
    }
    if (vk.properties.limits.maxPerStageDescriptorSampledImages < quint32(kPools) + 8) { error = QCoreApplication::translate("Engine", "La carte graphique lit trop peu de textures à la fois"); return false; }

    // Filtres.
    const auto sampler = [&](VkFilter filter, VkSamplerAddressMode edge, bool levels, bool compare) {
        VkSamplerCreateInfo info = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        info.magFilter = info.minFilter = filter;
        info.mipmapMode = levels ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
        info.addressModeU = info.addressModeV = info.addressModeW = edge;
        info.anisotropyEnable = levels && vk.anisotropy > 1.f;
        info.maxAnisotropy = vk.anisotropy;
        info.compareEnable = compare;
        info.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        info.maxLod = levels ? VK_LOD_CLAMP_NONE : 0.f;
        VkSampler s = VK_NULL_HANDLE;
        vk.CreateSampler(vk.device, &info, nullptr, &s);
        return s;
    };
    m_tileSampler = sampler(VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, true, false);
    m_linear = sampler(VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, false, false);
    m_nearest = sampler(VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, false, false);
    m_compare = sampler(VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, false, true);
    m_repeat = sampler(VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_REPEAT, true, false);

    // Organisation des liaisons, la même que dans les shaders.
    const auto layout = [&](const QList<VkDescriptorSetLayoutBinding>& bindings) {
        VkDescriptorSetLayoutCreateInfo info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        info.bindingCount = quint32(bindings.size());
        info.pBindings = bindings.constData();
        VkDescriptorSetLayout l = VK_NULL_HANDLE;
        vk.CreateDescriptorSetLayout(vk.device, &info, nullptr, &l);
        return l;
    };
    constexpr VkDescriptorType kImage = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kBuffer = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    constexpr VkShaderStageFlags kPixel = VK_SHADER_STAGE_FRAGMENT_BIT, kDraw = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    QList<VkDescriptorSetLayoutBinding> common = {{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, kDraw | VK_SHADER_STAGE_COMPUTE_BIT, nullptr}, {1, kImage, 1, kPixel, nullptr},
                             {2, kImage, 1, kPixel, nullptr}, {3, kImage, quint32(kPools), kPixel, nullptr}, {4, kImage, 1, kPixel, nullptr}, {5, kImage, 1, kPixel, nullptr},
                             {6, kBuffer, 1, kPixel, nullptr}, {7, kImage, 1, kPixel, nullptr}, {8, kImage, 1, kPixel, nullptr}, {9, kImage, 1, kPixel, nullptr}};
    if (vk.rays) {   // géométrie pour les rayons
        common.append({10, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, kPixel, nullptr});
        common.append({11, kBuffer, 1, kPixel, nullptr});
    }
    m_commonLayout = layout(common);
    m_drawLayout = layout({{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1, kDraw, nullptr}});
    m_setLayouts[TileKind] = layout({{0, kImage, 1, kDraw, nullptr}, {1, kImage, 1, kPixel, nullptr}});
    m_setLayouts[BaseKind] = layout({{0, kBuffer, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr}});
    QList<VkDescriptorSetLayoutBinding> post;
    for (quint32 i = 0; i < 11; ++i) post.append(VkDescriptorSetLayoutBinding{i, kImage, 1, kPixel, nullptr});
    m_setLayouts[PostKind] = layout(post);
    constexpr VkDescriptorType kStore = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    m_setLayouts[ComputeKind] = layout({{0, kStore, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}, {1, kStore, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}, {2, kStore, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}});
    for (int k = 0; k < kKinds; ++k) {
        const VkDescriptorSetLayout sets[] = {m_commonLayout, m_drawLayout, m_setLayouts[k]};
        VkPipelineLayoutCreateInfo info = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        info.setLayoutCount = 3;
        info.pSetLayouts = sets;
        vk.CreatePipelineLayout(vk.device, &info, nullptr, &m_layouts[k]);
    }

    // Images préparées d'avance.
    const VkDeviceSize align = qMax(VkDeviceSize(16), vk.properties.limits.minUniformBufferOffsetAlignment);
    m_frameStride = (sizeof(FrameData) + align - 1) / align * align;
    const auto commands = [&](VkCommandPool& pool, VkCommandBuffer* buffers, quint32 count) {
        VkCommandPoolCreateInfo p = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        p.queueFamilyIndex = vk.family;
        p.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        vk.CreateCommandPool(vk.device, &p, nullptr, &pool);
        VkCommandBufferAllocateInfo a = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        a.commandPool = pool;
        a.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        a.commandBufferCount = count;
        vk.AllocateCommandBuffers(vk.device, &a, buffers);
    };
    const VkFenceCreateInfo fence = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    const VkSemaphoreCreateInfo semaphore = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (Flight& f : m_flights) {
        VkCommandBuffer pair[2] = {};
        commands(f.commands, pair, 2);
        f.upload = pair[0];
        f.draw = pair[1];
        vk.CreateFence(vk.device, &fence, nullptr, &f.done);
        vk.CreateSemaphore(vk.device, &semaphore, nullptr, &f.acquired);
        const VkDescriptorPoolSize sizes[] = {{kImage, 640}, {kBuffer, 8}, {kStore, 32}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 4}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 64}, {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 2}};
        VkDescriptorPoolCreateInfo p = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        p.maxSets = 128;
        p.poolSizeCount = vk.rays ? 6 : 5;
        p.pPoolSizes = sizes;
        vk.CreateDescriptorPool(vk.device, &p, nullptr, &f.pool);
        f.frameData = vk.createBuffer(m_frameStride * kFrameVariants, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true);
        if (!f.frameData.handle) { error = QCoreApplication::translate("Engine", "Mémoire graphique insuffisante"); return false; }
    }
    for (Copy& c : m_copies) {
        commands(c.commands, &c.cmd, 1);
        vk.CreateFence(vk.device, &fence, nullptr, &c.done);
    }
    if (!reloadShaders(error)) return false;
    ++m_frame;
    beginFlight();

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
    m_indices = makeBuffer(idx.constData(), VkDeviceSize(idx.size()) * sizeof(quint16), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);

    // Images communes.
    m_flatHeight = vk.createImage({VK_FORMAT_R32_SFLOAT, 1, 1, 1, 1, kFilled});
    m_flatDerived = vk.createImage({VK_FORMAT_R16G16B16A16_SFLOAT, 1, 1, 1, 1, kFilled});
    m_blank = vk.createImage({VK_FORMAT_R8G8B8A8_SRGB, 1, 1, 1, 1, kFilled, true});
    m_shadow = vk.createImage({VK_FORMAT_D32_SFLOAT, kShadowSize, kShadowSize, 1, kCascades, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, true});
    m_lut = vk.createImage({VK_FORMAT_R16G16B16A16_SFLOAT, kLutW, kLutH, 1, 1, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT});
    constexpr VkImageUsageFlags kOceanUse = VK_IMAGE_USAGE_STORAGE_BIT | kFilled;
    m_oceanField = vk.createImage({VK_FORMAT_R32G32B32A32_SFLOAT, kOceanSize, kOceanSize, 1, 3, VK_IMAGE_USAGE_STORAGE_BIT, true});
    m_oceanWaves = vk.createImage({VK_FORMAT_R16G16B16A16_SFLOAT, kOceanSize, kOceanSize, kOceanLevels, 3, kOceanUse, true});
    m_oceanMoments = vk.createImage({VK_FORMAT_R16G16B16A16_SFLOAT, kOceanSize, kOceanSize, kOceanLevels, 3, kOceanUse, true});
    for (const vk::Image* i : {&m_flatHeight, &m_flatDerived, &m_blank, &m_shadow, &m_lut, &m_oceanField, &m_oceanWaves, &m_oceanMoments})
        if (!i->handle) { error = QCoreApplication::translate("Engine", "Mémoire graphique insuffisante"); return false; }
    const float one = 1.f;
    const quint16 flat[4] = {0, 0, toHalf(1.f), 0};
    const quint32 nothing = 0;
    fillImage(m_flatHeight, 0, &one, 4);
    fillImage(m_flatDerived, 0, flat, 8);
    fillImage(m_blank, 0, &nothing, 4);
    turn(m_flight->upload, m_shadow, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true);
    for (vk::Image* i : {&m_lut, &m_oceanField, &m_oceanWaves, &m_oceanMoments}) turn(m_flight->upload, *i, VK_IMAGE_LAYOUT_GENERAL, true);
    const VkClearColorValue zero = {};
    for (const vk::Image* i : {&m_oceanWaves, &m_oceanMoments}) {   // l'écume relit l'image précédente : elle doit partir de zéro
        const VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, quint32(i->levels), 0, 3};
        vk.CmdClearColorImage(m_flight->upload, i->handle, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &all);
    }
    for (int i = 0; i < kCascades; ++i) m_shadowViews[i] = vk.createView(m_shadow, i, 0);
    m_oceanTops[0] = vk.createView(m_oceanWaves, -1, 0);
    m_oceanTops[1] = vk.createView(m_oceanMoments, -1, 0);
    m_flatSet = heightSet(m_flatHeight, m_flatDerived);
    m_photos = QList<Photo>(qsizetype(kPhotoSide) * kPhotoSide);
    m_sentPhotos = m_photos;
    m_photoBuffer = makeBuffer(m_photos.constData(), VkDeviceSize(m_photos.size()) * sizeof(Photo), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);

    // Façades : peintes en arrière-plan, bien avant que le premier bâtiment ne soit à l'écran.
    m_wallCells = QList<FacadeCell>(kFacadeLayers);
    FacadeCell* const cells = m_wallCells.data();
    for (int k = 0; k < kFacadeLayers; ++k) m_painters.start([cells, k] { cells[k] = paintFacadeLayer(k); });

    // Arbres : formes et feuillages sont calculés ici une fois pour toutes.
    m_trees.build();
    m_treeVertices = makeBuffer(m_trees.vertices.constData(), VkDeviceSize(m_trees.vertices.size()) * sizeof(TreeVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    m_treeIndices = makeBuffer(m_trees.indices.constData(), VkDeviceSize(m_trees.indices.size()) * sizeof(quint32), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    m_trees.vertices = {};
    m_trees.indices = {};
    int levels = 1;
    while ((TreeModels::kLeafSide >> levels) > 0) ++levels;
    m_leaves = vk.createImage({VK_FORMAT_R8G8B8A8_UNORM, TreeModels::kLeafSide, TreeModels::kLeafSide, levels, int(LeafKind::Count), kFilled, true});
    m_treeSet = takeSet(m_setLayouts[PostKind]);
    if (!m_treeVertices.handle || !m_treeIndices.handle || !m_leaves.handle || !m_treeSet.handle) { error = QCoreApplication::translate("Engine", "Mémoire graphique insuffisante"); return false; }
    for (int k = 0; k < int(LeafKind::Count); ++k) {
        const QByteArray leaves = paintLeaves(LeafKind(k));
        fillImage(m_leaves, k, leaves.constData(), VkDeviceSize(leaves.size()));
    }
    const VkDescriptorImageInfo leaves = {m_repeat, m_leaves.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    for (quint32 i = 0; i < 3; ++i) {
        VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = m_treeSet.handle;
        w.dstBinding = i;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &leaves;
        vk.UpdateDescriptorSets(vk.device, 1, &w, 0, nullptr);
    }
    endFlight(nullptr);
    return true;
}

/**
 * @details Sans mémoire graphique suffisante, les murs gardent une teinte unie.
 */
void GlobeRenderer::loadWalls() {
    m_painters.waitForDone();
    int levels = 1;
    while ((kFacadeCell >> levels) > 0) ++levels;
    m_wallColor = m_vk->createImage({VK_FORMAT_R8G8B8A8_SRGB, kFacadeCell, kFacadeCell, levels, kFacadeLayers, kFilled, true});
    m_wallShape = m_vk->createImage({VK_FORMAT_R8G8B8A8_UNORM, kFacadeCell, kFacadeCell, levels, kFacadeLayers, kFilled, true});
    if (m_wallColor.handle && m_wallShape.handle) {
        turn(m_flight->upload, m_wallColor, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true);
        turn(m_flight->upload, m_wallShape, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true);
        for (int k = 0; k < kFacadeLayers; ++k) {
            const FacadeCell& c = m_wallCells.at(k);
            fillImage(m_wallColor, k, c.color.constData(), VkDeviceSize(c.color.size()));
            fillImage(m_wallShape, k, c.shape.constData(), VkDeviceSize(c.shape.size()));
        }
    }
    m_wallCells = {};
}

/**
 * @brief Libère les ressources de la carte graphique.
 *
 * @details Attend la fin du travail en cours, puis détruit tout. Sans effet avant init(), et sans danger après un init() interrompu.
 */
void GlobeRenderer::shutdown() {
    m_painters.clear();
    m_painters.waitForDone();
    m_wallCells = {};
    if (!m_vk || !m_vk->device) return;
    vk::Context& vk = *m_vk;
    vk.DeviceWaitIdle(vk.device);
    setLayers({});
    freeRays();
    for (Mesh& m : m_meshes) vk.release(m.vbo);
    m_meshes.clear();
    for (Pool& p : m_pools) { vk.release(p.tex); p = {}; }
    for (vk::Image* i : {&m_lut, &m_flatHeight, &m_flatDerived, &m_blank, &m_shadow, &m_oceanField, &m_oceanWaves, &m_oceanMoments, &m_facades, &m_wallColor, &m_wallShape, &m_leaves, &m_color, &m_depth,
                         &m_motion, &m_contact, &m_screen, &m_matter, &m_normal, &m_mirror, &m_light, &m_haze, &m_glow[0], &m_glow[1], &m_glow[2], &m_history[0], &m_history[1], &m_final[0], &m_final[1], &m_neuralOutput}) vk.release(*i);
    vk.release(m_indices);
    vk.release(m_photoBuffer);
    vk.release(m_treeVertices);
    vk.release(m_treeIndices);
    for (Flight& f : m_flights) {
        vk.release(f.frameData);
        vk.release(f.trees);
        for (Chunk& c : f.staging) vk.release(c.buffer);
        for (Chunk& c : f.draws) vk.release(c.buffer);
    }
    for (Copy& c : m_copies) vk.release(c.buffer);
    vk.collect(~quint64(0));
    for (VkImageView* v : {&m_shadowViews[0], &m_shadowViews[1], &m_shadowViews[2], &m_oceanTops[0], &m_oceanTops[1]})
        if (*v) { vk.DestroyImageView(vk.device, *v, nullptr); *v = VK_NULL_HANDLE; }
    for (Flight& f : m_flights) {
        if (f.commands) vk.DestroyCommandPool(vk.device, f.commands, nullptr);
        if (f.done) vk.DestroyFence(vk.device, f.done, nullptr);
        if (f.acquired) vk.DestroySemaphore(vk.device, f.acquired, nullptr);
        if (f.pool) vk.DestroyDescriptorPool(vk.device, f.pool, nullptr);
        f = {};
    }
    for (Copy& c : m_copies) {
        if (c.commands) vk.DestroyCommandPool(vk.device, c.commands, nullptr);
        if (c.done) vk.DestroyFence(vk.device, c.done, nullptr);
        c = {};
    }
    m_copyCount = 0;
    for (VkPipeline& p : m_pipelines)
        if (p) { vk.DestroyPipeline(vk.device, p, nullptr); p = VK_NULL_HANDLE; }
    for (int k = 0; k < kKinds; ++k) {
        if (m_layouts[k]) vk.DestroyPipelineLayout(vk.device, m_layouts[k], nullptr);
        if (m_setLayouts[k]) vk.DestroyDescriptorSetLayout(vk.device, m_setLayouts[k], nullptr);
        m_layouts[k] = VK_NULL_HANDLE;
        m_setLayouts[k] = VK_NULL_HANDLE;
    }
    for (VkDescriptorSetLayout* l : {&m_commonLayout, &m_drawLayout})
        if (*l) { vk.DestroyDescriptorSetLayout(vk.device, *l, nullptr); *l = VK_NULL_HANDLE; }
    for (VkDescriptorPool p : std::as_const(m_setPools)) vk.DestroyDescriptorPool(vk.device, p, nullptr);
    m_setPools.clear();
    m_flatSet = {};
    m_treeSet = {};
    for (VkSampler* s : {&m_tileSampler, &m_linear, &m_nearest, &m_compare, &m_repeat})
        if (*s) { vk.DestroySampler(vk.device, *s, nullptr); *s = VK_NULL_HANDLE; }
    m_freeFacades.clear();
    m_flight = nullptr;
    m_vk = nullptr;
}

/**
 * @brief Remplace les couches et vide le cache.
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
    m_plots.clear();
    m_covers.clear();
    m_forestKey.clear();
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
 * processUploads(), dans le thread du rendu.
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
 * @brief Recharge le relief sans toucher aux images.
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
 * @details Rend la place des images à leur réserve et remet la destruction du reste à la fin du travail en cours de la carte. Un second
 * appel est sans effet.
 *
 * @param t tuile en cache
 */
void GlobeRenderer::freeTexture(Texture& t) {
    if (t.pool >= 0) { m_pools[t.pool].free.append(t.slice); t.pool = -1; }
    t.corners = {};
    t.cornerFaces = {};
    t.cornerFirst = {};
    t.open = {};
    t.ground = {};
    m_freeFacades.append(t.facades);
    t.facades.clear();
    m_vk->release(t.height);
    m_vk->release(t.derived);
    m_vk->release(t.vertices);
    m_vk->release(t.bases);
    dropSet(t.set);
    t.mesh.reset();
    t.plants.reset();
    t.grown = {};
    t.grownEpoch = {};
    t.grownGround = {};
    t.sown = {};
    t.bytes = 0;
}

qint64 GlobeRenderer::imageCacheLimit() const {
    const qint64 wanted = qint64(settings.imageCache) << 20, card = m_vk ? qint64(m_vk->localMemory()) : 0;
    return card > 0 ? qMin(wanted, card * 6 / 10) : wanted;
}

ImageCacheUse GlobeRenderer::imageCache() const {
    ImageCacheUse u;
    for (const Pool& p : m_pools)
        if (p.tex.handle) u.used += qint64(p.capacity - p.free.size()) * p.width * p.height * 4 * 4 / 3;
    u.limit = imageCacheLimit();
    u.card = m_vk ? qint64(m_vk->localMemory()) : 0;
    return u;
}

/**
 * @details Appelée en début d'image, quand plus rien n'est en cours d'écriture. Les réserves changent de taille : les images sont rendues, puis reviennent du cache
 * disque. Le relief et les bâtiments restent en place. L'ancienne mémoire n'est libérée qu'une fois la carte graphique passée à autre chose.
 */
void GlobeRenderer::applyImageCache() {
    const qint64 bytes = imageCacheLimit();
    if (bytes == m_budgetBytes) return;
    m_budgetBytes = bytes;
    m_budget = ImageBudget::of(bytes);
    for (auto it = m_textures.begin(); it != m_textures.end();)
        if (it->pool >= 0) { freeTexture(it.value()); it = m_textures.erase(it); } else ++it;
    for (Pool& p : m_pools) { m_vk->release(p.tex); p = {}; }
    m_plots.clear();
    m_covers.clear();
    m_forestKey.clear();
    m_crowded = false;
}

/**
 * @brief Réserve une place pour une image.
 *
 * @details Changer de liaisons pour chacune des 100 couches possibles serait lent. Les images sont
 * donc rangées par taille dans quelques textures en tableau : une couche n'est plus qu'un numéro de réserve et de place.
 * Cherche une place libre dans une réserve de la bonne taille. À défaut, crée une réserve, au besoin à la place d'une
 * réserve vide d'une autre taille. Les grandes cartes d'eau, de routes et de sous-bois n'ont droit qu'à une part des réserves : elles sont bien plus
 * lourdes qu'une photo, et sans cette limite un paysage vu jusqu'à l'horizon ne laissait plus de place aux photos les plus fines.
 *
 * @param w largeur (pixels)
 * @param h hauteur (pixels)
 * @param[out] slice place obtenue
 * @return l'indice de la réserve, ou -1 si tout est plein
 */
int GlobeRenderer::takeSlice(int w, int h, int& slice) {
    const auto bulky = [](int side) { return side > 256; };
    int spare = -1, heavy = 0;
    for (const Pool& p : m_pools) heavy += p.tex.handle && bulky(qMax(p.width, p.height));
    const bool limited = bulky(qMax(w, h)) && heavy >= m_budget.pools - m_budget.photos;
    for (int i = 0; i < m_budget.pools; ++i) {
        Pool& p = m_pools[i];
        if (p.tex.handle && p.width == w && p.height == h && !p.free.isEmpty()) {
            slice = p.free.takeLast();
            return i;
        }
        if (limited && !(p.tex.handle && bulky(qMax(p.width, p.height)))) continue;   // ne peut que remplacer une autre grande réserve, vide
        if (!p.tex.handle) { if (spare < 0 || m_pools[spare].tex.handle) spare = i; }
        else if (spare < 0 && p.free.size() == p.capacity) spare = i;
    }
    if (spare < 0) return -1;
    Pool& p = m_pools[spare];
    m_vk->release(p.tex);
    p = {};
    p.width = w;
    p.height = h;
    while ((qMax(w, h) >> p.levels) > 0) ++p.levels;
    const qint64 most = qMin(qint64(512), qint64(m_vk->properties.limits.maxImageArrayLayers));
    p.capacity = int(qBound(qint64(4), qint64(128) * m_budget.scale * 65536 / (qint64(w) * h), most));   // environ 45 Mo, ou un multiple
    p.tex = m_vk->createImage({VK_FORMAT_R8G8B8A8_SRGB, w, h, p.levels, p.capacity, kFilled, true});
    if (!p.tex.handle) { p = {}; return -1; }   // mémoire graphique pleine
    turn(m_flight->upload, p.tex, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true);
    for (int k = p.capacity; k-- > 0;) p.free.append(k);
    slice = p.free.takeLast();
    return spare;
}

/**
 * @brief Transfère une tuile vers le GPU, ou note son échec.
 *
 * @details Ignore une tuile déjà chargée ou d'une source disparue, sauf des bâtiments améliorés par des photos de rue, qui remplacent les
 * premiers. Pour un échec, note s'il est définitif ou la date du prochain essai. Sinon, range l'image dans une réserve, ou crée deux
 * textures pour un relief : altitudes, et grandeurs dérivées.
 *
 * @param p tuile reçue
 */
void GlobeRenderer::upload(TilePayload& p) {
    if (p.key.source < 0 || p.key.source >= int(m_layers.size())) return;
    if (p.refined && !m_textures.contains(p.key)) return;   // oubliée entre-temps
    Texture& t = m_textures[p.key];
    if (t.ready && !p.refined) return;
    if (!p.refined) t.lastUse = m_frame;
    if (!p.ok) {
        t.failed = true;
        t.permanent = p.permanentFailure;
        t.retryAt = m_time + kRetryDelay;
        return;
    }
    const auto retry = [&] {   // mémoire pleine : nouvel essai plus tard
        freeTexture(t);
        t.failed = true;
        t.permanent = false;
        t.retryAt = m_time + kRetryDelay;
    };
    if (p.buildings) {
        freeTexture(t);
        t.mesh = p.buildings;
        BuildingMesh& m = *t.mesh;
        if (!m.vertices.isEmpty() && !m_wallCells.isEmpty()) loadWalls();
        if (!m.facades.isEmpty() && !m_facades.handle) {
            int levels = 1;
            while ((kFacadeSide >> levels) > 0) ++levels;
            m_facades = m_vk->createImage({VK_FORMAT_R8G8B8A8_SRGB, kFacadeSide, kFacadeSide, levels, kFacades, kFilled, true});
            if (m_facades.handle) {
                turn(m_flight->upload, m_facades, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true);
                for (int k = kFacades; k-- > 0;) m_freeFacades.append(k);
            }
        }
        QList<float> slices;   // numéro sur la carte de chaque photo de la tuile, + 1 ; 0 faute de place
        for (const QByteArray& photo : std::as_const(m.facades)) {
            const bool fits = photo.size() == qsizetype(kFacadeSide) * kFacadeSide * 4 && !m_freeFacades.isEmpty();
            slices.append(fits ? float(m_freeFacades.last() + 1) : 0.f);
            if (!fits) continue;
            t.facades.append(m_freeFacades.takeLast());
            fillImage(m_facades, t.facades.last(), photo.constData(), VkDeviceSize(photo.size()));
        }
        m.facades = {};
        if (!m.vertices.isEmpty()) {
            for (BuildingVertex& v : m.vertices)   // points d'appui d'un ouvrage qui épouse le relief : à la suite des bâtiments
                if (v.index < 0) v.index = float(m.feet.size()) - 1 - v.index;
            if (m_vk->rays) keepCorners(t, m);
            for (BuildingVertex& v : m.vertices)
                if (v.wall[2] > 0) v.wall[2] = slices.value(qsizetype(v.wall[2]) - 1);
            t.bytes = m.vertices.size() * qsizetype(sizeof(BuildingVertex));
            t.vertices = makeBuffer(m.vertices.constData(), VkDeviceSize(t.bytes), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
            t.bases = makeBuffer(nullptr, VkDeviceSize(m.feet.size() + m.anchors.size()) * sizeof(float), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            t.set = takeSet(m_setLayouts[BaseKind]);
            if (!t.vertices.handle || !t.bases.handle || !t.set.handle) { retry(); return; }
            const VkDescriptorBufferInfo b = {t.bases.handle, 0, VK_WHOLE_SIZE};
            VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = t.set.handle;
            w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w.pBufferInfo = &b;
            m_vk->UpdateDescriptorSets(m_vk->device, 1, &w, 0, nullptr);
            m.vertices = {};   // seuls les points au sol restent utiles
        }
        t.epoch = 0;
        t.ready = true;
        t.failed = false;
        return;
    }
    if (p.plants) {
        const qsizetype chunks = qMax(qsizetype(0), p.plants->first.size() - 1);
        t.plants = p.plants;
        t.grown = QList<GrownTree>(p.plants->spots.size());
        t.grownEpoch = QList<quint64>(chunks, 0);
        t.grownGround = QList<float>(chunks, 0.f);
        t.sown = QList<SownSquare>(p.plants->fields.side ? chunks : 0);
        t.bytes = p.plants->spots.size() * qsizetype(sizeof(TreeSpot) + sizeof(GrownTree));
        constexpr int side = VegetationMesh::kCover;
        if (p.plants->cover.size() == qsizetype(side) * side * 4) {   // sans place sur la carte, la photo reste simplement telle quelle
            t.pool = takeSlice(side, side, t.slice);
            if (t.pool >= 0) fillImage(m_pools[t.pool].tex, t.slice, p.plants->cover.constData(), VkDeviceSize(side) * side * 4);
        }
        t.ready = true;
        t.failed = false;
        return;
    }
    if (!p.heights.isEmpty()) {
        int levels = 1;
        while ((qMax(p.width, p.height) >> levels) > 0) ++levels;
        t.height = m_vk->createImage({VK_FORMAT_R32_SFLOAT, p.width, p.height, 1, 1, kFilled});
        t.derived = m_vk->createImage({VK_FORMAT_R16G16B16A16_SFLOAT, p.width, p.height, levels, 1, kFilled});
        if (!t.height.handle || !t.derived.handle) { retry(); return; }
        fillImage(t.height, 0, p.heights.constData(), VkDeviceSize(p.heights.size()) * 4);
        QList<quint16> half(p.derived.size());
        for (qsizetype i = 0; i < half.size(); ++i) half[i] = toHalf(p.derived.at(i));
        fillImage(t.derived, 0, half.constData(), VkDeviceSize(half.size()) * 2);
        t.set = heightSet(t.height, t.derived);
        if (!t.set.handle) { retry(); return; }
        t.heights = std::move(p.heights);
        t.lo = p.minHeight;
        t.hi = p.maxHeight;
        t.baked = p.baked;
        ++m_reliefEpoch;
    } else {
        t.pool = takeSlice(p.width, p.height, t.slice);
        if (t.pool < 0) { m_crowded = true; retry(); if (qMax(p.width, p.height) <= 256) t.retryAt = m_time + 1.0; return; }   // plus de place : evict() en fera, et la photo revient aussitôt
        fillImage(m_pools[t.pool].tex, t.slice, p.rgba.constData(), VkDeviceSize(p.width) * VkDeviceSize(p.height) * 4);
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
    double height = 0;
    sampleGroundHeight(lat, lon, height);
    return height;
}

bool GlobeRenderer::sampleGroundHeight(double lat, double lon, double& height) const {
    constexpr int z = LocalLayer::kMaxLevel;
    const double tx = lonToTile(lon, z), ty = latToTile(lat, z);
    const int n = 1 << z;
    const TileId id{z, qBound(0, int(tx), n - 1), qBound(0, int(ty), n - 1)};
    TileId f;
    const Texture* t = bestHeights(id, f);
    if (!t || t->heights.isEmpty() || t->width < 1 || t->heightPx < 1) return false;
    const double scale = qPow(2.0, f.z - z);
    const double u = qBound(0.0, (tx * scale - f.x) * t->width - 0.5, t->width - 1.0);
    const double v = qBound(0.0, (ty * scale - f.y) * t->heightPx - 0.5, t->heightPx - 1.0);
    const int x0 = int(u), y0 = int(v), x1 = qMin(x0 + 1, t->width - 1), y1 = qMin(y0 + 1, t->heightPx - 1);
    auto h = [&](int x, int y) { return t->heights[qsizetype(y) * qsizetype(t->width) + qsizetype(x)]; };
    const float h00 = h(x0, y0), h10 = h(x1, y0), h01 = h(x0, y1), h11 = h(x1, y1);
    if (h00 == kNoHeight || h10 == kNoHeight || h01 == kNoHeight || h11 == kNoHeight) return false;
    const double a = u - x0, b = v - y0;
    height = (h00 * (1 - a) + h10 * a) * (1 - b) + (h01 * (1 - a) + h11 * a) * b;
    return qIsFinite(height);
}

bool GlobeRenderer::elevationRangeInView(const Camera& camera, double aspect, double& minimum, double& maximum) const {
    if (aspect <= 0) return false;
    const CameraFrame frame = camera.frame(aspect);
    bool foundAny = false;
    constexpr int kColumns = 65, kRows = 37;
    for (int y = 0; y < kRows; ++y) {
        const double ny = 1.0 - 2.0 * y / (kRows - 1);
        for (int x = 0; x < kColumns; ++x) {
            const double nx = 2.0 * x / (kColumns - 1) - 1.0;
            const Vec3d ray = normalize(frame.forward + frame.right * (nx * frame.tanHalfFov * frame.aspect) + frame.up * (ny * frame.tanHalfFov));
            double distance = 0;
            if (!intersectEllipsoid(frame.position, ray, distance)) continue;
            const Geodetic point = toGeodetic(frame.position + ray * distance);
            double height = 0;
            if (!sampleGroundHeight(point.lat, point.lon, height)) continue;
            if (!foundAny) minimum = maximum = height;
            else { minimum = qMin(minimum, height); maximum = qMax(maximum, height); }
            foundAny = true;
        }
    }
    return foundAny;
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
    // Toutes les réserves sont prises, par exemple par de grandes cartes d'eau : on rend ce qui n'est plus affiché, sans attendre que le cache soit plein.
    if (m_crowded) {
        m_crowded = false;
        for (auto it = m_textures.begin(); it != m_textures.end();)
            if (it->pool >= 0 && it->lastUse + 2 < m_frame) { freeTexture(it.value()); it = m_textures.erase(it); } else ++it;
    }
    purge(m_textures, m_budget.textures, [this](Texture& t) { freeTexture(t); });
    purge(m_meshes, kMaxMeshes, [this](Mesh& m) { m_vk->release(m.vbo); });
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

// --- Commandes et transferts -----------------------------------------------------

/**
 * @brief Attend la fin de la plus ancienne image et ouvre les commandes de la suivante.
 *
 * @details Deux images sont préparées à tour de rôle : le processeur travaille sur l'une pendant que la carte dessine l'autre. Une fois
 * l'ancienne terminée, ce qu'elle retenait peut être détruit et ses tampons resservent.
 */
void GlobeRenderer::beginFlight() {
    vk::Context& vk = *m_vk;
    vk.frame = m_frame;
    m_flight = &m_flights[m_frame % kInFlight];
    Flight& f = *m_flight;
    if (f.number) {
        vk.WaitForFences(vk.device, 1, &f.done, VK_TRUE, ~0ull);
        vk.ResetFences(vk.device, 1, &f.done);
        vk.collect(f.number);
    }
    f.number = m_frame;
    vk.ResetCommandPool(vk.device, f.commands, 0);
    vk.ResetDescriptorPool(vk.device, f.pool, 0);
    f.common = VK_NULL_HANDLE;
    for (Chunk& c : f.staging) c.used = 0;
    for (Chunk& c : f.draws) { c.used = 0; c.set = VK_NULL_HANDLE; }
    VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vk.BeginCommandBuffer(f.upload, &begin);
    vk.BeginCommandBuffer(f.draw, &begin);
}

/**
 * @brief Envoie les commandes à la carte.
 *
 * @details Les transferts passent d'abord, puis une barrière, puis le dessin. Avec une fenêtre, le résultat est recopié dans l'image que
 * l'écran va montrer.
 */
void GlobeRenderer::endFlight(vk::Swapchain* screen) {
    vk::Context& vk = *m_vk;
    Flight& f = *m_flight;
    barrier(f.upload);
    vk.EndCommandBuffer(f.upload);
    const bool shown = screen && m_final[0].handle && screen->acquire(m_final[0].width, m_final[0].height, f.acquired);
    if (shown) {
        VkImageMemoryBarrier2 b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        b.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;   // même étape que l'attente du sémaphore
        b.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = screen->image();
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkDependencyInfo d = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        d.imageMemoryBarrierCount = 1;
        d.pImageMemoryBarriers = &b;
        vk.CmdPipelineBarrier2(f.draw, &d);
        VkImageBlit copy = {};
        copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.srcOffsets[1] = {m_final[0].width, m_final[0].height, 1};
        copy.dstOffsets[1] = {screen->width, screen->height, 1};
        vk.CmdBlitImage(f.draw, m_final[0].handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, screen->image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy, VK_FILTER_LINEAR);
        b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        b.dstAccessMask = 0;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        vk.CmdPipelineBarrier2(f.draw, &d);
    }
    vk.EndCommandBuffer(f.draw);
    VkCommandBufferSubmitInfo buffers[2] = {{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO}, {VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO}};
    buffers[0].commandBuffer = f.upload;
    buffers[1].commandBuffer = f.draw;
    VkSemaphoreSubmitInfo wait = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO}, signal = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    VkSubmitInfo2 submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.commandBufferInfoCount = 2;
    submit.pCommandBufferInfos = buffers;
    if (shown) {
        wait.semaphore = f.acquired;
        wait.stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        signal.semaphore = screen->rendered();
        signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        submit.waitSemaphoreInfoCount = submit.signalSemaphoreInfoCount = 1;
        submit.pWaitSemaphoreInfos = &wait;
        submit.pSignalSemaphoreInfos = &signal;
    }
    if (vk.QueueSubmit2(vk.queue, 1, &submit, f.done) != VK_SUCCESS) { m_lost = true; return; }
    if (shown) screen->present();
}

VkBuffer GlobeRenderer::stage(const void* data, VkDeviceSize size, VkDeviceSize& offset) {
    Chunk* chunk = nullptr;
    for (Chunk& c : m_flight->staging)
        if (c.used + size <= c.buffer.size) { chunk = &c; break; }
    if (!chunk) {
        Chunk c;
        c.buffer = m_vk->createBuffer(qMax(size, kStagingChunk), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
        if (!c.buffer.handle) return VK_NULL_HANDLE;
        m_flight->staging.append(c);
        chunk = &m_flight->staging.last();
    }
    offset = chunk->used;
    std::memcpy(static_cast<char*>(chunk->buffer.mapped) + offset, data, size_t(size));
    chunk->used = qMin((offset + size + 15) / 16 * 16, chunk->buffer.size);
    return chunk->buffer.handle;
}

vk::Buffer GlobeRenderer::makeBuffer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage) {
    const vk::Buffer b = m_vk->createBuffer(size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false);
    if (b.handle && data) fillBuffer(b, data, size);
    return b;
}

/**
 * @brief Prévoit la copie de données dans un tampon existant.
 *
 * @details La barrière placée avant la copie attend la fin des images précédentes, qui lisent peut-être encore le tampon.
 */
void GlobeRenderer::fillBuffer(const vk::Buffer& b, const void* data, VkDeviceSize size) {
    VkBufferCopy copy = {};
    copy.size = size;
    const VkBuffer from = stage(data, size, copy.srcOffset);
    if (!from) return;
    barrier(m_flight->upload);
    m_vk->CmdCopyBuffer(m_flight->upload, from, b.handle, 1, &copy);
}

void GlobeRenderer::fillImage(vk::Image& image, int layer, const void* data, VkDeviceSize size) {
    VkBufferImageCopy copy = {};
    const VkBuffer from = stage(data, size, copy.bufferOffset);
    if (!from) return;
    const VkCommandBuffer cmd = m_flight->upload;
    VkImageMemoryBarrier2 b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;   // l'ancien contenu de la place ne sert plus
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image.handle;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, quint32(image.levels), quint32(layer), 1};
    VkDependencyInfo d = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.imageMemoryBarrierCount = 1;
    d.pImageMemoryBarriers = &b;
    m_vk->CmdPipelineBarrier2(cmd, &d);
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, quint32(layer), 1};
    copy.imageExtent = {quint32(image.width), quint32(image.height), 1};
    m_vk->CmdCopyBufferToImage(cmd, from, image.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    reduce(cmd, image, layer, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    image.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

/**
 * @brief Calcule les niveaux réduits d'une image.
 *
 * @details Chaque niveau est une copie réduite de moitié du précédent, avec filtrage linéaire. Pour une image sRGB, la carte convertit en
 * lumière avant de moyenner, comme il se doit.
 */
void GlobeRenderer::reduce(VkCommandBuffer cmd, const vk::Image& image, int layer, int count, VkImageLayout from, VkImageLayout to) {
    const auto change = [&](int level, int levels, VkImageLayout a, VkImageLayout b) {
        VkImageMemoryBarrier2 m = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        m.srcStageMask = m.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        m.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        m.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        m.oldLayout = a;
        m.newLayout = b;
        m.srcQueueFamilyIndex = m.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        m.image = image.handle;
        m.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, quint32(level), quint32(levels), quint32(layer), quint32(count)};
        VkDependencyInfo d = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        d.imageMemoryBarrierCount = 1;
        d.pImageMemoryBarriers = &m;
        m_vk->CmdPipelineBarrier2(cmd, &d);
    };
    if (image.levels > 1) change(1, image.levels - 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    for (int l = 1; l < image.levels; ++l) {
        change(l - 1, 1, l == 1 ? from : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkImageBlit half = {};
        half.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, quint32(l - 1), quint32(layer), quint32(count)};
        half.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, quint32(l), quint32(layer), quint32(count)};
        half.srcOffsets[1] = {qMax(1, image.width >> (l - 1)), qMax(1, image.height >> (l - 1)), 1};
        half.dstOffsets[1] = {qMax(1, image.width >> l), qMax(1, image.height >> l), 1};
        m_vk->CmdBlitImage(cmd, image.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &half, VK_FILTER_LINEAR);
    }
    if (image.levels > 1) change(0, image.levels - 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to);
    change(image.levels - 1, 1, image.levels > 1 ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL : from, to);
}

void GlobeRenderer::turn(VkCommandBuffer cmd, vk::Image& image, VkImageLayout layout, bool discard) {
    VkImageMemoryBarrier2 b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.oldLayout = discard ? VK_IMAGE_LAYOUT_UNDEFINED : image.layout;
    b.newLayout = layout;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image.handle;
    b.subresourceRange = {image.aspect, 0, quint32(image.levels), 0, quint32(image.layers)};
    VkDependencyInfo d = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.imageMemoryBarrierCount = 1;
    d.pImageMemoryBarriers = &b;
    m_vk->CmdPipelineBarrier2(cmd, &d);
    image.layout = layout;
}

void GlobeRenderer::barrier(VkCommandBuffer cmd) {
    VkMemoryBarrier2 b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    VkDependencyInfo d = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.memoryBarrierCount = 1;
    d.pMemoryBarriers = &b;
    m_vk->CmdPipelineBarrier2(cmd, &d);
}

/**
 * @brief Réserve la place des données d'un objet et les attache au groupe 1.
 *
 * @details Les données de tous les objets se suivent dans un grand tampon. Seul un décalage change d'un objet à l'autre, ce qui coûte bien
 * moins qu'un jeu de liaisons par objet.
 */
void GlobeRenderer::bindDraw(const void* data, VkDeviceSize size, VkPipelineLayout layout) {
    constexpr VkDeviceSize kRange = sizeof(TerrainDraw) + VkDeviceSize(kMaxImagery) * sizeof(LayerDraw);
    const VkDeviceSize align = qMax(VkDeviceSize(16), m_vk->properties.limits.minStorageBufferOffsetAlignment);
    Chunk* chunk = nullptr;
    for (Chunk& c : m_flight->draws)
        if (c.used + kRange <= c.buffer.size) { chunk = &c; break; }
    if (!chunk) {
        Chunk c;
        c.buffer = m_vk->createBuffer(kDrawChunk, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        if (!c.buffer.handle) return;
        m_flight->draws.append(c);
        chunk = &m_flight->draws.last();
    }
    if (!chunk->set) {
        VkDescriptorSetAllocateInfo a = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        a.descriptorPool = m_flight->pool;
        a.descriptorSetCount = 1;
        a.pSetLayouts = &m_drawLayout;
        if (m_vk->AllocateDescriptorSets(m_vk->device, &a, &chunk->set) != VK_SUCCESS) return;
        const VkDescriptorBufferInfo b = {chunk->buffer.handle, 0, kRange};
        VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = chunk->set;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
        w.pBufferInfo = &b;
        m_vk->UpdateDescriptorSets(m_vk->device, 1, &w, 0, nullptr);
    }
    const quint32 offset = quint32(chunk->used);
    std::memcpy(static_cast<char*>(chunk->buffer.mapped) + offset, data, size_t(size));
    chunk->used = (chunk->used + size + align - 1) / align * align;
    m_vk->CmdBindDescriptorSets(m_flight->draw, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 1, &chunk->set, 1, &offset);
}

void GlobeRenderer::bindFrame(VkCommandBuffer cmd, VkPipelineBindPoint point, VkPipelineLayout layout, int which) {
    const quint32 offset = quint32(m_frameStride) * quint32(which);
    m_vk->CmdBindDescriptorSets(cmd, point, layout, 0, 1, &m_flight->common, 1, &offset);
}

GlobeRenderer::DescriptorSet GlobeRenderer::takeSet(VkDescriptorSetLayout layout) {
    DescriptorSet s;
    VkDescriptorSetAllocateInfo a = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    a.descriptorSetCount = 1;
    a.pSetLayouts = &layout;
    for (qsizetype i = m_setPools.size(); i-- > 0;) {
        a.descriptorPool = m_setPools.at(i);
        if (m_vk->AllocateDescriptorSets(m_vk->device, &a, &s.handle) == VK_SUCCESS) { s.pool = a.descriptorPool; return s; }
    }
    const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4096}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2048}};
    VkDescriptorPoolCreateInfo p = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    p.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    p.maxSets = 2048;
    p.poolSizeCount = 2;
    p.pPoolSizes = sizes;
    if (m_vk->CreateDescriptorPool(m_vk->device, &p, nullptr, &a.descriptorPool) != VK_SUCCESS) return {};
    m_setPools.append(a.descriptorPool);
    s.pool = a.descriptorPool;
    if (m_vk->AllocateDescriptorSets(m_vk->device, &a, &s.handle) != VK_SUCCESS) return {};
    return s;
}

void GlobeRenderer::dropSet(DescriptorSet& s) {
    if (s.handle) m_vk->later([vk = m_vk, s] { vk->FreeDescriptorSets(vk->device, s.pool, 1, &s.handle); });
    s = {};
}

GlobeRenderer::DescriptorSet GlobeRenderer::heightSet(const vk::Image& height, const vk::Image& derived) {
    const DescriptorSet s = takeSet(m_setLayouts[TileKind]);
    const VkDescriptorImageInfo images[] = {{m_linear, height.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {m_tileSampler, derived.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkWriteDescriptorSet w[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
    for (int i = 0; i < 2; ++i) {
        w[i].dstSet = s.handle;
        w[i].dstBinding = quint32(i);
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[i].pImageInfo = &images[i];
    }
    if (s.handle) m_vk->UpdateDescriptorSets(m_vk->device, 2, w, 0, nullptr);
    return s;
}

/**
 * @brief Remplit le groupe 0 de l'image en cours.
 *
 * @details Appelé après les transferts, car ils peuvent créer une réserve d'images. Une réserve absente est remplacée par une image vide.
 */
void GlobeRenderer::writeCommonSet() {
    VkDescriptorSetAllocateInfo a = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    a.descriptorPool = m_flight->pool;
    a.descriptorSetCount = 1;
    a.pSetLayouts = &m_commonLayout;
    m_vk->AllocateDescriptorSets(m_vk->device, &a, &m_flight->common);
    constexpr VkImageLayout kRead = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kOpen = VK_IMAGE_LAYOUT_GENERAL;
    const VkDescriptorBufferInfo frame = {m_flight->frameData.handle, 0, sizeof(FrameData)}, photos = {m_photoBuffer.handle, 0, VK_WHOLE_SIZE};
    const VkDescriptorImageInfo single[] = {{m_linear, m_lut.view, kOpen}, {m_compare, m_shadow.view, kRead}, {m_repeat, m_oceanWaves.view, kOpen}, {m_repeat, m_oceanMoments.view, kOpen},
                                            {m_tileSampler, m_facades.handle ? m_facades.view : m_blank.view, kRead},
                                            {m_repeat, m_wallColor.handle ? m_wallColor.view : m_blank.view, kRead}, {m_repeat, m_wallShape.handle ? m_wallShape.view : m_blank.view, kRead}};
    VkDescriptorImageInfo pools[kPools];
    for (int i = 0; i < kPools; ++i) pools[i] = {m_tileSampler, m_pools[i].tex.handle ? m_pools[i].tex.view : m_blank.view, kRead};
    QList<VkWriteDescriptorSet> writes;
    const auto write = [&](quint32 binding, VkDescriptorType type, quint32 count, const VkDescriptorImageInfo* images, const VkDescriptorBufferInfo* buffer) {
        VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = m_flight->common;
        w.dstBinding = binding;
        w.descriptorCount = count;
        w.descriptorType = type;
        w.pImageInfo = images;
        w.pBufferInfo = buffer;
        writes.append(w);
    };
    constexpr VkDescriptorType kImage = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, nullptr, &frame);
    write(1, kImage, 1, &single[0], nullptr);
    write(2, kImage, 1, &single[1], nullptr);
    write(3, kImage, quint32(kPools), pools, nullptr);
    write(4, kImage, 1, &single[2], nullptr);
    write(5, kImage, 1, &single[3], nullptr);
    write(6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, nullptr, &photos);
    write(7, kImage, 1, &single[4], nullptr);
    write(8, kImage, 1, &single[5], nullptr);
    write(9, kImage, 1, &single[6], nullptr);
    VkWriteDescriptorSetAccelerationStructureKHR world = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
    const RayTop& top = m_rayTops[m_frame % kInFlight];
    const VkDescriptorBufferInfo solids = {top.solids.handle, 0, VK_WHOLE_SIZE};
    if (m_raysOn) {
        world.accelerationStructureCount = 1;
        world.pAccelerationStructures = &top.handle;
        write(10, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, nullptr, nullptr);
        writes.last().pNext = &world;
        write(11, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, nullptr, &solids);
    }
    m_vk->UpdateDescriptorSets(m_vk->device, quint32(writes.size()), writes.constData(), 0, nullptr);
}

VkDescriptorSet GlobeRenderer::storageSet(const QList<VkImageView>& views) {
    VkDescriptorSetAllocateInfo a = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    a.descriptorPool = m_flight->pool;
    a.descriptorSetCount = 1;
    a.pSetLayouts = &m_setLayouts[ComputeKind];
    VkDescriptorSet set = VK_NULL_HANDLE;
    m_vk->AllocateDescriptorSets(m_vk->device, &a, &set);
    for (qsizetype i = 0; i < views.size(); ++i) {
        const VkDescriptorImageInfo image = {VK_NULL_HANDLE, views.at(i), VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = set;
        w.dstBinding = quint32(i);
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        w.pImageInfo = &image;
        m_vk->UpdateDescriptorSets(m_vk->device, 1, &w, 0, nullptr);
    }
    return set;
}

/**
 * @brief Ouvre le dessin dans des images.
 *
 * @details Vulkan compte les lignes depuis le haut et nos shaders ont leur axe vertical vers le haut : une hauteur de vue négative fait la
 * conversion. Les cartes d'ombre ne sont pas retournées, car shadow.glsl les relit avec le même repère.
 */
void GlobeRenderer::beginPass(VkCommandBuffer cmd, const QList<VkImageView>& colors, VkImageView depth, int width, int height, bool clear, float background, bool flip) {
    QList<VkRenderingAttachmentInfo> targets;
    for (VkImageView v : colors) {
        VkRenderingAttachmentInfo t = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        t.imageView = v;
        t.imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
        t.loadOp = clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        t.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        targets.append(t);
    }
    VkRenderingAttachmentInfo z = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    z.imageView = depth;
    z.imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
    z.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    z.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    z.clearValue.depthStencil = {background, 0};
    VkRenderingInfo info = {VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea.extent = {quint32(width), quint32(height)};
    info.layerCount = 1;
    info.colorAttachmentCount = quint32(targets.size());
    info.pColorAttachments = targets.constData();
    info.pDepthAttachment = depth ? &z : nullptr;
    m_vk->CmdBeginRendering(cmd, &info);
    const VkViewport view = {0.f, flip ? float(height) : 0.f, float(width), flip ? -float(height) : float(height), 0.f, 1.f};
    m_vk->CmdSetViewport(cmd, 0, 1, &view);
    m_vk->CmdSetScissor(cmd, 0, 1, &info.renderArea);
}

void GlobeRenderer::fullscreen(Pipeline pipeline, const QList<vk::Image*>& targets, const QList<vk::Image*>& inputs) {
    const VkCommandBuffer cmd = m_flight->draw;
    VkDescriptorSetAllocateInfo a = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    a.descriptorPool = m_flight->pool;
    a.descriptorSetCount = 1;
    a.pSetLayouts = &m_setLayouts[PostKind];
    VkDescriptorSet set = VK_NULL_HANDLE;
    m_vk->AllocateDescriptorSets(m_vk->device, &a, &set);
    for (qsizetype i = 0; i < inputs.size(); ++i) {
        if (!inputs.at(i)) continue;   // place inutilisée par ce shader
        if (inputs.at(i)->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) turn(cmd, *inputs.at(i), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        const VkDescriptorImageInfo image = {inputs.at(i)->format == VK_FORMAT_D32_SFLOAT || inputs.at(i) == &m_color ? m_nearest : m_linear, inputs.at(i)->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = set;
        w.dstBinding = quint32(i);
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &image;
        m_vk->UpdateDescriptorSets(m_vk->device, 1, &w, 0, nullptr);
    }
    QList<VkImageView> views;
    for (vk::Image* t : targets) {
        turn(cmd, *t, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, true);
        views.append(t->view);
    }
    beginPass(cmd, views, VK_NULL_HANDLE, targets.first()->width, targets.first()->height, false, 0, true);
    m_vk->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines[pipeline]);
    bindFrame(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layouts[PostKind], 0);
    m_vk->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layouts[PostKind], 2, 1, &set, 0, nullptr);
    m_vk->CmdDraw(cmd, 3, 1, 0, 0);
    m_vk->CmdEndRendering(cmd);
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
    if (m.vbo.handle) return m;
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
    m.vbo = makeBuffer(vertices.constData(), VkDeviceSize(vertices.size()) * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    return m;
}

/**
 * @brief Recrée les images à la taille de rendu si elle change.
 *
 * @details Luminance à grande dynamique, profondeur, trajets, ombres de contact et image finie.
 *
 * @param w largeur (pixels)
 * @param h hauteur (pixels)
 */
void GlobeRenderer::resizeTargets(int w, int h) {
    if (w == m_w && h == m_h) return;
    for (vk::Image* i : {&m_color, &m_matter, &m_normal, &m_depth, &m_motion, &m_contact, &m_screen, &m_light, &m_haze, &m_mirror, &m_glow[0], &m_glow[1], &m_glow[2]}) m_vk->release(*i);
    constexpr VkImageUsageFlags kUse = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    m_color = m_vk->createImage({VK_FORMAT_R16G16B16A16_SFLOAT, w, h, 1, 1, kUse});
    m_depth = m_vk->createImage({VK_FORMAT_D32_SFLOAT, w, h, 1, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT});
    m_motion = m_vk->createImage({VK_FORMAT_R16G16_SFLOAT, w, h, 1, 1, kUse});
    m_contact = m_vk->createImage({VK_FORMAT_R8_UNORM, w, h, 1, 1, kUse});
    m_screen = m_vk->createImage({VK_FORMAT_R8G8B8A8_UNORM, w, h, 1, 1, kUse});
    constexpr VkFormat kLight = VK_FORMAT_R16G16B16A16_SFLOAT;
    m_matter = m_vk->createImage({VK_FORMAT_R8G8B8A8_UNORM, w, h, 1, 1, kUse});
    m_normal = m_vk->createImage({VK_FORMAT_R16G16_SFLOAT, w, h, 1, 1, kUse});
    m_mirror = m_vk->createImage({kLight, w, h, 1, 1, kUse});
    m_light = m_vk->createImage({kLight, (w + 1) / 2, (h + 1) / 2, 1, 1, kUse});
    m_haze = m_vk->createImage({kLight, (w + 1) / 2, (h + 1) / 2, 1, 1, kUse});
    for (int i = 0, k = 4; i < 3; ++i, k *= 4) m_glow[i] = m_vk->createImage({kLight, (w + k - 1) / k, (h + k - 1) / k, 1, 1, kUse});
    m_w = w;
    m_h = h;
    m_historyValid = false;
    m_neuralHistoryValid = false;
}

void GlobeRenderer::resizeOutput(int w, int h) {
    if (m_final[0].width == w && m_final[0].height == h) return;
    for (vk::Image* i : {&m_history[0], &m_history[1], &m_final[0], &m_final[1], &m_neuralOutput}) m_vk->release(*i);
    constexpr VkImageUsageFlags kUse = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    for (vk::Image& i : m_history) i = m_vk->createImage({VK_FORMAT_R16G16B16A16_SFLOAT, w, h, 1, 1, kUse | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT});
    for (vk::Image& i : m_final) i = m_vk->createImage({VK_FORMAT_R8G8B8A8_UNORM, w, h, 1, 1, kUse | VK_IMAGE_USAGE_TRANSFER_SRC_BIT});
    m_historyValid = false;
    m_neuralHistoryValid = false;
}

// --- Capture ----------------------------------------------------------------------

/**
 * @brief Demande une copie asynchrone de la dernière image.
 *
 * @details Prend un des quatre tampons d'une file circulaire et y lance une copie, avec sa propre barrière : pollCaptures() saura quand elle
 * est terminée. Les lignes sont copiées de bas en haut, ordre attendu par l'enregistreur vidéo.
 */
bool GlobeRenderer::capture(int tag) {
    if (m_copyCount == kCopies || !m_vk || m_final[0].layout != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) return false;
    vk::Context& vk = *m_vk;
    Copy& c = m_copies[(m_copyHead + m_copyCount) % kCopies];
    const int w = m_final[0].width, h = m_final[0].height;
    const VkDeviceSize size = VkDeviceSize(w) * VkDeviceSize(h) * 4;
    if (c.buffer.size != size) {
        vk.release(c.buffer);
        c.buffer = vk.createBuffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, true);
        if (!c.buffer.handle) return false;
    }
    vk.ResetCommandPool(vk.device, c.commands, 0);
    vk.ResetFences(vk.device, 1, &c.done);
    VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vk.BeginCommandBuffer(c.cmd, &begin);
    barrier(c.cmd);
    QList<VkBufferImageCopy> rows(h);
    for (int y = 0; y < h; ++y) {
        VkBufferImageCopy& r = rows[y];
        r = {};
        r.bufferOffset = VkDeviceSize(h - 1 - y) * VkDeviceSize(w) * 4;
        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        r.imageOffset = {0, y, 0};
        r.imageExtent = {quint32(w), 1, 1};
    }
    vk.CmdCopyImageToBuffer(c.cmd, m_final[0].handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, c.buffer.handle, quint32(rows.size()), rows.constData());
    VkMemoryBarrier2 b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    b.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    b.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    VkDependencyInfo d = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.memoryBarrierCount = 1;
    d.pMemoryBarriers = &b;
    vk.CmdPipelineBarrier2(c.cmd, &d);
    vk.EndCommandBuffer(c.cmd);
    VkCommandBufferSubmitInfo buffer = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    buffer.commandBuffer = c.cmd;
    VkSubmitInfo2 submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &buffer;
    if (vk.QueueSubmit2(vk.queue, 1, &submit, c.done) != VK_SUCCESS) return false;
    c.w = w; c.h = h; c.tag = tag;
    ++m_copyCount;
    return true;
}

/**
 * @brief Remet les copies prêtes, dans l'ordre des demandes.
 *
 * @details Examine les copies de la plus ancienne à la plus récente. S'arrête à la première copie inachevée, ce qui conserve l'ordre, sauf si
 * l'attente est demandée.
 */
void GlobeRenderer::pollCaptures(const std::function<void(const quint8*, int, int, int)>& sink, bool wait) {
    while (m_copyCount) {
        Copy& c = m_copies[m_copyHead];
        const VkResult state = m_vk->WaitForFences(m_vk->device, 1, &c.done, VK_TRUE, wait ? ~0ull : 0ull);
        if (state == VK_TIMEOUT) return;
        if (state == VK_SUCCESS) sink(static_cast<const quint8*>(c.buffer.mapped), c.w, c.h, c.tag);
        m_copyHead = (m_copyHead + 1) % kCopies;
        --m_copyCount;
    }
}

// --- Couches ----------------------------------------------------------------------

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

/** @brief Côté (m) du motif de rides des eaux intérieures, repris de river.glsl. */
static constexpr double kRipplePatch = 64.0;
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
 * @brief Ordre de dessin des couches drapées à un endroit.
 *
 * @details En mode manuel, c'est l'ordre de la liste. En mode automatique, les photos du sol passent dessous, de la plus grossière à la plus
 * fine, et le reste (cartes, eau, lumières) garde son ordre par-dessus. La finesse comparée est celle de ce qui est vraiment chargé : une
 * photo fine dont seule une version lointaine est arrivée ne cache pas une photo moyenne déjà nette. À finesse égale, la source la plus
 * précise passe devant.
 */
QList<int> GlobeRenderer::orderAt(const TileId& id) {
    if (!settings.bestLayer) return m_order;
    struct Candidate { int layer; double shown, native; };
    QList<Candidate> photos;
    QList<int> rest;
    const double lat = tileLat(id.y + 0.5, id.z);
    for (int s : std::as_const(m_order)) {
        const LayerDesc& l = m_layers[s];
        if (!l.photo || l.type != LayerType::Imagery || l.blend != BlendMode::Normal) { rest.append(s); continue; }
        if (!l.active()) continue;
        TileId source;
        const Texture* t = best(s, id, l.servedLevel(id), source);
        const double native = l.groundResolution(id);
        photos.append({s, t ? qMax(native, metersPerPixel(source.z, lat, t->width)) : 1e9, native});
    }
    std::stable_sort(photos.begin(), photos.end(), [](const Candidate& a, const Candidate& b) {
        // 5 % d'écart ne se voient pas : la source la plus précise l'emporte alors.
        return qFabs(a.shown - b.shown) > 0.05 * qMin(a.shown, b.shown) ? a.shown > b.shown : a.native > b.native;
    });
    QList<int> out;
    for (const Candidate& c : std::as_const(photos)) out.append(c.layer);
    out.append(rest);
    return out;
}

/**
 * @brief Demande les photos du sol utiles à un endroit, de la plus fine à la plus grossière.
 *
 * @details S'arrête à la première photo qui couvre toute la tuile : les autres ne sont pas téléchargées. Passe à la suivante si la photo a
 * des zones vides, si elle n'existe pas ici, ou si rien n'est encore affichable.
 */
void GlobeRenderer::requestBest(const TileId& id, const std::function<void(int)>& ask) {
    QList<int> photos;
    for (int s : std::as_const(m_order)) {
        const LayerDesc& l = m_layers[s];
        if (l.photo && l.type == LayerType::Imagery && l.blend == BlendMode::Normal && l.active() && l.servedLevel(id) >= 0) photos.append(s);
    }
    std::stable_sort(photos.begin(), photos.end(), [&](int a, int b) { return m_layers[a].groundResolution(id) < m_layers[b].groundResolution(id); });
    for (int s : std::as_const(photos)) {
        ask(s);
        const LayerDesc& l = m_layers[s];
        const auto it = m_textures.constFind({s, id.ancestor(l.servedLevel(id))});
        const bool known = it != m_textures.constEnd();
        if (known && it->ready) {
            if (it->opaque && l.opacity >= 1 && l.heightMin <= -20000 && l.heightMax >= 20000) return;
            continue;
        }
        if (known && it->failed) continue;
        TileId source;
        if (best(s, id, l.servedLevel(id), source)) return;   // en route, avec de quoi patienter
    }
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
    const QList<int> order = orderAt(id);
    for (qsizetype i = order.size(); i-- > 0;) {
        const int s = order.at(i);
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

// --- Mer --------------------------------------------------------------------------

/**
 * @brief Calcule la houle de l'image en cours.
 *
 * @details Trois shaders de calcul se suivent : le spectre des vagues à l'instant courant, sa transformée de Fourier
 * inverse par lignes puis par colonnes, et les textures lues par le terrain. Leurs niveaux réduits sont ensuite
 * recalculés. Rien n'est fait si ni l'heure ni les réglages n'ont changé.
 */
void GlobeRenderer::simulateOcean() {
    if (!m_oceanDue) return;
    m_oceanDue = false;
    const VkCommandBuffer cmd = m_flight->draw;
    const VkPipelineLayout layout = m_layouts[ComputeKind];
    const VkDescriptorSet set = storageSet({m_oceanField.view, m_oceanTops[0], m_oceanTops[1]});
    m_vk->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 2, 1, &set, 0, nullptr);
    bindFrame(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0);
    m_vk->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipelines[OceanSpectrum]);
    m_vk->CmdDispatch(cmd, kOceanSize / 8, kOceanSize / 8, 3);
    m_vk->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipelines[OceanFft]);
    for (int columns = 0; columns < 2; ++columns) {
        barrier(cmd);
        bindFrame(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, columns ? 4 : 0);
        m_vk->CmdDispatch(cmd, 1, kOceanSize, 3);
    }
    barrier(cmd);
    m_vk->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipelines[OceanMaps]);
    m_vk->CmdDispatch(cmd, kOceanSize / 8, kOceanSize / 8, 3);
    for (const vk::Image* i : {&m_oceanWaves, &m_oceanMoments}) reduce(cmd, *i, 0, 3, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
}

/**
 * @brief Décide si la houle doit être recalculée et prépare ses réglages.
 *
 * @details Le seuil d'écume est réglé pour que la part de mer blanchie suive le vent, selon la loi de Monahan et O'Muircheartaigh.
 */
void GlobeRenderer::prepareOcean() {
    const double time = std::fmod(m_time, 3600.0);
    const bool changed = m_oceanKey[0] != settings.waveHeight || m_oceanKey[1] != settings.windDirection || m_oceanTime < 0;
    m_oceanDue = changed || time != m_oceanTime;
    if (!m_oceanDue) return;
    const double step = changed ? 1e3 : qBound(0.0, std::fmod(time - m_oceanTime + 3600.0, 3600.0), 1e3);
    m_oceanTime = time;
    m_oceanKey[0] = settings.waveHeight;
    m_oceanKey[1] = settings.windDirection;

    // Vent équivalent, part de mer couverte d'écume, puis seuil d'une loi normale qui laisse passer cette part.
    const double wind = qSqrt(qMax(0.03, double(settings.waveHeight)) * 9.81 / 0.21);
    const double cover = qBound(1e-7, 3.84e-6 * qPow(wind, 3.41), 0.2);
    const double tail = qSqrt(-2.0 * qLn(cover)), z = tail - (2.30753 + 0.27061 * tail) / (1.0 + 0.99229 * tail + 0.04481 * tail * tail);
    constexpr double kSteepness = 0.12;   // écart type du resserrement dans les deux premiers océans
    m_frameData.time = float(time);
    // Le vent vient de l'azimut donné ; les vagues avancent à l'opposé.
    m_frameData.windAngle = float((270.0 - double(settings.windDirection)) * kDeg);
    m_frameData.foamThreshold = float(z * kSteepness);
    m_frameData.foamKeep = float(qExp(-step / 1.5));
}

// --- Bâtiments, terrain et ombres --------------------------------------------------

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
    Block spare = block;   // ouvrage ajouté par le programme dans une tuile sans bâtiment : une autre source peut en avoir
    spare.count = 0;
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
        block.cell = cell;
        block.place = i;
        if (block.count == 0) continue;
        it->lastUse = m_frame;
        if (it->mesh->onlyModels) { if (spare.count == 0) spare = block; continue; }
        return true;
    }
    if (spare.count == 0) return false;
    block = spare;
    return true;
}

/**
 * @brief Dresse la liste des bâtiments de l'image et demande ceux qui manquent.
 *
 * @details Une cellule est retenue dès qu'une de ses tuiles de terrain atteint le niveau d'activation : les bâtiments
 * apparaissent donc près de la caméra et pas à l'horizon. Rien n'est dessiné là où le relief affiché est un modèle de surface,
 * qui contient déjà les bâtiments. Les cellules voisines déjà chargées sont ajoutées pour leurs ombres,
 * si elles sont hors champ. Un grand ouvrage se voit de bien plus loin que ses voisins, et un pont dépasse sa cellule : la sienne est retenue tant que la caméra en est assez proche.
 *
 * @param tiles tuiles de terrain visibles
 * @param eye position de la caméra (m, ECEF)
 */
void GlobeRenderer::collectBlocks(const QList<VisibleTile>& tiles, const Vec3d& eye) {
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
        if (relief && (relief->baked & VegetationMesh::Roofs)) covered.insert(cell);
    }
    if (settings.farMonuments)
        for (const ModelSite& s : modelSites()) {
            const double lat = s.lat * kDeg, lon = s.lon * kDeg;
            if (length(toEcef({lat, lon, 0}) - eye) > modelReach(s)) continue;
            const TileId c{kBuildingCell, int(lonToTile(lon, kBuildingCell)), int(latToTile(lat, kBuildingCell))};
            if (known.contains(c)) continue;
            known.insert(c);
            TileId source;
            const Texture* relief = bestHeights(c, source);
            if (relief && (relief->baked & VegetationMesh::Roofs)) covered.insert(c); else cells.append(c);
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
        if (t->bases.handle && t->epoch != m_reliefEpoch && !stale.contains(t)) stale.append(t);
    }
    std::stable_sort(stale.begin(), stale.end(), [](const Texture* a, const Texture* b) { return a->epoch < b->epoch; });
    qsizetype budget = 3000;
    for (Texture* t : std::as_const(stale)) {
        if (budget <= 0) { m_unsettled = true; break; }
        const QList<BuildingFoot> &feet = t->mesh->feet, &anchors = t->mesh->anchors;
        QList<float> bases(feet.size() + anchors.size());
        for (qsizetype i = 0; i < anchors.size(); ++i) bases[feet.size() + i] = float(groundHeight(anchors[i].lat[0], anchors[i].lon[0]));
        for (qsizetype i = 0; i < feet.size(); ++i) {
            double low = 1e9;
            for (int k = 0; k < BuildingFoot::kPoints; ++k) low = qMin(low, groundHeight(feet[i].lat[k], feet[i].lon[k]));
            bases[i] = float(low);
        }
        fillBuffer(t->bases, bases.constData(), VkDeviceSize(bases.size()) * sizeof(float));
        if (m_vk->rays) t->ground = bases;
        t->epoch = m_reliefEpoch;
        budget -= feet.size() + anchors.size();
    }
}

/**
 * @brief Remplit la table qui associe à chaque endroit sa photo aérienne, puis l'envoie si elle a changé.
 *
 * @details Le terrain est dessiné tuile par tuile, avec ses images. Un bâtiment chevauche plusieurs de ces tuiles : son shader
 * cherche donc la bonne image dans une table, à raison d'une case par tuile du niveau 19. La photo retenue est l'image normale
 * la plus haute dans l'ordre de dessin, assez opaque et au moins de niveau 15 : au-delà, un toit ne ferait que quelques
 * pixels. Chaque cellule reçoit d'abord sa photo d'ensemble, utile quand le sol est hors champ mais pas le toit, puis les
 * tuiles visibles la précisent, de la plus lointaine à la plus proche.
 *
 * @param tiles tuiles de terrain visibles
 */
void GlobeRenderer::updatePhotos(const QList<VisibleTile>& tiles) {
    m_photos.fill(Photo());
    const auto fill = [this](const TileId& wanted) {
        const TileId id = wanted.ancestor(kPhotoLevel);
        const QList<int> order = orderAt(id);
        for (qsizetype i = order.size(); i-- > 0;) {
            const LayerDesc& l = m_layers[order.at(i)];
            if (l.type != LayerType::Imagery || l.blend != BlendMode::Normal || !l.active() || l.opacity < 0.5f) continue;
            TileId source;
            const Texture* t = best(order.at(i), id, l.servedLevel(id), source);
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
    fillBuffer(m_photoBuffer, m_photos.constData(), VkDeviceSize(bytes));
    m_sentPhotos = m_photos;
}

/**
 * @brief Dessine les bâtiments.
 *
 * @details Les bâtiments jamais posés sur un relief attendent l'image suivante. Pour une carte d'ombre, les cellules hors du
 * volume éclairé sont écartées.
 *
 * @param origin origine des coordonnées de rendu (m, ECEF)
 * @param box volume d'ombre, ou nullptr pour la vue
 * @param openOnly vrai pour s'en tenir aux cellules qui ont un treillis : les rayons font l'ombre des autres
 */
void GlobeRenderer::drawBlocks(const Vec3d& origin, const ShadowBox* box, bool openOnly) {
    if (m_blocks.isEmpty()) return;
    const VkCommandBuffer cmd = m_flight->draw;
    const VkPipelineLayout layout = m_layouts[BaseKind];
    m_vk->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines[box ? BuildingShadow : settings.wireframe ? BuildingWire : m_raysOn ? BuildingRays : Building]);
    for (const Block& b : std::as_const(m_blocks)) {
        const auto it = m_textures.constFind(b.key);
        if (it == m_textures.constEnd() || !it->epoch || !it->vertices.handle || (!box && !b.visible) || (openOnly && !it->open.value(b.place))) continue;
        const BuildingMesh& m = *it->mesh;
        const Vec3d offset = m.center - origin;
        if (box) {
            const double reach = box->radius + metersPerPixel(b.key.id.z, tileLat(b.key.id.y + 0.5, b.key.id.z), 1) + 10000;
            if (qFabs(dot(offset, box->x)) > reach || qFabs(dot(offset, box->y)) > reach) continue;
        }
        const Vec3d east = normalize(Vec3d{-m.up.y, m.up.x, 0});
        const int cells = 1 << (kPhotoLevel - b.key.id.z);
        BuildingDraw d = {};
        put(d.offset, offset);
        put(d.up, m.up);
        put(d.east, east);
        put(d.north, cross(m.up, east));
        d.photoScale = float(cells);
        d.photoBase[0] = float(b.key.id.x * cells);
        d.photoBase[1] = float(b.key.id.y * cells);
        bindDraw(&d, sizeof d, layout);
        m_vk->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &it->set.handle, 0, nullptr);
        const VkDeviceSize start = 0;
        m_vk->CmdBindVertexBuffers(cmd, 0, 1, &it->vertices.handle, &start);
        m_vk->CmdDraw(cmd, quint32(b.count), 1, quint32(b.first), 0);
        if (!box) ++stats.buildings;
    }
}

// --- Végétation ----------------------------------------------------------------------

/**
 * @details Comme pour les bâtiments, la première couche qui a des arbres dans une cellule l'emporte, donc deux sources ne se superposent
 * jamais. Rien n'est planté sur un relief de surface, qui contient déjà les arbres. Les cellules voisines déjà chargées sont ajoutées pour
 * leurs ombres.
 */
void GlobeRenderer::collectPlants(const QList<VisibleTile>& tiles) {
    m_plots.clear();
    m_covers.clear();
    int level = 99;
    for (const LayerDesc& l : std::as_const(m_layers))
        if (l.type == LayerType::Vegetation && l.active()) level = qMin(level, qMax(l.minLevel, kBuildingCell));
    if (level == 99 || (settings.treeDensity <= 0 && settings.fieldRange <= 0)) return;
    const auto pick = [&](const TileId& cell, bool ask) {
        for (int s = 0; s < int(m_layers.size()); ++s) {
            const LayerDesc& l = m_layers[s];
            if (l.type != LayerType::Vegetation || !l.active() || !l.area.intersects(cell)) continue;
            const TileKey key{s, cell.ancestor(l.tileLevel)};
            if (ask) request(s, key.id);
            const auto it = m_textures.find(key);
            if (it == m_textures.end() || (!it->ready && !it->failed)) return;   // en route : attendre plutôt que changer de source après coup
            if (!it->ready || !it->plants || it->plants->side < VegetationMesh::kChunks) continue;
            const int cells = 1 << (kBuildingCell - key.id.z);
            const Plot p{key, (cell.x - key.id.x * cells) * VegetationMesh::kChunks, (cell.y - key.id.y * cells) * VegetationMesh::kChunks};
            bool any = it->plants->fields.side > 0;
            for (int y = p.y; y < p.y + VegetationMesh::kChunks && !any; ++y)
                any = it->plants->first[y * it->plants->side + p.x + VegetationMesh::kChunks] > it->plants->first[y * it->plants->side + p.x];
            if (!any) continue;
            it->lastUse = m_frame;
            m_plots.append(p);
            if (it->pool >= 0) m_covers.insert(cell, key);
            return;
        }
    };
    QList<TileId> cells;
    QSet<TileId> known;
    for (const VisibleTile& t : tiles) {   // de la plus proche à la plus lointaine
        if (t.id.z < level) continue;
        const TileId cell = t.id.ancestor(kBuildingCell);
        if (known.contains(cell)) continue;
        known.insert(cell);
        TileId source;
        const Texture* relief = bestHeights(t.id, source);
        if (!relief || !(relief->baked & VegetationMesh::Trees)) cells.append(cell);
    }
    for (const TileId& c : std::as_const(cells)) pick(c, true);
    if (!settings.shadows) return;
    for (const TileId& c : std::as_const(cells))
        for (int k = 0; k < 9; ++k) {
            const TileId n{c.z, c.x + k % 3 - 1, c.y + k / 3 - 1};
            if (known.contains(n)) continue;
            known.insert(n);
            pick(n, false);
        }
}

/**
 * @details Le choix des arbres n'est refait que si la vue, la lumière, le relief ou les réglages ont changé.
 */
void GlobeRenderer::gatherTrees(int viewportH) {
    m_forest.resize(qsizetype(kTreePasses) * kTreeShapes);
    m_batches = QList<Batch>(m_forest.size(), Batch{0, 0});

    // Sous le vent seul, rien de ce qui suit ne change : le choix de l'image précédente resservira tel quel.
    QList<double> key = {double(viewportH), double(settings.exaggeration), double(settings.treeDensity), double(settings.fieldRange), double(settings.clusteredVegetation), m_treeLoad, double(m_reliefEpoch), double(m_cascadeCount), double(m_plots.size())};
    for (const Vec3d& a : {m_view.position, m_view.forward, m_view.right, m_cascades[0].box.center, m_cascades[0].box.z}) { key.append(a.x); key.append(a.y); key.append(a.z); }
    for (double a : {m_view.tanX, m_view.tanY, m_cascades[0].box.radius, m_cascades[1].box.radius}) key.append(a);
    for (const Plot& p : std::as_const(m_plots)) key.append(double(p.key.id.x) * 1048576.0 + p.key.id.y + p.key.source * 1e14 + p.x * 0.001 + p.y * 0.00001);
    if (key != m_forestKey) {
        m_forestKey = key;
        chooseTrees(viewportH);
    }
    stats.trees = m_shownTrees;
    stats.nearestSpecies = m_nearestSpecies;
    stats.tufts = m_shownTufts;
    stats.crop = Crop::None;
    const Geodetic target = toGeodetic(m_view.position + m_view.forward * (m_view.nearPlane * 1000));   // le point visé, dont vient le plan proche
    for (const Plot& p : std::as_const(m_plots)) {
        const VegetationMesh& m = *m_textures[p.key].plants;
        const Parcel* parcel = m.fields.at(lonToTile(target.lon, m.id.z) - m.id.x, latToTile(target.lat, m.id.z) - m.id.y);
        if (!parcel) continue;
        stats.crop = parcel->crop;
        stats.cropDeclared = parcel->declared;
        break;
    }
    m_animated = settings.windStrength > 0 && (m_tallestTree > 12 || m_shownTufts > 0);   // plus loin, le mouvement ferait moins d'un pixel

    // Envoi, tous les arbres à la suite.
    qsizetype total = 0;
    for (const QList<TreeInstance>& f : std::as_const(m_forest)) total += f.size();
    if (!total) return;
    vk::Buffer& buffer = m_flight->trees;
    const VkDeviceSize bytes = VkDeviceSize(total) * sizeof(TreeInstance);
    if (buffer.size < bytes) {
        m_vk->release(buffer);
        buffer = m_vk->createBuffer(bytes * 3 / 2, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true);
    }
    if (!buffer.handle) return;
    quint32 at = 0;
    for (qsizetype i = 0; i < m_forest.size(); ++i) {
        const QList<TreeInstance>& f = m_forest[i];
        if (f.isEmpty()) continue;
        std::memcpy(static_cast<char*>(buffer.mapped) + VkDeviceSize(at) * sizeof(TreeInstance), f.constData(), size_t(f.size()) * sizeof(TreeInstance));
        m_batches[i] = {at, quint32(f.size())};
        at += quint32(f.size());
    }
}

/**
 * @details Procède par carrés d'une centaine de mètres. Un carré prend place sur le relief à sa première apparition, puis de nouveau quand le
 * relief change, avec un budget par image. Au loin, seule une partie des arbres est gardée, un peu élargie : la forêt garde sa couleur et sa
 * densité apparente. Un arbre rétrécit avant de disparaître, pour que rien ne saute aux yeux.
 */
void GlobeRenderer::chooseTrees(int viewportH) {
    constexpr int kMost = 110000, kBudget = 6000;   // arbres dessinés dans la vue ; arbres posés par image
    for (QList<TreeInstance>& f : m_forest) f.clear();
    m_shownTrees = m_shownTufts = 0;
    m_tallestTree = 0;
    m_nearestSpecies = -1;
    if (m_plots.isEmpty()) return;
    chooseTufts(viewportH);
    const auto clusterFarVegetation = [&] {
        if (!settings.clusteredVegetation) return;
        const double pixelsPerMeter = viewportH / (2 * m_view.tanY);
        for (qsizetype i = TreeModels::kDetails - 1; i < m_forest.size(); i += TreeModels::kDetails)
            clusterVegetationInstances(m_forest[i], m_view.position, pixelsPerMeter);
    };
    if (settings.treeDensity <= 0) {
        clusterFarVegetation();
        if (m_unsettled) m_forestKey.clear();
        return;
    }

    struct Square { Texture* t; int index; double distance; quint8 passes; };
    QList<Square> squares;
    const ViewState& v = m_view;
    const double exag = double(settings.exaggeration), slantX = qSqrt(1 + v.tanX * v.tanX), slantY = qSqrt(1 + v.tanY * v.tanY);
    const double scale = viewportH / (2 * v.tanY);   // pixels par mètre à un mètre
    const double farthest = 45.0 * qMax(1.0, exag) * scale / 3.5;   // au-delà, le plus grand arbre courant fait moins de 3,5 pixels
    for (const Plot& p : std::as_const(m_plots)) {
        Texture* t = &m_textures[p.key];
        const VegetationMesh& m = *t->plants;
        const Vec3d base = m.center - v.position;
        for (int k = 0; k < VegetationMesh::kChunks * VegetationMesh::kChunks; ++k) {
            const int i = (p.y + k / VegetationMesh::kChunks) * m.side + p.x + k % VegetationMesh::kChunks;
            if (m.first[i] == m.first[i + 1]) continue;
            const Vec3d at = base + m.chunks[i] + m.up * (double(t->grownGround[i]) * exag);
            const double reach = m.reach + 60, d = length(at), depth = dot(at, v.forward);
            if (d - reach > farthest) continue;
            quint8 passes = 0;
            const bool unknown = t->grownEpoch[i] == 0;   // altitude inconnue : garder par prudence
            if (unknown || (depth > -reach && qFabs(dot(at, v.right)) < depth * v.tanX + reach * slantX && qFabs(dot(at, v.up)) < depth * v.tanY + reach * slantY)) passes = 1;
            for (int c = 0; c < qMin(m_cascadeCount, kTreePasses - 1); ++c) {
                const ShadowBox& b = m_cascades[c].box;
                const Vec3d q = at + v.position - b.center;
                if (qFabs(dot(q, b.x)) < b.radius + reach && qFabs(dot(q, b.y)) < b.radius + reach) passes |= quint8(2 << c);
            }
            if (passes) squares.append(Square{t, i, d, passes});
        }
    }
    std::sort(squares.begin(), squares.end(), [](const Square& a, const Square& b) { return a.distance < b.distance; });

    // Pose sur le relief : d'abord les carrés jamais posés, puis ceux dont le relief a changé.
    int budget = kBudget;
    for (int stale = 0; stale < 2; ++stale)
        for (const Square& q : std::as_const(squares)) {
            Texture& t = *q.t;
            quint64& epoch = t.grownEpoch[q.index];
            if (epoch == m_reliefEpoch || (epoch != 0) != (stale == 1)) continue;
            if (budget <= 0) { m_unsettled = true; break; }
            const VegetationMesh& m = *t.plants;
            double sum = 0;
            for (int i = m.first[q.index]; i < m.first[q.index + 1]; ++i) {
                const TreeSpot& s = m.spots[i];
                const double ground = groundHeight(tileLat(m.id.y + s.place[1] / 65535.0, m.id.z), tileLon(m.id.x + s.place[0] / 65535.0, m.id.z));
                t.grown[i] = growTree(m, s, ground);
                sum += ground;
            }
            const int count = m.first[q.index + 1] - m.first[q.index];
            t.grownGround[q.index] = float(sum / count);
            epoch = m_reliefEpoch;
            budget -= count;
        }

    m_treeFull = 15.0 * scale / 22.0 * m_treeLoad;
    double tallest = 0, nearest = 1e300;
    int shown = 0;
    const double aim = v.nearPlane * 1000;   // distance du point visé, dont vient le plan proche
    for (const Square& q : std::as_const(squares)) {
        const Texture& t = *q.t;
        if (!t.grownEpoch[q.index]) continue;
        const VegetationMesh& m = *t.plants;
        const Vec3d base = m.center - v.position;
        const int first = m.first[q.index], count = m.first[q.index + 1] - first;
        const double keep = qBound(0.05, 15.0 * scale / qMax(1.0, q.distance - m.reach) / 22.0, 1.0) * m_treeLoad * qBound(0.0, double(settings.treeDensity), 1.0);
        const double widen = qMin(1.5, 1 / qSqrt(qMax(0.05, keep)));
        for (int i = 0; i < count; ++i) {
            const double rank = (i + 0.5) / count;
            if (rank > keep) break;
            const GrownTree& g = t.grown[first + i];
            if (g.height <= 0) continue;
            const TreeSpot& s = m.spots[first + i];
            const Vec3d at = base + Vec3d{double(s.pos[0]), double(s.pos[1]), double(s.pos[2])} + m.up * (qMax(0.0, double(g.ground)) * exag);
            const double d = qMax(1.0, length(at)), pixels = double(g.height) * exag * scale / d;
            if (pixels < 3.5) continue;
            double size = qMin(1.0, (pixels - 3.0) / 2.5);
            if (keep < 1) size *= qMin(1.0, (keep - rank) / (0.15 * keep) + 0.15);
            TreeInstance e = {};
            put(e.pos, at);
            e.height = float(double(g.height) * exag * size);
            e.width = float(double(g.width) * size * (g.height > 2.5f ? widen : 1.0));
            e.turn = g.turn;
            std::copy(g.tint, g.tint + 3, e.tint);
            e.tint[3] = quint8(s.random >> 8);
            const int detail = pixels > 230 ? 0 : pixels > 52 ? 1 : 2, shape = (g.species * TreeModels::kVariants + g.variant) * TreeModels::kDetails;
            if (q.passes & 1) {
                m_forest[shape + detail].append(e);
                ++shown;
                const double ahead = dot(at, v.forward);
                if (ahead > 0) {
                    tallest = qMax(tallest, pixels);
                    const double off = d * d - ahead * ahead + (ahead - aim) * (ahead - aim);   // carré de la distance au point visé
                    if (off < nearest) { nearest = off; m_nearestSpecies = g.species; }
                }
            }
            if (q.passes & 2) m_forest[kTreeShapes + shape + qMax(1, detail)].append(e);
            if (q.passes & 4) m_forest[2 * kTreeShapes + shape + 2].append(e);
        }
    }
    m_shownTrees = shown;
    m_tallestTree = tallest;
    if (shown > kMost) m_treeLoad = qMax(0.1, m_treeLoad * qMax(0.7, double(kMost) * 0.97 / shown));
    else if (m_treeLoad < 1 && shown < kMost * 3 / 4) m_treeLoad = qMin(1.0, m_treeLoad * 1.03);
    clusterFarVegetation();
    if (m_unsettled) m_forestKey.clear();   // il reste des arbres à poser : recommencer à l'image suivante
}

/**
 * @details Un carré n'est semé qu'à l'approche de l'observateur, dans la limite d'un quota par image. L'altitude est lue aux nœuds d'une grille, dont vient aussi
 * la pente : un champ en côte suit le sol. Près de l'observateur, tous les carrés sont dessinés ; plus loin, un sur quatre, deux fois plus large. Au-delà, la
 * photo montre déjà le champ.
 */
void GlobeRenderer::chooseTufts(int viewportH) {
    constexpr int kBudget = 12000;   // carrés semés par image
    constexpr double kNear = 95;   // distance jusqu'à laquelle aucun carré n'est sauté (m)
    const double farthest = double(settings.fieldRange);
    const ViewState& v = m_view;
    const double exag = double(settings.exaggeration), slantX = qSqrt(1 + v.tanX * v.tanX), slantY = qSqrt(1 + v.tanY * v.tanY), scale = viewportH / (2 * v.tanY);
    struct Square { Texture* t; int index; double distance; bool shown, shadow; };
    QList<Square> squares;
    for (const Plot& p : std::as_const(m_plots)) {
        Texture* t = &m_textures[p.key];
        if (t->sown.isEmpty()) continue;
        const VegetationMesh& m = *t->plants;
        const Vec3d base = m.center - v.position;
        for (int k = 0; k < VegetationMesh::kChunks * VegetationMesh::kChunks; ++k) {
            const int i = (p.y + k / VegetationMesh::kChunks) * m.side + p.x + k % VegetationMesh::kChunks;
            SownSquare& s = t->sown[i];
            // Altitude pas encore connue : celle du sol sous le point visé en tient lieu.
            const double ground = s.epoch ? double(s.ground) : groundHeight(tileLat(m.id.y + (i / m.side + 0.5) / m.side, m.id.z), tileLon(m.id.x + (i % m.side + 0.5) / m.side, m.id.z));
            const Vec3d at = base + m.chunks[i] + m.up * (qMax(0.0, ground) * exag);
            const double reach = m.reach + 30, d = length(at), depth = dot(at, v.forward);
            if (d - reach > farthest) {
                if (d - reach > 2.5 * farthest && s.epoch) s = {};   // loin derrière : rend la mémoire
                continue;
            }
            const bool shown = depth > -reach && qFabs(dot(at, v.right)) < depth * v.tanX + reach * slantX && qFabs(dot(at, v.up)) < depth * v.tanY + reach * slantY;
            bool shadow = false;
            if (m_cascadeCount > 0) {
                const ShadowBox& b = m_cascades[0].box;
                const Vec3d q = at + v.position - b.center;
                shadow = qFabs(dot(q, b.x)) < b.radius + reach && qFabs(dot(q, b.y)) < b.radius + reach;
            }
            if (shown || shadow) squares.append(Square{t, i, d, shown, shadow});
        }
    }
    std::sort(squares.begin(), squares.end(), [](const Square& a, const Square& b) { return a.distance < b.distance; });

    int budget = kBudget;
    for (int stale = 0; stale < 2; ++stale)
        for (const Square& q : std::as_const(squares)) {
            SownSquare& s = q.t->sown[q.index];
            if (s.epoch == m_reliefEpoch || (s.epoch != 0) != (stale == 1)) continue;
            if (budget <= 0) { m_unsettled = true; break; }
            const VegetationMesh& m = *q.t->plants;
            const double size = 1.0 / m.side, x0 = (q.index % m.side) * size, y0 = (q.index / m.side) * size, meters = m.reach / 0.7072 * m.side;
            if (!s.epoch) {
                for (const Tuft& t : sowTufts(m.fields, x0, y0, size, meters)) {
                    const Vec3d p = toEcef({tileLat(m.id.y + double(t.y), m.id.z), tileLon(m.id.x + double(t.x), m.id.z), 0}) - m.center;
                    s.tufts.append(SownTuft{t, {float(p.x), float(p.y), float(p.z)}, 0, {0, 0}});
                }
            }
            constexpr int kGrid = 24;   // un nœud tous les 4 m environ
            float grid[(kGrid + 1) * (kGrid + 1)];
            double sum = 0;
            for (int k = 0; k < (kGrid + 1) * (kGrid + 1); ++k) {
                grid[k] = s.tufts.isEmpty() ? 0.f : float(groundHeight(tileLat(m.id.y + y0 + double(k / (kGrid + 1)) / kGrid * size, m.id.z), tileLon(m.id.x + x0 + double(k % (kGrid + 1)) / kGrid * size, m.id.z)));
                sum += double(grid[k]);
            }
            const float cell = float(size * meters / kGrid);
            for (SownTuft& t : s.tufts) {
                const float fx = float((double(t.tuft.x) - x0) / size * kGrid), fy = float((double(t.tuft.y) - y0) / size * kGrid);
                const int i = qBound(0, int(fx), kGrid - 1), j = qBound(0, int(fy), kGrid - 1);
                const float a = fx - float(i), b = fy - float(j), *g = grid + j * (kGrid + 1) + i, nw = g[0], ne = g[1], sw = g[kGrid + 1], se = g[kGrid + 2];
                t.ground = (nw * (1 - a) + ne * a) * (1 - b) + (sw * (1 - a) + se * a) * b;
                t.slope[0] = ((ne - nw) * (1 - b) + (se - sw) * b) / cell;
                t.slope[1] = ((nw - sw) * (1 - a) + (ne - se) * a) / cell;
            }
            s.ground = float(sum / ((kGrid + 1) * (kGrid + 1)));
            s.epoch = m_reliefEpoch;
            budget -= 200 + int(s.tufts.size());
        }

    int shown = 0;
    for (const Square& q : std::as_const(squares)) {
        const SownSquare& s = q.t->sown[q.index];
        if (!s.epoch) continue;
        const VegetationMesh& m = *q.t->plants;
        const Vec3d base = m.center - v.position;
        for (const SownTuft& t : s.tufts) {
            const Vec3d at = base + Vec3d{double(t.pos[0]), double(t.pos[1]), double(t.pos[2])} + m.up * (qMax(0.0, double(t.ground)) * exag);
            const double d = qMax(0.5, length(at));
            if (d > farthest || (!t.tuft.sparse && d > kNear * 1.15)) continue;
            const double pixels = double(t.tuft.height) * exag * scale / d;
            if (pixels < 0.7) continue;
            // Hors du champ, à l'unité : un carré de cent mètres en contient près de deux mille.
            const double depth = dot(at, v.forward), reach = 4;
            const bool seen = q.shown && depth > -reach && qFabs(dot(at, v.right)) < depth * v.tanX + reach * slantX && qFabs(dot(at, v.up)) < depth * v.tanY + reach * slantY;
            const bool shade = q.shadow && t.tuft.height > 0.35f && d < 70;
            if (!seen && !shade) continue;
            // Les carrés sautés s'effacent peu à peu pendant que leurs voisins s'élargissent.
            const double thin = qBound(0.0, (d - kNear * 0.75) / (kNear * 0.40), 1.0), fade = qMin(1.0, (farthest - d) / (0.25 * farthest)) * qMin(1.0, (pixels - 0.5) / 0.8);
            const double grow = t.tuft.sparse ? fade : fade * (1 - thin);
            if (grow <= 0.04) continue;
            TreeInstance e = {};
            put(e.pos, at);
            e.height = float(double(t.tuft.height) * exag * grow);
            e.width = t.tuft.width * float(t.tuft.sparse ? 1 + thin : 1.0);
            e.turn = t.tuft.turn;
            std::copy(t.tuft.tint, t.tuft.tint + 3, e.tint);
            e.tint[3] = t.tuft.random;
            for (int k = 0; k < 2; ++k) e.slope[k] = t.ground > 0 ? t.slope[k] * float(exag) : 0.f;
            const int shape = (t.tuft.species * TreeModels::kVariants + t.tuft.variant) * TreeModels::kDetails;
            if (seen) {
                m_forest[shape + (d < 22 ? 0 : d < 70 ? 1 : 2)].append(e);
                ++shown;
            }
            if (shade) m_forest[kTreeShapes + shape + 2].append(e);
        }
    }
    m_shownTufts = shown;
}

/**
 * @details Un seul ordre par forme dessine tous les arbres qui la partagent. Le vent est calculé par tree.vert : le processeur ne donne que sa
 * direction, sa force et l'avancée de deux trains de rafales, attachés au sol et non à la caméra.
 */
void GlobeRenderer::drawTrees(const Vec3d& origin, int pass) {
    const VkCommandBuffer cmd = m_flight->draw;
    const VkPipelineLayout layout = m_layouts[PostKind];
    TreeDraw d = {};
    bool ready = false;
    const Geodetic eye = toGeodetic(m_view.position);
    const Vec3d up = geodeticUp(eye.lat, eye.lon), east = normalize(Vec3d{-up.y, up.x, 0}), north = cross(up, east);
    for (int i = 0; i < kTreeShapes; ++i) {
        const Batch& b = m_batches[qsizetype(pass) * kTreeShapes + i];
        if (!b.count) continue;
        if (!ready) {
            ready = true;
            const double from = double(settings.windDirection) * kDeg;   // le vent vient de cet azimut
            const Vec3d wind = east * -qSin(from) + north * -qCos(from);
            put(d.shift, m_view.position - origin);
            put(d.up, up);
            put(d.east, east);
            put(d.north, north);
            put(d.windDir, wind);
            const double time = std::fmod(m_time, 3600.0), along = dot(m_view.position, wind);
            d.time = float(time);
            d.wind = qBound(0.f, settings.windStrength, 1.f);
            d.gust0 = float(std::fmod(along / 131.0 - time / 9.0, 1.0));   // rafales de 131 m et 43 m, qui avancent avec le vent
            d.gust1 = float(std::fmod(along / 43.0 - time / 3.75, 1.0));
            m_vk->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines[pass ? TreeShadow : settings.wireframe ? TreeWire : m_raysOn ? TreeRays : Tree]);
            bindFrame(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, pass);
            m_vk->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &m_treeSet.handle, 0, nullptr);
            const VkBuffer buffers[] = {m_treeVertices.handle, m_flight->trees.handle};
            const VkDeviceSize starts[] = {0, 0};
            m_vk->CmdBindVertexBuffers(cmd, 0, 2, buffers, starts);
            m_vk->CmdBindIndexBuffer(cmd, m_treeIndices.handle, 0, VK_INDEX_TYPE_UINT32);
        }
        const int shape = i / TreeModels::kDetails;
        const Species& s = species(shape / TreeModels::kVariants);
        std::copy(s.barkColor, s.barkColor + 3, d.bark);
        bindDraw(&d, sizeof d, layout);
        const TreeModels::Range& r = m_trees.ranges[shape / TreeModels::kVariants][shape % TreeModels::kVariants][i % TreeModels::kDetails];
        m_vk->CmdDrawIndexed(cmd, quint32(r.count), b.count, quint32(r.first), 0, b.first);
    }
}

/**
 * @brief Dessine une tuile de terrain.
 *
 * @details Rassemble les données de la tuile : relief, images visibles et position des vagues. Une carte d'ombre n'a besoin que du relief.
 */
void GlobeRenderer::drawTile(const TileId& id, const Vec3d& origin, int water, double waveScale, bool shadow) {
    const Mesh& mesh = meshFor(id);
    if (!mesh.vbo.handle) return;
    struct { TerrainDraw head; LayerDraw layers[kMaxImagery]; } d;
    d.head = {};
    put(d.head.offset, mesh.center - origin);
    d.head.skirt = float(metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) * 0.03);
    TileId src;
    const int relief = reliefLayer();
    const Texture* e = relief >= 0 ? best(relief, id, m_layers[relief].servedLevel(id), src) : nullptr;
    d.head.heightUv[0] = d.head.heightUv[1] = 1.f;
    if (e) uvTransform(id, src, d.head.heightUv);
    d.head.hasElevation = e ? 1 : 0;
    d.head.waterSlot = d.head.inlandSlot = -1;
    if (!shadow) {
        int slot = -1;
        const QList<Drape> images = drapes(id, water, slot);
        // Là où des arbres sont dessinés, le sous-bois remplace leur image à plat, juste au-dessus de la dernière photo du sol.
        const TileKey under = id.z >= kBuildingCell && m_shownTrees > 0 ? m_covers.value(id.ancestor(kBuildingCell), TileKey{-1, {}}) : TileKey{-1, {}};
        const auto cover = under.source >= 0 ? m_textures.constFind(under) : m_textures.constEnd();
        const Texture* road = nullptr;   // routes et chemins, posés sur la photo eux aussi
        TileId roadTile;
        float roadShare = 0, roadTexel = 0;
        for (int s = 0; s < int(m_layers.size()) && !road; ++s) {
            const LayerDesc& l = m_layers[s];
            if (l.type != LayerType::Roads || !l.active() || l.servedLevel(id) < 0) continue;
            const Texture* t = best(s, id, l.servedLevel(id), roadTile);
            if (!t || t->pool < 0 || t->width <= 4) continue;
            road = t;
            roadShare = l.opacity;
            roadTexel = float(metersPerPixel(roadTile.z, tileLat(roadTile.y + 0.5, roadTile.z), t->width));
        }
        const bool shaded = cover != m_textures.constEnd() && cover->pool >= 0;
        const int extra = int(shaded) + int(road != nullptr);
        int above = -1;
        for (int i = 0; i < int(images.size()) && extra > 0 && images.size() + extra <= kMaxImagery; ++i)
            if (m_layers[images[i].layer].photo && m_layers[images[i].layer].blend == BlendMode::Normal) above = i;
        if (above >= 0 && above < slot) slot += extra;
        for (const Drape& i : images) {
            const LayerDesc& l = m_layers[i.layer];
            LayerDraw& out = d.layers[d.head.layerCount++];
            out = {{float(i.texture->pool), float(i.texture->slice), l.photo && l.blend == BlendMode::Normal ? 1.f : 0.f, 0.f}, {}, {l.opacity, float(int(l.blend)), l.heightMin, l.heightMax}};
            uvTransform(id, i.source, out.uv);
            if (&i - images.constData() != above) continue;
            if (road) {   // Mode 6. Les arbres passent ensuite : leur sous-bois ne doit pas recouvrir la chaussée, donc la route vient après lui.
                LayerDraw& way = d.layers[d.head.layerCount + int(shaded)];
                way = {{float(road->pool), float(road->slice), 0.f, 0.f}, {}, {roadShare, 6.f, roadTexel, 0.f}};
                uvTransform(id, roadTile, way.uv);
                stats.roads = true;
            }
            if (!shaded) { ++d.head.layerCount; continue; }
            LayerDraw& ground = d.layers[d.head.layerCount];
            d.head.layerCount += extra;
            // Mode 4 : s'efface avec la distance, quand les arbres dessinés se font plus rares et que la photo suffit.
            ground = {{float(cover->pool), float(cover->slice), 0.f, 0.f}, {}, {qBound(0.f, settings.treeDensity, 1.f), 4.f, float(m_treeFull), float(m_treeFull * 2.5)}};
            uvTransform(id, under.id, ground.uv);
        }
        d.head.waterSlot = slot;
        // Fleuves et lacs : juste au-dessus de la photo du sol. Une carte opaque posée par-dessus les cache comme elle la cache.
        const Texture* fresh = nullptr;
        TileId source;
        int rivers = -1;
        for (int s = 0; s < int(m_layers.size()) && !fresh; ++s) {
            const LayerDesc& l = m_layers[s];
            if (l.type != LayerType::Rivers || !l.active() || l.servedLevel(id) < 0) continue;
            const Texture* t = best(s, id, l.servedLevel(id), source);
            if (t && t->pool >= 0 && t->width > 4) { fresh = t; rivers = s; }
        }
        int photo = images.isEmpty() ? 0 : -1;
        for (int i = 0, at = 0; i < int(images.size()); ++i) {
            const LayerDesc& l = m_layers[images[i].layer];
            ++at;
            if (i == above) at += extra;   // le sous-bois et les routes sont comptés avec leur photo
            if (l.photo && l.blend == BlendMode::Normal) photo = qMax(photo, at);
        }
        if (fresh && photo >= 0 && d.head.layerCount < kMaxImagery) {
            d.head.inlandSlot = photo;
            LayerDraw& out = d.layers[d.head.layerCount++];
            const double range = metersPerPixel(source.z, tileLat(source.y + 0.5, source.z), fresh->width) * RiverImage::kReach;
            out = {{float(fresh->pool), float(fresh->slice), 0.f, 0.f}, {}, {m_layers[rivers].opacity, 5.f, float(range), 0.f}};
            uvTransform(id, source, out.uv);
            stats.rivers = true;
        }
        if (slot >= 0 || d.head.inlandSlot >= 0 || id.z >= 14) {   // le grain du sol se place comme les vagues
            // Position de la tuile dans chaque motif, calculée en double : les vagues restent fixées au globe. Le nombre
            // de motifs autour de la Terre est entier, donc sans raccord au 180e méridien.
            const double span = qPow(2.0, -id.z);
            for (int i = 0; i < 8; ++i) {
                const double patch = i < 6 ? kOceanPatch[i % 3] * waveScale * (1 + i / 3) : i == 6 ? kGustPatch : kRipplePatch;
                const double turns = qMax(1.0, std::floor(2 * kPi * kWgsA / patch + 0.5));
                const double x = id.x * span * turns, y = id.y * span * turns;
                put(d.head.waveOrigin[i], Vec3d{x - std::floor(x), y - std::floor(y), span * turns});
            }
        }
    }
    const VkCommandBuffer cmd = m_flight->draw;
    const VkPipelineLayout layout = m_layouts[TileKind];
    bindDraw(&d, sizeof(TerrainDraw) + size_t(d.head.layerCount) * sizeof(LayerDraw), layout);
    m_vk->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, e ? &e->set.handle : &m_flatSet.handle, 0, nullptr);
    const VkDeviceSize start = 0;
    m_vk->CmdBindVertexBuffers(cmd, 0, 1, &mesh.vbo.handle, &start);
    m_vk->CmdDrawIndexed(cmd, quint32(m_indexCount), 1, 0, 0, 0);
}

/**
 * @brief Place les cascades d'ombre.
 *
 * @details Trois cartes de surfaces croissantes autour du point visé. Leur rayon varie par paliers et leur centre est calé sur la grille des
 * texels, pour que les ombres ne scintillent pas en mouvement. Aucune carte si la vue est trop lointaine ou la lumière sous l'horizon.
 */
void GlobeRenderer::placeShadows(const Camera& cam, const Vec3d& sun) {
    m_cascadeCount = 0;
    const Vec3d up = geodeticUp(cam.lat, cam.lon);
    const double sinEl = dot(sun, up);
    // Vu de trop loin, le relief ne projette rien de visible ; sous l'horizon, rien à projeter.
    if (!settings.shadows || settings.shadowStrength <= 0 || cam.range > 1.5e6 || sinEl < -0.03 || reliefLayer() < 0) return;
    static const double kReach[kCascades] = {0.5, 1.8, 7.0};
    for (int i = 0; i < kCascades; ++i) {
        ShadowBox& b = m_cascades[i].box;
        b = {};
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
        b.ahead = b.radius + qMin(150000.0, 9000.0 * double(settings.exaggeration) / qMax(0.05, sinEl));
        b.cellSize = texel * 6;
        const Vec3d x = b.x * (1 / b.radius), y = b.y * (1 / b.radius), z = b.z * (-1 / (b.ahead + b.behind));
        const float m[16] = {float(x.x), float(y.x), float(z.x), 0, float(x.y), float(y.y), float(z.y), 0, float(x.z), float(y.z), float(z.z), 0,
                             float(b.shiftX / b.radius), float(b.shiftY / b.radius), float(b.ahead / (b.ahead + b.behind)), 1};
        std::copy(m, m + 16, m_cascades[i].matrix);
        m_cascades[i].bias = float(texel * 3.0);
    }
    m_cascadeCount = kCascades;
}

/**
 * @brief Dessine les cascades d'ombre.
 *
 * @param sp paramètres de sélection de l'image en cours
 */
void GlobeRenderer::renderShadows(const SelectParams& sp) {
    if (!m_cascadeCount) return;
    const VkCommandBuffer cmd = m_flight->draw;
    turn(cmd, m_shadow, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, true);
    for (int i = 0; i < kCascades; ++i) {
        const ShadowBox& b = m_cascades[i].box;
        beginPass(cmd, {}, m_shadowViews[i], kShadowSize, kShadowSize, true, 1.f, false);
        m_vk->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines[TerrainShadow]);
        bindFrame(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layouts[TileKind], 1 + i);
        m_vk->CmdBindIndexBuffer(cmd, m_indices.handle, 0, VK_INDEX_TYPE_UINT16);
        for (const TileId& id : selectShadowTiles(b, sp)) {
            drawTile(id, b.center, -1, 1, true);
            ++stats.shadowTiles;
        }
        drawBlocks(b.center, &b, i == 0 && m_raysComplete);
        if (i + 1 < kTreePasses) drawTrees(b.center, i + 1);
        m_vk->CmdEndRendering(cmd);
    }
    turn(cmd, m_shadow, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

// --- Rendu -------------------------------------------------------------------------

/**
 * @brief Dessine une image et met à jour wanted().
 *
 * @details Transfère quelques tuiles reçues, choisit les tuiles visibles et note celles qui manquent. Dessine
 * ensuite les ombres, puis le terrain dans une image à grande dynamique, avec une projection relative à la caméra
 * et une profondeur inversée qui reste précise du sol à l'orbite. Une passe plein écran ajoute l'atmosphère, les
 * étoiles et la correction des tons. Viennent enfin l'agrandissement (DLSS ou cumul temporel), le lissage et la netteté.
 */
void GlobeRenderer::render(int width, int height, const Camera& cam, const Vec3d& sun, double timeSec, vk::Swapchain* screen) {
    if (width < 1 || height < 1 || !m_vk || !m_pipelines[0] || m_lost) return;
    ++m_frame;
    m_time = timeSec;
    beginFlight();
    applyImageCache();
    processUploads(24);

    // Taille de calcul : plus petite que la fenêtre si l'image est agrandie ensuite.
    const bool dlss = m_upscaler && m_upscaler->hasDlss();
    const Upscale mode = settings.upscale != Upscale::Auto ? settings.upscale : dlss ? Upscale::Native : Upscale::Off;
    m_temporal = mode != Upscale::Off;
    int rw = width, rh = height;
    if (m_temporal) { if (m_upscaler) m_upscaler->renderSize(mode, rw, rh); else Upscaler().renderSize(mode, rw, rh); }
    resizeOutput(width, height);
    resizeTargets(rw, rh);
    if (settings.neural && m_upscaler && m_upscaler->hasNeural() && !m_neuralOutput.handle) {
        constexpr VkImageUsageFlags use = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                          VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        m_neuralOutput = m_vk->createImage({VK_FORMAT_R16G16B16A16_SFLOAT, width, height, 1, 1, use});
    }
    if (!m_final[0].handle || !m_history[1].handle || !m_color.handle || !m_depth.handle || !m_motion.handle || !m_contact.handle || !m_screen.handle ||
        (settings.neural && m_upscaler && m_upscaler->hasNeural() && !m_neuralOutput.handle) ||
        !m_matter.handle || !m_normal.handle || !m_mirror.handle || !m_light.handle || !m_haze.handle || !m_glow[0].handle || !m_glow[1].handle || !m_glow[2].handle) {
        m_w = 0;   // mémoire graphique insuffisante : nouvel essai à l'image suivante
        m_vk->release(m_final[0]);
        endFlight(nullptr);
        return;
    }
    if (mode != m_lastMode) { m_historyValid = false; m_neuralHistoryValid = false; m_lastMode = mode; }
    if (!settings.neural || !m_upscaler || !m_upscaler->hasNeural()) m_neuralHistoryValid = false;

    m_wanted.clear();
    m_wantedSet.clear();
    {   // Déjà décodées, en attente de transfert : ne pas les redemander.
        QMutexLocker g(&m_inboxLock);
        for (const auto& p : m_inbox)
            if (!p.refined) m_wantedSet.insert(p.key);
    }

    const float exag = settings.exaggeration;
    SelectParams sp;
    sp.cam = cam.frame(double(width) / height);
    sp.viewportH = height;
    sp.texelError = double(settings.texelError);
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
        return t ? HeightRange{double(qMax(0.f, t->lo) * exag), double(qMax(0.f, t->hi) * exag)} : HeightRange{};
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
    const auto automatic = [&](int s) { return settings.bestLayer && m_layers[s].photo && m_layers[s].blend == BlendMode::Normal; };
    int active = 0;
    for (int s = 0; s < int(m_layers.size()); ++s) active += m_layers[s].type == LayerType::Imagery && m_layers[s].active() && !automatic(s);
    // Peu de couches : toutes sont chargées, et changer leur ordre est immédiat. Au-delà, celles qui sont cachées
    // attendent, et la finesse baisse si les images restantes ne tiennent pas dans le cache.
    constexpr int kFewLayers = 12, kBudget = 2200;
    if (settings.bestLayer)
        for (const auto& t : tiles) requestBest(t.id, [&](int s) { ask(s, t.id, 0); });
    if (active <= kFewLayers) {
        for (int s : std::as_const(m_order))
            if (m_layers[s].active() && m_layers[s].type == LayerType::Imagery && !automatic(s))
                for (const auto& t : tiles) ask(s, t.id, 0);
    } else {
        QList<TileKey> needed;
        for (const auto& t : tiles) {
            int slot = 0;
            QList<int> useful;
            drapes(t.id, -1, slot, &useful);
            for (int s : std::as_const(useful))
                if (!automatic(s)) needed.append(TileKey{s, t.id});
        }
        int coarser = 0;
        while ((needed.size() >> (2 * coarser)) > kBudget && coarser < 4) ++coarser;
        for (const auto& n : std::as_const(needed)) ask(n.source, n.id, coarser);
    }
    // Eaux intérieures et routes : au niveau de la tuile, sans dépasser celui de la source.
    for (int s = 0; s < int(m_layers.size()); ++s)
        if ((m_layers[s].type == LayerType::Rivers || m_layers[s].type == LayerType::Roads) && m_layers[s].active())
            for (const auto& t : tiles) {
                // Une carte du dernier niveau a 1024 points de côté, quatre fois plus que la photo de la tuile. De loin, celle du niveau d'avant suffit à l'eau,
                // et la photo montre déjà les routes : seules les tuiles proches demandent la carte fine.
                const bool distant = t.id.z <= m_layers[s].maxLevel;
                if (distant && m_layers[s].type == LayerType::Roads) continue;
                ask(s, t.id, distant ? 1 : 0);
            }
    if (relief != m_lastRelief) { m_lastRelief = relief; ++m_reliefEpoch; }
    collectBlocks(tiles, sp.cam.position);
    settleBlocks();
    collectPlants(tiles);
    std::stable_sort(m_wanted.begin(), m_wanted.end(),
                     [](const TileKey& a, const TileKey& b) { return a.id.z < b.id.z; });

    // Vue relative à la caméra : seuls les décalages, calculés en double, passent en float.
    const CameraFrame& c = sp.cam;
    m_previousView = m_view;
    m_view = {c.position, c.right, c.up, c.forward, c.tanHalfFov * c.aspect, c.tanHalfFov, qBound(0.05, cam.range * 0.001, 1000.0)};
    const Vec3d moved = m_view.position - m_previousView.position;
    // Un grand saut n'a rien en commun avec l'image d'avant : le cumul repart de zéro.
    const bool jumped = length(moved) > 0.5 * qMax(100.0, cam.range) || dot(m_view.forward, m_previousView.forward) < 0.5;
    if (jumped) m_historyValid = m_neuralHistoryValid = false;
    const bool resetHistory = !m_historyValid;
    const bool still = length(moved) < 1e-6 * cam.range && dot(m_view.forward, m_previousView.forward) > 1 - 1e-12 && dot(m_view.up, m_previousView.up) > 1 - 1e-12;
    m_accumulated = m_historyValid && still ? m_accumulated + 1 : 0;
    // Z inversé, plan lointain à l'infini : profondeur = near / distance.
    const auto projection = [](const ViewState& v, float out[16]) {
        const Vec3d r = v.right * (1 / v.tanX), u = v.up * (1 / v.tanY), d = v.forward;
        const float m[16] = {float(r.x), float(u.x), 0, float(d.x), float(r.y), float(u.y), 0, float(d.y), float(r.z), float(u.z), 0, float(d.z), 0, 0, float(v.nearPlane), 0};
        std::copy(m, m + 16, out);
    };
    float jitter[2] = {0, 0};
    if (m_temporal) {
        const int cycle = qBound(8, qRound(8.0 * width / rw * height / rh), 64), i = int(m_frame % quint64(cycle)) + 1;
        jitter[0] = halton(i, 2) - 0.5f;
        jitter[1] = halton(i, 3) - 0.5f;
    }

    FrameData& F = m_frameData;
    projection(m_view, F.viewProj);
    projection(m_previousView, F.previousViewProj);
    for (int k = 0; k < 4; ++k) {   // décalage d'une fraction de pixel, vers la droite et vers le bas
        F.viewProj[k * 4] += 2.f * jitter[0] / float(rw) * F.viewProj[k * 4 + 3];
        F.viewProj[k * 4 + 1] -= 2.f * jitter[1] / float(rh) * F.viewProj[k * 4 + 3];
    }
    std::copy(jitter, jitter + 2, F.jitter);
    stats = {};
    placeShadows(cam, sun);
    for (int i = 0; i < m_cascadeCount; ++i) {
        std::copy(m_cascades[i].matrix, m_cascades[i].matrix + 16, F.shadowMat[i]);
        F.shadowBias[i] = m_cascades[i].bias;
    }
    F.shadowCount = m_cascadeCount;
    gatherTrees(rh);
    placeLamps(sun);
    buildRays(tiles);
    F.rays = m_raysOn;
    F.fineTexture = settings.fineTextures;
    F.rayFrame = m_temporal ? qint32(m_frame & 1023) : 0;
    put(F.sunDir, sun);
    F.exaggeration = exag;
    put(F.shadowOffset, c.position - toEcef({cam.lat, cam.lon, cam.targetHeight}));
    // S'efface en s'éloignant plutôt que de disparaître d'un coup.
    F.shadowStrength = settings.shadowStrength * float(qBound(0.0, (1.5e6 - cam.range) / 7.0e5, 1.0));
    F.shadowSoftness = settings.shadowSoftness;
    put(F.camKm, c.position * 0.001);
    F.nearPlane = float(m_view.nearPlane);
    F.nearKm = float(m_view.nearPlane * 0.001);
    put(F.right, c.right * m_view.tanX);
    put(F.up, c.up * m_view.tanY);
    put(F.forward, c.forward);
    put(F.camDelta, jumped ? Vec3d{} : moved);
    F.exposure = settings.exposure;
    F.sharpness = settings.sharpen ? settings.sharpness : 0.f;
    F.mipBias = m_temporal ? float(std::log2(double(rw) / width)) - 0.5f : 0.f;
    F.tan[0] = float(m_view.tanX);
    F.tan[1] = float(m_view.tanY);
    F.reliefShading = settings.reliefShading;
    F.skyOcclusion = settings.skyOcclusion;
    F.hypsometry = settings.hypsometry;
    F.elevationMin = settings.elevationMin;
    F.elevationMax = settings.elevationMax;
    F.elevationPalette = settings.elevationPalette;
    F.slopeOverlay = settings.slopeOverlay;
    F.contours = settings.contours;
    F.contourInterval = settings.contourInterval;
    const int water = waterLayer();
    F.waterOpacity = water >= 0 ? m_layers[water].opacity : 0.f;
    F.waveHeight = settings.waveHeight;
    F.foam = settings.foam;
    F.clarity = qMax(1.f, settings.waterClarity);
    // Au-dessus de kWaveAltitude, le motif grandit avec l'altitude : il occupe toujours la même place à l'écran. Il grandit
    // aussi vers les pôles, où Mercator dilate les distances. L'altitude varie sans saut, même quand le regard se libère.
    constexpr double kWaveAltitude = 1200.0;
    const double zoomed = settings.wavesAtAnyZoom ? qMax(1.0, toGeodetic(c.position).h / kWaveAltitude) : 1.0;
    const double octave = std::log2(zoomed / qMax(0.05, qCos(cam.lat)));
    const double waveScale = qPow(2.0, std::floor(octave));
    F.waveScale[0] = float(waveScale);
    F.waveScale[1] = float(2 * waveScale);
    F.waveBlend = float(octave - std::floor(octave));
    m_oceanDue = false;
    if (water >= 0) prepareOcean();
    F.time = float(std::fmod(m_time, 3600.0));   // les rivières coulent même sans la mer
    F.windAngle = float((270.0 - double(settings.windDirection)) * kDeg);
    F.columns = 0;
    F.atmosphere = settings.atmosphere;
    F.stars = settings.stars;
    F.contactShadows = settings.contactShadows;
    // De près seulement : au-delà, ces effets passent sous le pixel et leur coût serait perdu.
    const float close = float(qBound(0.0, (20000.0 - cam.range) / 8000.0, 1.0));
    F.indirect = settings.indirectLight * close;
    F.haze = settings.atmosphere ? settings.haze * close : 0.f;
    F.mirror = settings.reflections * close;
    F.glow = settings.glow;
    F.wetness = settings.wetness * close;
    F.ground = settings.groundDetail;
    F.nightLights = settings.nightLights;
    const bool photos = settings.roofPhotos && !m_blocks.isEmpty();
    if (photos) updatePhotos(tiles);
    F.roofPhoto = photos;
    F.facades = settings.facadePhotos;
    F.wallTextures = settings.wallTextures && m_wallColor.handle && m_wallShape.handle;
    F.temporal = m_temporal;
    F.history = m_historyValid;
    char* mapped = static_cast<char*>(m_flight->frameData.mapped);
    for (int i = 0; i < kFrameVariants; ++i) {
        FrameData copy = F;
        if (i >= 1 && i <= m_cascadeCount) std::copy(m_cascades[i - 1].matrix, m_cascades[i - 1].matrix + 16, copy.viewProj);
        if (i == 4) copy.columns = 1;
        std::memcpy(mapped + m_frameStride * VkDeviceSize(i), &copy, sizeof copy);
    }
    writeCommonSet();

    const VkCommandBuffer cmd = m_flight->draw;
    if (!m_lutReady) computeTransmittance();
    simulateOcean();
    renderShadows(sp);

    // Scène.
    for (vk::Image* i : {&m_color, &m_matter, &m_normal, &m_depth}) turn(cmd, *i, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, true);
    beginPass(cmd, {m_color.view, m_matter.view, m_normal.view}, m_depth.view, rw, rh, true, 0.f, true);
    m_vk->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines[settings.wireframe ? TerrainWire : m_raysOn ? TerrainRays : Terrain]);
    bindFrame(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layouts[TileKind], 0);
    m_vk->CmdBindIndexBuffer(cmd, m_indices.handle, 0, VK_INDEX_TYPE_UINT16);
    TileId seen{-1, 0, 0};   // tuile sous le point visé
    for (const auto& t : tiles) {
        drawTile(t.id, c.position, water, waveScale, false);
        stats.deepestLevel = qMax(stats.deepestLevel, t.id.z);
        const int x = int(lonToTile(cam.lon, t.id.z)), y = int(latToTile(cam.lat, t.id.z));
        if (t.id.x == x && t.id.y == y) seen = t.id;
    }
    drawBlocks(c.position, nullptr);
    drawTrees(c.position, 0);
    m_vk->CmdEndRendering(cmd);
    if (seen.z >= 0) {
        int slot = 0;
        for (const Drape& d : drapes(seen, -1, slot)) {   // la dernière image opaque est celle qu'on voit
            const LayerDesc& l = m_layers[d.layer];
            if (l.blend != BlendMode::Normal || l.opacity < 0.5f) continue;
            stats.baseLayer = d.layer;
            stats.baseResolution = qMax(l.groundResolution(seen), metersPerPixel(d.source.z, cam.lat, d.texture->width));
        }
    }
    stats.tiles = int(tiles.size());
    stats.wanted = int(m_wanted.size());
    stats.renderWidth = rw;
    stats.renderHeight = rh;

    // Ombres de contact, puis atmosphère, étoiles et conversion pour l'écran.
    if (settings.contactShadows) fullscreen(Contact, {&m_contact}, {&m_depth});
    else if (m_contact.layout == VK_IMAGE_LAYOUT_UNDEFINED) turn(cmd, m_contact, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true);
    // Lumière avancée. Une passe éteinte laisse une image dont composite.frag ne se sert pas, mais qui doit rester lisible.
    const auto pass = [&](bool on, Pipeline pipeline, vk::Image& target, const QList<vk::Image*>& inputs) {
        if (on) fullscreen(pipeline, {&target}, inputs);
        else if (target.layout == VK_IMAGE_LAYOUT_UNDEFINED) turn(cmd, target, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true);
    };
    pass(F.indirect > 0, m_raysOn ? IndirectRays : Indirect, m_light, {&m_color, &m_depth, nullptr, nullptr, &m_normal});
    pass(F.haze > 0, Haze, m_haze, {nullptr, &m_depth});
    pass(F.mirror > 0, m_raysOn ? MirrorRays : Mirror, m_mirror, {&m_color, &m_depth, nullptr, &m_matter, &m_normal});
    for (int i = 0; i < 3; ++i) pass(F.glow > 0, Glow, m_glow[i], {i ? &m_glow[i - 1] : &m_color, nullptr, nullptr, nullptr, nullptr, &m_light});
    fullscreen(Composite, {&m_screen, &m_motion}, {&m_color, &m_depth, &m_contact, &m_matter, &m_normal, &m_light, &m_haze, &m_mirror, &m_glow[0], &m_glow[1], &m_glow[2]});

    vk::Image* image = &m_screen;
    if (m_temporal) {
        for (vk::Image* i : {&m_screen, &m_motion, &m_depth})
            if (i->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) turn(cmd, *i, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        vk::Image &past = m_history[m_historyIndex], &next = m_history[1 - m_historyIndex];
        bool done = false;
        if (dlss) {
            UpscaleFrame u;
            u.cmd = cmd;
            u.color = &m_screen;
            u.depth = &m_depth;
            u.motion = &m_motion;
            u.output = &next;
            u.view = m_view;
            u.previous = resetHistory ? m_view : m_previousView;
            std::copy(jitter, jitter + 2, u.jitter);
            u.reset = resetHistory;
            u.mode = mode;
            turn(cmd, next, VK_IMAGE_LAYOUT_GENERAL, true);
            done = m_upscaler->evaluate(u);
        }
        if (!done) {
            if (past.layout == VK_IMAGE_LAYOUT_UNDEFINED) turn(cmd, past, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true);
            fullscreen(Temporal, {&next}, {&m_screen, &m_motion, &past});
        }
        image = &next;
        m_historyIndex = 1 - m_historyIndex;
        m_historyValid = true;
    }
    // Lissage d'abord : le rendu neuronal traite l'image déjà agrandie, avant la netteté.
    if (settings.smoothEdges && !m_temporal) { fullscreen(Smooth, {&m_final[1]}, {image}); image = &m_final[1]; }
    if (settings.neural && m_upscaler && m_upscaler->hasNeural()) {
        if (image->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) turn(cmd, *image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        turn(cmd, m_neuralOutput, VK_IMAGE_LAYOUT_GENERAL, true);
        UpscaleFrame u;
        u.cmd = cmd;
        u.color = image;
        u.depth = &m_depth;
        u.motion = &m_motion;
        u.output = &m_neuralOutput;
        u.view = m_view;
        u.previous = m_neuralHistoryValid ? m_previousView : m_view;
        std::copy(jitter, jitter + 2, u.jitter);
        u.reset = !m_neuralHistoryValid;
        u.mode = mode;
        if (m_upscaler->evaluateNeural(u)) {
            image = &m_neuralOutput;
            m_neuralHistoryValid = true;
        } else {
            m_neuralHistoryValid = false;
        }
    }
    fullscreen(Sharpen, {&m_final[0]}, {image});   // simple copie si la netteté est décochée
    turn(cmd, m_final[0], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    endFlight(screen);

    evict();
    stats.textures = int(m_textures.size());
    stats.facades = m_facades.handle ? kFacades - int(m_freeFacades.size()) : 0;
}

} // namespace gf
