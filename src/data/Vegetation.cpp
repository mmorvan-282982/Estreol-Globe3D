/**
 * @file
 * @brief Implémentation de la plantation.
 */
#include "Vegetation.h"
#include "Mvt.h"
#include "Outline.h"
#include "Rivers.h"
#include <QtEndian>
#include <algorithm>
#include <utility>

namespace gf {
namespace {

constexpr int kMask = 512;   ///< Côté du masque pour une tuile du niveau kBuildingCell, soit un point tous les 1,7 m environ en France

/** @brief Zone de végétation d'un seul tenant dans la source. */
struct Zone { Habitat habitat; double angle = 0; double box[4]; };

/** @brief Écart entre deux arbres d'un type de végétation (m). */
double spacing(Habitat h) {
    switch (h) {
        case Habitat::Open: return 15;
        case Habitat::Hedge: return 3.2;
        case Habitat::Scrub: return 3.4;
        case Habitat::Orchard: return 6;
        case Habitat::Vineyard: return 5;
        case Habitat::Poplar: return 7;
        case Habitat::Mangrove: return 5;
        case Habitat::Banana: return 3.5;
        default: return 7.2;
    }
}
/** @brief Vrai pour une plantation en rangs. */
bool inRows(Habitat h) { return h == Habitat::Orchard || h == Habitat::Vineyard || h == Habitat::Poplar || h == Habitat::Banana; }

/** @brief Usage du sol d'une zone sans arbres, d'après les attributs du schéma OpenMapTiles ; un sol nu, rocheux ou humide n'est pas semé. */
GroundUse groundUseOf(const QByteArray& nature, const QByteArray& detail) {
    if (nature == QByteArray("farmland")) return GroundUse::Farmland;
    if (detail == QByteArray("park") || detail == QByteArray("garden") || detail == QByteArray("golf_course") || detail == QByteArray("village_green") || detail == QByteArray("recreation_ground")) return GroundUse::Park;
    if (nature == QByteArray("grass")) return GroundUse::Grass;
    if (nature == QByteArray("rock") || nature == QByteArray("sand") || nature == QByteArray("ice") || nature == QByteArray("wetland")) return GroundUse::Blocked;
    return GroundUse::Unknown;
}

/** @brief Remplace chaque point par la moyenne d'un carré qui l'entoure : la part de bâti du voisinage. */
void softenTown(QByteArray& town, int side, int radius) {
    QList<qint64> sum(qsizetype(side + 1) * (side + 1), 0);
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            const qsizetype o = qsizetype(y + 1) * (side + 1) + x + 1;
            sum[o] = uchar(town.constData()[qsizetype(y) * side + x]) + sum[o - 1] + sum[o - side - 1] - sum[o - side - 2];
        }
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            const int x0 = qMax(0, x - radius), y0 = qMax(0, y - radius), x1 = qMin(side, x + radius + 1), y1 = qMin(side, y + radius + 1);
            const auto at = [&](int u, int v) { return sum[qsizetype(v) * (side + 1) + u]; };
            town.data()[qsizetype(y) * side + x] = char((at(x1, y1) - at(x0, y1) - at(x1, y0) + at(x0, y0)) / (qint64(x1 - x0) * (y1 - y0)));
        }
}

/** @brief Lit un texte d'attribut ; vide si la valeur n'est pas un texte. */
QByteArray text(Pbf v) {
    QByteArray out;
    while (v.next()) {
        if (v.field == 1 && v.wire == 2) {
            const Pbf t = v.bytes();
            out = QByteArray(reinterpret_cast<const char*>(t.p), t.end - t.p);
        } else v.skip();
    }
    return out;
}

/**
 * @brief Parcourt les surfaces d'une couche.
 *
 * @param layer couche
 * @param nature attribut principal, ou vide
 * @param detail attribut secondaire, ou vide
 * @param use fonction appelée avec les contours, l'étendue de la tuile et les deux valeurs
 * @return faux si la couche est illisible
 */
