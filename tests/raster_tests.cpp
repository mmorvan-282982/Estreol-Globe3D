/**
 * @file
 * @brief Tests des données locales : projections, GeoTIFF, ASC, mosaïque multi-résolution.
 */
#include "data/LocalLayer.h"
#include "Check.h"
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstring>
using namespace gf;

/**
 * @brief Écrit un GeoTIFF minimal : canaux entrelacés, une seule bande de lignes, sans compression.
 *
 * @details Écrit l'en-tête, les pixels, les valeurs longues des étiquettes, puis le répertoire TIFF. La position
 * du répertoire est reportée à la fin dans l'en-tête. Une valeur de 4 octets ou moins est placée dans l'étiquette
 * elle-même, comme l'exige le format.
 *
 * @tparam T type des valeurs
 * @param path chemin du fichier
 * @param w largeur (pixels)
 * @param h hauteur (pixels)
 * @param spp canaux par pixel
 * @param format 1 entier sans signe, 2 entier signé, 3 flottant
 * @param epsg système de coordonnées
 * @param x0 bord ouest
 * @param y0 bord nord
 * @param px taille du pixel
 * @param data valeurs
 * @param nodata valeur « pas de donnée » en texte, ou nullptr
 */
template <class T> static void writeTiff(const QString& path, int w, int h, int spp, int format, int epsg, double x0, double y0, double px,
                                         const QList<T>& data, const char* nodata = nullptr) {
    QByteArray b;
    auto put = [&](quint64 v, int n) { while (n--) { b.append(char(v)); v >>= 8; } };
    auto putD = [&](double v) { quint64 u; std::memcpy(&u, &v, 8); put(u, 8); };
    b = QByteArray("II\x2a\0\0\0\0\0", 8);
    const quint32 img = quint32(b.size()), bytes = quint32(data.size() * sizeof(T));
    b.append(reinterpret_cast<const char*>(data.constData()), qsizetype(bytes));
    const quint32 bps = quint32(b.size()); for (int i = 0; i < spp; ++i) put(sizeof(T) * 8, 2);
    if (b.size() & 1) b.append('\0');
    const quint32 scale = quint32(b.size()); putD(px); putD(px); putD(0);
    const quint32 tie = quint32(b.size()); for (double v : {0., 0., 0., x0, y0, 0.}) putD(v);
    const bool geog = epsg == 4326;
    const quint32 keys = quint32(b.size());
    for (int v : {1, 1, 0, 3, 1024, 0, 1, geog ? 2 : 1, 1025, 0, 1, 1, geog ? 2048 : 3072, 0, 1, epsg}) put(quint64(v), 2);
    const quint32 nd = quint32(b.size()), ndLen = nodata ? quint32(std::strlen(nodata) + 1) : 0;
    if (nodata) { b.append(nodata, qsizetype(ndLen)); while (b.size() & 1) b.append('\0'); }
    const quint32 ifd = quint32(b.size());
    struct E { int tag, type; quint32 n, v; };
    QList<E> e = {{256, 4, 1, quint32(w)}, {257, 4, 1, quint32(h)}, {258, 3, quint32(spp), spp > 2 ? bps : quint32(sizeof(T) * 8)}, {259, 3, 1, 1},
        {262, 3, 1, spp >= 3 ? 2u : 1u}, {273, 4, 1, img}, {277, 3, 1, quint32(spp)}, {278, 4, 1, quint32(h)}, {279, 4, 1, bytes},
        {339, 3, 1, quint32(format)}, {33550, 12, 3, scale}, {33922, 12, 6, tie}, {34735, 3, 16, keys}};
    quint32 inl = 0;   // une valeur de 4 octets ou moins s'écrit dans l'entrée elle-même
    if (nodata) std::memcpy(&inl, nodata, qMin(ndLen, 4u));
    if (nodata) e.push_back({42113, 2, ndLen, ndLen <= 4 ? inl : nd});
    put(e.size(), 2);
    for (auto& t : e) { put(quint64(t.tag), 2); put(quint64(t.type), 2); put(t.n, 4); put(t.v, 4); }
    put(0, 4);
    for (int i = 0; i < 4; ++i) b[4 + i] = char(ifd >> (8 * i));
    QFile file(path);
    CHECK(file.open(QIODevice::WriteOnly) && file.write(b) == b.size());
}

/**
 * @brief Relief de référence des tests.
 *
 * @details Fonction lisse de la position, connue exactement : tout écart mesuré vient donc du lecteur ou du
 * recalage.
 *
 * @param lon longitude (degrés)
 * @param lat latitude (degrés)
 * @return l'altitude (m)
 */
static double truth(double lon, double lat) { return 1000 + 300 * qSin(lon * 40) + 200 * qCos(lat * 55); }

