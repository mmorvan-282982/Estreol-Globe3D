/**
 * @file
 * @brief Tests des bâtiments et du relief fin : décodage, activation par zoom, choix de la source.
 */
#include "AerialScene.h"
#include "Check.h"
#include "data/LidarRoof.h"
#include "data/HarbourModels.h"
#include "data/OpenModels.h"
#include "Headless.h"
#include "VectorTileWriter.h"
#include "render/FacadeModels.h"
#include "render/GlobeRenderer.h"
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <limits>
#include <utility>
using namespace gf;

/**
 * @brief Contour carré, horaire à l'écran.
 *
 * @details Quatre points à partir du coin nord-ouest.
 *
 * @param x bord ouest
 * @param y bord nord
 * @param side côté
 * @return le contour
 */
static QList<RingPoint> square(double x, double y, double side) { return {{x, y}, {x + side, y}, {x + side, y + side}, {x, y + side}}; }
/**
 * @brief Aire totale des triangles.
 *
 * @details Somme des aires absolues : un recouvrement la rendrait trop grande.
 *
 * @param t sommets, trois par trois
 * @return l'aire
 */
static double covered(const QList<RingPoint>& t) {
    double a = 0;
    for (qsizetype i = 0; i + 2 < t.size(); i += 3)
        a += qFabs((t[i + 1].x - t[i].x) * (t[i + 2].y - t[i].y) - (t[i + 1].y - t[i].y) * (t[i + 2].x - t[i].x)) / 2;
    return a;
}

/** @brief Teste la lecture des tuiles, sans carte graphique. */
static void decoding() {
    BuildingSchema schema;
    schema.layer = "batiment";
    schema.height = "hauteur";
    schema.floors = "nombre_d_etages";
    schema.minHeight = "bas";
    schema.hidden = "hide_3d";

    // Triangulation : carré, forme en L, deux trous.
    CHECK(qFabs(covered(triangulate({square(0, 0, 100)})) - 10000) < 1e-6);
    CHECK(qFabs(covered(triangulate({{{0, 0}, {100, 0}, {100, 40}, {40, 40}, {40, 100}, {0, 100}}})) - 6400) < 1e-6);
    CHECK(qFabs(covered(triangulate({square(0, 0, 100), square(10, 10, 20), square(60, 50, 30)})) - 8700) < 1e-6);
    CHECK(triangulate({}).isEmpty());

    const TileId id{15, 16598, 11272};   // Paris
    VectorTileWriter w;
    QList<RingPoint> hole = square(1040, 1040, 20);
    std::reverse(hole.begin(), hole.end());
    w.polygon({square(1000, 1000, 100), hole}, {{"hauteur", 25}, {"usage", 3}});
    w.polygon({square(2000, 2000, 50)}, {{"nombre_d_etages", 4}});
    w.polygon({square(3000, 3000, 50)}, {});
    w.polygon({square(3500, 3000, 50)}, {{"hauteur", 9}, {"hide_3d", 1}});
    w.polygon({square(-200, 100, 50)}, {{"hauteur", 9}});   // centré dans la tuile voisine
    w.polygon({square(500, 500, 50)}, {{"hauteur", 30}, {"bas", 12}});
    const QByteArray tile = w.tile("batiment");
    BuildingMesh m;
    CHECK(decodeBuildings(tile, id, schema, m));
    CHECK(m.feet.size() == 4 && m.first.size() == 2 && m.first[1] == int(m.vertices.size()) && m.vertices.size() % 3 == 0);
    const double metre = metersPerPixel(15, tileLat(id.y + 0.5, 15), 4096);
    float top[4] = {}, low[4] = {99, 99, 99, 99};
    double roof = 0;
    for (qsizetype i = 0; i + 2 < m.vertices.size(); i += 3) {
        const BuildingVertex* v = &m.vertices[i];
        Vec3d p[3];
        for (int k = 0; k < 3; ++k) {
            const int b = int(v[k].index);
            top[b] = qMax(top[b], v[k].height);
            low[b] = qMin(low[b], v[k].height);
            p[k] = Vec3d{v[k].pos[0], v[k].pos[1], v[k].pos[2]};
        }
        if (v[0].normal[2] == 127 && v[0].index == 0) roof += length(cross(p[1] - p[0], p[2] - p[0])) / 2;
        // Les murs extérieurs regardent vers l'extérieur, ceux de la cour vers la cour.
        if (v[0].index == 0 && v[0].normal[2] == 0) {
            const Vec3d east = normalize(Vec3d{-m.up.y, m.up.x, 0}), north = cross(m.up, east);
            const Vec3d middle = (p[0] + p[1]) * 0.5;
            const Vec3d centre = toEcef({tileLat(id.y + 1050.0 / 4096, 15), tileLon(id.x + 1050.0 / 4096, 15), 0}) - m.center;
            const double side = dot(middle - centre, east * (v[0].normal[0] / 127.0) + north * (v[0].normal[1] / 127.0));
            CHECK(length(middle - centre) > 40 * metre ? side > 0 : side < 0);
        }
    }
    CHECK(qFabs(roof / (9600 * metre * metre) - 1) < 0.01);
    CHECK(top[0] == 25 && top[1] == 12 && top[2] == 5 && top[3] == 30);
    CHECK(low[0] < 0 && low[1] < 0 && low[3] == 12);
    CHECK(qFabs(m.feet[0].lat[0] - tileLat(id.y + 1000.0 / 4096, 15)) < 1e-12);

    // Une tuile plus grossière est rangée par cellule.
    VectorTileWriter quad;
    quad.polygon({square(100, 100, 50)}, {});
    quad.polygon({square(3000, 100, 50)}, {});
    quad.polygon({square(3000, 3000, 50)}, {});
    CHECK(decodeBuildings(quad.tile("batiment"), {14, 0, 0}, schema, m) && m.first.size() == 5);
    CHECK(m.first[1] > 0 && m.first[2] > m.first[1] && m.first[3] == m.first[2] && m.first[4] > m.first[3]);

    // Autre couche, réponse vide, gzip à bloc non compressé, puis données coupées ou abîmées.
    CHECK(decodeBuildings(w.tile("route"), id, schema, m) && m.vertices.isEmpty());
    CHECK(decodeBuildings({}, id, schema, m) && m.vertices.isEmpty() && m.first.size() == 2);
    const quint32 n = quint32(tile.size());
    QByteArray gz("\x1f\x8b\x08\x00\x00\x00\x00\x00\x00\x03\x01", 11);
    for (quint32 v : {n, ~n}) gz.append(char(v)).append(char(v >> 8));
    gz.append(tile).append(QByteArray(4, '\0'));
    for (int s = 0; s < 32; s += 8) gz.append(char(n >> s));
    CHECK(decodeBuildings(gz, id, schema, m) && m.feet.size() == 4);
    for (qsizetype cut = 1; cut < tile.size(); ++cut) decodeBuildings(QByteArray(tile.constData(), cut), id, schema, m);
    quint32 random = 1;
    for (int pass = 0; pass < 3000; ++pass) {
        QByteArray bad = tile;
        for (int k = 0; k < 4; ++k) {
            random = random * 1664525 + 1013904223;
            bad[qsizetype(random >> 8) % bad.size()] = char(random >> 24);
        }
        decodeBuildings(bad, id, schema, m);
    }

    // Altitudes flottantes : trous, raccord progressif, réponse d'une autre taille.
    QList<float> raw(256 * 256, 120.5f), heights, weights;
    raw[0] = std::numeric_limits<float>::quiet_NaN();
    raw[1] = -99999.f;
    raw[256] = 0.f;
    const auto bytes = [&] { return QByteArray(reinterpret_cast<const char*>(raw.constData()), raw.size() * 4); };
    bool any = false;
    CHECK(decodeRaw32(bytes(), 256, heights, weights, any) && any);
    CHECK(weights[0] == 0 && weights[1] == 0 && weights[256] == 0 && weights[5] > 0 && weights[5] < weights[10] && weights[65535] == 1);
    CHECK(heights[65535] == 120.5f && heights[0] == 0);
    raw.fill(-99999.f);
    CHECK(decodeRaw32(bytes(), 256, heights, weights, any) && !any);
    CHECK(!decodeRaw32(QByteArray("<ServiceException/>"), 256, heights, weights, any));
}

