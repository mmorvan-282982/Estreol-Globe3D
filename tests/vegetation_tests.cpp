/**
 * @file
 * @brief Tests de la végétation : essences selon le lieu, plantation, puis dessin et mouvement au vent.
 */
#include "AerialScene.h"
#include "Check.h"
#include "Headless.h"
#include "VectorTileWriter.h"
#include "data/HeightReply.h"
#include "data/Raster.h"
#include "render/VegetationLod.h"
#include <QCoreApplication>
#include <cstring>
#include <utility>
using namespace gf;

/** @brief Contour rectangulaire, horaire à l'écran. */
static QList<RingPoint> box(double x, double y, double w, double h) { return {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}}; }

/** @brief Part, de 0 à 1, prise par quelques essences dans un type de végétation. */
static double share(double lat, double lon, double alt, Habitat h, int essence, std::initializer_list<int> wanted) {
    int found = 0;
    constexpr int kDraws = 2000;
    for (int i = 0; i < kDraws; ++i) {
        const int id = chooseSpecies(floraZone(lat * kDeg, lon * kDeg), lat * kDeg, alt, h, essence, (i + 0.5) / kDraws);
        for (int w : wanted) found += id == w;
    }
    return double(found) / kDraws;
}

/** @brief Vérifie que les essences conviennent au lieu et à l'altitude. */
static void flora() {
    static const struct { double lat, lon; FloraZone zone; } kPlaces[] = {
        {44.3, -0.8, FloraZone::Landes}, {48.1, -1.7, FloraZone::Atlantic}, {48.05, 7.0, FloraZone::Continental}, {45.9, 6.9, FloraZone::Continental},
        {43.3, 5.4, FloraZone::Mediterranean}, {43.7, 7.2, FloraZone::Mediterranean}, {42.2, 9.1, FloraZone::Mediterranean}, {42.8, -0.4, FloraZone::Atlantic},
        {-21.1, 55.5, FloraZone::Mascarenes}, {66.0, 26.0, FloraZone::Boreal}, {-3.1, -60.0, FloraZone::Rainforest}, {-2.3, 35.0, FloraZone::Savanna},
        {35.7, 139.7, FloraZone::EastAsia}, {-33.8, 151.0, FloraZone::Australia}, {49.3, -123.0, FloraZone::AmericaWest}, {44.0, -72.0, FloraZone::AmericaEast},
        {25.0, 10.0, FloraZone::Desert}, {13.0, 77.0, FloraZone::Monsoon}, {-41.0, -71.5, FloraZone::SouthernTemperate}, {55.7, 37.6, FloraZone::Continental}};
    for (const auto& p : kPlaces) CHECK(floraZone(p.lat * kDeg, p.lon * kDeg) == p.zone);
    CHECK(treeLine(46 * kDeg) > 1900 && treeLine(46 * kDeg) < 2400 && treeLine(68 * kDeg) < 900 && treeLine(0) > 3500);

    CHECK(share(44.3, -0.8, 60, Habitat::Needleleaf, 0, {MaritimePine}) > 0.85);
    CHECK(share(48.05, 7.0, 900, Habitat::Needleleaf, 0, {SilverFir, Spruce}) > 0.75);
    CHECK(share(48.05, 7.0, 900, Habitat::Broadleaf, 0, {Beech}) > 0.55);
    CHECK(share(45.9, 6.9, 1900, Habitat::Needleleaf, 0, {Larch, MountainPine, Spruce}) > 0.9);
    CHECK(share(43.3, 5.4, 100, Habitat::Needleleaf, 0, {AleppoPine, StonePine}) > 0.7);
    CHECK(share(43.3, 5.4, 100, Habitat::Orchard, 0, {Olive}) == 1 && share(48.1, -1.7, 50, Habitat::Orchard, 0, {Apple}) == 1);
    CHECK(share(-2.3, 35.0, 1500, Habitat::Open, 0, {UmbrellaThorn, Baobab}) > 0.7);
    // Une essence relevée sur place l'emporte, avec quelques arbres d'accompagnement.
    CHECK(share(48.1, -1.7, 50, Habitat::Needleleaf, essenceCode("Douglas"), {Douglas}) > 0.9);
    // Rien d'exotique en France métropolitaine, quels que soient le milieu et l'altitude.
    for (const auto& p : {std::make_pair(44.3, -0.8), std::make_pair(48.1, -1.7), std::make_pair(48.05, 7.0), std::make_pair(43.3, 5.4), std::make_pair(42.8, -0.4)})
        for (int h = 1; h <= int(Habitat::Lone); ++h)
            if (Habitat(h) != Habitat::Mangrove && Habitat(h) != Habitat::Banana)
                for (double alt = 0; alt < 3000; alt += 250)
                    CHECK(share(p.first, p.second, alt, Habitat(h), 0, {CoconutPalm, UmbrellaThorn, Baobab, Eucalyptus, RainforestTree, Mangrove, BananaPlant, SugarMaple, PonderosaPine, BlackSpruce,
                                                                       Sequoia, JapaneseCedar, Bamboo, Teak, Araucaria, SouthernBeech, Casuarina, DesertShrub}) == 0);
    CHECK(chooseSpecies(FloraZone::Continental, 46 * kDeg, 2900, Habitat::Wood, 0, 0.5) == -1);
    CHECK(chooseSpecies(FloraZone::Continental, 46 * kDeg, 300, Habitat::None, 0, 0.5) == -1);

    CHECK(essenceCode("NR") == 0 && essenceCode("") == 0 && essenceCode("Lande") == 0);
    CHECK(essenceCode("Pin maritime") == essenceCode("Forêt fermée de pin maritime pur") && essenceCode("Pin maritime") != essenceCode("Pin sylvestre"));
    CHECK(essenceCode("Hêtre") == essenceCode("Forêt fermée de hêtre pur") && essenceCode("Sapin, épicéa") != essenceCode("Pins mélangés"));
    CHECK(habitatOf("Forêt fermée de conifères", "") == Habitat::Needleleaf && habitatOf("Lande herbacée", "") == Habitat::None);
    CHECK(habitatOf("wood", "orchard") == Habitat::Orchard && habitatOf("wood", "") == Habitat::Wood && habitatOf("grass", "park") == Habitat::None);
}

