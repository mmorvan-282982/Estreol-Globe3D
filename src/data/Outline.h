/**
 * @file
 * @brief Outils communs à la plantation et au semis : tirages reproductibles et remplissage de contours.
 */
#pragma once
#include "VectorTile.h"
#include <QList>
#include <algorithm>
#include <cmath>

namespace gf {

/** @brief Mélange un entier pour en tirer un nombre d'apparence aléatoire, toujours le même. */
inline quint32 scramble(quint32 v) {
    v = (v ^ 61u) ^ (v >> 16);
    v *= 9u;
    v ^= v >> 4;
    v *= 0x27d4eb2du;
    return v ^ (v >> 15);
}
/** @brief Tirage de 0 à 1 (exclu). */
inline double chance(quint32 seed) { return double(scramble(seed) >> 8) / 16777216.0; }

/**
 * @brief Remplit l'intérieur d'un polygone dans une grille.
 *
 * @details Règle pair-impair : sur chaque ligne, l'intérieur alterne à chaque contour traversé, donc les trous restent vides quel que soit
 * le sens des contours.
 *
 * @param rings contours
 * @param scale passage des contours aux cases
 * @param side côté de la grille
 * @param write fonction appelée pour chaque suite de cases : début et fin (exclue), dans la grille entière
 */
template <class Write>
void fillRings(const QList<QList<RingPoint>>& rings, double scale, int side, const Write& write) {
    double y0 = 1e300, y1 = -1e300;
    for (const QList<RingPoint>& r : rings)
        for (const RingPoint& p : r) { y0 = qMin(y0, p.y); y1 = qMax(y1, p.y); }
    QList<double> cross;
    for (int row = int(qBound(0.0, std::ceil(y0 * scale - 0.5), double(side))); row < side && (row + 0.5) / scale < y1; ++row) {
        const double y = (row + 0.5) / scale;
        cross.clear();
        for (const QList<RingPoint>& r : rings)
            for (qsizetype i = 0, j = r.size() - 1; i < r.size(); j = i++)
                if ((r[i].y > y) != (r[j].y > y)) cross.append(r[j].x + (y - r[j].y) * (r[i].x - r[j].x) / (r[i].y - r[j].y));
        std::sort(cross.begin(), cross.end());
        for (qsizetype k = 0; k + 1 < cross.size(); k += 2) {
            const int a = int(qBound(0.0, std::ceil(cross[k] * scale - 0.5), double(side))), b = int(qBound(0.0, std::ceil(cross[k + 1] * scale - 0.5), double(side)));
            if (b > a) write(qsizetype(row) * side + a, qsizetype(row) * side + b);
        }
    }
}

/** @brief Direction du plus long côté d'un contour : les rangs d'une parcelle la suivent en général. */
inline double longestSide(const QList<RingPoint>& r) {
    double best = -1, angle = 0;
    for (qsizetype i = 0, j = r.size() - 1; i < r.size(); j = i++) {
        const double dx = r[i].x - r[j].x, dy = r[i].y - r[j].y, l = dx * dx + dy * dy;
        if (l > best) { best = l; angle = qAtan2(dy, dx); }
    }
    return angle;
}

} // namespace gf
