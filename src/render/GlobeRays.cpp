/**
 * @file
 * @brief Lancer de rayons : géométrie des bâtiments et du relief proches, mise à la disposition des shaders.
 *
 * @details Suit le découpage de NVIDIA RTX Kit sans en lier les bibliothèques : extensions standard VK_KHR_acceleration_structure et VK_KHR_ray_query, donc toute carte qui les offre convient (GeForce RTX,
 * Radeon RX 6000 et suivantes, Arc). Une structure basse par cellule de bâtiments et par tuile de relief est gardée d'une image à l'autre ; la structure haute, qui les place autour de la caméra, est refaite à
 * chaque image : les positions restent précises partout sur le globe.
 */
#include "GlobeRenderer.h"
#include "data/HarbourModels.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace gf {
namespace {
constexpr double kRayReach = 2500;   ///< Distance jusqu'à laquelle un objet est donné aux rayons (m)
constexpr int kRaySolids = 512;   ///< Objets au plus
constexpr int kRayTiles = 48;   ///< Tuiles de relief au plus
constexpr qsizetype kRayBudget = 900000;   ///< Sommets préparés par image
constexpr int kRayGrid = 64;   ///< Mailles par côté de tuile, comme kGrid : les rayons partent de la surface vraiment dessinée

void put(float out[3], const Vec3d& v) { out[0] = float(v.x); out[1] = float(v.y); out[2] = float(v.z); }
quint32 packSigned(const Vec3d& v) {
    const auto byte = [](double x) { return quint32(quint8(qint8(qRound(qBound(-1.0, x, 1.0) * 127)))); };
    return byte(v.x) | byte(v.y) << 8 | byte(v.z) << 16;
}
}

void GlobeRenderer::dropSolid(RaySolidMesh& s) {
    if (s.handle) m_vk->later([vk = m_vk, h = s.handle] { vk->DestroyAccelerationStructureKHR(vk->device, h, nullptr); });
    m_vk->release(s.shape);
    m_vk->release(s.store);
    s = {};
}

/**
 * @details Les positions, trois par triangle, sont suivies de deux entiers par triangle, orientation et teinte, que rays.glsl relit par leur adresse. Le tampon de travail est rendu dès que la carte a fini.
 */
bool GlobeRenderer::buildSolid(RaySolidMesh& s, const QList<float>& corners, const QList<quint32>& faces) {
    vk::Context& vk = *m_vk;
    dropSolid(s);
    const quint32 points = quint32(corners.size() / 3), triangles = points / 3;
    if (!triangles) return true;   // rien à toucher
    const VkDeviceSize head = VkDeviceSize(corners.size()) * 4, tail = VkDeviceSize(faces.size()) * 4;
    s.shape = makeBuffer(nullptr, head + tail, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR);
    if (!s.shape.handle) return false;
    QByteArray bytes(qsizetype(head + tail), '\0');
    std::memcpy(bytes.data(), corners.constData(), size_t(head));
    if (tail) std::memcpy(bytes.data() + head, faces.constData(), size_t(tail));
    fillBuffer(s.shape, bytes.constData(), head + tail);
    const VkDeviceAddress at = vk.address(s.shape);
    s.faces = at + head;

    VkAccelerationStructureGeometryKHR g = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    g.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    g.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
    g.geometry.triangles = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR};
    g.geometry.triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    g.geometry.triangles.vertexData.deviceAddress = at;
    g.geometry.triangles.vertexStride = 12;
    g.geometry.triangles.maxVertex = points - 1;
    g.geometry.triangles.indexType = VK_INDEX_TYPE_NONE_KHR;
    return raise(g, triangles, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR, s.store, s.handle, s.address);
}