/** @brief Hauteur d'un toit reconstruit en un point (m), -1 en dehors. */
static double roofAt(const RoofShape& roof, double x, double y) {
    for (const RoofFace& f : roof.faces) {
        if (!f.roof) continue;
        for (qsizetype i = 1; i + 1 < f.points.size(); ++i) {
            const RingPoint &a = f.points[0], &b = f.points[i], &c = f.points[i + 1];
            const double d = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
            const double p = ((x - a.x) * (c.y - a.y) - (c.x - a.x) * (y - a.y)) / d, q = ((b.x - a.x) * (y - a.y) - (x - a.x) * (b.y - a.y)) / d;
            if (p >= -1e-6 && q >= -1e-6 && p + q <= 1 + 1e-6) return double(f.heights[0]) * (1 - p - q) + double(f.heights[i]) * p + double(f.heights[i + 1]) * q;
        }
    }
    return -1;
}

/** @brief Les données OSM ne raffinent que les parties mesurées d'un repère nommé. */
static void osmLandmarks() {
    const TileId id{15, 16598, 11272};
    QJsonArray elements;
    QJsonObject landmark;
    landmark.insert(QStringLiteral("type"), QStringLiteral("node"));
    landmark.insert(QStringLiteral("tags"), QJsonObject{{QStringLiteral("name"), QStringLiteral("Église de test")},
                                                         {QStringLiteral("building"), QStringLiteral("church")}});
    elements.append(landmark);
    const auto way = [&](int west, int north, int side, QJsonObject tags) {
        QJsonArray geometry;
        const QList<RingPoint> ring = square(west, north, side);
        for (const RingPoint& p : ring) {
            geometry.append(QJsonObject{{QStringLiteral("lon"), tileLon(id.x + p.x / 4096.0, id.z) / kDeg},
                                        {QStringLiteral("lat"), tileLat(id.y + p.y / 4096.0, id.z) / kDeg}});
        }
        elements.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("way")},
                                    {QStringLiteral("tags"), tags},
                                    {QStringLiteral("geometry"), geometry}});
    };
    way(1000, 1000, 1000, {{QStringLiteral("building:part"), QStringLiteral("yes")},
                           {QStringLiteral("height"), QStringLiteral("18 m")},
                           {QStringLiteral("min_height"), QStringLiteral("6")},
                           {QStringLiteral("building:material"), QStringLiteral("stone")}});
    way(2200, 1000, 300, {{QStringLiteral("building:part"), QStringLiteral("yes")}});
    BuildingMesh detailed;
    CHECK(decodeOsmLandmarkParts(QJsonDocument(QJsonObject{{QStringLiteral("elements"), elements}}).toJson(), id, detailed));
    CHECK(detailed.outlines.size() == 1 && detailed.outlines[0].top == 18 && detailed.outlines[0].bottom == 6 &&
          detailed.outlines[0].traits.wall == WallMaterial::Stone && !detailed.vertices.isEmpty());

    QJsonObject noLandmark{{QStringLiteral("elements"), QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("node")},
        {QStringLiteral("tags"), QJsonObject{{QStringLiteral("name"), QStringLiteral("Ordinary building")}}}}}}};
    BuildingMesh ordinary;
    CHECK(decodeOsmLandmarkParts(QJsonDocument(noLandmark).toJson(), id, ordinary) && ordinary.outlines.isEmpty());

    BuildingSchema schema;
    schema.layer = "b";
    schema.height = "height";
    VectorTileWriter writer;
    writer.polygon({square(900, 900, 1200)}, {{"height", 12}});
    BuildingMesh base, merged;
    CHECK(decodeBuildings(writer.tile("b"), id, schema, base));
    mergeLandmarkBuildings(base, detailed, merged);
    CHECK(merged.outlines.size() == 2);
    BuildingMesh groundParts = detailed;
    groundParts.outlines[0].bottom = 0;
    mergeLandmarkBuildings(base, groundParts, merged);
    CHECK(merged.outlines.size() == 1 && merged.outlines[0].bottom == 0);
}