template <class Use>
bool eachArea(Pbf layer, const QByteArray& nature, const QByteArray& detail, const Use& use) {
    QList<QByteArray> values;
    QList<int> roles;   // pour chaque nom d'attribut : 1 = principal, 2 = secondaire, 0 = sans intérêt
    double extent = 4096;
    for (Pbf l = layer; l.next();) {
        if (l.field == 3 && l.wire == 2) {
            const Pbf name = l.bytes();
            roles.append(name.is(nature) ? 1 : name.is(detail) ? 2 : 0);
        } else if (l.field == 4 && l.wire == 2) values.append(text(l.bytes()));
        else if (l.field == 5 && l.wire == 0) extent = double(l.varint());
        else l.skip();
    }
    if (!(extent >= 1)) return false;
    while (layer.next()) {
        if (layer.field != 2 || layer.wire != 2) { layer.skip(); continue; }
        Pbf f = layer.bytes(), tags{f.p, f.p}, shape{f.p, f.p};
        quint64 kind = 0;
        while (f.next()) {
            if (f.field == 2 && f.wire == 2) tags = f.bytes();
            else if (f.field == 3 && f.wire == 0) kind = f.varint();
            else if (f.field == 4 && f.wire == 2) shape = f.bytes();
            else f.skip();
        }
        if (f.bad) return false;
        if (kind != 3) continue;
        QByteArray a, b;
        while (!tags.bad && tags.p < tags.end) {
            const quint64 key = tags.varint(), value = tags.varint();
            if (value >= quint64(values.size()) || key >= quint64(roles.size())) continue;
            const int role = roles[qsizetype(key)];
            if (role == 1) a = values[qsizetype(value)];
            if (role == 2) b = values[qsizetype(value)];
        }
        QList<QList<RingPoint>> rings;
        if (!readRings(shape, rings)) return false;
        if (!rings.isEmpty()) use(rings, extent, a, b);
    }
    return !layer.bad;
}

/**
 * @brief Prépare ce qui remplace les arbres de la photo et du relief.
 *
 * @details Sous un arbre repéré, la photo montre son houppier à plat, qui ferait double emploi. Sa couleur est remplacée par celle du sol
 * voisin, étendue de proche en proche par une pyramide d'images de plus en plus petites, puis mêlée à une teinte de litière.
 *
 * @param greenery arbres repérés
 * @param woods vrai pour chaque point situé dans un bois de la carte
 * @param built vrai pour chaque point situé sur un bâtiment
 * @param view photos
 * @param[in,out] out plantation à compléter
 */