/** @brief Vérifie la plantation d'une tuile. */
static void planting() {
    const TileId id{15, 17020, 11360};   // Vosges
    VegetationSchema schema;
    schema.layer = "zone_de_vegetation";
    schema.nature = "nature";
    schema.detail = "";
    schema.buildings = "batiment";
    const double meters = metersPerPixel(15, tileLat(id.y + 0.5, 15), 1);
    VectorTileWriter woods, houses;
    QList<RingPoint> glade = box(500, 500, 500, 500);
    std::reverse(glade.begin(), glade.end());
    woods.polygon({box(0, 0, 2048, 2048), glade}, {{"nature", 0, "Forêt fermée de feuillus"}});
    woods.polygon({box(2300, 100, 1500, 1500)}, {{"nature", 0, "Vigne"}});
    woods.polygon({box(100, 2300, 1500, 1500)}, {{"nature", 0, "Lande herbacée"}});
    houses.polygon({box(1500, 1500, 200, 200)}, {});
    const QByteArray tile = woods.tile("zone_de_vegetation") + houses.tile("batiment");
    VegetationMesh m, again;
    CHECK(plantTile(tile, id, schema, {}, {}, {}, m) && plantTile(tile, id, schema, {}, {}, {}, again));
    CHECK(m.spots.size() == again.spots.size() && std::memcmp(m.spots.constData(), again.spots.constData(), size_t(m.spots.size()) * sizeof(TreeSpot)) == 0);
    CHECK(m.first.size() == m.side * m.side + 1 && m.first.last() == int(m.spots.size()) && m.chunks.size() == m.side * m.side);
    int trees = 0, vines = 0, wrong = 0;
    for (int c = 0; c < m.side * m.side; ++c)
        for (int i = m.first[c]; i < m.first[c + 1]; ++i) {
            const TreeSpot& s = m.spots[i];
            const double x = s.place[0] / 65535.0 * 4096, y = s.place[1] / 65535.0 * 4096;
            const auto in = [&](double x0, double y0, double w) { return x > x0 + 12 && x < x0 + w - 12 && y > y0 + 12 && y < y0 + w - 12; };
            if (s.habitat == Habitat::Broadleaf) ++trees;
            if (s.habitat == Habitat::Vineyard) ++vines;
            wrong += in(500, 500, 500) || in(1500, 1500, 200) || in(100, 2300, 1500) || x > 3830 || y > 2070;
            wrong += int(y / 4096 * m.side) * m.side + int(x / 4096 * m.side) != c && std::abs(std::fmod(x / 512, 1.0) - 0.5) < 0.49 && std::abs(std::fmod(y / 512, 1.0) - 0.5) < 0.49;
        }
    CHECK(wrong == 0);
    const double hectares = (0.25 - 500.0 * 500 / 4096 / 4096 - 200.0 * 200 / 4096 / 4096) * meters * meters / 1e4;
    CHECK(trees / hectares > 170 && trees / hectares < 215);   // un plant tous les 7,2 m
    CHECK(vines > 1000);

    // Hauteurs mesurées : 12 m partout, une coupe à blanc, un arbre isolé et un toit plat hors des zones.
    constexpr int n = 512;
    QByteArray raw(n * n * 4, '\0');
    const auto put = [&](int x, int y, float h) { std::memcpy(raw.data() + (y * n + x) * 4, &h, 4); };
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            float h = y < 256 && x < 256 ? 12.f : 0.05f;
            if (x < 40 && y < 40) h = 0.3f;
            const float d = float(std::hypot(x - 400, y - 400));
            if (d < 5) h = 17.f - d * 1.5f;
            if (x > 300 && x < 320 && y > 440 && y < 460) h = 8.f;
            put(x, y, h);
        }
    CanopyGrid canopy;
    CHECK(decodeCanopy(raw, canopy) && canopy.size == n);
    CHECK(plantTile(tile, id, schema, {}, canopy, {}, again));
    int lone = 0, cut = 0, tall = 0;
    for (const TreeSpot& s : std::as_const(again.spots)) {
        lone += s.habitat == Habitat::Lone;
        cut += s.habitat == Habitat::Broadleaf && s.place[0] < 35 * 128 && s.place[1] < 35 * 128;
        const GrownTree t = growTree(again, s, 400);
        tall += s.habitat == Habitat::Broadleaf && qFabs(t.height - 12.f) < 0.01f;
        if (s.habitat == Habitat::Lone) CHECK(qFabs(t.height - 17.f) < 0.01f);
    }
    CHECK(lone == 1 && cut == 0 && tall > 1000);
    CHECK(decodeCanopy(QByteArray(n * n * 4, '\0'), canopy) && canopy.size == 0);   // zéro partout : zone non mesurée, pas un désert
    CHECK(!decodeCanopy(QByteArray("<ServiceException/>"), canopy));

    // Peuplement connu sur la moitié ouest du bois.
    ForestStand stand;
    stand.essence = essenceCode("Châtaignier");
    stand.rings = {box(0, 0, 0.25, 1)};
    CHECK(plantTile(tile, id, schema, {stand}, {}, {}, again));
    int chestnuts = 0, west = 0, east = 0;
    for (const TreeSpot& s : std::as_const(again.spots)) {
        if (s.habitat != Habitat::Broadleaf) continue;
        const bool here = growTree(again, s, 400).species == Chestnut;
        if (s.place[0] < 16000) { ++west; chestnuts += here; }
        else if (s.place[0] > 17000) east += here;
    }
    CHECK(chestnuts > west * 0.88 && east < west * 0.1);

    // Une tuile vide est valable ; une tuile abîmée est refusée ou lue sans débordement.
    CHECK(plantTile({}, id, schema, {}, {}, {}, again) && again.spots.isEmpty());
    for (int cut_ = 1; cut_ < int(tile.size()); cut_ += 7) plantTile(tile.left(cut_), id, schema, {}, {}, {}, again);
    quint32 seed = 1;
    for (int k = 0; k < 300; ++k) {
        QByteArray bad = tile;
        for (int j = 0; j < 4; ++j) { seed = seed * 1664525u + 1013904223u; bad.data()[(seed >> 8) % quint32(bad.size())] = char(seed >> 3); }
        plantTile(bad, id, schema, {}, {}, {}, again);
    }
}