/** @brief Monuments : reconnaissance, emprises OSM, travées continues sur une courbe, couronnement. */
static void monuments() {
    // Position : le monument, pas ses voisins ni une construction basse.
    const auto known = [](double lat, double lon, double height) { const LandmarkSite* s = knownLandmark(lat * kDeg, lon * kDeg, height, 5000); return s ? s->kind : Landmark::None; };
    CHECK(known(48.8530, 2.3499, 35) == Landmark::Gothic && known(41.8902, 12.4922, 48) == Landmark::Arena && known(48.8583, 2.2945, 300) == Landmark::Iron);
    CHECK(known(-13.1633, -72.5456, 5) == Landmark::Ruin && known(39.9163, 116.3972, 5) == Landmark::Imperial && known(48.8604, 2.3385, 28) == Landmark::Palace && known(29.9792, 31.1342, 138) == Landmark::Pyramid);
    CHECK(known(47.0822, 2.3993, 37) == Landmark::Gothic && known(19.8876, 86.0945, 30) == Landmark::Khmer && known(40.5892, -4.1477, 20) == Landmark::Palace && !knownLandmark(47.0822 * kDeg, 2.3993 * kDeg, 9, 120));   // autres biens du patrimoine mondial ; une maison voisine n'en est pas un
    CHECK(known(48.8530, 2.3499, 4) == Landmark::None && known(48.8570, 2.3499, 35) == Landmark::None && known(0, 0, 50) == Landmark::None);

    // Une tour de cathédrale haute de 69 m, sans autre attribut que sa hauteur, n'est pas un immeuble de verre.
    const TileId id{15, 16598, 11300};   // loin des monuments connus
    const auto corners = [&](const QList<RingPoint>& ring, int from, int to) {
        QJsonArray g;
        for (int k = from; k <= to; ++k) {
            const RingPoint& p = ring[k % ring.size()];
            g.append(QJsonObject{{QStringLiteral("lon"), tileLon(id.x + p.x / 4096.0, id.z) / kDeg}, {QStringLiteral("lat"), tileLat(id.y + p.y / 4096.0, id.z) / kDeg}});
        }
        return g;
    };
    const auto decode = [&](const QJsonObject& tags, bool split, bool part, BuildingMesh& out) {   // relation dont le bord est en deux morceaux
        const QList<RingPoint> zone = square(700, 700, 1000), tower = square(1050, 1050, 80);
        QJsonArray members{QJsonObject{{QStringLiteral("type"), QStringLiteral("way")}, {QStringLiteral("role"), QStringLiteral("outer")}, {QStringLiteral("geometry"), corners(zone, 0, split ? 2 : 4)}}};
        if (split) members.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("way")}, {QStringLiteral("role"), QStringLiteral("outer")}, {QStringLiteral("geometry"), corners(zone, 2, 4)}});
        QJsonArray elements{QJsonObject{{QStringLiteral("type"), QStringLiteral("relation")}, {QStringLiteral("tags"), tags}, {QStringLiteral("members"), members}}};
        if (part) elements.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("way")}, {QStringLiteral("tags"), QJsonObject{{QStringLiteral("building:part"), QStringLiteral("yes")}, {QStringLiteral("height"), QStringLiteral("69")}}}, {QStringLiteral("geometry"), corners(tower, 0, 4)}});
        return decodeOsmLandmarkParts(QJsonDocument(QJsonObject{{QStringLiteral("elements"), elements}}).toJson(), id, out);
    };
    const auto styleOf = [](const BuildingMesh& m) { for (const BuildingVertex& v : m.vertices) if (v.look[0]) return FacadeStyle(v.look[0] - 1); return FacadeStyle::Count; };
    const auto named = [](const char* name, const char* key, const char* value, const char* key2 = "height", const char* value2 = "10") {
        return QJsonObject{{QStringLiteral("name"), QString::fromUtf8(name)}, {QString::fromUtf8(key), QString::fromUtf8(value)}, {QString::fromUtf8(key2), QString::fromUtf8(value2)}};
    };
    BuildingMesh m;
    CHECK(decode(named("Cathédrale Notre-Dame", "building", "cathedral"), true, true, m) && m.zones.size() == 1 && m.zones[0].ring.size() == 4 && m.outlines.size() == 1);
    CHECK(m.outlines[0].traits.landmark == Landmark::Gothic && styleOf(m) == FacadeStyle::Gothic);
    CHECK(decode(named("Église Saint-Paul", "building", "church"), false, true, m) && styleOf(m) == FacadeStyle::Church);   // sans date ni architecture : pas de gothique inventé
    CHECK(decode(named("Musée d'art moderne", "tourism", "museum"), false, true, m) && m.zones.isEmpty());
    CHECK(decode(named("Château fort", "historic", "castle", "castle_type", "defensive"), false, true, m) && styleOf(m) == FacadeStyle::Fortress);
    CHECK(decode(named("Grande Mosquée", "building", "mosque"), false, true, m) && styleOf(m) == FacadeStyle::Islamic);
    CHECK(decode(named("五重塔", "building", "pagoda"), false, true, m) && styleOf(m) == FacadeStyle::Pagoda);
    CHECK(decode(named("Temple de Mars", "building", "temple", "historic:civilization", "ancient_roman"), false, true, m) && styleOf(m) == FacadeStyle::Temple);

    CHECK(decode(named("Schloss Test", "building", "palace"), false, true, m) && styleOf(m) == FacadeStyle::Palace);
    CHECK(decode(named("Site ancien", "historic", "ruins"), false, true, m) && styleOf(m) == FacadeStyle::Ruin);
    CHECK(decode(named("Temple hindou", "building", "temple", "religion", "hindu"), false, true, m) && styleOf(m) == FacadeStyle::Khmer);
    CHECK(heritageOf(35.0 * kDeg, 135.7 * kDeg) == Heritage::Japan && heritageOf(37.58 * kDeg, 126.98 * kDeg) == Heritage::China && heritageOf(-13.2 * kDeg, -72.5 * kDeg) == Heritage::Andes && heritageOf(48.9 * kDeg, 2.3 * kDeg) == Heritage::Europe);

    // Formes : toute architecture, tout toit, tout contour. Jamais de nombre invalide, jamais plus haut que la carte sauf coupole ajoutée, ruine et pyramide sans mesure.
    const double perMetre = 1 / (metersPerPixel(15, tileLat(id.y + 0.5, 15), 1) / 4096);
    QList<QList<QList<RingPoint>>> plans{{square(2000, 2000, 20 * perMetre)}, {square(2000, 2000, 1.2 * perMetre)}, {{{2000, 2000}, {2000 + 60 * perMetre, 2000}, {2000 + 60 * perMetre, 2000 + 14 * perMetre}, {2000, 2000 + 14 * perMetre}}},
        {{{2000, 2000}, {2000 + 50 * perMetre, 2000}, {2000 + 50 * perMetre, 2000 + 12 * perMetre}, {2000 + 12 * perMetre, 2000 + 12 * perMetre}, {2000 + 12 * perMetre, 2000 + 40 * perMetre}, {2000, 2000 + 40 * perMetre}}}};
    QList<RingPoint> disc, court = square(2000 + 15 * perMetre, 2000 + 15 * perMetre, 30 * perMetre);
    for (int k = 0; k < 24; ++k) disc.append({2000 + 9 * perMetre * qCos(k * kPi / 12), 2000 + 9 * perMetre * qSin(k * kPi / 12)});
    std::reverse(court.begin(), court.end());
    plans.append({disc});
    plans.append({square(2000, 2000, 60 * perMetre), court});
    for (int kind = 1; kind <= int(Landmark::Duomo); ++kind)
        for (int form = 0; form <= int(RoofForm::Cupola); ++form)
            for (const auto& plan : plans)
                for (double high : {3.0, 5.0, 12.0, 70.0}) {
                    BuildingMesh in = m, out;   // seules la tuile et son origine servent
                    in.zones = {};
                    BuildingOutline o;
                    o.rings = plan;
                    o.top = high;
                    o.uncertainty = 1;
                    o.traits.landmark = Landmark(kind);
                    o.traits.form = RoofForm(form);
                    in.outlines = {o};
                    rebuildBuildings(in, {}, {}, out);
                    float peak = 0;
                    bool sane = !out.vertices.isEmpty() && out.vertices.size() % 3 == 0 && out.vertices.size() < 60000;
                    for (const BuildingVertex& v : out.vertices) { sane = sane && qIsFinite(v.pos[0]) && qIsFinite(v.height) && qIsFinite(v.cell[0]) && qIsFinite(v.cell[1]) && qAbs(v.pos[0]) < 1e5f; peak = qMax(peak, v.height); }
                    const bool free = kind == int(Landmark::Ruin) || kind == int(Landmark::Pyramid) || kind == int(Landmark::Islamic) || kind >= int(Landmark::Basilica);
                    if (!(sane && peak > 1 && (free || peak < high * 1.35 + 1.5))) say(QStringLiteral("forme %1, toit %2, hauteur %3 : sommet %4").arg(kind).arg(form).arg(high).arg(double(peak)));
                    CHECK(sane && peak > 1 && (free || peak < high * 1.35 + 1.5));
                }

    // Coupoles connues : posée une seule fois sur une nef abaissée, à la place des tranches de la carte ; rien sans église.
    {
        const TileId tile{15, int(lonToTile(11.25694 * kDeg, 15)), int(latToTile(43.77313 * kDeg, 15))};
        const double cx = (lonToTile(11.25694 * kDeg, 15) - tile.x) * 4096, cy = (latToTile(43.77313 * kDeg, 15) - tile.y) * 4096, one = 1 / (metersPerPixel(15, 43.77313 * kDeg, 1) / 4096);
        const auto place = [&](double x, double y) { return RingPoint{std::round(cx + x * one), std::round(cy + y * one)}; };
        const QList<RingPoint> church{place(-110, -20), place(-28, -20), place(-28, -45), place(28, -45), place(28, 45), place(-28, 45), place(-28, 20), place(-110, 20)};
        BuildingSchema names;
        names.layer = "b"; names.height = "h"; names.minHeight = "m";
        for (bool sliced : {false, true}) {
            VectorTileWriter writer;
            writer.polygon({church}, {{"h", 114}});
            if (sliced) writer.polygon({{place(-20, -20), place(20, -20), place(20, 20), place(-20, 20)}}, {{"h", 90}, {"m", 50}});
            BuildingMesh florence, again;
            CHECK(decodeBuildings(writer.tile("b"), tile, names, florence) && florence.outlines.size() == 2);
            CHECK(florence.outlines[0].top < 45 && florence.outlines[1].traits.added && florence.outlines[1].top > 114);
            mergeLandmarkBuildings(florence, BuildingMesh(), again);
            CHECK(again.outlines.size() == 2);
        }
        VectorTileWriter empty;
        empty.polygon({{place(70, 60), place(80, 60), place(80, 70), place(70, 70)}}, {{"h", 9}});
        BuildingMesh none;
        CHECK(decodeBuildings(empty.tile("b"), tile, names, none) && none.outlines.size() == 1);
    }

    // Sans partie détaillée, le monument donne son aspect au volume de base, et à lui seul. Contour : une ellipse de 188 m sur 156 m.
    const double unit = metersPerPixel(15, tileLat(id.y + 0.5, 15), 1) / 4096;
    QList<RingPoint> oval;
    for (int k = 0; k < 90; ++k) oval.append({std::round(1200 + 94 / unit * qCos(k * kPi / 45)), std::round(1200 + 78 / unit * qSin(k * kPi / 45))});
    VectorTileWriter w;
    w.polygon({oval}, {{"hauteur", 48}});
    w.polygon({square(2500, 2500, 100)}, {{"hauteur", 12}});
    BuildingSchema schema;
    schema.layer = "b"; schema.height = "hauteur";
    BuildingMesh base, merged;
    CHECK(decodeBuildings(w.tile("b"), id, schema, base) && base.outlines.size() == 2);
    CHECK(decode(named("Colosseo", "historic", "monument", "name:en", "Colosseum"), true, false, m) && m.outlines.isEmpty() && m.zones.size() == 1);
    mergeLandmarkBuildings(base, m, merged);
    CHECK(merged.outlines.size() == 2 && merged.outlines[0].traits.landmark == Landmark::Arena && merged.outlines[1].traits.landmark == Landmark::None);
    // Arcades continues : aucune travée coupée, aucun mur aveugle, quatre niveaux ; deux murs voisins ont la même orientation à leur joint.
    float most = 0;
    int walls = 0;
    for (qsizetype i = 0; i + 5 < merged.vertices.size(); i += 6) {
        const BuildingVertex* const v = &merged.vertices[i];
        if (v->index != 0 || !v->look[0]) { if (!v->look[0]) i -= 3; continue; }
        CHECK(v->look[1] == 4 && !(v->look[3] & BlankFacade) && v[1].cell[0] > v[0].cell[0]);
        for (qsizetype j = 0; j + 5 < merged.vertices.size(); ++j) {
            const BuildingVertex& o = merged.vertices[j];
            if (o.index == 0 && o.look[0] && o.pos[0] == v[1].pos[0] && o.pos[1] == v[1].pos[1]) CHECK(qAbs(o.normal[0] - v[1].normal[0]) <= 1 && qAbs(o.normal[1] - v[1].normal[1]) <= 1);
        }
        most = qMax(most, v[1].cell[0]);
        ++walls;
    }
    // Creux : vu du dessus, le milieu est au niveau de l'arène et non du dernier étage.
    float middle = 0;
    for (const BuildingVertex& v : std::as_const(merged.vertices))
        if (v.index == 0 && !v.look[0] && v.normal[2] == 127) middle = v.height;
    CHECK(middle > 0 && middle < 3);
    CHECK(walls == 90 && qFabs(most - std::round(most)) < 0.01f && most > 75 && most < 90);
}

