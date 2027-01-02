/**
 * @file
 * @brief Lumière avancée, place en mémoire des images et accord entre programme et shaders.
 */
#include "Check.h"
#include "Headless.h"
#include "VectorTileWriter.h"
#include <QCoreApplication>
#include <cmath>
#include <cstdio>
#ifdef GF_VERSION
#include <QDir>
#include <QTemporaryDir>
#endif

using namespace gf;

namespace {
constexpr int kW = 240, kH = 160;

/** @brief Rue entre deux murs, sur un sol plat et gris. */
struct Street {
    vk::Context vk;
    GlobeRenderer r;
    Camera cam;
    TileId id{15, 16598, 11273};
    QByteArray tile;

    explicit Street() {
        const double m = metersPerPixel(15, tileLat(id.y + 0.5, 15), 1), u = 4096 / m, c = m / 2;
        VectorTileWriter b;
        for (double y : {c - 20, c + 8})
            b.polygon({{{std::round((c - 80) * u), std::round(y * u)}, {std::round((c + 80) * u), std::round(y * u)}, {std::round((c + 80) * u), std::round((y + 12) * u)}, {std::round((c - 80) * u), std::round((y + 12) * u)}}},
                      {{"h", 18, nullptr}});
        tile = b.tile("b");
        cam.lat = tileLat(id.y + 0.5, 15);
        cam.lon = tileLon(id.x + 0.5, 15);
        cam.range = 40;
        cam.tilt = 78 * kDeg;
        cam.heading = 88 * kDeg;
        cam.targetHeight = 50;
    }
    void layers(int finest = 1) {
        QList<LayerDesc> l(3);
        l[0].type = LayerType::Elevation;
        l[0].maxLevel = 15;
        l[1].type = LayerType::Buildings;
        l[1].minLevel = 15;
        l[1].tileLevel = 15;
        l[2].type = LayerType::Imagery;
        l[2].maxLevel = finest;
        r.setLayers(l);
    }
    QByteArray draw(double elevation, int side = 4) {
        const Vec3d sun = lightDirection(cam.lat, cam.lon, 200 * kDeg, elevation * kDeg);
        for (int n = 0; n < 60; ++n) {
            r.render(kW, kH, cam, sun, 3 + n * 10);
            if (r.wanted().isEmpty() && !r.uploadsPending()) break;
            for (const TileKey& k : r.wanted()) {
                TilePayload p;
                p.key = k;
                p.ok = true;
                if (k.source == 0) {
                    p.width = p.height = 4;
                    p.heights.fill(50.f, 16);
                    p.minHeight = p.maxHeight = 50;
                    for (int i = 0; i < 16; ++i) for (float v : {0.f, 0.f, 1.f, 0.f}) p.derived.append(v);
                } else if (k.source == 1) {
                    BuildingSchema s;
                    s.layer = "b";
                    s.height = "h";
                    p.buildings = QSharedPointer<BuildingMesh>::create();
                    decodeBuildings(k.id == id ? tile : QByteArray(), k.id, s, *p.buildings);
                } else {
                    p.width = p.height = side;
                    p.rgba = QByteArray(qsizetype(side) * side * 4, char(255));
                    for (qsizetype i = 0; i < p.rgba.size(); ++i) if (i % 4 != 3) p.rgba.data()[i] = char(120);
                }
                r.submit(std::move(p));
            }
        }
        r.render(kW, kH, cam, sun, 3);
        int w = 0;
        return headless::image(r, w);
    }
    void off() {
        RenderSettings& s = r.settings;
        s.indirectLight = s.haze = s.reflections = s.glow = s.wetness = s.groundDetail = s.nightLights = 0;
    }
};

/** @brief Clarté moyenne, de 0 à 255, d'un rectangle compté depuis le bas. */
double mean(const QByteArray& image, int x0, int y0, int x1, int y1, int channel = -1) {
    double sum = 0, n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            for (int c = 0; c < 3; ++c)
                if (channel < 0 || c == channel) { sum += uchar(image.at((qsizetype(y) * kW + x) * 4 + c)); ++n; }
    return sum / n;
}
double change(const QByteArray& a, const QByteArray& b) {
    double sum = 0;
    for (qsizetype i = 0; i < a.size(); ++i) sum += std::abs(int(uchar(a.at(i))) - int(uchar(b.at(i))));
    return sum / double(a.size());
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const QString shaders = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("spirv");
    Street s;
    QString error;
    if (!headless::open(s.vk, error)) { std::printf("ignoré : %s\n", error.toUtf8().constData()); return 77; }

#ifdef GF_VERSION
    {   // Des shaders d'une autre version sont refusés avec un message clair, au lieu de donner une Terre bleue.
        QTemporaryDir other;
        for (const QString& f : QDir(shaders).entryList(QDir::Files)) QFile::copy(shaders + QLatin1Char('/') + f, other.filePath(f));
        QFile::remove(other.filePath(QStringLiteral("version.txt")));
        QFile stamp(other.filePath(QStringLiteral("version.txt")));
        CHECK(stamp.open(QIODevice::WriteOnly) && stamp.write("0.1.0\n") > 0);
        stamp.close();
        GlobeRenderer wrong;
        QString why;
        CHECK(!wrong.init(s.vk, other.path(), nullptr, why));
        CHECK(why.contains(QStringLiteral("0.1.0")) && why.contains(QStringLiteral(GF_VERSION)));
        wrong.shutdown();
    }
#endif
    if (!s.r.init(s.vk, shaders, nullptr, error)) { std::printf("échec : %s\n", error.toUtf8().constData()); return 1; }
    s.layers();
    s.off();

    // Le sol prend la couleur de sa photo : un gris reste gris, et non bleu.
    const QByteArray plain = s.draw(60);
    CHECK(plain.size() == kW * kH * 4);
    const double red = mean(plain, 115, 111, 135, 117, 0), blue = mean(plain, 115, 111, 135, 117, 2);   // au bout de la rue, au soleil
    std::printf("sol : rouge %.0f, bleu %.0f\n", red, blue);
    CHECK(red > 40 && blue < red * 1.6);

    // Soleil bas, venu du sud : la rue est à l'ombre, une façade est éclairée.
    const QByteArray dry = s.draw(35);
    const auto with = [&](float RenderSettings::*field, float value, double elevation) {
        s.off();
        s.r.settings.*field = value;
        const QByteArray out = s.draw(elevation);
        s.off();
        return out;
    };
    const QByteArray bounced = with(&RenderSettings::indirectLight, 1.f, 35);
    // La façade ocre éclaire la rue d'une lumière plus chaude que celle du ciel.
    std::printf("rue : rouge %.1f sans rebond, %.1f avec\n", mean(dry, 100, 5, 140, 40, 0), mean(bounced, 100, 5, 140, 40, 0));
    CHECK(mean(bounced, 100, 5, 140, 40, 0) > mean(dry, 100, 5, 140, 40, 0) + 8);
    CHECK(change(dry, with(&RenderSettings::haze, 1.f, 35)) > 0.3);
    s.cam.range = 6;   // le grain ne se voit que de près
    const QByteArray smooth = s.draw(35), rough = with(&RenderSettings::groundDetail, 1.f, 35);
    CHECK(change(smooth, rough) > 0.4 && std::abs(mean(smooth, 0, 0, kW, 60) - mean(rough, 0, 0, kW, 60)) < 3);
    s.cam.range = 40;
    const QByteArray wet = with(&RenderSettings::wetness, 1.f, 35);
    CHECK(change(dry, wet) > 1);
    s.off();
    s.r.settings.wetness = 1;
    s.r.settings.reflections = 1;
    CHECK(change(wet, s.draw(35)) > 0.05);
    CHECK(change(dry, with(&RenderSettings::reflections, 0.f, 35)) < 0.01);   // tout éteint : image inchangée
    const QByteArray night = with(&RenderSettings::nightLights, 0.f, -20), lamps = with(&RenderSettings::nightLights, 1.f, -20);
    std::printf("nuit : %.1f sans lumières, %.1f avec\n", mean(night, 0, 0, kW, kH), mean(lamps, 0, 0, kW, kH));
    CHECK(mean(lamps, 0, 0, kW, kH) > mean(night, 0, 0, kW, kH) + 1);
    CHECK(change(night, with(&RenderSettings::glow, 1.f, -20)) >= 0);

    // Rayons : sans carte compatible, l'image reste la même ; avec elle, ils changent la lumière sans la dérégler.
    s.r.settings.indirectLight = 1;
    s.r.settings.rayTracing = false;
    const QByteArray maps = s.draw(35);
    s.r.settings.rayTracing = true;
    const QByteArray rays = s.draw(35);
    std::printf("rayons %s : clarté %.1f sans, %.1f avec, %d volumes\n", s.r.canTraceRays() ? "possibles" : "impossibles", mean(maps, 0, 0, kW, kH), mean(rays, 0, 0, kW, kH), int(s.r.stats.raySolids));
    CHECK(s.r.canTraceRays() ? change(maps, rays) > 0.05 && s.r.stats.raySolids > 0 : change(maps, rays) < 0.01);
    CHECK(std::abs(mean(maps, 0, 0, kW, kH) - mean(rays, 0, 0, kW, kH)) < 20);
    s.off();

    // Trente lieux, dont les images ont trente tailles différentes : plus que de réserves. Les anciennes laissent leur place, et la photo reste visible.
    s.layers(15);
    const double home = s.cam.lon;
    QByteArray last;
    for (int k = 0; k < 30; ++k) {
        s.cam.lon = home + 0.02 * (k + 1);
        last = s.draw(60, 8 + 4 * k);
    }
    std::printf("trentième lieu : gris %.0f, tuile du niveau %d\n", mean(last, 100, 5, 140, 25), s.r.stats.deepestLevel);
    CHECK(s.r.stats.baseLayer == 2 && s.r.stats.wanted == 0);
    s.r.shutdown();
    return report();
}