/**
 * @brief Vérifie la détection sur un quartier inventé, puis ce qui remplace les arbres du relief et de la photo.
 *
 * @details Le quartier contient des pièges : toits absents de la carte, maïs, voitures, mâts, tas de ferraille, arbres taillés à plat, ombres, photo
 * décalée de 2,5 m.
 */
static void detection() {
    const TileId id{15, 17020, 11360};
    const double meters = metersPerPixel(15, tileLat(id.y + 0.5, 15), 1);
    const AerialScene s(meters, 5, 3);
    VegetationSchema schema{"v", "nature", "", "b"};
    VectorTileWriter woods, houses;
    woods.polygon({box(0, 0, 4096 * 0.45, 4096 * 0.45)}, {{"nature", 0, "Forêt fermée mixte"}});
    for (const AerialScene::House& h : s.houses) if (h.mapped) houses.polygon({h.ring(meters)}, {});
    const QByteArray tile = woods.tile("v") + houses.tile("b");
    VegetationMesh m, blind;
    CHECK(plantTile(tile, id, schema, {}, s.canopy, s.view, m) && plantTile(tile, id, schema, {}, s.canopy, {}, blind));
    const Score town = rate(s, m, false), wood = rate(s, m, true), shapeOnly = rate(s, blind, false);
    say(QStringLiteral("Hors des bois : %1 % des arbres retrouvés, %2 % des arbres plantés sont vrais ; sans couleur : %3 % et %4 %").arg(town.found * 100, 0, 'f', 1)
            .arg(town.right * 100, 0, 'f', 1).arg(shapeOnly.found * 100, 0, 'f', 1).arg(shapeOnly.right * 100, 0, 'f', 1));
    say(QStringLiteral("Dans le bois : %1 % et %2 %, à %3 m près").arg(wood.found * 100, 0, 'f', 1).arg(wood.right * 100, 0, 'f', 1).arg(wood.off, 0, 'f', 2));
    CHECK(town.found > 0.94 && town.right > 0.97 && town.off < 0.6);
    CHECK(wood.found > 0.85 && wood.right > 0.90);
    CHECK(town.found > shapeOnly.found && town.right >= shapeOnly.right);

    // Conifères reconnus à l'infrarouge.
    int needles = 0, right = 0;
    for (const TreeSpot& t : std::as_const(m.spots)) {
        if (t.habitat != Habitat::Mixed || t.essence != essenceCode("conifère")) continue;
        ++needles;
        double nearest = 1e9;
        bool conifer = false;
        for (const AerialScene::Tree& r : s.trees) {
            const double d = std::hypot(r.x - t.place[0] / 65535.0 * meters, r.y - t.place[1] / 65535.0 * meters);
            if (d < nearest) { nearest = d; conifer = r.needles; }
        }
        right += conifer;
    }
    CHECK(needles > 100 && right > needles * 0.9);

    // Relief de surface : les arbres descendent au sol, les bâtiments restent si on ne les demande pas.
    constexpr int n = AerialScene::n;
    QList<float> surface(qsizetype(n) * n), ground(qsizetype(n) * n, 300.f), known(qsizetype(n) * n, 1.f);
    for (qsizetype i = 0; i < surface.size(); ++i) surface[i] = 300.f + s.canopy.heights[i];
    QList<float> bare = surface, empty = surface;
    clearSurface(bare, ground, known, id, m, VegetationMesh::Trees);
    clearSurface(empty, ground, known, id, m, VegetationMesh::Trees | VegetationMesh::Roofs);
    const auto at = [&](const QList<float>& h, double x, double y) { return double(h[qsizetype(y / meters * n) * n + qsizetype(x / meters * n)]) - 300; };
    int standing = 0, roofs = 0, gone = 0, count = 0;
    for (const AerialScene::Tree& t : s.trees) standing += at(bare, t.x, t.y) > 1;
    for (const AerialScene::House& h : s.houses) {
        if (!h.mapped) { CHECK(at(empty, h.x, h.y) > 3); continue; }   // absent de la carte : le moteur ne le dessine pas, la donnée reste
        ++count;
        roofs += at(bare, h.x, h.y) > 3;
        gone += at(empty, h.x, h.y) < 1;
    }
    CHECK(standing < s.trees.size() * 0.06 && roofs == count && gone == count);
    const QList<float> before = surface;
    clearSurface(surface, ground, known, TileId{15, id.x + 1, id.y}, m, 3);   // autre tuile : rien ne change
    CHECK(surface[5000] == before[5000]);

    // Photo : le sous-bois couvre les houppiers, avec la couleur du sol voisin, et laisse le reste.
    constexpr int side = VegetationMesh::kCover;
    CHECK(m.cover.size() == side * side * 4);
    const auto cover = [&](double x, double y, int c) { return int(uchar(m.cover.constData()[(int(y / meters * side) * side + int(x / meters * side)) * 4 + c])); };
    int painted = 0;
    for (const AerialScene::Tree& t : s.trees) painted += cover(qMin(meters - 2, t.x + 2.5), qMin(meters - 2, t.y + 0.8), 3) > 128;
    CHECK(painted > s.trees.size() * 0.9);
    CHECK(cover(s.houses[3].x, s.houses[3].y, 3) == 0 && cover(meters * 0.25, meters * 0.85, 3) == 0);   // toit, maïs
    CHECK(cover(meters * 0.1, meters * 0.35, 0) > 50 && cover(meters * 0.1, meters * 0.35, 0) < 140);

    // Mesures incohérentes : ignorées sans débordement.
    CanopyGrid broken = s.canopy;
    broken.known.resize(10);
    AerialView odd = s.view;
    odd.color.width = 4000;
    CHECK(plantTile(tile, id, schema, {}, broken, odd, blind) && blind.cover.isEmpty());
    CHECK(plantTile(tile, id, schema, {}, {}, s.view, blind) && blind.baked.isEmpty());   // sans hauteur, rien à ôter du relief

    // Photo seule : les arbres sont cherchés sur elle, à leur place sur la photo.
    const AerialScene plain(meters, 5, 0);
    CHECK(plantTile(tile, id, schema, {}, {}, plain.view, blind));
    const Score photo = rate(plain, blind, false);
    say(QStringLiteral("Photo seule : %1 % et %2 %").arg(photo.found * 100, 0, 'f', 1).arg(photo.right * 100, 0, 'f', 1));
    CHECK(photo.found > 0.75 && photo.right > 0.75);

    // Cas difficiles : contre un mur, au bord de la tuile, sans LiDAR, houppiers mêlés, feuillage gris.
    const AerialScene hard(meters, 5, 3, true);
    VectorTileWriter more;
    for (const AerialScene::House& h : hard.houses) if (h.mapped) more.polygon({h.ring(meters)}, {});
    CHECK(plantTile(woods.tile("v") + more.tile("b"), id, schema, {}, hard.canopy, hard.view, m));
    QList<double> kinds;
    for (const TreeSpot& t : std::as_const(m.spots)) CHECK(int(t.habitat) <= int(Habitat::Lone));   // aucun arbre dans un bâtiment
    const Score rough = rate(hard, m, false, &kinds);
    say(QStringLiteral("Cas difficiles : %1 % et %2 % ; contre un mur %3 %, au bord %4 %, sans LiDAR %5 %, mêlés %6 %, gris %7 %").arg(rough.found * 100, 0, 'f', 1).arg(rough.right * 100, 0, 'f', 1)
            .arg(kinds[1] * 100, 0, 'f', 0).arg(kinds[2] * 100, 0, 'f', 0).arg(kinds[3] * 100, 0, 'f', 0).arg(kinds[4] * 100, 0, 'f', 0).arg(kinds[5] * 100, 0, 'f', 0));
    CHECK(rough.found > 0.85 && rough.right > 0.95 && kinds[1] > 0.9 && kinds[2] > 0.6 && kinds[3] > 0.85 && kinds[4] > 0.7 && kinds[5] > 0.9);
}