/** @brief Monuments et ponts ajourés : géométrie saine, passages vraiment ouverts, place, remplacement des volumes pleins. */
static void openModels() {
    using Triangle = const ModelVertex*;
    // Triangles pleins coupés par un segment, hors treillis : zéro si le regard passe.
    const auto hits = [](const QList<ModelVertex>& m, Vec3d a, Vec3d b) {
        int n = 0;
        const Vec3d d = b - a;
        for (qsizetype i = 0; i + 2 < m.size(); i += 3) {
            Triangle t = &m[i];
            if (t->look[3] & LatticeFacade) continue;
            const Vec3d p{t[0].x, t[0].y, t[0].h}, e1 = Vec3d{t[1].x, t[1].y, t[1].h} - p, e2 = Vec3d{t[2].x, t[2].y, t[2].h} - p, h = cross(d, e2);
            const double det = dot(e1, h);
            if (qAbs(det) < 1e-12) continue;
            const Vec3d s = a - p, q = cross(s, e1);
            const double u = dot(s, h) / det, v = dot(d, q) / det, w = dot(e2, q) / det;
            n += u >= 0 && v >= 0 && u + v <= 1 && w >= 0 && w <= 1;
        }
        return n;
    };
    const auto find = [](const char* name) -> const ModelSite& { for (const ModelSite& s : modelSites()) if (QByteArray(s.name) == QByteArray(name)) return s; return modelSites().first(); };
    for (const ModelSite& s : modelSites()) {
        QList<ModelVertex> m;
        s.build(m);
        bool sane = !m.isEmpty() && m.size() % 3 == 0 && m.size() < (s.posts ? 400000 : 200000);
        double top = 0;
        for (const ModelVertex& v : m) {
            const double n = v.nx * v.nx + v.ny * v.ny + v.nh * v.nh;
            sane = sane && qIsFinite(v.x) && qIsFinite(v.y) && qIsFinite(v.h) && qIsFinite(double(v.cell[0])) && qIsFinite(double(v.cell[1])) && qAbs(n - 1) < 1e-6 && v.look[0] > 0 && v.h > -8.5;
            sane = sane && qAbs(v.x) < s.width / 2 + 30 && qAbs(v.y) < s.length / 2 + 60;
            top = qMax(top, v.h);
        }
        if (!sane || qAbs(top - s.top) > 0.03 * s.top + 1) say(QStringLiteral("%1 : %2 sommets, haut de %3 m").arg(QString::fromUtf8(s.name)).arg(int(m.size())).arg(top));
        CHECK(sane && qAbs(top - s.top) <= 0.03 * s.top + 1);
    }
    // Arc de l'Étoile : on passe sous les deux voûtes, pas à travers les massifs ni l'attique.
    QList<ModelVertex> arc, tower, gard;
    find("Arc de triomphe de l'Étoile").build(arc);
    CHECK(hits(arc, {0.1, -60, 2}, {0.1, 60, 2}) == 0 && hits(arc, {0.1, -60, 27}, {0.1, 60, 27}) == 0 && hits(arc, {-60, 0.1, 2}, {60, 0.1, 2}) == 0 && hits(arc, {-60, 0.1, 17}, {60, 0.1, 17}) == 0);
    CHECK(hits(arc, {15, -60, 12}, {15, 60, 12}) >= 2 && hits(arc, {0.1, -60, 33}, {0.1, 60, 33}) >= 2 && hits(arc, {-60, 0.1, 24}, {60, 0.1, 24}) >= 2 && hits(arc, {15, 9, 100}, {15, 9, 10}) >= 1);
    // Tour Eiffel : le vide sous les arcs, et rien de plein à travers un pilier hormis ses arêtes.
    find("Tour Eiffel").build(tower);
    CHECK(hits(tower, {0.3, -90, 20}, {0.3, 90, 20}) == 0 && hits(tower, {-90, 0.3, 30}, {90, 0.3, 30}) == 0 && hits(tower, {-50, -90, 9}, {-50, -20, 9}) == 0 && hits(tower, {0.7, 0.4, 330}, {0.7, 0.4, 200}) > 0);
    find("Pont du Gard").build(gard);
    CHECK(hits(gard, {-20, 8 - 142.35 / 12, 5}, {20, 8 - 142.35 / 12, 5}) == 0 && hits(gard, {-20, 0, 30}, {20, 0, 30}) == 0 && hits(gard, {-20, 0, 45}, {20, 0, 45}) == 0 && hits(gard, {-20, 0, 40.9}, {20, 0, 40.9}) > 0);

    // Patrimoine mondial : les vides qui font le monument sont ouverts, la matière est là où il faut.
    QList<ModelVertex> gate, stones, tower2, temple, bridge;
    find("Torii d'Itsukushima").build(gate);
    CHECK(hits(gate, {0.1, -20, 5}, {0.1, 20, 5}) == 0 && hits(gate, {5.45, -20, 5}, {5.45, 20, 5}) >= 2 && hits(gate, {0.1, 0.1, 30}, {0.1, 0.1, 14}) >= 1);
    find("Stonehenge").build(stones);
    const auto ring = [](double stone, double r, double h) { const double a = kPi / 2 - (stone - 0.5) * 2 * kPi / 30; return Vec3d{r * qCos(a), r * qSin(a), h}; };
    CHECK(hits(stones, ring(0.5, 13, 2), ring(0.5, 18, 2)) == 0 && hits(stones, ring(0.5, 13, 4.5), ring(0.5, 18, 4.5)) >= 2);   // entre les pierres 30 et 1 : on passe, sous un linteau
    CHECK(hits(stones, ring(1, 14, 2), ring(1, 17, 2)) >= 2 && hits(stones, ring(13, 14, 2), ring(13, 17, 2)) == 0);   // pierre 1 debout, pierre 13 disparue
    find("Tour de Pise").build(tower2);
    double least[2] = {1e9, 1e9}, last[2] = {-1e9, -1e9};   // étendue au pied, puis au sommet
    for (const ModelVertex& v : std::as_const(tower2)) { const int k = v.h > 54 ? 1 : v.h > -1 && v.h < 2 ? 0 : -1; if (k >= 0) { least[k] = qMin(least[k], v.y); last[k] = qMax(last[k], v.y); } }
    CHECK(qAbs((least[1] + last[1] - least[0] - last[0]) / 2 - 3.8) < 0.3 && find("Tour de Pise").bearing == 180);   // environ 3,9 m de dévers, vers le sud
    find("Parthénon").build(temple);
    CHECK(hits(temple, {0.3, 0.3, 60}, {0.3, 0.3, 3}) == 0 && hits(temple, {-30, 33.7 / 16 * 1.0, 6}, {-12, 33.7 / 16 * 1.0, 6}) == 0);   // pas de toit ; jour entre deux colonnes
    find("Vieux pont de Mostar").build(bridge);
    CHECK(hits(bridge, {-10, 0.2, 12}, {10, 0.2, 12}) == 0 && hits(bridge, {-10, 0.2, 19.3}, {10, 0.2, 19.3}) >= 2);
    QList<ModelVertex> mont;
    find("Mont-Saint-Michel").build(mont);
    double peak = 0, off = 0;
    for (const ModelVertex& v : std::as_const(mont)) if (v.h > peak) { peak = v.h; off = qHypot(v.x, v.y); }
    CHECK(qAbs(peak - 151.6) < 0.2 && off < 1.5);   // l'archange, à l'aplomb de la croisée
    CHECK(hits(mont, {0.3, -300, 130}, {0.3, 300, 130}) >= 2 && hits(mont, {-300, 0.3, 50}, {300, 0.3, 50}) >= 2 && hits(mont, {-160, 0.3, 90}, {-60, 0.3, 90}) == 0);
    QList<ModelVertex> palace;
    find("Potala").build(palace);
    CHECK(hits(palace, {0, -200, 85}, {0, 200, 85}) >= 2 && hits(palace, {-200, 9.7, 106.5}, {200, 9.7, 106.5}) >= 2 && hits(palace, {70, -200, 108}, {70, 200, 108}) == 0);   // le palais Rouge domine le palais Blanc
    QList<ModelVertex> giza, petra, wall;
    find("Grande pyramide de Gizeh").build(giza);
    find("Trésor de Pétra").build(petra);
    find("Grande Muraille de Mutianyu").build(wall);
    const auto bounds = [](const QList<ModelVertex>& m, int axis) {
        double low = 1e9, high = -1e9;
        for (const ModelVertex& v : m) { const double p = axis == 0 ? v.x : axis == 1 ? v.y : v.h; low = qMin(low, p); high = qMax(high, p); }
        return qMakePair(low, high);
    };
    CHECK(qAbs(bounds(giza, 0).first + bounds(giza, 0).second) < 0.1 && qAbs(bounds(giza, 2).second - 138.8) < 0.1);
    CHECK(bounds(petra, 0).second - bounds(petra, 0).first > 30 && qAbs(bounds(petra, 2).second - 39.5) < 0.1);
    CHECK(bounds(wall, 1).second - bounds(wall, 1).first > 1700 && qAbs(bounds(wall, 2).second - 14.7) < 0.3);   // de la tour 1 à la tour 23
    const ModelSite& muraille = find("Grande Muraille de Mutianyu");
    bool held = muraille.posts != nullptr;
    for (const ModelVertex& v : wall) held = held && v.post >= 0 && v.post < muraille.posts().size() && qHypot(v.x - muraille.posts()[v.post][0], v.y - muraille.posts()[v.post][1]) < 24;
    CHECK(held);   // chaque sommet suit un point d'appui voisin
    for (const ModelSite& s : modelSites()) {   // chaque ouvrage apparaît dans sa tuile, même vide, une seule fois
        const TileId t{15, int(lonToTile(s.lon * kDeg, 15)), int(latToTile(s.lat * kDeg, 15))};
        BuildingMesh alone;
        CHECK(decodeBuildings({}, t, BuildingSchema(), alone) && alone.onlyModels && !alone.outlines.isEmpty() && alone.vertices.size() > 500);
        for (qsizetype k = 0; k < modelSites().size(); ++k) if (&modelSites()[k] == &s) { int seen = 0; for (const BuildingOutline& o : std::as_const(alone.outlines)) seen += o.traits.model == k + 1; CHECK(seen == 1); }
    }

    // Dans une tuile : la boîte de la carte laisse la place au modèle, le voisin reste ; refaire l'opération ne change rien.
    const auto tileOf = [&](const ModelSite& s) { return TileId{15, int(lonToTile(s.lon * kDeg, 15)), int(latToTile(s.lat * kDeg, 15))}; };
    const ModelSite& eiffel = find("Tour Eiffel");
    const TileId id = tileOf(eiffel);
    const double x = (lonToTile(eiffel.lon * kDeg, 15) - id.x) * 4096, y = (latToTile(eiffel.lat * kDeg, 15) - id.y) * 4096, one = 1 / metersPerPixel(15, eiffel.lat * kDeg, 4096);
    VectorTileWriter w;
    w.polygon({square(std::round(x - 62 * one), std::round(y - 62 * one), std::round(124 * one))}, {{"h", 324}});
    w.polygon({square(std::round(x - 170 * one), std::round(y), std::round(20 * one))}, {{"h", 12}});
    BuildingSchema schema;
    schema.layer = "b"; schema.height = "h";
    BuildingMesh m, again;
    CHECK(decodeBuildings(w.tile("b"), id, schema, m) && m.outlines.size() == 2 && m.outlines[0].top == 12 && m.outlines[1].traits.model > 0 && !m.onlyModels);
    mergeLandmarkBuildings(m, BuildingMesh(), again);
    CHECK(again.outlines.size() == 2 && again.vertices.size() == m.vertices.size() && again.feet.size() == 2);
    int open = 0;
    for (const BuildingVertex& v : std::as_const(m.vertices)) open += v.index > 0.5f && (v.look[3] & LatticeFacade);
    CHECK(open > 3000);
    // Tuile vide sous un pont : il est là, et signalé comme seul ; ailleurs, rien n'est inventé.
    CHECK(decodeBuildings({}, tileOf(find("Golden Gate")), schema, m) && m.outlines.size() == 1 && m.onlyModels && !m.vertices.isEmpty());
    CHECK(decodeBuildings({}, {15, 100, 12000}, schema, m) && m.outlines.isEmpty() && !m.onlyModels);
    // Le nord du modèle est au nord : le bout y > 0 du Golden Gate est plus près du pôle.
    CHECK(decodeBuildings({}, tileOf(find("Golden Gate")), schema, m));
    double north = -1e9, south = 1e9;
    for (const BuildingVertex& v : std::as_const(m.vertices)) { const double p = double(v.pos[2]); north = qMax(north, p); south = qMin(south, p); }
    CHECK(m.feet[0].lat[3] > m.feet[0].lat[0] && north > 780 && south < -780 && north - south < 2000);

    // Arc quelconque de la BD TOPO : un volume percé.
    const TileId place{15, 17020, 11360};
    const double unit = 1 / metersPerPixel(15, tileLat(place.y + 0.5, 15), 4096);
    VectorTileWriter a;
    a.polygon({{{1000, 1000}, {std::round(1000 + 18 * unit), 1000}, {std::round(1000 + 18 * unit), std::round(1000 + 7 * unit)}, {1000, std::round(1000 + 7 * unit)}}}, {{"h", 17}, {"n", 0, "Arc de triomphe"}});
    schema.nature = "n";
    CHECK(decodeBuildings(a.tile("b"), place, schema, m) && m.outlines.size() == 1 && m.outlines[0].traits.arch && m.vertices.size() > 1000);

    // Correction des places : une valeur absurde est refusée. Les places d'origine sont remises.
    const double lat = find("Golden Gate").lat, lon = find("Golden Gate").lon, cap = find("Golden Gate").bearing;
    CHECK(placeModels("{\"Golden Gate\": {\"cap\": -7}, \"Tour Eiffel\": {\"lat\": 400}, \"inconnu\": {\"lat\": 1}}") == 1 && find("Golden Gate").bearing == -7 && find("Tour Eiffel").lat < 49);
    CHECK(placeModels("pas du JSON") == 0);
    placeModels(QJsonDocument(QJsonObject{{QStringLiteral("Golden Gate"), QJsonObject{{QStringLiteral("lat"), lat}, {QStringLiteral("lon"), lon}, {QStringLiteral("cap"), cap}}}}).toJson());
}