void paintCover(const Greenery& greenery, const QList<quint8>& woods, const QList<quint8>& built, const AerialView& view, VegetationMesh& out) {
    constexpr int side = VegetationMesh::kCover;
    const int n = greenery.size;
    const auto taken = [&](qsizetype i) { return greenery.owner[i] > 0 || (woods[i] && greenery.verdicts[i] == Greenery::Yes); };
    out.baked = QByteArray(qsizetype(side) * side, '\0');
    QList<float> alpha(qsizetype(side) * side, 0.f);
    bool any = false;
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            const int x0 = x * n / side, x1 = qMax(x0 + 1, (x + 1) * n / side), y0 = y * n / side, y1 = qMax(y0 + 1, (y + 1) * n / side);
            int trees = 0, roofs = 0, near = 0;
            for (int v = qMax(0, y0 - 1); v < qMin(n, y1 + 1); ++v)
                for (int u = qMax(0, x0 - 1); u < qMin(n, x1 + 1); ++u) {
                    const qsizetype i = qsizetype(v) * n + u;
                    const bool t = taken(i);
                    near += t;
                    roofs += built[i];
                    // Sur la photo, le houppier est décalé : c'est là qu'il faut peindre.
                    if (u >= x0 && u < x1 && v >= y0 && v < y1) trees += taken(qsizetype(qBound(0, v - greenery.shiftY, n - 1)) * n + qBound(0, u - greenery.shiftX, n - 1));
                }
            // Le relief est nettoyé un peu plus large que l'objet : son bord est interpolé entre le haut et le sol.
            const qsizetype i = qsizetype(y) * side + x;
            out.baked.data()[i] = char((near ? VegetationMesh::Trees : 0) | (roofs ? VegetationMesh::Roofs : 0));
            alpha[i] = float(trees) / float((x1 - x0) * (y1 - y0));
            any |= trees > 0;
        }
    if (!any) return;

    struct Level { int side; QList<float> px; };   // rouge, vert, bleu pondérés, puis poids
    QList<Level> levels = {Level{side, QList<float>(qsizetype(side) * side * 4, 0.f)}};
    const AerialImage& photo = view.color;
    const bool color = photo.width >= side && photo.height >= side && photo.rgba.size() == qsizetype(photo.width) * photo.height * 4;
    for (int y = 0; y < side && color; ++y)
        for (int x = 0; x < side; ++x) {
            const qsizetype i = qsizetype(y) * side + x;
            const int gx = qBound(0, x * n / side - greenery.shiftX, n - 1), gy = qBound(0, y * n / side - greenery.shiftY, n - 1);
            const qsizetype g = qsizetype(gy) * n + gx;
            if (out.baked.constData()[i] || taken(g) || built[g]) continue;
            const uchar* p = reinterpret_cast<const uchar*>(photo.rgba.constData()) + (qint64(y) * photo.height / side * photo.width + qint64(x) * photo.width / side) * 4;
            if (p[0] + p[1] + p[2] < 130) continue;   // ombre
            float* q = &levels[0].px[i * 4];
            for (int c = 0; c < 3; ++c) q[c] = p[c];
            q[3] = 1;
        }
    while (levels.last().side > 1) {   // réduction : chaque point reçoit la moyenne des quatre qu'il couvre
        const Level& big = levels.last();
        Level half{big.side / 2, QList<float>(qsizetype(big.side / 2) * (big.side / 2) * 4, 0.f)};
        for (int y = 0; y < big.side; ++y)
            for (int x = 0; x < big.side; ++x)
                for (int c = 0; c < 4; ++c) half.px[(qsizetype(y / 2) * half.side + x / 2) * 4 + c] += big.px[(qsizetype(y) * big.side + x) * 4 + c] * 0.25f;
        levels.append(half);
    }
    static const float kSoil[3] = {104, 100, 70};
    {
        float* top = &levels.last().px[0];
        const float w = top[3];
        for (int c = 0; c < 3; ++c) top[c] = w > 0 ? top[c] / w : kSoil[c];
    }
    for (qsizetype l = levels.size() - 1; l-- > 0;) {   // agrandissement : un point sans mesure prend la couleur du niveau plus petit
        const Level& small_ = levels[l + 1];
        Level& big = levels[l];
        for (int y = 0; y < big.side; ++y)
            for (int x = 0; x < big.side; ++x) {
                const double fx = qBound(0.0, (x + 0.5) / 2 - 0.5, small_.side - 1.0), fy = qBound(0.0, (y + 0.5) / 2 - 0.5, small_.side - 1.0);
                const int ix = int(fx), iy = int(fy), jx = qMin(ix + 1, small_.side - 1), jy = qMin(iy + 1, small_.side - 1);
                const float u = float(fx - ix), v = float(fy - iy);
                float* q = &big.px[(qsizetype(y) * big.side + x) * 4];
                const float w = qMin(1.f, q[3]);
                for (int c = 0; c < 3; ++c) {
                    const auto at = [&](int i, int j) { return small_.px[(qsizetype(j) * small_.side + i) * 4 + c]; };
                    q[c] += (1 - w) * ((at(ix, iy) * (1 - u) + at(jx, iy) * u) * (1 - v) + (at(ix, jy) * (1 - u) + at(jx, jy) * u) * v);
                }
            }
    }
    static const float kLitter[3] = {92, 84, 58};
    out.cover = QByteArray(qsizetype(side) * side * 4, '\0');
    for (qsizetype i = 0; i < alpha.size(); ++i) {
        const int x = int(i % side) * n / side, y = int(i / side) * n / side;
        const float litter = woods[qsizetype(y) * n + x] ? 0.65f : 0.30f, speck = 0.90f + 0.20f * float(chance(quint32(i)));
        for (int c = 0; c < 3; ++c) out.cover.data()[i * 4 + c] = char(qBound(0, qRound((levels[0].px[i * 4 + c] * (1 - litter) + kLitter[c] * litter) * speck), 255));
        out.cover.data()[i * 4 + 3] = char(qRound(alpha[i] * 255));
    }
}

} // namespace