/** @details Crée la structure et son tampon, puis enregistre le calcul parmi les transferts, après les copies qui le précèdent. */
bool GlobeRenderer::raise(const VkAccelerationStructureGeometryKHR& g, quint32 count, VkAccelerationStructureTypeKHR type, VkBuildAccelerationStructureFlagsKHR flags, vk::Buffer& store, VkAccelerationStructureKHR& handle, VkDeviceAddress& address) {
    vk::Context& vk = *m_vk;
    VkAccelerationStructureBuildGeometryInfoKHR b = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
    b.type = type;
    b.flags = flags;
    b.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    b.geometryCount = 1;
    b.pGeometries = &g;
    VkAccelerationStructureBuildSizesInfoKHR size = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    vk.GetAccelerationStructureBuildSizesKHR(vk.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &b, &count, &size);
    store = vk.createBuffer(size.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false);
    const VkDeviceSize align = qMax(quint32(16), vk.scratchAlign);
    vk::Buffer scratch = vk.createBuffer(size.buildScratchSize + align, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false);
    if (!store.handle || !scratch.handle) { vk.release(store); vk.release(scratch); return false; }
    VkAccelerationStructureCreateInfoKHR c = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
    c.buffer = store.handle;
    c.size = size.accelerationStructureSize;
    c.type = type;
    if (vk.CreateAccelerationStructureKHR(vk.device, &c, nullptr, &handle) != VK_SUCCESS) { handle = VK_NULL_HANDLE; vk.release(store); vk.release(scratch); return false; }
    b.dstAccelerationStructure = handle;
    b.scratchData.deviceAddress = (vk.address(scratch) + align - 1) / align * align;
    VkAccelerationStructureBuildRangeInfoKHR range = {};
    range.primitiveCount = count;
    const VkAccelerationStructureBuildRangeInfoKHR* ranges = &range;
    barrier(m_flight->upload);
    vk.CmdBuildAccelerationStructuresKHR(m_flight->upload, 1, &b, &ranges);
    vk.release(scratch);
    VkAccelerationStructureDeviceAddressInfoKHR d = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
    d.accelerationStructure = handle;
    address = vk.GetAccelerationStructureDeviceAddressKHR(vk.device, &d);
    return true;
}

/**
 * @details Garde sur le processeur de quoi refaire la géométrie quand le sol change : place, hauteur et pied de chaque sommet. Un triangle découpé en treillis est laissé de côté : plein, il ferait une ombre fausse.
 */
void GlobeRenderer::keepCorners(Texture& t, const BuildingMesh& m) {
    const Vec3d east = normalize(Vec3d{-m.up.y, m.up.x, 0}), north = cross(m.up, east);
    const int cells = int(m.first.size()) - 1;
    t.cornerFirst = QList<int>(qMax(0, cells) + 1, 0);
    t.open = QList<bool>(qMax(0, cells), false);
    for (int c = 0; c < cells; ++c) {
        t.cornerFirst[c] = int(t.corners.size());
        for (int i = m.first[c]; i + 2 < m.first[c + 1]; i += 3) {
            if (m.vertices.at(i).look[3] & LatticeFacade) { t.open[c] = true; continue; }
            for (int k = 0; k < 3; ++k) {
                const BuildingVertex& v = m.vertices.at(i + k);
                t.corners.append(RayCorner{{v.pos[0], v.pos[1], v.pos[2]}, v.height, v.index});
            }
            const BuildingVertex& v = m.vertices.at(i);
            t.cornerFaces.append(packSigned(east * (v.normal[0] / 127.0) + north * (v.normal[1] / 127.0) + m.up * (v.normal[2] / 127.0)));
            t.cornerFaces.append(quint32(v.tint[0]) | quint32(v.tint[1]) << 8 | quint32(v.tint[2]) << 16);
        }
    }
    if (cells > 0) t.cornerFirst[cells] = int(t.corners.size());
}

/**
 * @details Prépare les cellules nouvelles ou posées sur un relief qui a changé, dans la limite d'un nombre de sommets par image, puis réunit tout ce qui est proche. m_raysComplete dit si tous les bâtiments proches
 * y sont : la première carte d'ombre peut alors ne garder que les arbres, et l'ombre des murs vient des seuls rayons.
 */