/**
 * @brief Exécute les tests.
 *
 * @details Compare les projections à des valeurs connues, puis crée quatre fichiers du même relief, à trois
 * résolutions et dans trois projections. Contrôle ensuite la précision, les coutures, le fondu, la transparence,
 * la lecture ASC et l'agrandissement d'un ancêtre.
 *
 * @return 0 si tout est correct
 */
int main() {
    QTemporaryDir temporary;
    const QDir dir(temporary.filePath(QStringLiteral("données é")));   // chemin accentué, exprès
    CHECK(dir.mkpath(QStringLiteral(".")));
    auto at = [&](const char* n) { return dir.filePath(QString::fromLatin1(n)); };

    // Projections : Lambert-93, puis UTM 31N sur la tour Eiffel.
    Projection p;
    double x, y;
    CHECK(Projection::fromEpsg(2154, p));
    p.forward(3 * kDeg, 46.5 * kDeg, x, y);
    CHECK(qFabs(x - 700000) < 1e-3 && qFabs(y - 6600000) < 1e-3);
    // Constantes IGN de la projection : Ys = 12655612,050 et C = 11754255,426 (ordonnées du pôle et de l'équateur).
    p.forward(3 * kDeg, 90 * kDeg - 1e-13, x, y);
    CHECK(qFabs(y - 12655612.050) < 0.01);
    p.forward(3 * kDeg, 0, x, y);
    CHECK(qFabs(y - (12655612.050 - 11754255.426)) < 0.01);
    CHECK(Projection::fromEpsg(32631, p));
    p.forward(2.2945 * kDeg, 48.8582 * kDeg, x, y);
    say(QStringLiteral("  Eiffel, UTM 31N : %1 %2").arg(x, 0, 'f', 1).arg(y, 0, 'f', 1));
    CHECK(qFabs(x - 448252) < 2 && qFabs(y - 5411933) < 2);
    CHECK(!Projection::fromEpsg(27700, p));

    // Trois résolutions et trois projections du même relief.
    auto make = [&](const char* name, int epsg, double lon, double lat, double px, int n, float bias, int ox = 0) {
        Projection q; Projection::fromEpsg(epsg, q);
        double cx, cy; q.forward(lon * kDeg, lat * kDeg, cx, cy);
        const double x0 = cx - n * px / 2 + ox * px, y0 = cy + n * px / 2;
        struct Inv final : RasterFile { explicit Inv(const Projection& a) { m_proj = a; } bool read(int, int, int, int, int, float*) override { return false; } } inv(q);
        QList<float> v(qsizetype(n * n));
        for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) {
            double lo, la; inv.unproject(x0 + (i + 0.5) * px, y0 - (j + 0.5) * px, lo, la);
            v[qsizetype(j * n + i)] = float(truth(lo / kDeg, la / kDeg)) + bias;
        }
        writeTiff(at(name), n, n, 1, 3, epsg, x0, y0, px, v, "-9999");
    };
    make("coarse.tif", 4326, 6.0, 45.0, 0.0005, 600, 0);      // ~50 m
    make("mid.tif", 32631, 6.0, 45.0, 10, 800, 0);            // 10 m
    make("fineA.tif", 2154, 6.0, 45.0, 1, 1000, 50, -500);    // 1 m, deux dalles jointives
    make("fineB.tif", 2154, 6.0, 45.0, 1, 1000, 50, 500);
    QString error;
    LocalLayer relief;
    for (const char* f : {"fineA.tif", "coarse.tif", "mid.tif", "fineB.tif"}) CHECK(relief.add(at(f), {}, 32, 0, error));
    if (!error.isEmpty()) say(error);
    say(QStringLiteral("  ") + relief.describe());
    CHECK(relief.coverage().size() == 4 && qFabs(relief.finestResolution() - 1) < 0.02);
    double lat, lon, size;
    relief.extent(lat, lon, size);
    CHECK(qFabs(lat / kDeg - 45) < 0.01 && qFabs(lon / kDeg - 6) < 0.01);

    // Précision géométrique, à toutes les échelles, sur la couche fusionnée.
    for (int z : {10, 12, 14, 16}) {
        const TileId id{z, int(lonToTile(6.05 * kDeg, z)), int(latToTile(45.05 * kDeg, z))};
        HeightStack s;
        CHECK(relief.heights(id, s));
        double worst = 0;
        for (int j = 40; j < 216; j += 8) for (int i = 40; i < 216; i += 8) {
            const qsizetype k = qsizetype(j * 256 + i);
            if (s.weights[k] < 1) continue;
            const double lo = tileLon(id.x + (i + 0.5) / 256, z) / kDeg, la = tileLat(id.y + (j + 0.5) / 256, z) / kDeg;
            worst = qMax(worst, qFabs(double(s.heights[k]) - truth(lo, la)));
        }
        say(QStringLiteral("  niveau %1 : écart max %2 m").arg(z).arg(worst, 0, 'f', 2));
        CHECK(worst < 3);
    }
    // Couture entre dalles jointives : poids plein, donc aucun trou ni creux de fondu.
    {
        const int z = 17;
        const TileId id{z, int(lonToTile(6.0 * kDeg, z)), int(latToTile(45.0 * kDeg, z))};
        HeightStack s;
        CHECK(relief.heights(id, s) && s.count == 3);
        const qsizetype last = qsizetype(s.count - 1) * 65536;
        float lo = 1;
        for (qsizetype i = 0; i < 65536; ++i) lo = qMin(lo, s.weights[last + i]);
        CHECK(lo == 1.f);
    }
    // Fondu : le poids croît sans saut depuis le bord extérieur de la mosaïque.
    {
        const int z = 17;
        double lonEdge = 0, latEdge = 0;
        const auto f = openRaster(at("fineB.tif"), {}, error);
        f->unproject(f->geo[0] + 1000, f->geo[3] - 500, lonEdge, latEdge);
        const TileId id{z, int(lonToTile(lonEdge, z)), int(latToTile(latEdge, z))};
        HeightStack s;
        CHECK(relief.heights(id, s));
        const qsizetype last = qsizetype(s.count - 1) * 65536;
        float jump = 0, lo = 1, hi = 0;
        for (qsizetype j = 0; j < 256; ++j) for (qsizetype i = 1; i < 256; ++i) {
            const float a = s.weights[last + j * 256 + i - 1], b = s.weights[last + j * 256 + i];
            jump = qMax(jump, qFabs(a - b)); lo = qMin(lo, b); hi = qMax(hi, b);
        }
        say(QStringLiteral("  fondu : poids %1 à %2, saut max %3").arg(double(lo)).arg(double(hi)).arg(double(jump), 0, 'f', 3));
        CHECK(lo == 0 && hi > 0.3f && jump < 0.12f);
    }

    // Imagerie avec zone vide : transparence, pas de noir.
    QList<quint8> rgb(300 * 300 * 3);
    for (qsizetype j = 0; j < 300; ++j) for (qsizetype i = 0; i < 300; ++i) for (qsizetype c = 0; c < 3; ++c) rgb[(j * 300 + i) * 3 + c] = i < 150 ? 0 : quint8(60 + c * 50);
    writeTiff(at("ortho.tif"), 300, 300, 3, 1, 3857, 600000, 6000000, 2, rgb, "0");
    LocalLayer ortho;
    CHECK(ortho.add(at("ortho.tif"), {}, 0, 0, error));
    const Coverage cv = ortho.coverage()[0];
    const TileId t{16, int((cv.x0 + cv.x1) / 2 * 65536), int((cv.y0 + cv.y1) / 2 * 65536)};
    const QByteArray pixels = ortho.imagery(t);
    const uchar* img = reinterpret_cast<const uchar*>(pixels.constData());
    int clear = 0, good = 0, bad = 0;
    for (qsizetype i = 0; i + 3 < pixels.size(); i += 4) {
        if (img[i + 3] == 0) ++clear;
        else if (qAbs(img[i] - 60) <= 1 && qAbs(img[i + 1] - 110) <= 1 && qAbs(img[i + 2] - 160) <= 1) ++good;
        else ++bad;
    }
    say(QStringLiteral("  ortho : %1 transparents, %2 corrects, %3 faux").arg(clear).arg(good).arg(bad));
    CHECK(clear > 500 && good > 500 && bad == 0);
    CHECK(ortho.imagery({16, 0, 0}).isEmpty());

    // Grille ASC de l'IGN : projection demandée, puis lue.
    { QFile a(at("mnt.asc")); CHECK(a.open(QIODevice::WriteOnly)); a.write(QByteArray("ncols 4\nnrows 3\nxllcorner 900000\nyllcorner 6400000\ncellsize 5\nNODATA_value -99999\n1 2 3 4\n5 6 7 8\n9 10 -99999 12\n")); }
    CHECK(!openRaster(at("mnt.asc"), {}, error) && error.contains(QStringLiteral("coordonnées absent")));
    RasterOptions o; o.epsg = 2154;
    const auto asc = openRaster(at("mnt.asc"), o, error);
    float v[2] = {};
    CHECK(asc && asc->read(0, 1, 2, 2, 1, v) && v[0] == 10 && v[1] == -99999 && asc->geo[3] == 6400015 && asc->hasNodata);
    CHECK(!openRaster(at("absent.tif"), {}, error));

    // Agrandissement d'une tuile ancêtre : continuité entre deux filles voisines.
    QList<float> src(256 * 256);
    for (qsizetype i = 0; i < src.size(); ++i) src[i] = float(i % 256);
    const auto l = upsampleFromAncestor(src, 256, {3, 2, 2}, {5, 8, 8}), r = upsampleFromAncestor(src, 256, {3, 2, 2}, {5, 9, 8});
    CHECK(qFabs(r[0] - l[255] - 0.25f) < 1e-4f);

    return report();
}