/**
 * @details Un serveur répond souvent 0 hors de la zone mesurée, ce qui ressemble à un sol nu. Un carré de 32 points où tout vaut exactement 0
 * est donc traité comme inconnu : un vrai sol a toujours quelques brins d'herbe ou cailloux mesurés.
 */
bool decodeCanopy(const QByteArray& bytes, CanopyGrid& out) {
    out = {};
    int n = int(qSqrt(double(bytes.size() / 4)) + 0.5);
    if (n < 32 || n > 4096 || bytes.size() != qsizetype(n) * n * 4) return false;
    out.heights.resize(qsizetype(n) * n);
    out.known = QList<float>(qsizetype(n) * n, 0.f);
    bool any = false;
    for (qsizetype i = 0; i < out.heights.size(); ++i) {
        const float h = qFromLittleEndian<float>(bytes.constData() + i * 4);
        const bool valid = h > -20.f && h < 150.f;   // faux aussi pour NaN
        out.heights[i] = valid ? qMax(0.f, h) : 0.f;
        out.known[i] = valid ? 1.f : 0.f;
        any |= valid && h > 2.f;
    }
    if (!any) { out = {}; return true; }
    constexpr int kBlock = 32;
    for (int y = 0; y < n; y += kBlock)
        for (int x = 0; x < n; x += kBlock) {
            const int y1 = qMin(n, y + kBlock), x1 = qMin(n, x + kBlock);
            bool empty = true;
            for (int v = y; v < y1 && empty; ++v)
                for (int u = x; u < x1 && empty; ++u) empty = out.heights[qsizetype(v) * n + u] == 0.f;
            if (!empty) continue;
            for (int v = y; v < y1; ++v) std::fill(out.known.begin() + qsizetype(v) * n + x, out.known.begin() + qsizetype(v) * n + x1, 0.f);
        }
    out.size = n;
    return true;
}

/**
 * @details Dessine d'abord les zones et les bâtiments dans un masque, ce qui règle les recouvrements et les trous. Chaque zone reçoit ensuite
 * une grille de plants : décalés au hasard dans un bois, alignés dans une vigne ou un verger. Quand la hauteur de la végétation est mesurée,
 * findTrees() repère les arbres un par un, dans les zones comme en dehors : ils sont plantés à leur place, à leur taille et avec leur nuance. La grille
 * ne comble alors que ce qui dépasse du sol sans arbre reconnu.
 * Les plants sont enfin rangés par carré, puis au hasard : n'en dessiner que les premiers éclaircit sans laisser de trou.
 */
