/**
 * @file
 * @brief Tests des fleuves, rivières et lacs : dessin de la carte d'eau, puis rendu et mouvement.
 */
#include "Check.h"
#include "Headless.h"
#include "VectorTileWriter.h"
#include "data/Rivers.h"
#include "data/Vegetation.h"
#include <QCoreApplication>
#include <utility>
using namespace gf;

static const TileId kHome{14, 8425, 5790};

static QList<RingPoint> box(double x, double y, double w, double h) { return {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}}; }

/** @brief Un lac, un fleuve est-ouest en deux morceaux accolés, un pont, un ruisseau, et ce qui ne doit pas apparaître. */
static QByteArray sample() {
    VectorTileWriter areas, lines, roads;
    QList<RingPoint> island = box(700, 700, 100, 100);
    std::reverse(island.begin(), island.end());
    areas.polygon({box(500, 500, 600, 600), island}, {{"class", 0, "lake"}});
    areas.polygon({box(-64, 2000, 2112, 160)}, {{"class", 0, "river"}});
    areas.polygon({box(2048, 2000, 2112, 160)}, {{"class", 0, "river"}});
    areas.polygon({box(3000, 500, 300, 300)}, {{"class", 0, "ocean"}});
    areas.polygon({box(3500, 500, 300, 300)}, {{"class", 0, "lake"}, {"intermittent", 1}});
    lines.line({{4160, 2080}, {-64, 2080}}, {{"class", 0, "river"}});   // coule vers l'ouest
    lines.line({{1000, 4100}, {1000, 3000}}, {{"class", 0, "stream"}});   // vers le nord
    lines.line({{2000, 4100}, {2000, 3000}}, {{"class", 0, "stream"}, {"brunnel", 0, "tunnel"}});
    lines.line({{3000, 4100}, {3000, 3000}}, {{"class", 0, "ditch"}});
    roads.line({{1500, 1800}, {1500, 2400}}, {{"class", 0, "primary"}, {"brunnel", 0, "bridge"}});
    roads.line({{1700, 1800}, {1700, 2400}}, {{"class", 0, "primary"}, {"brunnel", 0, "tunnel"}});
    return areas.tile("water") + lines.tile("waterway") + roads.tile("transportation");
}

/** @brief Routes : distance au bord, matière, marquage, carrefour, tunnel, et masque des cultures. */
static void roads() {
    VectorTileWriter w;
    w.line({{0, 1000}, {1000, 1000}}, {{"class", 0, "secondary"}});
    w.line({{1000, 1000}, {4096, 1000}}, {{"class", 0, "secondary"}});
    w.line({{1000, 1000}, {1000, 2000}}, {{"class", 0, "minor"}});
    w.line({{0, 3000}, {4096, 3000}}, {{"class", 0, "track"}});
    w.line({{0, 3500}, {4096, 3500}}, {{"class", 0, "tertiary"}, {"surface", 0, "unpaved"}});
    w.line({{2000, 2000}, {4096, 2000}}, {{"class", 0, "primary"}, {"brunnel", 0, "tunnel"}});
    w.line({{2000, 2500}, {4096, 2500}}, {{"class", 0, "rail"}});
    const QByteArray tile = w.tile("transportation");
    RoadImage r;
    CHECK(paintRoads(tile, kHome, "transportation", r) && r.any && r.side == RoadImage::kSide);
    const auto at = [&](int x, int y, int c) { return int(uchar(r.rgba.at((qsizetype(y) * r.side + x) * 4 + c))); };
    const auto kind = [&](int x, int y) { const double v = at(x, y, 0) / 255.0; return qRound((v <= 0.04045 ? v / 12.92 : qPow((v + 0.055) / 1.055, 2.4)) * 8); };
    CHECK(kind(600, 250) == RoadImage::Marked && at(600, 250, 3) > 128 && kind(252, 250) == RoadImage::Plain);   // pas de marquage au carrefour
    CHECK(kind(250, 400) == RoadImage::Plain && kind(600, 750) == RoadImage::Track && kind(600, 875) == RoadImage::Track);
    CHECK(at(600, 260, 3) < 128 && at(600, 300, 3) == 0 && at(800, 500, 3) == 0 && at(800, 625, 3) == 0);   // hors chaussée, tunnel, voie ferrée
    CHECK(at(600, 248, 2) != at(600, 251, 2));   // de part et d'autre de l'axe
    const QByteArray mask = roadMask(tile, "transportation", 512, r.texel * 2);
    CHECK(mask.size() == 512 * 512 && mask.at(125 * 512 + 300) == 1 && mask.at(140 * 512 + 300) == 0);
    CHECK(paintRoads(QByteArray(), kHome, "transportation", r) && !r.any && r.side == 4);
    CHECK(!paintRoads(tile.left(tile.size() / 2) + QByteArray(8, char(255)), kHome, "transportation", r));
}

