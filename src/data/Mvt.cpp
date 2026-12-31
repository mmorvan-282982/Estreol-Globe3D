/**
 * @file
 * @brief Implémentation de la lecture des tuiles vectorielles.
 */
#include "Mvt.h"
#include "Raster.h"

namespace gf {

static constexpr qsizetype kMaxTile = qsizetype(64) << 20;   ///< Taille maximale d'une tuile décompressée (octets)

/**
 * @brief Décompresse une réponse gzip que le réseau n'a pas déjà décompressée.
 *
 * @details Saute l'en-tête gzip et ses champs facultatifs, puis remplace cet en-tête par celui de zlib : le flux compressé est
 * le même. La taille finale est lue dans les quatre derniers octets.
 *
 * @param in réponse complète
 * @return les octets décompressés, ou un tableau vide en cas d'erreur
 */
QByteArray gunzip(const QByteArray& in) {
    const quint8* d = reinterpret_cast<const quint8*>(in.constData());
    const qsizetype n = in.size();
    if (n < 18 || d[2] != 8) return {};
    qsizetype at = 10;
    if (d[3] & 4) at += 2 + (d[10] | (d[11] << 8));
    for (int bit : {8, 16})
        if (d[3] & bit) { while (at < n && d[at]) ++at; ++at; }
    if (d[3] & 2) at += 2;
    const qsizetype size = qsizetype(quint32(d[n - 4]) | quint32(d[n - 3]) << 8 | quint32(d[n - 2]) << 16 | quint32(d[n - 1]) << 24);
    if (at >= n - 8 || size > kMaxTile) return {};
    QByteArray packed("\x78\x9c", 2);
    packed.append(in.constData() + at, n - at);
    QByteArray out(size, '\0');
    const long got = inflateZlib(reinterpret_cast<const quint8*>(packed.constData()), size_t(packed.size()), reinterpret_cast<quint8*>(out.data()), size_t(size));
    return got == size ? out : QByteArray();
}

/**
 * @brief Lit les contours d'un élément.
 *
 * @details Les commandes « aller à » et « tracer vers » portent des écarts codés en zigzag. Les points répétés sont retirés, car
 * ils donneraient des murs sans largeur.
 *
 * @param g champ de géométrie
 * @param[out] rings contours d'au moins trois points
 * @return faux si la géométrie est illisible
 */
bool readRings(Pbf g, QList<QList<RingPoint>>& rings) {
    QList<RingPoint> ring;
    double x = 0, y = 0;
    const auto close = [&] {
        while (ring.size() > 1 && ring.first().x == ring.last().x && ring.first().y == ring.last().y) ring.removeLast();
        if (ring.size() >= 3) rings.append(ring);
        ring = {};
    };
    while (!g.bad && g.p < g.end) {
        const quint64 head = g.varint();
        const int command = int(head & 7);
        if (command == 7) { close(); continue; }
        if (command != 1 && command != 2) return false;
        if (command == 1) close();
        for (quint64 k = head >> 3; k > 0 && !g.bad; --k) {
            const quint64 dx = g.varint(), dy = g.varint();
            x += double(qint64(dx >> 1) ^ -qint64(dx & 1));
            y += double(qint64(dy >> 1) ^ -qint64(dy & 1));
            if (ring.isEmpty() || ring.last().x != x || ring.last().y != y) ring.append(RingPoint{x, y});
        }
    }
    close();
    return !g.bad;
}

} // namespace gf
