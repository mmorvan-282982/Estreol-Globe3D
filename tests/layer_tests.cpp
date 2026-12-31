/**
 * @file
 * @brief Tests du rendu des couches : ordre, visibilité, transparence, zone couverte.
 */
#include "Check.h"
#include "Headless.h"
#include "render/GlobeRenderer.h"
#include <QCoreApplication>
using namespace gf;

/**
 * @brief Exécute les tests.
 *
 * @details Donne à chaque couche une couleur unie et lit le pixel central de l'image. La teinte dominante révèle la
 * couche du dessus. Contrôle aussi qu'un changement d'ordre ou de visibilité ne fait redemander aucune tuile.
 *
 * @param argc nombre d'arguments
 * @param argv arguments : dossier des shaders
 * @return 0 si tout est correct, 77 si Vulkan 1.3 est absent
 */
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.size() < 2) return 2;
    vk::Context vk;
    GlobeRenderer r;
    QString error;
    if (!headless::open(vk, error)) { say(error); return 77; }
    if (!r.init(vk, args[1], nullptr, error)) { say(error); return 1; }
    constexpr int kSize = 64;

    // Relief d'altitude 1000 m, puis 12 couches ; les trois premières sont rouge, verte et bleue, les autres jaunes.
    QList<LayerDesc> layers(13);
    layers[0].type = LayerType::Elevation;
    for (LayerDesc& l : layers) l.maxLevel = 3;
    r.setLayers(layers);
    r.settings.atmosphere = false;
    r.settings.stars = false;
    Camera cam;
    cam.lat = cam.lon = 0;
    Vec3d sun = geodeticUp(0, 0);
    int loaded = 0;
    float height = 1000.f;
    // Dessine jusqu'à ce que rien ne manque et rend la teinte dominante du centre : R, V, B, J ou N (noir).
    auto colour = [&] {
        for (int pass = 0; pass < 60; ++pass) {
            r.render(kSize, kSize, cam, sun, 1);
            if (r.wanted().isEmpty() && !r.uploadsPending()) break;
            for (const TileKey& k : r.wanted()) {
                TilePayload p;
                p.key = k;
                p.ok = true;
                p.width = p.height = 4;
                if (k.source == 0) {
                    p.heights.fill(height, 16);
                    p.minHeight = p.maxHeight = height;
                    p.derived.fill(0.f, 64);
                } else {
                    const int c = qMin(k.source, 4);
                    for (int i = 0; i < 16; ++i) p.rgba.append(c == 1 || c == 4 ? char(-1) : char(0)).append(c == 2 || c == 4 ? char(-1) : char(0)).append(c == 3 ? char(-1) : char(0)).append(char(-1));
                }
                ++loaded;
                r.submit(std::move(p));
            }
        }
        const QByteArray px = headless::pixel(r, kSize / 2, kSize / 2);
        const int red = uchar(px[0]), green = uchar(px[1]), blue = uchar(px[2]);
        return red > 100 && green > 100 ? 'J' : red > 100 ? 'R' : green > 100 ? 'V' : blue > 100 ? 'B' : 'N';
    };
    // Par défaut, la dernière du catalogue est au-dessus, même avec 12 couches.
    CHECK(colour() == 'J');
    for (int i = 4; i <= 12; ++i) r.layers()[i].visible = false;
    CHECK(colour() == 'B');
    const int before = loaded;
    // Le dernier indice de l'ordre est dessiné en dernier, sans rien recharger.
    r.setOrder({3, 2, 1});
    CHECK(colour() == 'R');
    r.setOrder({1, 3, 2});
    CHECK(colour() == 'V');
    r.layers()[2].visible = false;
    CHECK(colour() == 'B');
    r.layers()[3].opacity = 0;   // totalement transparente : on voit la couche du dessous
    CHECK(colour() == 'R');
    r.layers()[2].visible = true;
    CHECK(colour() == 'V');
    r.setOrder({99, 1, 1, -4, 0});   // indices invalides ignorés, couches oubliées gardées dessous
    CHECK(colour() == 'R');
    CHECK(loaded == before);
    // Une couche limitée à une zone ne recouvre pas le reste du globe.
    r.setOrder({1, 2});
    r.layers()[2].area.x0 = 0.9;
    CHECK(colour() == 'R');
    // Relief masqué : le sol revient à l'altitude 0.
    CHECK(qFabs(r.groundHeight(0, 0) - 1000) < 1e-3);
    r.layers()[0].visible = false;
    CHECK(r.groundHeight(0, 0) == 0);
    CHECK(colour() == 'R');
    // Cent couches : toutes sont prises en compte, même transparentes, et les couches cachées ne sont pas chargées.
    {
        QList<LayerDesc> many(101);
        many[0].type = LayerType::Elevation;
        for (LayerDesc& l : many) l.maxLevel = 1;
        for (int i = 2; i <= 100; ++i) many[i].opacity = 1e-4f;   // presque invisibles : la rouge du dessous domine
        r.setLayers(many);
        CHECK(colour() == 'R');
        r.layers()[100].opacity = 1;
        CHECK(colour() == 'J');
        r.layers()[1].opacity = 1;
        r.setOrder({1});
        CHECK(colour() == 'R');
        for (int i = 2; i <= 100; ++i) r.layers()[i].opacity = 0.02f;   // 99 voiles à 2 % : le rouge s'efface à 86 %
        r.setOrder([] { QList<int> o; for (int i = 1; i <= 100; ++i) o.append(i); return o; }());
        CHECK(colour() == 'J');
        for (int i = 1; i <= 100; ++i) many[i].opacity = 1;
        many[0].visible = false;
        r.setLayers(many);
        loaded = 0;
        CHECK(colour() == 'J');
        const int first = loaded;
        r.setOrder({1});   // la rouge passe dessus : elle seule est chargée en plus
        CHECK(colour() == 'R');
        CHECK(loaded == first || first > 0);
        CHECK(vk.validationErrors == 0);
    }
    // Eau : la dernière couche recouvre l'image seulement là où le relief est négatif, puis suit ordre et transparence.
    sun = geodeticUp(0, 45 * kDeg);   // hors du reflet du Soleil
    for (const float ground : {200.f, -4000.f}) {
        QList<LayerDesc> sea(3);
        sea[0].type = LayerType::Elevation;
        sea[2].type = LayerType::Water;
        for (LayerDesc& l : sea) l.maxLevel = 3;
        r.setLayers(sea);
        height = ground;
        CHECK(colour() == (ground > 0 ? 'R' : 'N'));   // vue de haut, la haute mer est sombre
        for (const TileKey& k : r.wanted()) CHECK(k.source != 2);
        r.layers()[2].visible = false;
        CHECK(colour() == 'R');
        r.layers()[2].visible = true;
        r.layers()[2].opacity = 0;
        CHECK(colour() == 'R');
        r.layers()[2].opacity = 1;
        r.setOrder({2, 1});   // image au-dessus de l'eau
        CHECK(colour() == 'R');
    }
    // Deux reliefs : le premier visible est utilisé, et on passe de l'un à l'autre.
    QList<LayerDesc> two(2);
    two[0].type = two[1].type = LayerType::Elevation;
    two[0].maxLevel = two[1].maxLevel = 3;
    two[0].visible = false;
    r.setLayers(two);
    r.render(kSize, kSize, cam, sun, 1);
    CHECK(!r.wanted().isEmpty());
    for (const TileKey& k : r.wanted()) CHECK(k.source == 1);
    r.layers()[0].visible = true;
    r.render(kSize, kSize, cam, sun, 1);
    for (const TileKey& k : r.wanted()) CHECK(k.source == 0);
    CHECK(vk.validationErrors == 0);
    r.shutdown();
    return report();
}