/** @brief Vérifie l'estimation des cultures, le découpage en parcelles et le semis. */
static void crops() {
    // Couleur puis lieu.
    CHECK(fieldTone(226, 204, 50) == FieldTone::BrightYellow && fieldTone(196, 170, 104) == FieldTone::Gold && fieldTone(122, 94, 66) == FieldTone::Brown);
    CHECK(fieldTone(104, 136, 60) == FieldTone::FreshGreen && fieldTone(58, 88, 40) == FieldTone::DeepGreen && fieldTone(150, 120, 160) == FieldTone::Violet);
    CHECK(fieldTone(128, 128, 130) == FieldTone::Mineral && fieldTone(5, 6, 5) == FieldTone::Unknown);
    const auto part = [](double lat, double lon, FieldTone tone, std::initializer_list<Crop> wanted) {
        int n = 0;
        for (int i = 0; i < 500; ++i) for (Crop w : wanted) n += estimateCrop(lat * kDeg, lon * kDeg, tone, (i + 0.5) / 500) == w;
        return n / 500.0;
    };
    CHECK(part(48.5, 2.5, FieldTone::BrightYellow, {Crop::Rapeseed}) == 1 && part(43.9, 5.9, FieldTone::Violet, {Crop::Lavender}) == 1);
    CHECK(part(48.5, 2.5, FieldTone::Gold, {Crop::Wheat, Crop::Barley}) == 1);
    CHECK(part(42, -93, FieldTone::DeepGreen, {Crop::Maize, Crop::Soybean}) == 1 && part(33.5, -90.5, FieldTone::DeepGreen, {Crop::Cotton}) > 0.3);
    CHECK(part(38, 139, FieldTone::FreshGreen, {Crop::Rice}) > 0.7 && part(52.2, 4.8, FieldTone::FreshGreen, {Crop::Meadow}) > 0.6);
    CHECK(part(48.5, 2.5, FieldTone::FreshGreen, {Crop::Rice, Crop::Cotton, Crop::SugarCane, Crop::Lavender}) == 0 && part(-21.1, 55.5, FieldTone::FreshGreen, {Crop::SugarCane}) > 0.6);
    CHECK(estimateCrop(0.8, 0, FieldTone::Mineral, 0.5) == Crop::None);
    // Le riz : dans un bassin rizicole et dans un champ de la carte, nulle part ailleurs.
    static const double kPaddies[][2] = {{43.3, 141.8}, {35.8, 126.9}, {47.2, 132}, {30.5, 114.5}, {30.6, 104.2}, {14.5, 100.3}, {20.5, 106.3}, {23.8, 90.3}, {16.5, 81}, {15.6, 120.8}};
    for (const auto& p : kPaddies) CHECK(riceGrows(p[0] * kDeg, p[1] * kDeg) && part(p[0], p[1], FieldTone::FreshGreen, {Crop::Rice}) > 0.7);
    CHECK(part(34.6, -91.3, FieldTone::FreshGreen, {Crop::Rice}) > 0.05);   // Arkansas
    static const double kDry[][2] = {{47.9, 107}, {43, 143.2}, {36.5, 104}, {37.5, 115.5}, {30, 91}, {18.5, 76}, {33.5, -84}, {28.5, -81.5}, {45, 5}, {43.6, 4.5}, {52, 5}, {-33.8, 148}, {25, 20}};
    for (const auto& p : kDry)
        for (int t = 0; t <= int(FieldTone::Mineral); ++t) CHECK(!riceGrows(p[0] * kDeg, p[1] * kDeg) && part(p[0], p[1], FieldTone(t), {Crop::Rice}) == 0);
    for (int i = 0; i <= 100; ++i)
        for (int t = 0; t <= int(FieldTone::Mineral); ++t) CHECK(estimateCrop(38 * kDeg, 139 * kDeg, FieldTone(t), i / 100.0, false) != Crop::Rice);
    CHECK(declaredCrop("BTH", "1") == Crop::Wheat && declaredCrop("ZZZ", "2") == Crop::Maize && declaredCrop("VRC", "21") == Crop::None && declaredCrop("", "") == Crop::None);
    CHECK(declaredCrop("Aardappelen, consumptie", "") == Crop::Potato && declaredCrop("Grasland, blijvend", "") == Crop::Meadow);
    for (int c = 1; c < int(Crop::Count); ++c)
        for (int t = 0; t <= int(FieldTone::Mineral); ++t) {
            const int look = cropLook(Crop(c), FieldTone(t));
            CHECK(look == -1 || isCrop(look));
        }

    // Une tuile : quatre champs de couleurs différentes, séparés par un chemin gris, un bois et un bâtiment.
    const TileId id{15, 16600, 11300};
    const double meters = metersPerPixel(15, tileLat(id.y + 0.5, 15), 1);
    static const int kPaint[5][3] = {{196, 170, 104}, {58, 88, 40}, {226, 204, 50}, {122, 94, 66}, {128, 128, 130}};
    AerialView view;
    constexpr int n = 512;
    view.color.width = view.color.height = n;
    view.color.rgba = QByteArray(n * n * 4, char(255));
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const int k = qAbs(x - n / 2) < 4 || qAbs(y - n / 2) < 4 ? 4 : (y > n / 2) * 2 + (x > n / 2);
            for (int c = 0; c < 3; ++c) view.color.rgba.data()[(y * n + x) * 4 + c] = char(kPaint[k][c] + (x * 7 + y * 13) % 9 - 4);
        }
    VectorTileWriter land, houses;
    land.polygon({box(0, 0, 4096, 4096)}, {{"class", 0, "farmland"}});
    land.polygon({box(200, 200, 600, 600)}, {{"class", 0, "wood"}});
    houses.polygon({box(1200, 1200, 200, 200)}, {});
    const QByteArray tile = land.tile("landcover") + houses.tile("building");
    VegetationMesh m;
    CHECK(plantTile(tile, id, {}, {}, {}, view, m));
    const FieldMap& f = m.fields;
    const Parcel *gold = f.at(0.4, 0.1), *deep = f.at(0.8, 0.2), *yellow = f.at(0.2, 0.8), *bare = f.at(0.8, 0.8);
    CHECK(gold && deep && yellow && bare && gold != deep && deep != bare && yellow != bare);
    if (!gold || !deep || !yellow || !bare) return;
    CHECK((gold->crop == Crop::Wheat || gold->crop == Crop::Barley) && !gold->declared && gold->look == CerealPlant);
    CHECK(yellow->crop == Crop::Rapeseed && yellow->look == RapeseedPlant && bare->look == -1);
    CHECK(!f.at(0.12, 0.12) && !f.at(1300 / 4096.0, 1300 / 4096.0) && !f.at(0.5, 0.25));   // bois, bâtiment, chemin
    CHECK(!f.at(-0.1, 0.5) && !f.at(1, 0.5));

    // Une parcelle déclarée l'emporte sur l'estimation.
    CHECK(plantTile(tile, id, {}, {}, {}, view, m, {DeclaredField{Crop::Potato, {box(0.55, 0.05, 0.4, 0.4)}}}));
    const Parcel* known = m.fields.at(0.75, 0.25);
    CHECK(known && known->declared && known->crop == Crop::Potato && known->look == LeafyPlant);

    // Semis : reproductible, sur les parcelles seulement, sans trou ni doublon d'un carré à l'autre.
    qsizetype total = 0;
    int wrong = 0, sparse = 0;
    for (int k = 0; k < 64; ++k) {
        const QList<Tuft> a = sowTufts(m.fields, (k % 8) / 8.0, (k / 8) / 8.0, 1 / 8.0, meters), b = sowTufts(m.fields, (k % 8) / 8.0, (k / 8) / 8.0, 1 / 8.0, meters);
        CHECK(a.size() == b.size() && (a.isEmpty() || std::memcmp(a.constData(), b.constData(), size_t(a.size()) * sizeof(Tuft)) == 0));
        for (const Tuft& t : a) {
            const Parcel* p = m.fields.at(double(t.x), double(t.y));
            wrong += !p || p->look != t.species || int(double(t.x) * 8) != k % 8 || int(double(t.y) * 8) != k / 8 || !(t.height > 0);
            sparse += t.sparse;
        }
        total += a.size();
    }
    const double sown = total * kTuftStep * kTuftStep / (meters * meters);
    CHECK(wrong == 0 && sown > 0.62 && sown < 0.76 && qAbs(double(sparse) / double(total) - 0.25) < 0.02);
    CHECK(sowTufts(FieldMap{}, 0, 0, 1, meters).isEmpty());
    CHECK(findFields({}, 512, {}, {}, view.color, meters, 0.8, 0, 1).side == 0);
}