/** @brief Teste la reconstruction des toits, sur des bâtiments dont la forme est connue. */
static void roofs() {
    const TileId id{15, 17020, 11360};
    const double meters = metersPerPixel(15, tileLat(id.y + 0.5, 15), 1), unit = meters / 4096;
    BuildingSchema schema;
    schema.layer = "b";
    schema.height = "hauteur";
    const AerialScene s(meters, 5, 0);
    VectorTileWriter w;
    QList<int> which;
    for (int i = 0; i < int(s.houses.size()); ++i)
        if (s.houses[i].mapped) { w.polygon({s.houses[i].ring(meters)}, {{"hauteur", s.houses[i].wall}}); which.append(i); }
    // Terrain en pente de 12 % vers l'est, et carte décalée de 0,6 m : les deux défauts courants.
    RoofSurvey survey;
    survey.heights = s.canopy;
    survey.ground.size = 256;
    survey.ground.known = QList<float>(256 * 256, 1.f);
    const auto soil = [&](double x) { return 300 + 0.12 * x; };
    for (int i = 0; i < 256 * 256; ++i) survey.ground.heights.append(float(soil((i % 256 + 0.5) / 256 * meters)));
    BuildingMesh m;
    CHECK(decodeBuildings(w.tile("b"), id, schema, m));
    // La surface réelle est horizontale au faîte : le LiDAR donne la hauteur au-dessus d'un sol qui monte.
    for (int y = 0; y < s.n; ++y)
        for (int x = 0; x < s.n; ++x) {
            const double px = (x + 0.5) / s.n * meters;
            for (int k : which) {
                const AerialScene::House& h = s.houses[k];
                const double z = std::hypot(h.x - px, h.y - (y + 0.5) / s.n * meters) < h.length ? h.at(px + 0.6, (y + 0.5) / s.n * meters) : -1;
                if (z > 0) survey.heights.heights[qsizetype(y) * s.n + x] = float(z + soil(h.x) - soil(px));
            }
        }
    const int flat = int(m.vertices.size());
    const int raised = raiseRoofs(m, survey);
    double error = 0, simple = 0;
    int points = 0, faces = 0;
    for (int k = 0; k < int(m.outlines.size()); ++k) {
        const AerialScene::House& h = s.houses[which[k]];
        const BuildingOutline& o = m.outlines[k];
        if (!o.roof) continue;
        faces += h.roof == AerialScene::Dome ? 0 : int(o.roof->faces.size());
        CHECK(o.roof->walls.size() == 4 && o.uncertainty < 1);
        double foot = 1e9;
        for (const RingPoint& p : o.rings.first()) foot = qMin(foot, soil(p.x * unit));
        for (int a = 2; a < 19; ++a)
            for (int b = 2; b < 19; ++b) {
                const double u = (a / 20.0 - 0.5) * h.length, v = (b / 20.0 - 0.5) * h.width;
                const double x = h.x + u * std::cos(h.angle) - v * std::sin(h.angle), y = h.y + u * std::sin(h.angle) + v * std::cos(h.angle);
                const double z = roofAt(*o.roof, x / unit, y / unit), real = h.at(x + 0.6, y);
                if (z < 0 || real < 0) continue;
                error += qFabs(z + foot - real - soil(h.x));
                simple += qFabs(h.wall + foot - real - soil(h.x));
                ++points;
            }
    }
    say(QStringLiteral("Toits : %1 sur %2 reconstruits, écart moyen %3 m contre %4 m à plat, %5 faces par bâtiment").arg(raised).arg(m.outlines.size())
            .arg(error / points, 0, 'f', 2).arg(simple / points, 0, 'f', 2).arg(double(faces) / raised, 0, 'f', 1));
    CHECK(raised >= int(m.outlines.size()) - 2 && error / points < 0.15 && simple / points > 0.8);
    CHECK(double(faces) / raised < 12);   // des pans, pas un nuage de facettes
    CHECK(int(m.vertices.size()) > flat && m.first.last() == int(m.vertices.size()) && m.vertices.size() % 3 == 0);
    bool sound = true;
    for (const BuildingVertex& v : std::as_const(m.vertices)) sound &= qIsFinite(v.height) && v.height > -5 && v.height < 40 && qIsFinite(v.pos[0]);
    CHECK(sound);

    // Les photos de rue s'ajoutent sans perdre le toit.
    BuildingFix fix;
    fix.top = 5;
    fix.photos.append(BuildingFix::Photo{1, 0});
    BuildingMesh again;
    rebuildBuildings(m, {fix}, {}, again);
    CHECK(again.outlines[0].roof && again.vertices.size() == m.vertices.size());

    // Bâtiment en T à deux niveaux, avec cheminée ; puis caché par des arbres ; puis démoli.
    const auto survey2 = [&](const auto& height) {
        RoofSurvey r;
        r.heights.size = 1024;
        r.heights.known = QList<float>(1024 * 1024, 1.f);
        r.heights.heights = QList<float>(1024 * 1024, 0.f);
        for (int y = 200; y < 330; ++y) for (int x = 200; x < 330; ++x) r.heights.heights[y * 1024 + x] = float(height((x + 0.5) * 4, (y + 0.5) * 4));
        return r;
    };
    VectorTileWriter t;
    t.polygon({{{900, 900}, {1100, 900}, {1100, 960}, {1030, 960}, {1030, 1060}, {970, 1060}, {970, 960}, {900, 960}}}, {{"hauteur", 8}});
    quint32 seed = 7;
    const auto any = [&] { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0; };
    CHECK(decodeBuildings(t.tile("b"), id, schema, m));
    CHECK(raiseRoofs(m, survey2([&](double x, double y) {
        if (x > 940 && x < 946 && y > 925 && y < 931) return 13.0;
        return y < 960 ? 8 + (30 - qFabs(y - 930)) * unit * 0.8 : 5.0 + 0.1 * any();
    })) == 1);
    const RoofShape& tee = *m.outlines[0].roof;
    CHECK(qFabs(roofAt(tee, 1000, 1020) - 5.05) < 0.2 && qFabs(roofAt(tee, 1050, 930) - 8 - 24 * unit) < 0.3 && roofAt(tee, 943, 928) < 8.5 + 24 * unit && tee.faces.size() < 20);
    CHECK(decodeBuildings(t.tile("b"), id, schema, m));
    CHECK(raiseRoofs(m, survey2([&](double, double) { return 6 + 8 * any(); })) == 0 && !m.outlines[0].roof);
    CHECK(raiseRoofs(m, survey2([&](double, double) { return 0.1 * any(); })) == 0);
    CHECK(raiseRoofs(m, {}) == 0);
}