static void painting() {
    RiverImage w;
    const QByteArray tile = sample();
    CHECK(paintRivers(tile, kHome, {}, w) && w.any && w.side == 1024 && w.rgba.size() == 1024 * 1024 * 4);
    if (w.side != 1024) return;
    const double texel = metersPerPixel(14, tileLat(kHome.y + 0.5, 14), 1) / w.side;
    const auto at = [&](double x, double y, int c) { return int(uchar(w.rgba.at((qsizetype(y / 4) * w.side + qsizetype(x / 4)) * 4 + c))); };
    const auto shore = [&](double x, double y) { return (at(x, y, 3) / 255.0 * 2 - 1) * w.range; };   // m
    const auto linear = [&](double x, double y, int c) { const double v = at(x, y, c) / 255.0; return v <= 0.04045 ? v / 12.92 : qPow((v + 0.055) / 1.055, 2.4); };
    const auto speed = [&](double x, double y, int c) { return (linear(x, y, c) * 2 - 1) * RiverImage::kFastest; };
    // Distance à la rive, à un quart de point près, jusque sur l'île.
    for (double d : {8.0, 20.0, 40.0}) CHECK(qFabs(shore(500 + d, 900) - (d + 2) / 4 * texel) < 0.35 * texel && qFabs(shore(500 - d, 900) + (d - 2) / 4 * texel) < 0.35 * texel);
    CHECK(at(900, 950, 3) == 255 && shore(750, 750) < 0 && at(2600, 1000, 3) == 0);
    // Aucune fausse rive entre les deux morceaux du fleuve, ni au bord de la tuile.
    for (double x : {4.0, 1000.0, 2040.0, 2048.0, 2056.0, 4090.0}) CHECK(qFabs(shore(x, 2080) - qMin(w.range, 20 * texel)) < texel);
    // Courant : vers l'ouest dans le fleuve, vers le nord dans le ruisseau, nul dans le lac.
    CHECK(speed(3000, 2080, 0) < -0.7 && qFabs(speed(3000, 2080, 1)) < 0.05 && speed(1000, 3500, 1) > 0.3 && qFabs(speed(900, 950, 0)) < 0.03);
    CHECK(shore(1000, 3500) > 0 && shore(1000 + 24, 3500) < 0);
    // Pont ; mer, eau temporaire, tunnel et fossé absents.
    CHECK(linear(1500, 2080, 2) > 0.95 && linear(1700, 2080, 2) < 0.05 && linear(1560, 2080, 2) < 0.05);
    CHECK(shore(3150, 650) < 0 && shore(3650, 650) < 0 && shore(2000, 3500) < 0 && shore(3000, 3500) < 0);

    // De loin, l'axe seul ne suffit pas ; une tuile sans eau tient en quatre points ; une tuile abîmée ne déborde pas.
    CHECK(paintRivers(tile, {10, 526, 361}, {}, w) && w.side == 512 && w.any);
    CHECK(paintRivers({}, kHome, {}, w) && !w.any && w.side == 4 && w.rgba.size() == 64);
    CHECK(!paintRivers(QByteArray("\x1f\x8bxx", 4), kHome, {}, w));
    for (int cut = 1; cut < int(tile.size()); cut += 41) paintRivers(tile.left(cut), kHome, {}, w);
    quint32 seed = 3;
    for (int k = 0; k < 12; ++k) {
        QByteArray bad = tile;
        for (int j = 0; j < 4; ++j) { seed = seed * 1664525u + 1013904223u; bad.data()[(seed >> 8) % quint32(bad.size())] = char(seed >> 3); }
        paintRivers(bad, kHome, {}, w);
    }

    // Ni arbre ni herbe dans l'eau.
    VectorTileWriter woods;
    woods.polygon({box(0, 0, 4096, 4096)}, {{"class", 0, "wood"}});
    VegetationMesh dry, wet;
    CHECK(plantTile(woods.tile("landcover"), kHome, {}, {}, {}, {}, dry) && plantTile(woods.tile("landcover") + tile, kHome, {}, {}, {}, {}, wet));
    int drowned = 0;
    for (const TreeSpot& s : std::as_const(wet.spots)) { const double x = s.place[0] / 65535.0 * 4096, y = s.place[1] / 65535.0 * 4096; drowned += x > 510 && x < 690 && y > 510 && y < 1090; }
    CHECK(drowned == 0 && wet.spots.size() < dry.spots.size() && wet.spots.size() > dry.spots.size() * 8 / 10);
}