/** @brief Vérifie la lecture des hauteurs envoyées par les serveurs : TIFF, image japonaise, surface moins sol. */
static void replies() {
    constexpr int n = 40;
    // TIFF minimal : une bande, flottants sur 32 bits, valeur « pas de donnée » écrite en texte, aucun géoréférencement.
    const auto tiff = [&](int w, int h, const QList<float>& values) {
        QByteArray f("II*\0\x08\0\0\0", 8);
        const auto put = [&](quint32 v, int bytes) { for (int i = 0; i < bytes; ++i) f.append(char(v >> (8 * i))); };
        const int data = 8 + 2 + 10 * 12 + 4 + 8;
        put(10, 2);
        const auto tag = [&](int id, int type, quint32 count, quint32 value) { put(quint32(id), 2); put(quint32(type), 2); put(count, 4); put(value, 4); };
        tag(256, 4, 1, quint32(w)); tag(257, 4, 1, quint32(h)); tag(258, 3, 1, 32); tag(259, 3, 1, 1); tag(273, 4, 1, quint32(data)); tag(277, 3, 1, 1); tag(278, 4, 1, quint32(h));
        tag(279, 4, 1, quint32(values.size() * 4)); tag(339, 3, 1, 3); tag(42113, 2, 6, quint32(data - 8));
        put(0, 4);
        f.append(QByteArray("-9998\0\0\0", 8));
        f.append(QByteArray(reinterpret_cast<const char*>(values.constData()), values.size() * 4));
        return f;
    };
    QList<float> ground(n * n, 12.f), surface(n * n, 12.f);
    for (int y = 10; y < 20; ++y) for (int x = 10; x < 20; ++x) { ground[y * n + x] = -9998.f; surface[y * n + x] = 20.f; }   // le sol manque sous le bâtiment
    surface[0] = 3.4e38f;
    QByteArray low, high;
    CHECK(tiffHeights(tiff(n, n, ground), low) == n && tiffHeights(tiff(n, n, surface), high) == n);
    const auto at = [&](const QByteArray& raw, int x, int y) { float v; std::memcpy(&v, raw.constData() + (y * n + x) * 4, 4); return v; };
    CHECK(low.size() == n * n * 4 && at(low, 5, 5) == 12.f && at(low, 15, 15) == kNoHeight && at(high, 0, 0) == kNoHeight);
    const QByteArray above = aboveGround(high, low);
    CHECK(above.size() == high.size() && qAbs(at(above, 15, 15) - 8.f) < 0.05f && at(above, 30, 30) < 0.05f && at(above, 30, 30) > 0 && at(above, 0, 0) == kNoHeight);
    QByteArray raw;
    CHECK(tiffHeights("<ServiceException/>", raw) == 0 && tiffHeights({}, raw) == 0 && tiffHeights(tiff(n, n / 2, ground), raw) == 0);
    const QByteArray good = tiff(n, n, ground);
    for (int k = 0; k < int(good.size()); k += 37) tiffHeights(good.left(k), raw);   // fichier tronqué : aucun débordement
    CHECK(aboveGround(high, {}).isEmpty() && aboveGround(QByteArray(10, 'x'), low).isEmpty());

    QByteArray pixels;
    for (int v : {123456, (1 << 24) - 250, 1 << 23, 0}) { pixels.append(char(v >> 16)); pixels.append(char(v >> 8)); pixels.append(char(v)); pixels.append(char(255)); }
    CHECK(gsiHeights(pixels, 2, raw) && !gsiHeights(pixels, 3, raw));
    float v[4];
    std::memcpy(v, raw.constData(), 16);
    CHECK(qAbs(v[0] - 1234.56f) < 0.01f && qAbs(v[1] + 2.5f) < 0.001f && v[2] == kNoHeight && v[3] == 0.f);
}

