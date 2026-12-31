/**
 * @file
 * @brief Fonctions propres au moteur Vulkan : cumul temporel, choix de la meilleure couche, photos de façades, mémoire.
 */
#include "Check.h"
#include "Headless.h"
#include "VectorTileWriter.h"
#include "Synthetic.h"
#include <QCoreApplication>
using namespace gf;

namespace {
/** @brief Répond aux demandes du moteur jusqu'à ce que rien ne manque. */
template <class Make>
void settle(GlobeRenderer& r, int w, int h, const Camera& cam, const Vec3d& sun, const Make& make) {
    for (int pass = 0; pass < 80; ++pass) {
        r.render(w, h, cam, sun, 1);
        if (r.wanted().isEmpty() && !r.uploadsPending()) break;
        for (const TileKey& k : r.wanted()) { TilePayload p; p.key = k; make(p); r.submit(std::move(p)); }
    }
}
/** @brief Écart moyen entre deux images, en niveaux de 0 à 255. */
double difference(const QByteArray& a, const QByteArray& b) {
    if (a.size() != b.size() || a.isEmpty()) return 255;
    double sum = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        if (i % 4 != 3) sum += qAbs(int(uchar(a[i])) - int(uchar(b[i])));
    return sum / double(a.size() / 4 * 3);
}
/** @brief Relief plat. */
void flat(TilePayload& p) {
    p.ok = true;
    p.width = p.height = 4;
    p.heights.fill(100.f, 16);
    p.minHeight = p.maxHeight = 100;
    p.derived.fill(0.f, 64);
}
/** @brief Image d'une seule couleur, transparente à droite si demandé. */
void plain(TilePayload& p, int r, int g, int b, bool half = false) {
    p.ok = true;
    p.width = p.height = 256;
    for (int i = 0; i < 65536; ++i) p.rgba.append(char(r)).append(char(g)).append(char(b)).append(char(half && i % 256 > 127 ? 0 : 255));
}

/** @brief Le passage d'un écran à l'autre doit retomber sur la projection directe. */
void matrices() {
    Camera a, b;
    a.lat = b.lat = 45 * kDeg;
    a.range = 1000;
    b.range = 1100;
    b.heading = 0.1;
    b.tilt = 0.4;
    const auto state = [](const Camera& c) { const CameraFrame f = c.frame(1.5); return ViewState{f.position, f.right, f.up, f.forward, f.tanHalfFov * 1.5, f.tanHalfFov, 0.7}; };
    const ViewState va = state(a), vb = state(b);
    const auto project = [](const ViewState& v, const Vec3d& p, double c[4]) {
        const Vec3d d = p - v.position;
        c[0] = dot(d, v.right) / v.tanX; c[1] = dot(d, v.up) / v.tanY; c[2] = v.nearPlane; c[3] = dot(d, v.forward);
    };
    float m[16];
    clipToClip(va, vb, m);
    const Vec3d p = toEcef({45 * kDeg + 1e-5, 6 * kDeg + 2e-5, 12});
    double ca[4], cb[4];
    project(va, p, ca);
    project(vb, p, cb);
    double got[4] = {};
    for (int row = 0; row < 4; ++row)
        for (int c = 0; c < 4; ++c) got[row] += double(m[c * 4 + row]) * ca[c];
    for (int k = 0; k < 3; ++k) CHECK(qFabs(got[k] / got[3] - cb[k] / cb[3]) < 1e-3);
}
}

