/**
 * @file
 * @brief Tests du noyau, sans GPU ni réseau.
 */
#include "compute/ReliefProcessor.h"
#include "core/Quadtree.h"
#include "core/Synthetic.h"
#include "Check.h"
#include "app/AppConfig.h"
#include "app/ColumnLayout.h"
#include "app/Coordinates.h"
#include "app/FetchQueue.h"
#include "data/WorldWindConfig.h"
#include <QFile>
#include <QTemporaryDir>
#include <QSet>

using namespace gf;

/**
 * @brief Fabrique une grille à partir d'une fonction.
 *
 * @details Appelle la fonction pour chaque pixel, ligne par ligne.
 *
 * @param n pixels par côté
 * @param f valeur en fonction de la colonne et de la ligne
 * @return n × n valeurs
 */
static QList<float> grid(int n, float (*f)(int, int)) {
    QList<float> v;
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) v.push_back(f(x, y));
    return v;
}

/**
 * @brief Exécute les tests.
 *
 * @details Contrôle à la suite les conversions géodésiques, les tuiles, le Soleil, la lumière, les rayons,
 * l'analyse et la fusion du relief, puis la sélection des tuiles. Avec CUDA, compare aussi ses résultats à ceux du
 * C.
 *
 * @return 0 si tout est correct
 */
