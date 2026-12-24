/**
 * @file
 * @brief Film hors écran (Linux, EGL), pour contrôler le rendu.
 *
 * Usage : film <shaders> <clés> <images/s> <largeur> <hauteur> <image unique ou -1> [relief local] [imagerie
 * locale].
 * Écrit des images RGB brutes (origine en bas) sur la sortie standard.
 * Une ligne par clé : t lat lon portée cap inclinaison soleilLat soleilLon exagération courbes teintes pentes
 * opacitéLocale.
 */
#include "core/Synthetic.h"
#include "render/GlobeRenderer.h"
#include "OffscreenContext.h"
#include <QAtomicInt>
#include <QCoreApplication>
#include <QFile>
#include <QTextStream>
#include <QScopedPointer>
#include <QThread>
#include <functional>
#include <cstdio>
using namespace gf;
using offscreen::load;

/**
 * @brief Rend le film.
 *
 * @details Lit les images clés, crée un contexte hors écran et interpole la caméra par des courbes sans à-coups. À
 * chaque image, dessine la vue, charge les tuiles manquantes avec deux threads, puis récupère les pixels par le
 * même chemin asynchrone que l'application. Vérifie que les images reviennent dans l'ordre.
 *
 * @param argc nombre d'arguments
 * @param argv arguments
 * @return 0 en cas de succès, 77 si OpenGL n'est pas disponible
 */
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    argc = int(args.size());
    QTextStream err(stderr);
    if (argc < 7) return 2;
    QList<QList<double>> keys;
    QFile file(args[2]);
    if (!file.open(QIODevice::ReadOnly)) return 2;
    for (const QByteArray& line : file.readAll().split('\n')) {
        QList<double> k;
        for (const QByteArray& word : line.simplified().split(' ')) k.append(word.toDouble());
        if (k.size() == 13) keys.append(k);
    }
    if (keys.isEmpty()) return 2;
    const double fps = args[3].toDouble();
    const int W = args[4].toInt(), H = args[5].toInt(), only = args[6].toInt();

    if (!offscreen::create()) { err << "Contexte OpenGL 4.6 indisponible\n"; return 77; }

    GlobeRenderer r;
    QString error;
    if (!r.init(load, args[1], error)) { err << error << "\n"; return 1; }
    GlApi gl; gl.load(load);
    const bool coarse = argc > 7;
    LocalLayer dem, ortho;
    if (argc > 7 && args[7] != QStringLiteral("-") && !dem.add(args[7], {}, 32, 0, error)) { err << error << "\n"; return 1; }
    if (argc > 8 && !ortho.add(args[8], {}, 8, 0, error)) { err << error << "\n"; return 1; }
    QList<LayerDesc> layers = {{QStringLiteral("Relief"), LayerType::Elevation, BlendMode::Normal, 0, coarse ? 7 : 13},
                                     {QStringLiteral("Imagerie"), LayerType::Imagery, BlendMode::Normal, 0, coarse ? 7 : 12},
                                     {QStringLiteral("Nuit"), LayerType::Imagery, BlendMode::Night, 0, 8}};
    const int demBase = layers[0].maxLevel;
    layers[0].local = dem.coverage();
    if (!ortho.isEmpty()) { layers.push_back({QStringLiteral("Ortho"), LayerType::Imagery, BlendMode::Normal, 0, 0}); layers.last().world = false; layers.last().local = ortho.coverage(); }
    LayerDesc water;
    water.name = QStringLiteral("Eau");
    water.type = LayerType::Water;
    layers.push_back(water);
    r.setLayers(layers);
    auto option = [](const char* name, float value) { return qgetenv(name).isEmpty() ? value : qgetenv(name).toFloat(); };
    r.settings.waveHeight = option("GF_VAGUES", 1.5f);
    r.settings.windDirection = option("GF_VENT", 300.f);
    r.layers().last().opacity = option("GF_EAU", 1.f);
    ReliefProcessor relief;
    unsigned fbo = 0, tex = 0;
    gl.CreateTextures(glc::TEXTURE_2D, 1, &tex);
    gl.TextureStorage2D(tex, 1, 0x8058, W, H);
    gl.CreateFramebuffers(1, &fbo);
    gl.NamedFramebufferTexture(fbo, glc::COLOR_ATTACHMENT0, tex, 0);

    auto loadWanted = [&] {
        const QList<TileKey> todo = r.wanted();
        QAtomicInt next(0);
        auto work = [&] {
            for (int i; (i = next.fetchAndAddRelaxed(1)) < todo.size();) {
                TilePayload p; p.key = todo[i]; p.ok = true; p.width = p.height = 256;
                if (p.key.source == 0) {
                    const TileId base = p.key.id.ancestor(qMin(p.key.id.z, demBase));
                    const auto px = syntheticTile(SyntheticKind::Elevation, base);
                    HeightStack st;
                    st.push(upsampleFromAncestor(HeightEncoding().decode(px), 256, base, p.key.id), QList<float>(65536, 1.f));
                    const bool fine = dem.heights(p.key.id, st);
                    p.ok = (fine || base == p.key.id) && relief.process(st, p.key.id, p);
                } else if (p.key.source == 3) { p.rgba = ortho.imagery(p.key.id); p.ok = !p.rgba.isEmpty(); }
                else p.rgba = syntheticTile(p.key.source == 1 ? SyntheticKind::Imagery : SyntheticKind::Night, p.key.id);
                p.permanentFailure = !p.ok;
                r.submit(std::move(p));
            }
        };
        const QScopedPointer<QThread> a(QThread::create(work)), b(QThread::create(work));
        a->start(); b->start();
        a->wait(); b->wait();
        return todo.size();
    };
    // Interpolation cubique monotone par morceaux : départs et arrivées en douceur.
    auto at = [&](double t, qsizetype c) {
        const qsizetype n = keys.size();
        qsizetype i = 0;
        while (i + 2 < n && t >= keys[i + 1][0]) ++i;
        if (n == 1) return keys[0][c];
        auto val = [&](qsizetype k) { return c == 3 ? qLn(keys[k][c]) : keys[k][c]; };
        auto slope = [&](qsizetype k) {
            if (k == 0 || k + 1 == n) return 0.0;
            const double a = (val(k) - val(k - 1)) / (keys[k][0] - keys[k - 1][0]), b = (val(k + 1) - val(k)) / (keys[k + 1][0] - keys[k][0]);
            return a * b <= 0 ? 0.0 : 2 * a * b / (a + b);
        };
        const double h = keys[i + 1][0] - keys[i][0], u = qBound(0.0, (t - keys[i][0]) / h, 1.0), u2 = u * u, u3 = u2 * u;
        const double v = (2 * u3 - 3 * u2 + 1) * val(i) + (u3 - 2 * u2 + u) * h * slope(i) + (3 * u2 - 2 * u3) * val(i + 1) + (u3 - u2) * h * slope(i + 1);
        return c == 3 ? qExp(v) : v;
    };
    const int frames = qRound((keys.last()[0] - keys[0][0]) * fps);
    QFile out;
    if (!out.open(stdout, QIODevice::WriteOnly)) return 2;
    QByteArray px(qsizetype(W) * H * 3, '\0');
    int expected = only >= 0 ? only : 0;
    bool ordered = true;
    const std::function<void(const quint8*, int, int, int)> write = [&](const quint8* p, int, int, int tag) {
        ordered &= tag == expected++;
        char* d = px.data();
        for (qsizetype i = 0; i < qsizetype(W) * H; ++i) for (int c = 0; c < 3; ++c) d[i * 3 + c] = char(p[i * 4 + c]);
        out.write(px);
    };
    double ground = -1;
    for (int f = only >= 0 ? only : 0; f < (only >= 0 ? only + 1 : frames); ++f) {
        const double t = keys[0][0] + f / fps;
        Camera c;
        c.lat = at(t, 1) * kDeg; c.lon = at(t, 2) * kDeg; c.range = at(t, 3); c.heading = at(t, 4) * kDeg; c.tilt = at(t, 5) * kDeg;
        const Vec3d sun = geodeticUp(at(t, 6) * kDeg, at(t, 7) * kDeg);
        RenderSettings& s = r.settings;
        s.exaggeration = float(at(t, 8)); s.contours = float(at(t, 9)); s.hypsometry = float(at(t, 10)); s.slopeOverlay = float(at(t, 11)); s.contourInterval = 200;
        if (!qgetenv("GF_TEXEL").isEmpty()) s.texelError = qgetenv("GF_TEXEL").toFloat();
        if (r.layers()[3].type == LayerType::Imagery) r.layers()[3].opacity = float(at(t, 12));
        const bool first = ground < 0;
        for (int pass = 0; pass < (first ? 80 : 1); ++pass) {
            const double g = qMax(0.0, r.groundHeight(c.lat, c.lon)) * s.exaggeration;
            ground = first ? g : ground + (g - ground) * 0.05;   // la caméra ne suit pas chaque bosse
            c.targetHeight = ground;
            const Geodetic eye = toGeodetic(c.frame(1).position);
            const double floor = qMax(0.0, r.groundHeight(eye.lat, eye.lon)) * s.exaggeration + 250;
            if (eye.h < floor) { ground += (floor - eye.h) * (first ? 1 : 0.2); c.targetHeight = ground; }
            const double raise = double(option("GF_REGARD", 0.f)) * kDeg;   // relève le regard sans bouger la caméra
            Camera view = c;
            if (raise > 0) view.turn(0, raise, [&](double la, double lo) { return qMax(0.0, r.groundHeight(la, lo)) * s.exaggeration; });
            r.render(fbo, W, H, view, sun, 20 + t);
            const qsizetype todo = loadWanted();
            if (first && !todo && !r.uploadsPending()) break;
        }
        // Même chemin que la capture de l'application : copies asynchrones, rendues dans l'ordre.
        if (!r.capture(fbo, W, H, f)) { r.pollCaptures(write, true); r.capture(fbo, W, H, f); }
        r.pollCaptures(write, false);
    }
    r.pollCaptures(write, true);
    if (const unsigned e = gl.GetError()) err << QStringLiteral("erreur OpenGL %1\n").arg(e);
    err << QStringLiteral("tuiles %1, tuiles d'ombre %2\n").arg(r.stats.tiles).arg(r.stats.shadowTiles);
    return out.flush() && ordered ? 0 : 1;
}