void GlobeRenderer::buildRays(const QList<VisibleTile>& tiles) {
    m_raysOn = m_raysComplete = false;
    if (!m_vk->rays || !settings.rayTracing || !m_rayPipelines) {
        for (RaySolidMesh& s : m_solids) dropSolid(s);
        m_solids.clear();
        return;
    }
    const Vec3d eye = m_view.position;
    const float exag = settings.exaggeration;
    qsizetype budget = kRayBudget;
    struct Near { VkDeviceAddress address, faces; Vec3d offset; bool house; };   // et non un pointeur : QHash déplace ses éléments
    QList<Near> near;
    QList<float> corners;
    QList<quint32> faces;
    bool complete = true;
    for (const Block& b : std::as_const(m_blocks)) {
        const auto it = m_textures.constFind(b.key);
        if (it == m_textures.constEnd() || !it->epoch || it->cornerFirst.isEmpty()) { complete = false; continue; }
        const Vec3d offset = it->mesh->center - eye;
        const double reach = metersPerPixel(b.cell.z, tileLat(b.cell.y + 0.5, b.cell.z), 1);
        const Vec3d middle = toEcef({tileLat(b.cell.y + 0.5, b.cell.z), tileLon(b.cell.x + 0.5, b.cell.z), 0}) - eye;
        if (length(middle) > kRayReach + reach) continue;
        if (near.size() >= kRaySolids - kRayTiles) { complete = false; break; }
        RaySolidMesh& s = m_solids[TileKey{b.key.source, b.cell}];
        if (s.epoch != it->epoch || s.exaggeration != exag || s.mesh != it->mesh.data()) {
            const int first = it->cornerFirst.value(b.place), count = it->cornerFirst.value(b.place + 1) - first;
            if (budget <= 0) { if (!s.handle) { complete = false; continue; } }
            else {
                budget -= count;
                const Vec3d up = it->mesh->up;
                corners.resize(qsizetype(count) * 3);
                float* out = corners.data();
                for (int i = 0; i < count; ++i) {
                    const RayCorner& c = it->corners.at(first + i);
                    const double high = (qMax(0.0, double(it->ground.value(qsizetype(c.index + 0.5f)))) + double(c.height)) * double(exag);
                    *out++ = float(double(c.pos[0]) + up.x * high);
                    *out++ = float(double(c.pos[1]) + up.y * high);
                    *out++ = float(double(c.pos[2]) + up.z * high);
                }
                faces = it->cornerFaces.mid(first / 3 * 2, count / 3 * 2);
                if (!buildSolid(s, corners, faces)) { complete = false; continue; }
                s.epoch = it->epoch;
                s.exaggeration = exag;
                s.mesh = it->mesh.data();
            }
        }
        s.lastUse = m_frame;
        if (s.handle) near.append(Near{s.address, s.faces, offset, true});
    }

    // Relief : les tuiles affichées, de la plus proche à la plus lointaine, avec la même maille et la même lecture des altitudes que terrain.vert.
    int count = 0;
    for (const VisibleTile& t : tiles) {
        if (count >= kRayTiles || budget <= 0) break;
        const double size = metersPerPixel(t.id.z, tileLat(t.id.y + 0.5, t.id.z), 1);
        const Vec3d center = tileBounds(t.id, {}).center;
        if (size > 2500 || length(center - eye) > kRayReach + size) continue;
        TileId source;
        const Texture* e = bestHeights(t.id, source);
        if (!e || e->heights.isEmpty()) continue;
        RaySolidMesh& s = m_solids[TileKey{-1, t.id}];
        if (!s.handle || !(s.source == source) || s.exaggeration != exag || s.mesh != e->heights.constData()) {
            constexpr int n = kRayGrid + 1;
            const double scale = qPow(2.0, source.z - t.id.z), u0 = t.id.x * scale - source.x, v0 = t.id.y * scale - source.y;
            const int w = e->width, h = e->heightPx;
            const auto height = [&](double u, double v) {   // filtre linéaire de la carte graphique, bords prolongés
                const double x = qBound(0.0, u * w - 0.5, w - 1.0), y = qBound(0.0, v * h - 0.5, h - 1.0);
                const int i = qMin(int(x), qMax(0, w - 2)), j = qMin(int(y), qMax(0, h - 2)), i1 = qMin(i + 1, w - 1), j1 = qMin(j + 1, h - 1);
                const double a = x - i, b = y - j;
                const float* g = e->heights.constData();
                return (double(g[j * w + i]) * (1 - a) + double(g[j * w + i1]) * a) * (1 - b) + (double(g[j1 * w + i]) * (1 - a) + double(g[j1 * w + i1]) * a) * b;
            };
            QList<Vec3d> grid(n * n);
            for (int y = 0; y < n; ++y) {
                const double lat = tileLat(t.id.y + double(y) / kRayGrid, t.id.z);
                for (int x = 0; x < n; ++x) {
                    const double lon = tileLon(t.id.x + double(x) / kRayGrid, t.id.z);
                    grid[y * n + x] = toEcef({lat, lon, 0}) - center + geodeticUp(lat, lon) * (qMax(0.0, height(u0 + double(x) / kRayGrid * scale, v0 + double(y) / kRayGrid * scale)) * double(exag));
                }
            }
            corners.clear();
            corners.reserve(qsizetype(kRayGrid) * kRayGrid * 18);
            for (int y = 0; y < kRayGrid; ++y)
                for (int x = 0; x < kRayGrid; ++x) {
                    const int a = y * n + x, b = a + 1, c = a + n, d = c + 1;
                    for (int k : {a, b, c, b, d, c}) { const Vec3d& p = grid.at(k); corners.append(float(p.x)); corners.append(float(p.y)); corners.append(float(p.z)); }   // mêmes diagonales que l'image
                }
            budget -= corners.size() / 3;
            if (!buildSolid(s, corners, {})) continue;
            s.source = source;
            s.exaggeration = exag;
            s.mesh = e->heights.constData();
        }
        s.lastUse = m_frame;
        ++count;
        near.append(Near{s.address, s.faces, center - eye, false});
    }
    for (auto it = m_solids.begin(); it != m_solids.end();)
        if (it->lastUse + 120 < m_frame) { dropSolid(it.value()); it = m_solids.erase(it); } else ++it;
    if (near.isEmpty()) return;

    // Structure haute.
    RayTop& top = m_rayTops[m_frame % kInFlight];
    if (!top.instances.handle) {
        top.instances = m_vk->createBuffer(kRaySolids * sizeof(VkAccelerationStructureInstanceKHR), VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, true);
        top.solids = m_vk->createBuffer(kRaySolids * sizeof(RaySolid), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        if (!top.instances.handle || !top.solids.handle) return;
    }
    if (top.handle) m_vk->later([vk = m_vk, h = top.handle] { vk->DestroyAccelerationStructureKHR(vk->device, h, nullptr); });
    top.handle = VK_NULL_HANDLE;
    m_vk->release(top.store);
    const quint32 total = quint32(qMin(near.size(), qsizetype(kRaySolids)));
    auto* instances = static_cast<VkAccelerationStructureInstanceKHR*>(top.instances.mapped);
    auto* solids = static_cast<RaySolid*>(top.solids.mapped);
    for (quint32 i = 0; i < total; ++i) {
        const Near& o = near.at(i);
        VkAccelerationStructureInstanceKHR x = {};
        x.transform.matrix[0][0] = x.transform.matrix[1][1] = x.transform.matrix[2][2] = 1.f;
        x.transform.matrix[0][3] = float(o.offset.x);
        x.transform.matrix[1][3] = float(o.offset.y);
        x.transform.matrix[2][3] = float(o.offset.z);
        x.instanceCustomIndex = i;
        x.mask = o.house ? 1 : 2;
        x.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        x.accelerationStructureReference = o.address;
        instances[i] = x;
        solids[i] = RaySolid{{quint32(o.faces), quint32(o.faces >> 32)}, o.house ? 1u : 2u, 0, {0.13f, 0.14f, 0.09f, 1.f}};   // relief hors de l'écran : vert-gris moyen
    }
    VkAccelerationStructureGeometryKHR g = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    g.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    g.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
    g.geometry.instances = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
    g.geometry.instances.data.deviceAddress = m_vk->address(top.instances);
    VkDeviceAddress unused = 0;
    if (!raise(g, total, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR, top.store, top.handle, unused)) return;
    m_raysOn = true;
    m_raysComplete = complete;
    stats.raySolids = int(total);
}

void GlobeRenderer::freeRays() {
    for (RaySolidMesh& s : m_solids) dropSolid(s);
    m_solids.clear();
    for (RayTop& t : m_rayTops) {
        if (t.handle) m_vk->later([vk = m_vk, h = t.handle] { vk->DestroyAccelerationStructureKHR(vk->device, h, nullptr); });
        m_vk->release(t.store);
        m_vk->release(t.instances);
        m_vk->release(t.solids);
        t = {};
    }
    m_raysOn = m_raysComplete = false;
}

// --- Phares ------------------------------------------------------------------------

/**
 * @details Un feu s'allume quand le Soleil est couché chez lui. Les huit plus proches sont donnés au shader, avec l'orientation de leur optique à cet instant.
 */
void GlobeRenderer::placeLamps(const Vec3d& sun) {
    FrameData& F = m_frameData;
    F.lampCount = 0;
    if (!settings.lighthouses) return;
    struct Lit { Beacon b; double away; Vec3d at; double dark; };
    QList<Lit> lit;
    const auto add = [&](const Beacon& b) {
        const double lat = b.lat * kDeg, lon = b.lon * kDeg;
        const Vec3d up = geodeticUp(lat, lon), foot = toEcef({lat, lon, 0}) - m_view.position;
        const double away = length(foot), dark = 1 - qBound(0.0, (dot(up, sun) + 0.10) / 0.12, 1.0);
        if (dark <= 0 || away > qMin(60000.0, double(b.reach) * 1000 + 5000)) return;
        lit.append(Lit{b, away, foot + up * ((qMax(0.0, groundHeight(lat, lon)) + double(b.lamp)) * double(settings.exaggeration)), dark});
    };
    if (m_beacons.isEmpty()) m_beacons = knownBeacons();
    for (const Beacon& b : std::as_const(m_beacons)) add(b);
    QSet<TileKey> seen;
    for (const Block& b : std::as_const(m_blocks)) {
        if (seen.contains(b.key)) continue;
        seen.insert(b.key);
        const auto it = m_textures.constFind(b.key);
        if (it != m_textures.constEnd() && it->mesh) for (const Beacon& k : std::as_const(it->mesh->beacons)) add(k);
    }
    std::sort(lit.begin(), lit.end(), [](const Lit& a, const Lit& b) { return a.away < b.away; });
    for (const Lit& l : std::as_const(lit)) {
        if (F.lampCount >= 8) break;
        const int i = F.lampCount++;
        put(F.lampPlace[i], l.at);
        F.lampPlace[i][3] = float(l.dark);
        for (int k = 0; k < 3; ++k) F.lampLight[i][k] = l.b.color[k] * float(l.dark);
        float angles[8];
        beamAngles(l.b, angles);
        F.lampBeams[i][0] = float(qBound(1, int(l.b.flashes), 4));
        F.lampBeams[i][1] = l.b.flashes > 1 ? angles[1] - angles[0] : 0.f;
        F.lampBeams[i][2] = float(qBound(1, int(l.b.panels), 4));
        F.lampBeams[i][3] = float(beamTurn(l.b, m_time));
    }
    if (F.lampCount) m_animated = true;
}

} // namespace gf