int main() {
    // Aller-retour géodésique, pôles compris.
    for (double lat = -90; lat <= 90; lat += 7.5)
        for (double lon = -175; lon < 180; lon += 35)
            for (double h : {-400.0, 0.0, 8848.0, 4.0e5}) {
                const Geodetic g{lat * kDeg, lon * kDeg, h}, b = toGeodetic(toEcef(g));
                CHECK(qFabs(b.lat - g.lat) < 1e-11 && qFabs(b.h - h) < 1e-5);
                if (qFabs(lat) < 89) CHECK(qFabs(b.lon - g.lon) < 1e-11);
            }
    CHECK(qFabs(length(toEcef({kPi / 2, 0, 0})) - 6356752.314245) < 1e-3);

    // Tuiles.
    CHECK(qFabs(tileLat(0, 0) / kDeg - 85.0511287798) < 1e-8);
    CHECK(qFabs(latToTile(tileLat(37.25, 7), 7) - 37.25) < 1e-9);
    CHECK((TileId{5, 17, 11}.ancestor(3) == TileId{3, 4, 2}));

    // Soleil : solstice de juin et de décembre 2026, midi UTC près du méridien 0.
    Vec3d s = sunDirection(1782043200.0);   // 2026-06-21 12:00 UTC
    CHECK(qFabs(qAsin(s.z) / kDeg - 23.44) < 0.05 && qFabs(qAtan2(s.y, s.x) / kDeg) < 1.0);
    s = sunDirection(1797854400.0);         // 2026-12-21 12:00 UTC
    CHECK(qFabs(qAsin(s.z) / kDeg + 23.44) < 0.05);

    // Lumière libre : aller-retour orientation / inclinaison, et plein nord au ras du sol.
    for (double az : {-170.0, -45.0, 0.0, 90.0}) for (double el : {-10.0, 5.0, 60.0}) {
        double a = 0, e = 0;
        lightAngles(lightDirection(0.8, -2.0, az * kDeg, el * kDeg), 0.8, -2.0, a, e);
        CHECK(qFabs(a - az * kDeg) < 1e-9 && qFabs(e - el * kDeg) < 1e-9);
    }
    CHECK(lightDirection(0, 0, 0, 0).z > 0.999999 && lightDirection(0, 0, kPi / 2, 0).y > 0.999999);

    // Configuration : l'ordre, les cases et la transparence sont retrouvés, même si le catalogue a changé.
    {
        const auto layer = [](const char* name, LayerType type, bool visible) {
            LayerSource s;
            s.desc.name = QString::fromUtf8(name);
            s.desc.type = type;
            s.desc.visible = visible;
            return s;
        };
        const LayerType image = LayerType::Imagery, relief = LayerType::Elevation;
        QList<LayerSource> a = {layer("R1", relief, true), layer("R2", relief, false), layer("A", image, true), layer("Mer", LayerType::Water, true), layer("B", image, false)};
        a[0].desc.visible = false;
        a[1].desc.visible = true;
        a[2].desc.opacity = 0.25f;
        a[4].desc.visible = true;
        const QList<LayerState> saved = layerStates(a, {4, 2, 3});
        CHECK(saved.size() == 5 && saved.at(2).name == QStringLiteral("B"));
        // Même catalogue.
        QList<LayerSource> b = {layer("R1", relief, true), layer("R2", relief, false), layer("A", image, true), layer("Mer", LayerType::Water, true), layer("B", image, false)};
        CHECK(applyLayerStates(b, saved) == QList<int>({4, 2, 3}));
        CHECK(!b[0].desc.visible && b[1].desc.visible && b[2].desc.opacity == 0.25f && b[4].desc.visible);
        // Couche ajoutée, couche supprimée, nouveau relief coché d'origine.
        QList<LayerSource> c = {layer("R0", relief, true), layer("R1", relief, true), layer("R2", relief, false), layer("Zéro", image, true), layer("A", image, true), layer("Neuve", image, true), layer("Mer", LayerType::Water, true)};
        CHECK(applyLayerStates(c, saved) == QList<int>({3, 4, 5, 6}));
        CHECK(!c[0].desc.visible && !c[1].desc.visible && c[2].desc.visible && c[5].desc.visible);
        // Rien d'enregistré : ordre du catalogue et un seul relief.
        QList<LayerSource> d = {layer("R1", relief, true), layer("R2", relief, true), layer("A", image, true), layer("B", image, false)};
        CHECK(applyLayerStates(d, {}) == QList<int>({2, 3}) && d[0].desc.visible && !d[1].desc.visible);
        // Chaque réglage a une clé unique et une valeur d'origine dans ses bornes.
        RenderSettings s;
        QStringList keys;
        eachSetting(s, [&](const char* k, float& v, float lo, float hi) { CHECK(v >= lo && v <= hi && !keys.contains(QString::fromUtf8(k))); keys.append(QString::fromUtf8(k)); },
                    [&](const char* k, bool&) { CHECK(!keys.contains(QString::fromUtf8(k))); keys.append(QString::fromUtf8(k)); });
        CHECK(keys.size() == 24);
    }

    // Coordonnées GPS : formats acceptés, puis textes qui n'en sont pas.
    {
        const struct { const char* text; double lat, lon; } good[] = {
            {"48.8584, 2.2945", 48.8584, 2.2945}, {" 48.8584 2.2945 ", 48.8584, 2.2945}, {"48,8584 2,2945", 48.8584, 2.2945},
            {"48,8584, 2,2945", 48.8584, 2.2945}, {"48,2", 48, 2}, {"-33.8567,151.2152", -33.8567, 151.2152},
            {"48°51'30.24\"N 2°17'40.2\"E", 48.8584, 2.2945}, {"48°51′30.24″ N, 2°17′40.2″ O", 48.8584, -2.2945},
            {"2.2945E 48.8584N", 48.8584, 2.2945}, {"S 33 51.402 E 151 12.912", -33.8567, 151.2152},
            {"https://www.google.com/maps/@48.8584,2.2945,15z", 48.8584, 2.2945},
            {"https://www.google.com/maps/place/X/@48.1,2.1,17z/data=!3m1!8m2!3d48.8584!4d2.2945", 48.8584, 2.2945},
            {"https://www.google.com/maps/search/?api=1&query=-33.8567%2C151.2152", -33.8567, 151.2152}};
        for (const auto& g : good) {
            double lat = 0, lon = 0;
            CHECK(parseCoordinates(QString::fromUtf8(g.text), lat, lon));
            CHECK(qAbs(lat - g.lat) < 1e-6 && qAbs(lon - g.lon) < 1e-6);
        }
        for (const char* bad : {"", "Paris", "12 rue de la Paix", "75002", "91.5, 2", "48.85, 200", "48 75 0 N 2 0 0 E", "48N 2N", "1 2 3",
                                "Évry 2", "https://www.google.com/maps/place/Paris", "nes 4 5"}) {
            double lat = 7, lon = 7;
            CHECK(!parseCoordinates(QString::fromUtf8(bad), lat, lon) && lat == 7 && lon == 7);
        }
    }

    // File de téléchargement : un serveur en panne ne prive pas les autres, et l'avancement est juste.
    {
        FetchQueue q;
        const QString dead = QStringLiteral("panne"), good = QStringLiteral("bon");
        int started = 0;
        for (int i = 0; i < 100; ++i) started += q.admit({0, {9, i, 0}}, dead);
        CHECK(started == FetchQueue::kPerHost);
        CHECK(q.admit({1, {9, 0, 0}}, good) && !q.admit({1, {9, 0, 0}}, good));
        CHECK(q.finish({1, {9, 0, 0}}, FetchQueue::Outcome::Received) == 0);
        int changes = 0;
        for (int i = 0; i < 6; ++i) changes += q.finish({0, {9, i, 0}}, FetchQueue::Outcome::Failed);
        CHECK(changes == -1 && q.isDown(0) && !q.isDown(1) && q.active() == 0);
        CHECK(q.admit({0, {9, 7, 0}}, dead) && !q.admit({0, {9, 8, 0}}, dead));   // une seule tentative à la fois
        for (int i = 0; i < 6; ++i) CHECK(q.admit({1, {8, i, 0}}, good));
        CHECK(!q.admit({1, {8, 6, 0}}, good));
        q.release({1, {8, 0, 0}});   // réponse reçue, décodage en cours : la place est libre
        CHECK(q.admit({1, {8, 6, 0}}, good) && q.contains({1, {8, 0, 0}}));
        CHECK(q.finish({0, {9, 7, 0}}, FetchQueue::Outcome::Received) == 1 && !q.isDown(0));
        for (int i = 0; i < 7; ++i) q.finish({1, {8, i, 0}}, FetchQueue::Outcome::Absent);
        CHECK(!q.isDown(1) && q.active() == 0 && q.percent(15) == 50);   // 15 terminées, 15 restantes
        CHECK(q.percent(0) == 100 && q.percent(5) == 0);
        for (int i = 0; i < 100; ++i) q.admit({2, {9, i, 0}}, QString());
        CHECK(q.full() && q.active() == FetchQueue::kTotal);
    }

    // Orientation libre : la caméra ne bouge pas, la molette suit le regard, la vue ne penche jamais.
    {
        const Camera::Ground hills = [](double la, double lo) { return 800.0 + 600.0 * qSin(la * 900) * qCos(lo * 700); };
        for (const double start : {500.0, 2.0e4, 5.0e6}) {
            Camera c;
            c.range = start;
            c.tilt = 0.5;
            c.targetHeight = hills(c.lat, c.lon);
            const Vec3d eye = c.frame(1).position;
            bool sky = false, ground = false;
            for (int i = 0; i < 400; ++i) {
                const CameraFrame before = c.frame(1);
                const double yaw = 0.02 * qSin(i * 0.13), pitch = i < 100 ? 0.02 : i < 200 ? -0.02 : 0.015 * qSin(i * 0.05);
                c.turn(yaw, pitch, hills);
                const CameraFrame f = c.frame(1);
                CHECK(length(f.position - eye) < 0.01 + start * 5e-6);   // moins d'un centième de pixel
                CHECK(length(f.forward - before.forward) < 0.05);   // aucun saut quand la description change
                const Geodetic g = toGeodetic(f.position);
                CHECK(qFabs(dot(f.right, geodeticUp(g.lat, g.lon))) < 5e-3);
                (c.look > 0 ? sky : ground) = true;
            }
            CHECK(sky && ground);
            // Vers le ciel : on monte dans la direction du regard ; un cran arrière fait reculer.
            while (c.look < 1.9) c.turn(0, 0.05, hills);
            CameraFrame a = c.frame(1);
            c.zoom(1, hills);
            CameraFrame b = c.frame(1);
            CHECK(length(normalize(b.position - a.position) - a.forward) < 1e-3 && length(b.forward - a.forward) < 1e-6);
            // Vers le sol : on s'approche du point visé sans jamais traverser le terrain.
            while (c.look > 0 || c.tilt > 1.0) c.turn(0, -0.05, hills);
            a = c.frame(1);
            for (int i = 0; i < 200; ++i) c.zoom(1, hills);
            b = c.frame(1);
            const Geodetic g = toGeodetic(b.position);
            CHECK(length(normalize(b.position - a.position) - a.forward) < 1e-3 && g.h > hills(g.lat, g.lon));
            // Presque à l'horizon : beaucoup de crans, toujours au-dessus du sol.
            while (c.look < 1.55) c.turn(0, 0.02, hills);
            for (int i = 0; i < 60; ++i) {
                c.zoom(i % 7 == 6 ? -1 : 1, hills);
                const Geodetic p = toGeodetic(c.frame(1).position);
                CHECK(p.h > hills(p.lat, p.lon) + 1.0);
            }
        }
    }

    // Altitudes brutes 16 bits : signe, absence de donnée, réponse qui n'est pas une tuile.
    const QList<float> raw = HeightEncoding::bil16().decode(QByteArray("\xe8\x03\xff\xff\x00\x80\x18\xfc", 8));
    CHECK(raw == QList<float>({1000.f, -1.f, 0.f, -1000.f}));
    CHECK(HeightEncoding::rawSide(256 * 256 * 2) == 256 && HeightEncoding::rawSide(8) == 2);
    CHECK(HeightEncoding::rawSide(731) == 0 && HeightEncoding::rawSide(0) == 0);

    // worldwind.xml : valeurs lues, valeur absurde ignorée, commentaire ignoré, document refusé.
    {
        QTemporaryDir dir;
        auto load = [&](const char* body, WorldWindConfig& c) {
            const QString path = dir.filePath(QStringLiteral("w.xml"));
            QFile f(path);
            CHECK(f.open(QIODevice::WriteOnly) && f.write(QByteArray(body)) > 0);
            f.close();
            QString error;
            return c.load(path, error);
        };
        WorldWindConfig c;
        CHECK(load("<?xml version=\"1.0\"?><WorldWindConfiguration version=\"1\"><LayerList href=\"a/b.xml\"/>"
                   "<Property name=\"gov.nasa.worldwind.avkey.InitialLatitude\"\n value=\"-12.5\"/>"
                   "<Property name=\"x.InitialAltitude\" value=\"2e6\"/><Property name=\"x.VerticalExaggeration\" value=\"abc\"/>"
                   "<Property name=\"x.OfflineMode\" value=\"true\"/><!--<Property name=\"x.UrlProxyHost\" value=\"1.2.3.4\"/>-->"
                   "</WorldWindConfiguration>", c));
        CHECK(c.latitude == -12.5 && c.altitude == 2e6 && c.exaggeration == 1 && c.offline && !c.hasLongitude);
        CHECK(c.layerList == QStringLiteral("a/b.xml") && c.proxyHost.isEmpty());
        WorldWindConfig d;
        CHECK(!load("<WorldWindConfiguration><Property", d) && !load("<autre/>", d) && d.latitude == 38);
    }

    // Colonne de panneaux : place suffisante, partage, petit panneau préservé, panneau replié, vue minuscule.
    CHECK(shareHeight(1000, {400, 300}) == QList<int>({400, 300}));
    CHECK(shareHeight(800, {600, 900}) == QList<int>({400, 400}));
    CHECK(shareHeight(800, {900, 300}) == QList<int>({500, 300}));
    CHECK(shareHeight(800, {48, 900}) == QList<int>({48, 752}));
    CHECK(shareHeight(-5, {48, 48}) == QList<int>({0, 0}));

    // Rayon / ellipsoïde.
    double t = 0;
    CHECK(intersectEllipsoid({1e7, 0, 0}, {-1, 0, 0}, t) && qFabs(t - (1e7 - kWgsA)) < 1e-3);
    CHECK(!intersectEllipsoid({1e7, 0, 0}, {0, 1, 0}, t));

    // Relief : plan incliné. Pente exacte partout, bords compris.
    const int n = 64;
    QList<float> one(n * n, 1.f), mpp(n, 10.f), h(n * n), d(n * n * 4);
    GfReliefParams p = ReliefProcessor::defaults();
    auto plane = grid(n, [](int x, int y) { return 100.f + 5.f * x + 2.f * y; });
    CHECK(gf_relief_cpu(plane.data(), one.data(), 1, n, n, mpp.data(), &p, h.data(), d.data()) == 0);
    for (int i = 0; i < n * n; ++i) {
        CHECK(qFabs(d[qsizetype(i * 4)] - 0.5f) < 1e-3f);
        CHECK(qFabs(d[qsizetype(i * 4 + 1)] + 0.2f) < 1e-3f);   // y descend vers le sud
    }
    // Terrain plat : ciel entièrement visible. Fond de puits : ciel fermé.
    auto flat = grid(n, [](int, int) { return -12.5f; });
    gf_relief_cpu(flat.data(), one.data(), 1, n, n, mpp.data(), &p, h.data(), d.data());
    CHECK(h[5] == -12.5f && d[(32 * n + 32) * 4 + 2] == 1.f);
    auto pit = grid(n, [](int x, int y) { return qHypot(x - 32.f, y - 32.f) < 4 ? 0.f : 500.f; });
    gf_relief_cpu(pit.data(), one.data(), 1, n, n, mpp.data(), &p, h.data(), d.data());
    CHECK(d[(32 * n + 32) * 4 + 2] < 0.05f);

    // Fusion : la couche fine remplace le fond selon son poids.
    {
        QList<float> layers(qsizetype(2 * n * n), 100.f), w(qsizetype(2 * n * n), 1.f);
        for (int i = 0; i < n * n; ++i) { layers[qsizetype(n * n + i)] = 300.f; w[qsizetype(n * n + i)] = float(i % n) / (n - 1); }
        CHECK(gf_relief_cpu(layers.data(), w.data(), 2, n, n, mpp.data(), &p, h.data(), d.data()) == 0);
        CHECK(qFabs(h[0] - 100.f) < 1e-3f && qFabs(h[qsizetype(n - 1)] - 300.f) < 1e-3f);
        CHECK(qFabs(h[21] - (100.f + 200.f * 21 / 63)) < 1e-2f);
    }

    // Quadtree : aucune tuile parente d'une autre, le point visé est couvert, volume maîtrisé.
    for (double range : {3e7, 3e6, 2e5, 5e3})
        for (double tilt : {0.0, 60.0, 80.0}) {
            Camera c;
            c.range = range; c.tilt = tilt * kDeg; c.heading = 0.7;
            SelectParams sp;
            sp.cam = c.frame(16.0 / 9);
            const auto tiles = selectTiles(sp);
            QSet<TileId> set;
            for (auto& v : tiles) set.insert(v.id);
            bool covered = false, overlap = false;
            const TileId target{20, int(lonToTile(c.lon, 20)), int(latToTile(c.lat, 20))};
            for (auto& v : tiles) {
                covered |= target.ancestor(v.id.z) == v.id;
                for (int z = 0; z < v.id.z; ++z) overlap |= set.contains(v.id.ancestor(z));
            }
            CHECK(covered);
            CHECK(!overlap);
            CHECK(tiles.size() < 700);
            say(QStringLiteral("  portée %1 km, inclinaison %2 : %3 tuiles").arg(range / 1000).arg(tilt).arg(tiles.size()));
        }

    // Chaîne complète sur une tuile synthétique.
    ReliefProcessor rp;
    TilePayload out;
    const TileId id{8, 132, 90};
    const auto px = syntheticTile(SyntheticKind::Elevation, id);
    HeightStack stack;
    stack.push(HeightEncoding().decode(px), QList<float>(65536, 1.f));
    stack.push(QList<float>(65536, 250.f), QList<float>(65536, 0.3f));
    CHECK(rp.process(stack, id, out));
    CHECK(out.minHeight <= out.maxHeight && out.derived.size() == 256u * 256u * 4u);

#ifdef GF_WITH_CUDA
    if (rp.hasCuda()) {   // le GPU doit rendre les mêmes valeurs que le C
        QList<float> m(256), hc(65536), dc(262144), hg(65536), dg(262144);
        for (int y = 0; y < 256; ++y) m[y] = float(metersPerPixel(id.z, tileLat(id.y + (y + 0.5) / 256, id.z), 256));
        gf_relief_cpu(stack.heights.data(), stack.weights.data(), stack.count, 256, 256, m.data(), &p, hc.data(), dc.data());
        CHECK(gf_relief_cuda(stack.heights.data(), stack.weights.data(), stack.count, 256, 256, m.data(), &p, hg.data(), dg.data()) == 0);
        double worst = 0, heightWorst = 0;
        int far = 0, heightFar = 0;
        for (qsizetype i = 0; i < hc.size(); ++i) {
            const double e = qFabs(hc[i] - hg[i]);
            heightWorst = qMax(heightWorst, e); heightFar += e > 1e-3;
        }
        for (qsizetype i = 0; i < dc.size(); ++i) {
            const double e = qFabs(dc[i] - dg[i]);
            worst = qMax(worst, e); far += e > 1e-3;
        }
        CHECK(heightFar == 0);
        CHECK(far == 0);
        say(QStringLiteral("  %1 : écart altitude max %2 (%3 valeurs > 1e-3), dérivées max %4 (%5 > 1e-3)")
                .arg(rp.backendName()).arg(heightWorst).arg(heightFar).arg(worst).arg(far));
    }
#endif
    return report();
}