/**
 * @brief Point d'entrée.
 * @return 0 si tout est correct, 77 sans carte graphique convenable
 */
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    roads();
    painting();
    if (args.size() < 2) return 2;
    vk::Context vk;
    GlobeRenderer r;
    QString error;
    if (!headless::open(vk, error)) { say(error); return failures() ? report() : 77; }
    if (!r.init(vk, args[1], nullptr, error)) { say(error); return 1; }
    constexpr int kSize = 128;
    // Relief, photo verte, eaux, puis une carte opaque, d'abord masquée.
    QList<LayerDesc> layers(4);
    layers[0].type = LayerType::Elevation;
    layers[0].maxLevel = 15;
    layers[1].maxLevel = layers[3].maxLevel = 1;
    layers[1].photo = true;
    layers[2].type = LayerType::Rivers;
    layers[2].minLevel = 7;
    layers[2].maxLevel = 14;
    layers[3].visible = false;
    r.setLayers(layers);
    r.settings.stars = false;
    Camera cam;
    cam.lat = tileLat(kHome.y + 0.5, 14);
    cam.lon = tileLon(kHome.x + 0.5, 14);
    cam.targetHeight = 300;
    cam.range = 40;
    cam.tilt = 70 * kDeg;
    cam.heading = 2.0;   // face au Soleil : l'éclat trahit le moindre mouvement
    const Vec3d sun = lightDirection(cam.lat, cam.lon, 2.0, 0.8);
    int asked = 0;
    const auto draw = [&](double time) {
        for (int pass = 0; pass < 80; ++pass) {
            r.render(kSize, kSize, cam, sun, time);
            if (r.wanted().isEmpty() && !r.uploadsPending()) break;
            for (const TileKey& k : r.wanted()) {
                TilePayload p;
                p.key = k;
                p.ok = true;
                if (k.source == 0) {
                    p.width = p.height = 4;
                    p.heights.fill(300.f, 16);
                    p.minHeight = p.maxHeight = 300;
                    for (int i = 0; i < 16; ++i) for (float v : {0.f, 0.f, 1.f, 0.f}) p.derived.append(v);
                } else if (k.source == 2) {
                    ++asked;
                    RiverImage w;
                    VectorTileWriter lake, axis;   // tout sous l'eau, vu du centre
                    axis.line({{0, 2048}, {4096, 2048}}, {{"class", 0, "river"}});
                    lake.polygon({box(-64, -64, 4224, 4224)}, {{"class", 0, "river"}});
                    p.ok = paintRivers(lake.tile("water") + axis.tile("waterway"), k.id, {}, w);
                    p.width = p.height = w.side;
                    p.rgba = w.rgba;
                } else {
                    p.width = p.height = 4;
                    for (int i = 0; i < 16; ++i) for (int c = 0; c < 4; ++c) p.rgba.append(char(k.source == 1 ? (c == 1 ? 150 : c == 3 ? 255 : 90) : 240));
                    if (k.source == 3) for (int i = 0; i < 16; ++i) p.rgba[i * 4 + 3] = char(255);
                }
                r.submit(std::move(p));
            }
        }
        int width = 0;
        return headless::image(r, width);
    };
    const auto apart = [](const QByteArray& a, const QByteArray& b) {
        double sum = 0;
        for (qsizetype i = 0; i < a.size() && i < b.size(); ++i) sum += qAbs(int(uchar(a.constData()[i])) - int(uchar(b.constData()[i])));
        return sum / double(qMax(qsizetype(1), a.size()));
    };
    const QByteArray water = draw(1), later = draw(1.6);
    CHECK(asked > 0 && r.stats.rivers);
    say(QStringLiteral("Mouvement %1, retour %2").arg(apart(water, later)).arg(apart(draw(1), water)));
    CHECK(apart(water, later) > 0.2 && draw(1) == water);   // l'eau bouge, et le même instant redonne la même image
    r.layers()[2].visible = false;
    const QByteArray land = draw(1);
    CHECK(!r.stats.rivers && apart(water, land) > 8);
    // Une carte opaque cache la photo : elle cache aussi l'eau.
    r.layers()[3].visible = true;
    const QByteArray map = draw(1);
    r.layers()[2].visible = true;
    CHECK(draw(1) == map && !r.stats.rivers);
    r.shutdown();
    return report();
}