/** @brief Vérifie les formes : indices valables, arbres dans leur gabarit, niveaux de détail de plus en plus légers. */
static void shapes() {
    TreeModels t;
    t.build();
    for (int s = 0; s < kSpecies; ++s)
        for (int v = 0; v < TreeModels::kVariants; ++v)
            for (int d = 0; d < TreeModels::kDetails; ++d) {
                const TreeModels::Range r = t.ranges[s][v][d];
                CHECK(r.count > 0 && r.count % 3 == 0 && r.first + r.count <= int(t.indices.size()));
                CHECK(d == 0 || r.count < t.ranges[s][v][d - 1].count);
                float top = 0, wide = 0;
                bool ok = true;
                for (int i = r.first; i < r.first + r.count; ++i) {
                    ok &= t.indices[i] < quint32(t.vertices.size());
                    const TreeVertex& p = t.vertices[qsizetype(t.indices[i])];
                    top = qMax(top, p.pos[2]);
                    wide = qMax(wide, qMax(qAbs(p.pos[0]), qAbs(p.pos[1])));
                    ok &= p.part[0] < int(LeafKind::Count);
                }
                CHECK(ok && top > 0.75f && top < 1.35f && wide > 0.25f && wide < 1.05f);
            }
    for (int k = 0; k < int(LeafKind::Count); ++k) {
        const QByteArray image = paintLeaves(LeafKind(k));
        double cover = 0;
        for (qsizetype i = 3; i < image.size(); i += 4) cover += uchar(image.constData()[i]) / 255.0;
        cover /= double(image.size() / 4);
        const LeafKind kind = LeafKind(k);
        const bool solid = kind == LeafKind::Bark || kind == LeafKind::Blade || kind == LeafKind::Water, turf = kind == LeafKind::Turf || kind == LeafKind::TurfTop;   // pleins par nature, ou serrés comme un gazon
        CHECK(solid ? cover > 0.99 : cover > 0.15 && cover < (turf ? 0.90 : 0.75));
    }
}