/** @brief Point d'entrée ; rend 0 si tout passe, 77 sans Vulkan 1.3. */
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    matrices();
    if (args.size() < 2) return 2;
    vk::Context vk;
    GlobeRenderer r;
    QString error;
    if (!headless::open(vk, error)) { say(error); return failures() ? report() : 77; }
    if (!r.init(vk, args[1], nullptr, error)) { say(error); return 1; }
    say(vk.describe());
    int width = 0;

    // --- Cumul temporel : l'image agrandie doit ressembler davantage à la vraie qu'un simple agrandissement.
    {
        QList<LayerDesc> layers(2);
        layers[0].type = LayerType::Elevation;
        layers[0].maxLevel = 7;
        layers[1].maxLevel = 7;
        const auto world = [](TilePayload& p) {
            p.ok = true;
            p.width = p.height = 256;
            if (p.key.source == 1) { p.rgba = syntheticTile(SyntheticKind::Imagery, p.key.id); return; }
            HeightStack s;
            s.push(HeightEncoding().decode(syntheticTile(SyntheticKind::Elevation, p.key.id)), QList<float>(65536, 1.f));
            static ReliefProcessor relief;
            p.ok = relief.process(s, p.key.id, p);
        };
        r.setLayers(layers);
        r.settings.smoothEdges = r.settings.sharpen = false;
        Camera cam;
        cam.lat = 45 * kDeg;
        cam.lon = 7 * kDeg;
        cam.range = 4e6;
        const Vec3d sun = geodeticUp(20 * kDeg, 20 * kDeg);
        constexpr int W = 320, H = 200;
        settle(r, W * 4, H * 4, cam, sun, world);   // vérité : quatre fois plus de points dans chaque sens, puis moyenne
        const QByteArray big = headless::image(r, width);
        QByteArray truth(qsizetype(W) * H * 4, '\0');
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                for (int c = 0; c < 3; ++c) {
                    int sum = 0;
                    for (int k = 0; k < 16; ++k) sum += uchar(big[(qsizetype(y * 4 + k / 4) * W * 4 + x * 4 + k % 4) * 4 + c]);
                    truth[(qsizetype(y) * W + x) * 4 + c] = char(sum / 16);
                }
        r.settings.upscale = Upscale::Off;
        settle(r, W, H, cam, sun, world);
        const double once = difference(headless::image(r, width), truth);
        settle(r, W / 2, H / 2, cam, sun, world);   // simple agrandissement d'une image deux fois plus petite
        const QByteArray half = headless::image(r, width);
        QByteArray stretched(truth.size(), '\0');
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                for (int c = 0; c < 4; ++c) stretched[(qsizetype(y) * W + x) * 4 + c] = half[(qsizetype(y / 2) * (W / 2) + x / 2) * 4 + c];
        const double naive = difference(stretched, truth);
        double result[2] = {};
        for (const Upscale mode : {Upscale::Native, Upscale::Performance}) {
            r.settings.upscale = mode;
            settle(r, W, H, cam, sun, world);
            CHECK(r.converging());
            for (int k = 0; k < 64; ++k) r.render(W, H, cam, sun, 1);
            CHECK(!r.converging());
            CHECK(r.stats.renderWidth == (mode == Upscale::Native ? W : W / 2) && r.stats.renderHeight == (mode == Upscale::Native ? H : H / 2));
            result[mode == Upscale::Native ? 0 : 1] = difference(headless::image(r, width), truth);
        }
        // En mouvement : le cumul doit suivre la caméra sans traînée. On compare à l'image fixe du même endroit.
        for (int k = 0; k < 24; ++k) { cam.lon -= 0.0015; cam.heading += 0.004; r.render(W, H, cam, sun, 1); }
        settle(r, W, H, cam, sun, world);
        const QByteArray moving = headless::image(r, width);
        r.settings.upscale = Upscale::Off;
        settle(r, W, H, cam, sun, world);
        const double trail = difference(moving, headless::image(r, width));
        say(QStringLiteral("Écart à la vérité : %1 en une image, %2 cumulée ; à demi-taille, %3 agrandie simplement, %4 cumulée ; %5 après un mouvement")
                .arg(once, 0, 'f', 2).arg(result[0], 0, 'f', 2).arg(naive, 0, 'f', 2).arg(result[1], 0, 'f', 2).arg(trail, 0, 'f', 2));
        CHECK(result[0] < once);
        CHECK(result[1] < 0.75 * naive);
        CHECK(trail < 1.5 * naive);
        // Un changement de taille ou de mode ne laisse ni image vide ni erreur.
        r.settings.upscale = Upscale::Balanced;
        for (int s : {64, 333, 100}) { r.render(s, s, cam, sun, 1); CHECK(headless::image(r, width).size() == qsizetype(s) * s * 4 && width == s); }
        r.settings.upscale = Upscale::Off;
        r.settings.smoothEdges = r.settings.sharpen = true;
    }

    // --- Meilleure couche : quatre photos, la plus fine disponible l'emporte à chaque endroit, quel que soit l'ordre de la liste.
    {
        enum { Relief, Fine, World, Middle, Map };
        QList<LayerDesc> layers(5);
        layers[Relief].type = LayerType::Elevation;
        for (LayerDesc& l : layers) l.maxLevel = 8;
        for (int i : {Fine, World, Middle}) layers[i].photo = true;
        layers[Fine].minLevel = 6;
        layers[Fine].maxLevel = 12;
        layers[Middle].maxLevel = 10;
        layers[Map].visible = false;
        Camera cam;
        cam.lat = 45 * kDeg;
        cam.lon = 7 * kDeg;
        cam.range = 60000;
        const Vec3d sun = geodeticUp(cam.lat, cam.lon);
        int asked[5] = {};
        bool missing = false, half = false;
        const auto make = [&](TilePayload& p) {
            ++asked[p.key.source];
            if (p.key.source == Relief) flat(p);
            else if (p.key.source == Fine) { if (missing) p.permanentFailure = true; else plain(p, 255, 0, 0, half); }
            else if (p.key.source == World) plain(p, 0, 0, 255);
            else if (p.key.source == Middle) plain(p, 0, 255, 0);
            else plain(p, 255, 255, 0);
        };
        const auto colour = [&] {
            settle(r, 64, 64, cam, sun, make);
            const QByteArray c = headless::pixel(r, 32, 32);
            const int red = uchar(c[0]), green = uchar(c[1]), blue = uchar(c[2]);
            return red > 100 && green > 100 ? 'J' : red > 100 ? 'R' : green > 100 ? 'V' : blue > 100 ? 'B' : 'N';
        };
        const auto restart = [&] { for (int& a : asked) a = 0; r.setLayers(layers); };
        r.settings.atmosphere = r.settings.stars = false;
        r.settings.farMonuments = false;   // une image ne montre que ce que le test y met
        r.settings.bestLayer = true;
        restart();
        CHECK(colour() == 'R' && r.stats.baseLayer == Fine);
        CHECK(r.stats.baseResolution > 0);
        // Après chargement, un déplacement ne demande plus que la photo la plus fine.
        for (int& a : asked) a = 0;
        cam.lon += 0.002;   // une tuile plus loin, dans une zone déjà connue de loin
        CHECK(colour() == 'R');
        CHECK(asked[Fine] > 0 && asked[World] == 0 && asked[Middle] == 0);
        // Absente ici : la suivante prend le relais.
        missing = true;
        restart();
        CHECK(colour() == 'V' && r.stats.baseLayer == Middle);
        // Décochée : jamais demandée.
        missing = false;
        layers[Fine].visible = false;
        restart();
        CHECK(colour() == 'V' && asked[Fine] == 0);
        layers[Fine].visible = true;
        // Une vraie finesse annoncée moins bonne que le niveau maximal est prise en compte.
        layers[Fine].resolution = 500;
        restart();
        CHECK(colour() == 'V');
        layers[Fine].resolution = 0;
        // Une carte cochée reste au-dessus des photos ; de loin, seule la photo mondiale existe.
        layers[Map].visible = true;
        restart();
        CHECK(colour() == 'J');
        layers[Map].visible = false;
        layers[Middle].minLevel = 6;
        restart();
        cam.range = 2e7;
        CHECK(colour() == 'B' && asked[Fine] == 0 && asked[Middle] == 0);
        cam.range = 60000;
        // Zones vides de la photo fine : la suivante se voit au travers.
        half = true;
        restart();
        settle(r, 64, 64, cam, sun, make);
        int red = 0, green = 0;
        const QByteArray all = headless::image(r, width);
        for (qsizetype i = 0; i < all.size(); i += 4) { red += uchar(all[i]) > 100; green += uchar(all[i + 1]) > 100; }
        CHECK(red > 400 && green > 400);
        // Mode manuel : l'ordre de la liste, même si la photo du dessus est grossière.
        half = false;
        r.settings.bestLayer = false;
        restart();
        r.setOrder({Fine, Middle, World});
        CHECK(colour() == 'B');
        r.settings.bestLayer = true;
    }

    // --- Photo de façade : le mur prend la couleur de la photo, dans le bon sens, et les places sont rendues.
    {
        QList<LayerDesc> layers(2);
        layers[0].type = LayerType::Elevation;
        layers[0].maxLevel = 15;
        layers[1].type = LayerType::Buildings;
        layers[1].minLevel = 15;
        Camera cam;
        cam.lat = 48.85 * kDeg;
        cam.lon = 2.35 * kDeg;
        cam.range = 90;
        cam.tilt = 80 * kDeg;   // regard vers le nord : le mur sud est de face
        cam.targetHeight = 112;
        const Vec3d sun = lightDirection(cam.lat, cam.lon, 180 * kDeg, 30 * kDeg);
        QSharedPointer<BuildingMesh> mesh;
        TileKey key;
        const auto make = [&](TilePayload& p) {
            if (p.key.source == 0) { flat(p); return; }
            const TileId id = p.key.id;
            const double x = (lonToTile(cam.lon, 15) - id.x) * 4096, y = (latToTile(cam.lat, 15) - id.y) * 4096, half = 14 / metersPerPixel(15, cam.lat, 4096);
            VectorTileWriter w;
            const bool here = x >= 0 && x < 4096 && y >= 0 && y < 4096;
            if (here) w.polygon({{{x - half, y - half}, {x + half, y - half}, {x + half, y + half}, {x - half, y + half}}}, {{"render_height", 25}});
            p.buildings = QSharedPointer<BuildingMesh>::create();
            p.ok = decodeBuildings(w.tile("building"), id, BuildingSchema(), *p.buildings);
            if (here) { mesh = p.buildings; key = p.key; }
        };
        r.setLayers(layers);
        settle(r, 128, 128, cam, sun, make);
        CHECK(r.stats.buildings == 1 && r.stats.facades == 0 && mesh);
        const QByteArray before = headless::image(r, width);
        QByteArray photo;   // moitié gauche rouge, moitié droite verte, haut bleu
        for (int row = 0; row < kFacadeSide; ++row)
            for (int col = 0; col < kFacadeSide; ++col) photo.append(char(row >= 64 && col < 128 ? 220 : 0)).append(char(row >= 64 && col >= 128 ? 220 : 0)).append(char(row < 64 ? 220 : 0)).append(char(-1));
        const auto refine = [&](double ridge) {
            BuildingFix fix;
            fix.building = 0;
            fix.top = 25;
            fix.ridge = ridge;
            fix.gable = ridge > 0 ? 3 : -1;
            fix.photos = {{3, 0}};   // mur 3 : du coin sud-est au coin sud-ouest
            TilePayload p;
            p.key = key;
            p.ok = p.refined = true;
            p.buildings = QSharedPointer<BuildingMesh>::create();
            rebuildBuildings(*mesh, {fix}, {photo}, *p.buildings);
            r.submit(std::move(p));
            settle(r, 128, 128, cam, sun, make);
        };
        refine(0);
        CHECK(r.stats.facades == 1);
        const auto dominant = [&](int x, int y) { const QByteArray c = headless::pixel(r, x, y); const int a = uchar(c[0]), b = uchar(c[1]), d = uchar(c[2]); return a > b + 30 && a > d + 30 ? 'R' : b > a + 30 && b > d + 30 ? 'V' : d > a + 30 && d > b + 30 ? 'B' : '?'; };
        // Vu depuis le sud, l'est est à droite : le début du mur, donc la gauche de la photo, est à droite de l'image.
        CHECK(dominant(80, 60) == 'R' && dominant(48, 60) == 'V');
        int blue = 0;
        for (int y = 64; y < 128; ++y) blue += dominant(64, y) == 'B';
        CHECK(blue > 4);
        r.settings.facadePhotos = false;
        settle(r, 128, 128, cam, sun, make);
        CHECK(difference(headless::image(r, width), before) < 1.0);
        r.settings.facadePhotos = true;
        for (int k = 0; k < 5; ++k) refine(k % 2 ? 6 : 0);   // les places sont rendues à chaque remplacement
        CHECK(r.stats.facades == 1 && r.stats.buildings == 1);
        refine(6);   // pignon : l'image monte plus haut au milieu
        settle(r, 128, 128, cam, sun, make);
        const QByteArray gabled = headless::image(r, width);
        CHECK(difference(gabled, before) > 1.0);
        r.setLayers(layers);
        r.render(128, 128, cam, sun, 1);
        CHECK(r.stats.facades == 0);
    }
    CHECK(r.reloadShaders(error));
    r.render(64, 64, Camera(), geodeticUp(0, 0), 2);
    CHECK(vk.validationErrors == 0);
    r.shutdown();
    r.shutdown();   // sans effet
    return report();
}
