/**
 * @file
 * @brief Implémentation de la lecture des hauteurs reçues.
 */
#include "HeightReply.h"
#include "Raster.h"
#include <QtEndian>
#include <cmath>

namespace gf {
namespace {

/** @brief Côté d'une grille Raw32 carrée, 0 si la taille ne convient pas. */
int sideOf(const QByteArray& raw) {
    const int n = int(std::sqrt(double(raw.size() / 4)) + 0.5);
    return n >= 2 && n <= 4096 && raw.size() == qsizetype(n) * n * 4 ? n : 0;
}
float valueAt(const QByteArray& raw, qsizetype i) { return qFromLittleEndian<float>(raw.constData() + i * 4); }
void store(QByteArray& raw, qsizetype i, float v) { qToLittleEndian(v, raw.data() + i * 4); }
/** @brief Vrai pour une altitude possible sur Terre ; faux aussi pour NaN. */
bool plausible(float h) { return h > -500.f && h < 9000.f; }

/** @brief Comble les trous d'une grille par une pyramide de moyennes : un trou prend la valeur du plus petit voisinage connu. */
QList<float> filled(const QByteArray& raw, int n) {
    struct Level { int side; QList<float> h, w; };
    QList<Level> levels = {Level{n, QList<float>(qsizetype(n) * n, 0.f), QList<float>(qsizetype(n) * n, 0.f)}};
    for (qsizetype i = 0; i < qsizetype(n) * n; ++i) {
        const float h = valueAt(raw, i);
        if (plausible(h)) { levels[0].h[i] = h; levels[0].w[i] = 1; }
    }
    while (levels.last().side > 1) {
        const Level& big = levels.last();
        const int m = (big.side + 1) / 2;
        Level half{m, QList<float>(qsizetype(m) * m, 0.f), QList<float>(qsizetype(m) * m, 0.f)};
        for (int y = 0; y < big.side; ++y)
            for (int x = 0; x < big.side; ++x) {
                const qsizetype i = qsizetype(y) * big.side + x, o = qsizetype(y / 2) * m + x / 2;
                if (big.w[i] > 0) { half.h[o] += big.h[i]; half.w[o] += 1; }
            }
        for (qsizetype o = 0; o < half.h.size(); ++o) if (half.w[o] > 0) { half.h[o] /= half.w[o]; half.w[o] = 1; }
        levels.append(half);
    }
    for (qsizetype l = levels.size() - 1; l-- > 0;) {
        const Level& coarse = levels[l + 1];
        Level& fine = levels[l];
        for (int y = 0; y < fine.side; ++y)
            for (int x = 0; x < fine.side; ++x) {
                const qsizetype i = qsizetype(y) * fine.side + x;
                if (fine.w[i] > 0) continue;
                const float fx = qBound(0.f, float(x) * 0.5f - 0.25f, float(coarse.side - 1)), fy = qBound(0.f, float(y) * 0.5f - 0.25f, float(coarse.side - 1));
                const int x0 = int(fx), y0 = int(fy), x1 = qMin(x0 + 1, coarse.side - 1), y1 = qMin(y0 + 1, coarse.side - 1);
                const float a = fx - float(x0), b = fy - float(y0);
                const auto at = [&](int u, int v) { return coarse.h[qsizetype(v) * coarse.side + u]; };
                fine.h[i] = (at(x0, y0) * (1 - a) + at(x1, y0) * a) * (1 - b) + (at(x0, y1) * (1 - a) + at(x1, y1) * a) * b;
            }
    }
    return levels[0].h;
}

} // namespace

int tiffHeights(const QByteArray& bytes, QByteArray& raw) {
    QString error;
    const QSharedPointer<RasterFile> file = openTiffData(bytes, error);
    if (!file || file->levels.isEmpty() || file->channels() != 1) return 0;
    const int n = file->levels[0].w;
    if (n != file->levels[0].h || n < 2 || n > 4096) return 0;
    QList<float> values(qsizetype(n) * n);
    if (!file->read(0, 0, 0, n, n, values.data())) return 0;
    raw.resize(qsizetype(n) * n * 4);
    for (qsizetype i = 0; i < values.size(); ++i) {
        const bool hole = !plausible(values[i]) || (file->hasNodata && double(values[i]) == file->nodata);
        store(raw, i, hole ? kNoHeight : values[i]);
    }
    return n;
}

/**
 * @details Codage écrit de mémoire d'après la description publique du service, à vérifier : centimètres en complément à deux sur 24 bits, et la valeur
 * 0x800000, soit un pixel (128, 0, 0), pour une absence de mesure.
 */
bool gsiHeights(const QByteArray& rgba, int side, QByteArray& raw) {
    if (side < 2 || rgba.size() != qsizetype(side) * side * 4) return false;
    raw.resize(rgba.size());
    const uchar* p = reinterpret_cast<const uchar*>(rgba.constData());
    for (qsizetype i = 0; i < qsizetype(side) * side; ++i, p += 4) {
        const int x = p[0] << 16 | p[1] << 8 | p[2];
        store(raw, i, x == 1 << 23 || p[3] == 0 ? kNoHeight : float(x < 1 << 23 ? x : x - (1 << 24)) * 0.01f);
    }
    return true;
}

QByteArray aboveGround(const QByteArray& surface, const QByteArray& ground) {
    const int n = sideOf(surface), m = sideOf(ground);
    if (!n || !m) return {};
    const QList<float> bare = filled(ground, m);
    QByteArray out(surface.size(), '\0');
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const qsizetype i = qsizetype(y) * n + x;
            const float top = valueAt(surface, i);
            const double fx = qBound(0.0, (x + 0.5) * m / n - 0.5, m - 1.0), fy = qBound(0.0, (y + 0.5) * m / n - 0.5, m - 1.0);
            const int x0 = int(fx), y0 = int(fy), x1 = qMin(x0 + 1, m - 1), y1 = qMin(y0 + 1, m - 1);
            const float a = float(fx - x0), b = float(fy - y0);
            const auto at = [&](int u, int v) { return bare[qsizetype(v) * m + u]; };
            const float low = (at(x0, y0) * (1 - a) + at(x1, y0) * a) * (1 - b) + (at(x0, y1) * (1 - a) + at(x1, y1) * a) * b;
            store(out, i, plausible(top) ? qMax(0.01f, top - low) : kNoHeight);   // jamais zéro : decodeCanopy() y verrait une absence de mesure
        }
    return out;
}

} // namespace gf
