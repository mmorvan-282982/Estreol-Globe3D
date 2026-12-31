/**
 * @file
 * @brief Tests des bâtiments et du relief fin : décodage, activation par zoom, choix de la source.
 */
#include "AerialScene.h"
#include "Check.h"
#include "data/LidarRoof.h"
#include "Headless.h"
#include "VectorTileWriter.h"
#include "render/GlobeRenderer.h"
#include <QCoreApplication>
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
    roofs();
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