/** @brief Teste le choix des façades, leur découpage en travées et leurs textures. */
static void facades() {
    // Attributs de la BD TOPO et codes des fichiers fonciers.
    CHECK(buildingUse("Résidentiel", "Eglise") == BuildingUse::Religious && buildingUse("Agricole", "Indifférenciée") == BuildingUse::Farm && buildingUse("", "") == BuildingUse::Unknown);
    CHECK(wallMaterial("40") == WallMaterial::Brick && wallMaterial("01") == WallMaterial::Stone && wallMaterial("00") == WallMaterial::Unknown && roofMaterial("20") == RoofMaterial::Slate && roofMaterial("") == RoofMaterial::Unknown);

    // Le lieu, puis l'usage, le matériau et la date.
    const auto part = [](const BuildingTraits& t, double lat, double lon, double area, double height, std::initializer_list<FacadeStyle> wanted) {
        int n = 0;
        for (quint32 i = 0; i < 400; ++i) for (FacadeStyle w : wanted) n += chooseFacade(t, lat * kDeg, lon * kDeg, area, height, i * 7919u + 3u).style == w;
        return n / 400.0;
    };
    using S = FacadeStyle;
    BuildingTraits any, home;
    home.use = BuildingUse::Home;
    CHECK(part(home, 48.87, 2.34, 250, 19, {S::Haussmann}) > 0.6 && part(home, 48.87, 2.34, 250, 19, {S::Clapboard, S::JapanFlats, S::Brownstone, S::HalfTimber}) == 0);
    CHECK(part(home, 50.63, 3.06, 90, 6, {S::Brick}) > 0.7 && part(home, 48.58, 7.75, 90, 6, {S::HalfTimber}) > 0.25 && part(home, 43.6, 4.9, 90, 6, {S::Shutters, S::Stone}) == 1);
    CHECK(part(any, 42.2, -71.2, 120, 6, {S::Clapboard, S::Brick}) == 1 && part(any, 35.66, 139.6, 90, 6, {S::JapanHouse}) == 1);
    BuildingTraits t = home;
    t.year = 1968;
    CHECK(part(t, 48.87, 2.34, 400, 28, {S::Concrete}) == 1);
    t = home;
    t.wall = WallMaterial::Brick;
    CHECK(part(t, 47.0, 2.5, 100, 6, {S::Brick}) == 1);
    t = {};
    t.use = BuildingUse::Religious;
    CHECK(part(t, 48.87, 2.34, 800, 20, {S::Church}) == 1);
    t.color[0] = 10; t.color[1] = 200; t.color[2] = 30;
    CHECK(chooseFacade(t, 0.8, 0, 100, 6, 1).wall[1] == 200);
    for (int s = 0; s < 3000; ++s) {   // jamais de valeur hors bornes, où que ce soit
        t = {};
        t.use = BuildingUse(s % 10);
        const FacadeLook f = chooseFacade(t, (-80 + s % 161) * kDeg, (-180 + (s * 37) % 360) * kDeg, 10 + s, 1 + s % 300, quint32(s));
        CHECK(int(f.style) < int(S::Count) && f.storeys >= 1 && f.storeys <= 250);
    }

    // Mur : travées entières, étages sur la hauteur, mitoyen sans fenêtre, porte sur un seul mur.
    const TileId id{15, 16597, 11272};
    const double unit = metersPerPixel(15, tileLat(id.y + 0.5, 15), 1) / 4096;
    const double w = std::round(12 / unit), d = std::round(10 / unit);
    VectorTileWriter tile;
    for (double x : {1000.0, 1000.0 + w}) tile.polygon({{{x, 1000}, {x + w, 1000}, {x + w, 1000 + d}, {x, 1000 + d}}}, {{"hauteur", x > 1000 ? 25.0 : 19.0, nullptr}, {"usage_1", 0, "Résidentiel"}, {"date_d_apparition", 0, "1890-01-01"}});
    BuildingSchema schema;
    schema.layer = "b"; schema.height = "hauteur"; schema.usage = "usage_1"; schema.year = "date_d_apparition";
    BuildingMesh m;
    CHECK(decodeBuildings(tile.tile("b"), id, schema, m) && m.outlines.size() == 2 && m.outlines[0].traits.year == 1890 && m.outlines[0].traits.use == BuildingUse::Home);
    int blank = 0, doors = 0, walls = 0;
    for (qsizetype i = 0; i + 5 < m.vertices.size(); ++i) {
        const BuildingVertex& v = m.vertices[i];
        if (!v.look[0]) { CHECK(v.normal[2] > 100); continue; }
        CHECK(v.look[1] >= 1 && v.look[2] >= 1 && v.cell[0] >= 0 && v.cell[0] <= float(v.look[2]) + ((v.look[3] & BlankFacade) ? 0.6f : 0.01f));
        if (v.height > 1) CHECK(qFabs(v.cell[1] - float(v.look[1])) < 0.01f);
        ++walls;
        blank += (v.look[3] & BlankFacade) != 0;
        doors += (v.look[3] & DoorFacade) != 0;
    }
    CHECK(walls >= 40 && blank == 12 && doors == 12);   // six sommets par mur : un mur mitoyen et une porte par bâtiment

    const auto isMasonry = [](S s) { return s == S::Arena || s == S::Temple || s == S::Fortress || s == S::Iron || s == S::Ruin || s == S::Pyramid || s == S::Khmer; };   // monuments sans vitrage

    // Textures : raccord d'une travée à l'autre, relief dans ses bornes, vitres là où il en faut.
    for (int s = 0; s < int(S::Count); ++s) {
        const FacadeCell a = paintFacade(S(s), UpperBay), b = paintFacade(S(s), BlankWall);
        CHECK(a.color.size() == kFacadeCell * kFacadeCell * 4 && a.shape.size() == a.color.size());
        double glass = 0, none = 0, seam = 0, inside = 0;
        for (int y = 0; y < kFacadeCell; ++y) {
            const auto at = [&](int x) { return int(uchar(b.color.constData()[(y * kFacadeCell + x) * 4 + 1])); };
            seam += qAbs(at(0) - at(kFacadeCell - 1));
            inside += qAbs(at(100) - at(101)) + qAbs(at(30) - at(31)) + qAbs(at(200) - at(201));
            for (int x = 0; x < kFacadeCell; ++x) { glass += uchar(a.shape.constData()[(y * kFacadeCell + x) * 4 + 2]) / 255.0; none += uchar(b.shape.constData()[(y * kFacadeCell + x) * 4 + 2]); }
        }
        glass /= kFacadeCell * kFacadeCell;
        if ((glass <= 0.02 && !isMasonry(S(s))) || seam >= inside + 40.0 * kFacadeCell) say(QStringLiteral("%1 : vitres %2, raccord %3 contre %4").arg(QString::fromUtf8(facadeModel(S(s)).name)).arg(glass).arg(seam).arg(inside));
        CHECK(none == 0 && (S(s) == S::Shop || isMasonry(S(s)) || glass > 0.02) && glass < 0.95 && seam < inside + 40.0 * kFacadeCell);
    }
}