bool plantTile(const QByteArray& bytes, const TileId& id, const VegetationSchema& schema, const QList<ForestStand>& stands, const CanopyGrid& canopy, const AerialView& view, VegetationMesh& out,
               const QList<DeclaredField>& declared) {
    out = {};
    if (id.z > kBuildingCell || id.z < kBuildingCell - 2) return false;
    const double lat = tileLat(id.y + 0.5, id.z), lon = tileLon(id.x + 0.5, id.z), meters = metersPerPixel(id.z, lat, 1);
    out.id = id;
    out.center = toEcef({lat, lon, 0});
    out.up = geodeticUp(lat, lon);
    out.zone = floraZone(lat, lon);
    out.side = VegetationMesh::kChunks << (kBuildingCell - id.z);
    out.reach = meters / out.side * 0.7072;
    QByteArray tile = bytes;
    if (tile.size() > 2 && uchar(tile.at(0)) == 0x1f && uchar(tile.at(1)) == 0x8b) {
        tile = gunzip(bytes);
        if (tile.isEmpty()) return false;
    }

    // 1. Masque : numéro de zone + 1, 0 si rien n'est planté, kBuilt sur un bâtiment.
    constexpr quint16 kBuilt = 65535;
    const int side = kMask << (kBuildingCell - id.z);
    QList<quint16> mask(qsizetype(side) * side, 0);
    QList<Zone> zones;
    const int plain = VegetationMesh::kCover << (kBuildingCell - id.z);   // grille des champs
    QList<quint8> use(qsizetype(plain) * plain, quint8(GroundUse::Unknown));
    const quint8* data = reinterpret_cast<const quint8*>(tile.constData());
    for (const bool built : {false, true}) {
        Pbf t{data, data + tile.size()};
        while (t.next()) {
            if (t.field != 3 || t.wire != 2) { t.skip(); continue; }
            const Pbf layer = t.bytes();
            bool wanted = false;
            for (Pbf l = layer; !wanted && l.next();) {
                if (l.field == 1 && l.wire == 2) wanted = l.bytes().is(built ? schema.buildings : schema.layer);
                else l.skip();
            }
            if (!wanted) continue;
            const bool ok = eachArea(layer, built ? QByteArray() : schema.nature, built ? QByteArray() : schema.detail,
                                     [&](const QList<QList<RingPoint>>& rings, double extent, const QByteArray& a, const QByteArray& b) {
                quint16 value = kBuilt;
                if (!built) {
                    Zone z{habitatOf(a, b), 0, {1, 1, 0, 0}};
                    const GroundUse ground = z.habitat == Habitat::None ? groundUseOf(a, b) : GroundUse::Blocked;
                    if (ground != GroundUse::Unknown)
                        fillRings(rings, plain / extent, plain, [&](qsizetype from, qsizetype to) { std::fill(use.begin() + from, use.begin() + to, quint8(ground)); });
                    if (z.habitat == Habitat::None || zones.size() >= kBuilt - 1) return;
                    for (const QList<RingPoint>& r : rings)
                        for (const RingPoint& p : r) {
                            z.box[0] = qMin(z.box[0], p.x / extent); z.box[1] = qMin(z.box[1], p.y / extent);
                            z.box[2] = qMax(z.box[2], p.x / extent); z.box[3] = qMax(z.box[3], p.y / extent);
                        }
                    if (inRows(z.habitat)) z.angle = longestSide(rings.first());
                    zones.append(z);
                    value = quint16(zones.size());
                }
                fillRings(rings, side / extent, side, [&](qsizetype from, qsizetype to) { std::fill(mask.begin() + from, mask.begin() + to, value); });
            });
            if (!ok) return false;
        }
        if (t.bad) return false;
    }

    // 2. Essences relevées sur place.
    constexpr int kStandSide = 256;
    QList<quint8> essences(stands.isEmpty() ? 0 : qsizetype(kStandSide) * kStandSide, 0);
    for (const ForestStand& s : stands)
        fillRings(s.rings, kStandSide, kStandSide, [&](qsizetype from, qsizetype to) { std::fill(essences.begin() + from, essences.begin() + to, quint8(s.essence)); });

    // 3. Arbres repérés d'après les hauteurs et les photos.
    const int n = canopy.size;
    const bool measured = n >= 32 && canopy.heights.size() == qsizetype(n) * n && canopy.known.size() == canopy.heights.size();
    const auto height = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= n || y >= n) return -1.f;
        const qsizetype i = qsizetype(y) * n + x;
        return canopy.known[i] < 0.5f ? -1.f : canopy.heights[i];
    };
    const auto wooded = [](Habitat h) { return h != Habitat::Scrub && h != Habitat::Vineyard && h != Habitat::Banana && h != Habitat::None; };
    QList<MapHint> hints = {MapHint::None};
    for (const Zone& z : std::as_const(zones)) hints.append(wooded(z.habitat) ? MapHint::Trees : MapHint::LowPlants);
    const Greenery greenery = findTrees(mask, side, hints, meters, canopy, view);
    const int g = greenery.size;
    if (measured && g) {
        QList<quint8> woods(qsizetype(g) * g, 0), built(qsizetype(g) * g, 0);
        for (int y = 0; y < g; ++y)
            for (int x = 0; x < g; ++x) {
                const quint16 v = mask[qsizetype(qint64(y) * side / g) * side + qsizetype(qint64(x) * side / g)];
                built[qsizetype(y) * g + x] = v == kBuilt;
                woods[qsizetype(y) * g + x] = v != kBuilt && hints[v] == MapHint::Trees;
            }
        paintCover(greenery, woods, built, view, out);
    }

    const QByteArray wet = waterMask(tile, schema.water, plain), paved = roadMask(tile, schema.roads, plain, metersPerPixel(id.z, tileLat(id.y + 0.5, id.z), 1) / plain);
    const auto drowned = [&](double x, double y) { return !wet.isEmpty() && wet.at(qsizetype(qBound(0, int(y * plain), plain - 1)) * plain + qBound(0, int(x * plain), plain - 1)); };

    struct Ranked { quint32 rank; TreeSpot spot; };
    QList<Ranked> all;
    const quint32 origin = scramble(quint32(id.x) * 73856093u ^ quint32(id.y) * 19349663u ^ quint32(id.z));
    const auto plant = [&](double x, double y, Habitat habitat, float tall, quint32 seed, double turn, const Crown* crown) {
        if (drowned(x, y) && habitat != Habitat::Mangrove) return;
        const Vec3d p = toEcef({tileLat(id.y + y, id.z), tileLon(id.x + x, id.z), 0}) - out.center;
        TreeSpot s = {{float(p.x), float(p.y), float(p.z)}, {quint16(x * 65535), quint16(y * 65535)}, tall, habitat, 0, quint16(scramble(seed ^ 0x5bd1u)), float(turn), 0, {128, 128, 128}, 0};
        if (!essences.isEmpty() && habitat != Habitat::Hedge && habitat != Habitat::Lone && !inRows(habitat))
            s.essence = essences[qsizetype(y * kStandSide) * kStandSide + qsizetype(x * kStandSide)];
        if (crown) {
            s.width = crown->width;
            std::copy(crown->shade, crown->shade + 3, s.shade);
            s.found = 1;
            // L'infrarouge départage feuillus et conifères là où ni la BD Forêt ni la carte ne le font.
            const bool open = habitat == Habitat::Wood || habitat == Habitat::Mixed || habitat == Habitat::Open;
            if (!s.essence && crown->leaf < 0 && (open || habitat == Habitat::Lone)) s.essence = quint8(essenceCode("conifère"));
            if (!s.essence && crown->leaf > 0 && open) s.essence = quint8(essenceCode("feuillu"));
        }
        const quint32 chunk = quint32(int(y * out.side) * out.side + int(x * out.side));
        all.append(Ranked{chunk << 16 | (scramble(seed ^ 0x9e37u) & 65535u), s});
    };

    // 4. Zones.
    for (qsizetype k = 0; k < zones.size(); ++k) {
        const Zone& z = zones[k];
        const bool rows = inRows(z.habitat);
        const double along = spacing(z.habitat), across = z.habitat == Habitat::Vineyard ? 2.4 : along;
        const double c = qCos(z.angle), s = qSin(z.angle), x0 = qMax(0.0, z.box[0]), y0 = qMax(0.0, z.box[1]), x1 = qMin(1.0, z.box[2]), y1 = qMin(1.0, z.box[3]);
        if (x1 <= x0 || y1 <= y0) continue;
        // Emprise de la zone dans le repère des rangs, en mètres.
        double a0 = 1e300, a1 = -1e300, b0 = 1e300, b1 = -1e300;
        for (int q = 0; q < 4; ++q) {
            const double px = (q & 1 ? x1 : x0) * meters, py = (q & 2 ? y1 : y0) * meters, a = px * c + py * s, b = py * c - px * s;
            a0 = qMin(a0, a); a1 = qMax(a1, a); b0 = qMin(b0, b); b1 = qMax(b1, b);
        }
        const bool tree = wooded(z.habitat);
        for (int j = int(std::floor(b0 / across)); j <= int(b1 / across); ++j)
            for (int i = int(std::floor(a0 / along)); i <= int(a1 / along); ++i) {
                const quint32 seed = scramble(origin ^ quint32(i + 100000) * 83492791u) ^ quint32(j + 100000) * 2654435761u;
                const double shift = rows ? 0.06 : 0.8, a = (i + 0.5 + (chance(seed) - 0.5) * shift) * along, b = (j + 0.5 + (chance(seed + 1) - 0.5) * shift) * across;
                const double x = (a * c - b * s) / meters, y = (a * s + b * c) / meters;
                if (x < 0 || y < 0 || x >= 1 || y >= 1 || mask[qsizetype(y * side) * side + qsizetype(x * side)] != k + 1) continue;
                float tall = 0;
                if (g && tree) {
                    const qsizetype at = qsizetype(y * g) * g + qsizetype(x * g);
                    if (greenery.owner[at] || greenery.verdicts[at] == Greenery::No) continue;   // arbre déjà repéré, ou sol nu
                }
                if (measured && tree) {   // sommet mesuré le plus haut autour du plant
                    const int cx = int(x * n), cy = int(y * n), r = qBound(1, int(along * 0.45 * n / meters), 4);
                    tall = -1;
                    for (int v = cy - r; v <= cy + r; ++v)
                        for (int u = cx - r; u <= cx + r; ++u) tall = qMax(tall, height(u, v));
                    if (tall >= 0 && tall < 2) continue;   // clairière, coupe ou parcelle nue
                    tall = tall < 0 || tall > 75 ? 0 : tall;
                }
                plant(x, y, z.habitat, tall, seed, rows ? -z.angle : chance(seed + 2) * 2 * kPi, nullptr);   // y va vers le sud dans la tuile, vers le nord au sol
            }
    }

    // 5. Arbres repérés. Hors des zones, un groupe serré est un bosquet, le reste des arbres isolés.
    for (qsizetype k = 0; k < greenery.crowns.size(); ++k) {
        const Crown& c = greenery.crowns[k];
        const Habitat zone = c.zone ? zones[c.zone - 1].habitat : Habitat::None;
        if (!wooded(zone) && zone != Habitat::None && c.height < 2.8f) continue;   // arbuste ou cep, déjà planté avec sa zone
        const quint32 seed = origin ^ scramble(quint32(c.x * 65535) << 16 | quint32(c.y * 65535));
        plant(double(c.x), double(c.y), wooded(zone) ? zone : c.grouped ? Habitat::Wood : Habitat::Lone, c.height, seed, chance(seed + 2) * 2 * kPi, &c);
    }

    // 6. Champs et pelouses, partout où ne sont ni bâtiment, ni bois, ni arbre.
    {
        QByteArray town(use.size(), '\0');
        for (int y = 0; y < plain; ++y)
            for (int x = 0; x < plain; ++x) {
                const qsizetype i = qsizetype(y) * plain + x;
                const quint16 v = mask[qsizetype(qint64(y) * side / plain) * side + qsizetype(qint64(x) * side / plain)];
                bool blocked = v != 0;
                if (g && !blocked) {
                    const qsizetype at = qsizetype(qint64(y) * g / plain) * g + qsizetype(qint64(x) * g / plain);
                    blocked = greenery.verdicts[at] == Greenery::Yes && greenery.owner[at] > 0;
                }
                blocked |= (!wet.isEmpty() && wet.at(i)) || (!paved.isEmpty() && paved.at(i));
                if (v == kBuilt) town.data()[i] = char(255);
                if (blocked) use[i] = quint8(GroundUse::Blocked);
            }
        softenTown(town, plain, qMax(1, int(35 * plain / meters)));
        out.fields = findFields(use, plain, town, declared, view.color, meters, lat, lon, origin);
    }

    // 7. Rangement.
    std::sort(all.begin(), all.end(), [](const Ranked& a, const Ranked& b) { return a.rank != b.rank ? a.rank < b.rank : a.spot.random < b.spot.random; });
    const int chunks = out.side * out.side;
    out.first = QList<int>(chunks + 1, 0);
    out.spots.reserve(all.size());
    for (const Ranked& r : std::as_const(all)) { out.spots.append(r.spot); ++out.first[qsizetype(r.rank >> 16) + 1]; }
    for (int k = 0; k < chunks; ++k) out.first[k + 1] += out.first[k];
    for (int k = 0; k < chunks; ++k)
        out.chunks.append(toEcef({tileLat(id.y + (k / out.side + 0.5) / out.side, id.z), tileLon(id.x + (k % out.side + 0.5) / out.side, id.z), 0}) - out.center);
    return true;
}