/** @brief Vérifie que le LOD fusionne les instances éloignées, mais préserve les proches. */
static void clusteredLod() {
    QList<VegetationInstance> instances;
    for (const Vec3d& p : {Vec3d{100, 0, 0}, Vec3d{100, 5, 1}, Vec3d{100, 9, 2}, Vec3d{100, 30, 0}, Vec3d{100, 32, 1}}) {
        VegetationInstance v = {};
        v.pos[0] = float(p.x); v.pos[1] = float(p.y); v.pos[2] = float(p.z);
        v.height = 10; v.width = 3; v.tint[0] = 100; v.tint[1] = 150; v.tint[2] = 200;
        instances.append(v);
    }
    const Vec3d camera{6371000, 0, 0};
    CHECK(clusterVegetationInstances(instances, camera, 1.0) == 3 && instances.size() == 2);
    CHECK(qAbs(instances[0].pos[1] - 14.0 / 3.0) < 0.01 && instances[0].width > 3 && qAbs(instances[0].height - 10) < 0.01);
    QList<VegetationInstance> close;
    for (const Vec3d& p : {Vec3d{100, 0, 0}, Vec3d{100, 5, 1}, Vec3d{100, 9, 2}}) {
        VegetationInstance v = {};
        v.pos[0] = float(p.x); v.pos[1] = float(p.y); v.pos[2] = float(p.z);
        v.height = 10; v.width = 3;
        close.append(v);
    }
    CHECK(clusterVegetationInstances(close, camera, 300.0) == 0 && close.size() == 3);
}

