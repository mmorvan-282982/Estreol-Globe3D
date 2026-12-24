/**
 * @file
 * @brief Tests du noyau, sans GPU ni réseau.
 */
#include "compute/ReliefProcessor.h"
#include "core/Quadtree.h"
#include "core/Synthetic.h"
#include "Check.h"
#include "app/ColumnLayout.h"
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
        double worst = 0; int far = 0;
        for (size_t i = 0; i < dc.size(); ++i) {
            const double e = qFabs(dc[i] - dg[i]);
            worst = qMax(worst, e); far += e > 1e-3;
        }
        CHECK(hc == hg);
        CHECK(far == 0);
        say(QStringLiteral("  %1 : écart max %2, %3 valeurs > 1e-3").arg(rp.backendName()).arg(worst).arg(far));
    }
#endif
    return report();
}