/**
 * @details Un point est ramené au sol si l'un des quatre points voisins du masque le demande. Là où l'altitude du sol manque, la surface reste.
 */
void clearSurface(QList<float>& heights, const QList<float>& ground, const QList<float>& known, const TileId& id, const VegetationMesh& mesh, int what) {
    const int n = int(qSqrt(double(heights.size())) + 0.5), shift = id.z - mesh.id.z;
    constexpr int side = VegetationMesh::kCover;
    if (qsizetype(n) * n != heights.size() || ground.size() != heights.size() || known.size() != heights.size() || shift < 0 || shift > 12) return;
    if (mesh.baked.size() != qsizetype(side) * side || !(id.ancestor(mesh.id.z) == mesh.id)) return;
    const double scale = double(side) / double(1 << shift), x0 = (id.x - (mesh.id.x << shift)) * scale, y0 = (id.y - (mesh.id.y << shift)) * scale;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const qsizetype i = qsizetype(y) * n + x;
            if (known[i] <= 0) continue;
            const int u = int(std::floor(x0 + (x + 0.5) / n * scale - 0.5)), v = int(std::floor(y0 + (y + 0.5) / n * scale - 0.5));
            int bits = 0;
            for (int k = 0; k < 4; ++k) bits |= mesh.baked.constData()[qsizetype(qBound(0, v + k / 2, side - 1)) * side + qBound(0, u + k % 2, side - 1)];
            if (bits & what) heights[i] = qMin(heights[i], ground[i]);
        }
}