/**
 * @brief Dessine un bois sans fenêtre et vérifie sa présence, son absence et son mouvement.
 *
 * @param argc nombre d'arguments
 * @param argv arguments : dossier des shaders
 * @return 0 si tout est correct, 77 sans carte graphique convenable
 */
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    flora();
    planting();
    detection();
    crops();
    replies();
    shapes();
    clusteredLod();
    if (args.size() < 2) return 2;
    vk::Context vk;
    GlobeRenderer r;
    QString error;
    if (!headless::open(vk, error)) { say(error); return failures() ? report() : 77; }
    if (!r.init(vk, args[1], nullptr, error)) { say(error); return 1; }
    constexpr int kSize = 160;
    QList<LayerDesc> layers(3);
    layers[0].type = LayerType::Elevation;
    layers[0].maxLevel = 15;
    layers[1].type = layers[2].type = LayerType::Vegetation;
    layers[1].minLevel = layers[2].minLevel = 15;
    layers[2].tileLevel = 14;
    r.setLayers(layers);
    r.settings.atmosphere = r.settings.stars = false;
    Camera cam;
    cam.lat = 48.05 * kDeg;
    cam.lon = 7.0 * kDeg;
    cam.targetHeight = 700;
    cam.range = 160;
    cam.tilt = 60 * kDeg;
    const Vec3d sun = lightDirection(cam.lat, cam.lon, 2.0, 0.8);
    bool national = true, surface = false, farm = false;
    int asked[3] = {};
    const auto draw = [&](double time) {
        for (int pass = 0; pass < 60; ++pass) {
            r.render(kSize, kSize, cam, sun, time);
            if (r.wanted().isEmpty() && !r.uploadsPending()) break;
            for (const TileKey& k : r.wanted()) {
                ++asked[k.source];
                TilePayload p;
                p.key = k;
                p.ok = true;
                if (k.source == 0) {
                    p.width = p.height = 4;
                    p.heights.fill(700.f, 16);
                    p.minHeight = p.maxHeight = 700;
                    p.derived.fill(0.f, 64);
                    p.baked = surface ? 3 : 0;
                } else {
                    VectorTileWriter w;
                    if (k.source == 2 || national) w.polygon({box(0, 0, 4096, 4096)}, {{"class", 0, k.source == 1 ? "Forêt fermée mixte" : "wood"}});
                    p.plants = QSharedPointer<VegetationMesh>::create();
                    VectorTileWriter field;
                    field.polygon({box(0, 0, 4096, 4096)}, {{"class", 0, "farmland"}});
                    p.ok = plantTile(farm ? field.tile("landcover") : w.tile("landcover"), k.id, {}, {}, {}, {}, *p.plants, farm ? QList<DeclaredField>{{Crop::Maize, {box(0, 0, 1, 1)}}} : QList<DeclaredField>{});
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
    r.settings.windStrength = 0;
    const QByteArray still = draw(1);
    CHECK(r.stats.trees > 100 && r.stats.nearestSpecies >= 0 && !r.animated() && asked[1] > 0 && asked[2] == 0);
    CHECK(still == draw(2));   // sans vent, rien ne bouge
    r.settings.windStrength = 0.6f;
    const QByteArray a = draw(3), b = draw(3.5);
    CHECK(r.animated() && apart(a, b) > 0.5);
    CHECK(draw(3) == a);   // même instant, même image

    // De haut, les arbres deviennent trop petits : ils disparaissent sans agiter l'image.
    Camera close = cam;
    cam.range = 60000;
    draw(4);
    CHECK(r.stats.trees == 0 && !r.animated());
    cam = close;

    // La source nationale n'a rien ici : la source mondiale prend le relais.
    national = false;
    r.setLayers(layers);
    draw(5);
    CHECK(asked[2] > 0 && r.stats.trees > 100);
    // Relief de surface : il contient déjà les arbres.
    surface = true;
    r.resetRelief(layers);
    draw(6);
    CHECK(r.stats.trees == 0);
    surface = false;
    r.resetRelief(layers);
    r.layers()[1].visible = r.layers()[2].visible = false;
    draw(7);
    CHECK(r.stats.trees == 0 && r.stats.tufts == 0);

    // Champs : semés près de l'observateur, agités par le vent, absents quand le réglage est à zéro.
    r.layers()[1].visible = true;
    farm = true;
    cam.range = 60;
    r.setLayers(layers);
    draw(8);
    const QByteArray corn = draw(8), later = draw(8.7);
    CHECK(r.stats.tufts > 500 && r.stats.trees == 0 && r.stats.crop == Crop::Maize && r.stats.cropDeclared && r.animated());
    CHECK(apart(corn, later) > 0.2 && draw(8) == corn);
    r.settings.fieldRange = 0;
    const QByteArray bare = draw(8);
    CHECK(r.stats.tufts == 0 && !r.animated() && apart(bare, corn) > 3);
    r.shutdown();
    return report();
}