/** @brief Teste les quais, les phares et leurs feux, sans carte graphique. */
static void harbours() {
    // Un ponton et une darse de la carte mondiale ; un trottoir ne doit rien donner.
    const TileId id{14, 8299, 5636};
    VectorTileWriter w;
    w.polygon({square(1000, 1000, 40)}, {{"class", 0, "pier"}});
    w.polygon({square(2000, 1000, 40)}, {{"class", 0, "path"}});
    w.line({{500, 3000}, {900, 3000}}, {{"class", 0, "pier"}});
    QList<BuildingOutline> list;
    readQuays(w.tile("transportation"), id, 4096, list);
    CHECK(list.size() == 2);
    for (const BuildingOutline& o : list) CHECK(Quay(o.traits.quay) == Quay::Pier && o.top > 1 && o.top < 4);

    // Le tablier d'un quai reste dans son contour, à la hauteur annoncée, aux défenses près.
    const QList<RingPoint> plan{{0, 0}, {60, 0}, {60, 8}, {0, 8}};
    for (const Quay kind : {Quay::Pier, Quay::Mole}) {
        QList<ModelVertex> out;
        buildQuay(plan, kind, out);
        CHECK(!out.isEmpty() && out.size() % 3 == 0 && out.size() < 40000);
        bool inside = true;
        for (const ModelVertex& v : out) inside = inside && v.x > -1.5 && v.x < 61.5 && v.y > -9.5 && v.y < 9.5 && v.h < 5;
        CHECK(inside);
    }

    // Chaque phare a sa lampe dans la tour, et un faisceau qui fait un tour complet en un nombre entier de groupes.
    CHECK(knownBeacons().size() == lighthouseSites().size() && knownBeacons().size() >= 30);
    for (const TowerKind kind : {TowerKind::Round, TowerKind::Octagon, TowerKind::Rock, TowerKind::Spiral, TowerKind::Bands, TowerKind::Square, TowerKind::Cordouan}) {
        TowerPlan p;
        p.kind = kind;
        p.height = 40;
        QList<ModelVertex> out;
        buildLighthouse(out, p);
        double top = 0;
        for (const ModelVertex& v : out) top = qMax(top, double(v.h));
        CHECK(out.size() % 3 == 0 && qAbs(top - 40) < 1.5 && lampHeight(p) > 28 && lampHeight(p) < 40);
    }
    for (const Beacon& b : knownBeacons()) {
        float angles[8];
        const int n = beamAngles(b, angles);
        CHECK(n >= 1 && n <= 8 && b.period > 0 && b.lamp > 3 && b.lamp < 90 && qAbs(b.lat) < 90 && qAbs(b.lon) <= 180);
        const double turn = qAbs(beamTurn(b, b.period * 0.13) - beamTurn(b, 0));   // une fraction de tour : un tour entier redonnerait le même angle
        CHECK(turn > 0.01);   // le faisceau tourne
    }
}

