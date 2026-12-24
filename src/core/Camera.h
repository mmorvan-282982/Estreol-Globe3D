/**
 * @file
 * @brief Caméra orbitale autour d'un point visé sur le terrain.
 */
#pragma once
#include "Geo.h"

namespace gf {

/** @brief Repère de vue calculé pour une image. */
struct CameraFrame {
    /** @brief Position (m, ECEF) et axes unitaires de la caméra. */
    Vec3d position, right, up, forward;
    /** @brief Tangente du demi-angle de champ vertical. */
    double tanHalfFov = 0.4;
    /** @brief Rapport largeur / hauteur de la vue. */
    double aspect = 1.0;
};

/** @brief Caméra définie par un point visé, une distance, un cap et une inclinaison. */
class Camera {
public:
    /** @brief Point visé (rad). */
    double lat = 46.0 * kDeg, lon = 6.0 * kDeg;   ///< Point visé
    double targetHeight = 0;                      ///< Altitude affichée du sol visé
    double range = 1.6e7;                         ///< Distance au point visé (m)
    double heading = 0, tilt = 0;                 ///< Tilt : 0 = vertical
    /** @brief Angle de champ vertical (rad). */
    double fovY = 45.0 * kDeg;

    /** @brief Bornes de la distance au point visé (m). */
    static constexpr double kMinRange = 30.0, kMaxRange = 6.0e7;

    /**
     * @brief Calcule le repère de vue courant.
     *
     * @details Construit le repère local est, nord et verticale au point visé, le tourne du cap pour obtenir
     * l'avant horizontal, puis bascule cet avant vers le sol selon l'inclinaison. La position s'obtient en
     * reculant depuis le point visé, le long de la direction de visée, de la distance @c range. Tout est en double
     * précision pour rester exact près du sol.
     *
     * @param aspect rapport largeur / hauteur de la vue
     * @return la position et les axes de la caméra
     */
    CameraFrame frame(double aspect) const {
        const Vec3d u = geodeticUp(lat, lon);
        const Vec3d e{-qSin(lon), qCos(lon), 0};
        const Vec3d n = cross(u, e);
        const Vec3d h = n * qCos(heading) + e * qSin(heading);
        CameraFrame f;
        f.forward = h * qSin(tilt) - u * qCos(tilt);
        f.up = h * qCos(tilt) + u * qSin(tilt);
        f.right = normalize(cross(f.forward, f.up));
        f.position = toEcef({lat, lon, targetHeight}) - f.forward * range;
        f.tanHalfFov = qTan(fovY * 0.5);
        f.aspect = aspect;
        return f;
    }
    /**
     * @brief Déplace le point visé en suivant un glissement de la souris.
     *
     * @details Convertit les pixels en angle au centre de la Terre, à partir de la taille d'un pixel à la distance
     * du point visé. Le déplacement est tourné selon le cap pour suivre l'écran, puis allongé quand la vue est
     * inclinée. L'écart en longitude est divisé par le cosinus de la latitude, car les méridiens se resserrent
     * vers les pôles. Loin du globe, la vitesse est plafonnée.
     *
     * @param dxPx déplacement horizontal (pixels), positif vers la droite
     * @param dyPx déplacement vertical (pixels), positif vers le bas
     * @param viewportH hauteur de la vue (pixels)
     */
    void pan(double dxPx, double dyPx, double viewportH) {
        const double m = 2.0 * range * qTan(fovY * 0.5) / viewportH;
        // Loin du globe, on borne la vitesse pour garder un geste naturel.
        const double k = qMin(m, 2.0 * kWgsA / viewportH) / kWgsA;
        const double right = -dxPx * k, fwd = dyPx * k / qMax(0.35, qCos(tilt));
        const double dn = fwd * qCos(heading) - right * qSin(heading);
        const double de = fwd * qSin(heading) + right * qCos(heading);
        lat = qBound(-89.0 * kDeg, lat + dn, 89.0 * kDeg);
        lon = std::remainder(lon + de / qMax(0.05, qCos(lat)), 2.0 * kPi);
    }
    /**
     * @brief Rapproche ou éloigne la caméra.
     *
     * @details Multiplie la distance par 0,85 à chaque cran. Une progression géométrique donne la même sensation
     * près du sol et en orbite. Le résultat reste entre @c kMinRange et @c kMaxRange.
     *
     * @param steps nombre de crans ; positif pour se rapprocher
     */
    void zoom(double steps) { range = qBound(kMinRange, range * qPow(0.85, steps), kMaxRange); }
    /**
     * @brief Tourne la caméra autour du point visé.
     *
     * @details Ajoute les variations aux angles courants. Le cap est ramené entre -180° et 180° ; l'inclinaison
     * est bornée pour ne jamais passer sous l'horizon.
     *
     * @param dHeading variation de cap (rad)
     * @param dTilt variation d'inclinaison (rad), bornée entre 0 et 85°
     */
    void rotate(double dHeading, double dTilt) {
        heading = std::remainder(heading + dHeading, 2.0 * kPi);
        tilt = qBound(0.0, tilt + dTilt, 85.0 * kDeg);
    }
};

} // namespace gf