/**
 * @details Dans un peuplement serré, la couronne reste étroite faute de lumière ; un arbre isolé s'étale. Près de la limite des arbres, la
 * taille diminue. Une hauteur mesurée remplace toujours l'estimation, sauf pour un arbuste.
 */
GrownTree growTree(const VegetationMesh& mesh, const TreeSpot& s, double altitude) {
    GrownTree t;
    t.ground = float(altitude);
    t.turn = s.turn;
    const double lat = tileLat(mesh.id.y + s.place[1] / 65535.0, mesh.id.z);
    const quint32 seed = quint32(s.random) * 65537u ^ quint32(s.place[0]) << 8 ^ s.place[1];
    const int id = chooseSpecies(mesh.zone, lat, altitude, s.habitat, s.essence, s.random / 65536.0);
    if (id < 0) return t;
    const Species& sp = species(id);
    const double r = 0.5 * (chance(seed + 3) + chance(seed + 4)), line = treeLine(lat);
    double h = sp.low + (sp.high - sp.low) * r;
    if (s.measured > 0 && sp.high > 2.5f) h = double(s.measured);
    else if (s.habitat == Habitat::Hedge) h = qMin(h, 3.0 + 7.0 * chance(seed + 5) * chance(seed + 6));
    else if (altitude > line - 400) h *= qBound(0.35, (line + 150 - altitude) / 550, 1.0);
    const bool crowded = s.habitat == Habitat::Broadleaf || s.habitat == Habitat::Needleleaf || s.habitat == Habitat::Mixed || s.habitat == Habitat::Wood;
    double w = h * double(sp.spread) * (0.88 + 0.24 * chance(seed + 7));
    if (crowded && sp.form != TreeForm::Bush) w = qMin(w, 4.5 + 0.22 * h);
    if (s.width > 0 && sp.form != TreeForm::Row) w = qBound(0.6 * w, double(s.width), 1.7 * w);   // houppier mesuré, sans trahir la silhouette de l'essence
    if (sp.form == TreeForm::Row) { h = sp.low + (sp.high - sp.low) * r; w = spacing(Habitat::Vineyard) * 1.04; }
    t.height = float(h);
    t.width = float(w);
    t.species = quint8(id);
    t.variant = quint8(scramble(seed + 8) & 1u);
    // Nuance : chaque arbre est un peu plus clair ou plus jaune que son voisin.
    const double light = 0.80 + 0.42 * chance(seed + 9), warm = (chance(seed + 10) - 0.5) * 0.24;
    const double k[3] = {light * (1 + warm), light, light * (1 - warm)};   // la nuance relevée sur la photo s'y ajoute
    for (int c = 0; c < 3; ++c) t.tint[c] = packTint(double(sp.leafColor[c]) * k[c] * s.shade[c] / 128.0);
    return t;
}

} // namespace gf