/**
 * @brief Lance les tests.
 *
 * @details Teste le décodage, puis le rendu si Vulkan 1.3 est disponible : bâtiments demandés seulement de près, source de
 * secours, relief de surface, position sur le sol, photo sur les toits et effets de qualité d'image.
 *
 * @param argc nombre d'arguments
 * @param argv arguments : dossier des shaders
 * @return 0 si tout passe, 77 sans Vulkan 1.3
 */
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    decoding();
    osmLandmarks();
    monuments();
    openModels();
    harbours();
    roofs();
    facades();
    if (args.size() < 2) return 2;
    vk::Context vk;
    GlobeRenderer r;
    QString error;
    if (!headless::open(vk, error)) { say(error); return failures() ? report() : 77; }
    if (!r.init(vk, args[1], nullptr, error)) { say(error); return 1; }
    constexpr int kSize = 128;

    // Un relief à 500 m, une source nationale et une source mondiale au niveau 14.
    QList<LayerDesc> layers(3);
    layers[0].type = LayerType::Elevation;
    layers[0].maxLevel = 15;
    layers[1].type = layers[2].type = LayerType::Buildings;
    layers[1].minLevel = layers[2].minLevel = 15;
    layers[2].tileLevel = 14;
    r.setLayers(layers);
    r.settings.atmosphere = r.settings.stars = false;
    r.settings.farMonuments = false;   // une image ne montre que ce que le test y met
    Camera cam;
    cam.lat = 48.85 * kDeg;
    cam.lon = 2.35 * kDeg;
    cam.targetHeight = 500;
    Vec3d sun = lightDirection(cam.lat, cam.lon, 2.0, 0.8);
    // La tour est centrée sur le point visé, dans la tuile de chaque niveau.
    const auto tower = [&](int z) {
        const double x = lonToTile(cam.lon, z), y = latToTile(cam.lat, z), half = 20 / metersPerPixel(z, cam.lat, 4096);
        VectorTileWriter w;
        w.polygon({square((x - std::floor(x)) * 4096 - half, (y - std::floor(y)) * 4096 - half, 2 * half)}, {{"render_height", 60}});
        return w.tile("building");
    };
    const TileId home{15, int(lonToTile(cam.lon, 15)), int(latToTile(cam.lat, 15))};
    int national = 0, world = 0;   // 0 : vide, 1 : tour, 2 : absente
    int asked[3] = {};
    bool surface = false;
    const auto draw = [&] {
        for (int& a : asked) a = 0;
        for (int pass = 0; pass < 60; ++pass) {
            r.render(kSize, kSize, cam, sun, 1);
            if (r.wanted().isEmpty() && !r.uploadsPending()) break;
            for (const TileKey& k : r.wanted()) {
                ++asked[k.source];
                TilePayload p;
                p.key = k;
                p.ok = true;
                if (k.source == 0) {
                    p.width = p.height = 4;
                    p.heights.fill(500.f, 16);
                    p.minHeight = p.maxHeight = 500;
                    p.derived.fill(0.f, 64);
                    p.baked = surface ? 3 : 0;
                } else {
                    CHECK(k.id.z == (k.source == 1 ? 15 : 14));
                    const int what = k.source == 1 ? national : world;
                    p.buildings = QSharedPointer<BuildingMesh>::create();
                    const bool here = k.id == home.ancestor(k.id.z);
                    p.ok = what != 2 && decodeBuildings(what == 1 && here ? tower(k.id.z) : QByteArray(), k.id, BuildingSchema(), *p.buildings);
                    p.permanentFailure = !p.ok;
                }
                r.submit(std::move(p));
            }
        }
        const QByteArray px = headless::pixel(r, kSize / 2, kSize / 2);
        return uchar(px[0]) > uchar(px[2]);   // les bâtiments sont chauds, le sol sans image est bleu
    };
    const auto restart = [&](int n, int w) { national = n; world = w; r.setLayers(layers); };

    restart(1, 1);
    cam.range = 60000;   // de loin : rien n'est demandé
    CHECK(!draw() && asked[1] == 0 && asked[2] == 0 && r.stats.buildings == 0);
    cam.range = 900;
    CHECK(draw() && asked[1] > 0 && r.stats.buildings == 1);
    CHECK(vk.validationErrors == 0);
    cam.range = 60000;
    CHECK(!draw() && r.stats.buildings == 0);   // elle disparaît en s'éloignant
    // Source nationale vide ou absente : la source mondiale prend le relais.
    cam.range = 900;
    for (int missing : {0, 2}) {
        restart(missing, 1);
        CHECK(draw() && asked[2] > 0 && r.stats.buildings == 1);
        restart(missing, 0);
        CHECK(!draw() && r.stats.buildings == 0);
    }
    // Les deux présentes : une seule est dessinée. Décochées : aucune demande.
    restart(1, 1);
    CHECK(draw() && r.stats.buildings == 1);
    for (int i : {1, 2}) r.layers()[i].visible = false;
    CHECK(!draw() && r.stats.buildings == 0);
    // Relief de surface : il contient déjà les bâtiments. Seul le relief est rechargé au changement.
    for (int i : {1, 2}) r.layers()[i].visible = true;
    surface = true;
    r.resetRelief(layers);
    CHECK(!draw() && asked[0] > 0 && asked[1] == 0 && r.stats.buildings == 0);
    surface = false;
    r.resetRelief(layers);
    CHECK(draw() && r.stats.buildings == 1);
    // Vue de côté : le mur est visible jusqu'à 60 m, plus au-delà.
    cam.tilt = 84 * kDeg;
    cam.range = 400;
    cam.targetHeight = 530;
    CHECK(draw());
    cam.targetHeight = 580;
    CHECK(!draw());

    // Photo sur les toits : la tour chevauche quatre images, chacune d'une couleur. Chaque quart de toit prend la sienne.
    {
        const double x = std::floor(lonToTile(cam.lon, 19)), y = std::floor(latToTile(cam.lat, 19));
        cam.lon = tileLon(x, 19);
        cam.lat = tileLat(y, 19);
        cam.tilt = 0;
        cam.range = 200;
        cam.targetHeight = 500;
        r.settings.texelError = 0.2f;   // la vue est petite : force le niveau 19
        sun = lightDirection(cam.lat, cam.lon, 2.0, 1.4);
        QList<LayerDesc> town(3);
        town[0].type = LayerType::Elevation;
        town[1].maxLevel = 19;
        town[2].type = LayerType::Buildings;
        town[2].minLevel = 15;
        const auto view = [&] {
            for (int pass = 0; pass < 60; ++pass) {
                r.render(kSize, kSize, cam, sun, 1);
                if (r.wanted().isEmpty() && !r.uploadsPending()) break;
                for (const TileKey& k : r.wanted()) {
                    TilePayload p;
                    p.key = k;
                    p.ok = true;
                    p.width = p.height = 4;
                    if (k.source == 0) {
                        p.heights.fill(500.f, 16);
                        p.minHeight = p.maxHeight = 500;
                        p.derived.fill(0.f, 64);
                    } else if (k.source == 1) {
                        const bool east = k.id.x & 1, south = k.id.y & 1;
                        for (int i = 0; i < 16; ++i) p.rgba.append(char(east ? -1 : 0)).append(char(south ? -1 : 0)).append(char(east || south ? 0 : -1)).append(char(-1));
                    } else {
                        const TileId id = k.id;
                        const double u = (lonToTile(cam.lon, id.z) - id.x) * 4096, v = (latToTile(cam.lat, id.z) - id.y) * 4096, half = 20 / metersPerPixel(id.z, cam.lat, 4096);
                        VectorTileWriter w;
                        if (u >= 0 && u < 4096 && v >= 0 && v < 4096) w.polygon({square(u - half, v - half, 2 * half)}, {{"render_height", 60}});
                        p.buildings = QSharedPointer<BuildingMesh>::create();
                        p.ok = decodeBuildings(w.tile("building"), id, BuildingSchema(), *p.buildings);
                    }
                    r.submit(std::move(p));
                }
            }
        };
        const auto pixel = [&](int px, int py) {   // 1 rouge, 2 vert, 4 bleu, 3 jaune, 7 sans couleur franche
            const QByteArray c = headless::pixel(r, px, py);
            const int top = qMax(uchar(c[0]), qMax(uchar(c[1]), uchar(c[2])));
            return (uchar(c[0]) * 2 > top ? 1 : 0) + (uchar(c[1]) * 2 > top ? 2 : 0) + (uchar(c[2]) * 2 > top ? 4 : 0);
        };
        const auto expected = [&](int east, int south) {
            const bool e = (int(x) - 1 + east) & 1, s = (int(y) - 1 + south) & 1;
            return e && s ? 3 : e ? 1 : s ? 2 : 4;
        };
        for (int level : {14, 15}) {
            town[2].tileLevel = level;
            r.setLayers(town);
            r.settings.roofPhotos = true;
            view();
            CHECK(r.stats.buildings == 1);
            for (int east : {0, 1})
                for (int south : {0, 1}) CHECK(pixel(kSize / 2 + (east ? 10 : -10), kSize / 2 + (south ? -10 : 10)) == expected(east, south));
            r.settings.roofPhotos = false;
            view();
            CHECK(pixel(kSize / 2 + 10, kSize / 2 + 10) == 7);
        }
        // Chaque combinaison des effets donne une image et aucune erreur.
        r.settings.roofPhotos = true;
        for (int k = 0; k < 8; ++k) {
            r.settings.smoothEdges = k & 1;
            r.settings.contactShadows = k & 2;
            r.settings.sharpen = k & 4;
            view();
            CHECK(pixel(kSize / 2 + 10, kSize / 2 + 10) == expected(1, 0));
        }
    }
    CHECK(vk.validationErrors == 0);
    r.shutdown();
    return report();
}
