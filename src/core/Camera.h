/**
 * @file
 * @brief Caméra : orbite autour d'un point du terrain, ou regard libre depuis sa position.
 */
#pragma once
#include "Geo.h"
#include <functional>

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

/**
 * @brief Caméra définie par un point visé, une distance, un cap et une inclinaison.
 *
 * Quand le regard ne rencontre pas le sol, le point de référence est à la verticale de la caméra et @c look donne la
 * direction du regard. Les autres champs gardent ainsi un sens : position, hauteur et cap.
 */
class Camera {
public:
    /** @brief Point visé (rad). */
    double lat = 46.0 * kDeg, lon = 6.0 * kDeg;   ///< Point visé
    double targetHeight = 0;                      ///< Altitude affichée du sol visé
    double range = 1.6e7;                         ///< Distance au point visé (m)
    double heading = 0, tilt = 0;                 ///< Tilt : 0 = vertical
    double look = 0;                              ///< Regard libre : angle depuis la verticale basse, 0 en orbite
    /** @brief Angle de champ vertical (rad). */
    double fovY = 45.0 * kDeg;

    /** @brief Bornes de la distance au point visé (m). */
    static constexpr double kMinRange = 30.0, kMaxRange = 6.0e7;
    /** @brief Altitude affichée du sol, selon la latitude et la longitude (rad). */
    using Ground = std::function<double(double lat, double lon)>;

    /**
     * @brief Calcule le repère de vue courant.
     *
     * @details Construit le repère local est, nord et verticale au point visé, le tourne du cap pour obtenir
     * l'avant horizontal, puis bascule cet avant vers le sol selon l'inclinaison. La position s'obtient en
     * reculant depuis le point visé, le long de la direction de visée, de la distance @c range. Le regard libre
     * bascule ensuite les axes, sans déplacer la caméra. Tout est en double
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
        f.position = toEcef({lat, lon, targetHeight}) - f.forward * range;
        f.forward = h * qSin(tilt + look) - u * qCos(tilt + look);
        f.up = h * qCos(tilt + look) + u * qSin(tilt + look);
        f.right = normalize(cross(f.forward, f.up));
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
     * @brief Avance ou recule la caméra dans la direction du regard.
     *
     * @details En orbite, multiplie la distance au point visé par 0,85 à chaque cran : la progression géométrique donne la
     * même sensation près du sol et dans l'espace. En regard libre, avance le long du regard d'une part de la distance à
     * l'obstacle, ou de la hauteur au-dessus du sol si le regard se perd dans le ciel. La caméra reste au-dessus du sol et
     * garde sa direction.
     *
     * @param steps nombre de crans ; positif pour avancer
     * @param ground altitude du sol
     */
    void zoom(double steps, const Ground& ground) {
        if (look == 0) {
            range = qBound(qMin(range, kMinRange), range * qPow(0.85, steps), kMaxRange);
            return;
        }
        const CameraFrame f = frame(1);
        double reach = 0;
        const bool blocked = hit(f.position, f.forward, ground, reach);
        if (!blocked) reach = qMax(range, kMinRange);
        double advance = reach * (1 - qPow(0.85, steps));
        if (blocked) advance = qMin(advance, qMax(0.0, reach - kMinRange));
        Geodetic eye = toGeodetic(f.position + f.forward * advance);
        eye.h = qBound(ground(eye.lat, eye.lon) + kClearance, eye.h, kMaxRange);
        aim(toEcef(eye), f.forward, f.right, ground);
    }
    /**
     * @brief Oriente la caméra sans la déplacer.
     *
     * @details Calcule le cap et l'angle du regard à la position de la caméra, y ajoute les variations, puis cherche ce que
     * rencontre le nouveau regard. L'angle va de la verticale basse à presque la verticale haute, ce qui évite un
     * retournement.
     *
     * @param dHeading variation de cap (rad), positive vers la droite
     * @param dPitch variation d'angle (rad), positive vers le haut
     * @param ground altitude du sol
     */
    void turn(double dHeading, double dPitch, const Ground& ground) {
        const CameraFrame f = frame(1);
        const Geodetic eye = toGeodetic(f.position);
        const Vec3d u = geodeticUp(eye.lat, eye.lon), e{-qSin(eye.lon), qCos(eye.lon), 0}, n = cross(u, e);
        const Vec3d h = horizontal(u, f.forward, f.right);
        const double course = qAtan2(dot(h, e), dot(h, n)) + dHeading;
        const double pitch = qBound(0.0, qAtan2(dot(f.forward, h), -dot(f.forward, u)) + dPitch, 175.0 * kDeg);
        const Vec3d ahead = n * qCos(course) + e * qSin(course);
        aim(f.position, ahead * qSin(pitch) - u * qCos(pitch), e * qCos(course) - n * qSin(course), ground);
    }
    /**
     * @brief Tourne la caméra autour du point visé.
     *
     * @details Ajoute les variations aux angles courants. Le cap est ramené entre -180° et 180° ; l'inclinaison
     * est bornée pour ne jamais passer sous l'horizon. En regard libre, il n'y a pas de point visé : seul le regard tourne.
     *
     * @param dHeading variation de cap (rad)
     * @param dTilt variation d'inclinaison (rad), bornée entre 0 et 85°
     */
    void rotate(double dHeading, double dTilt) {
        heading = std::remainder(heading + dHeading, 2.0 * kPi);
        if (look > 0) look = qBound(kDeg, look + dTilt, 175.0 * kDeg);
        else tilt = qBound(0.0, tilt + dTilt, kMaxTilt);
    }

private:
    static constexpr double kMaxTilt = 85.0 * kDeg;   ///< Inclinaison maximale en orbite
    static constexpr double kClearance = 3.0;         ///< Hauteur minimale au-dessus du sol (m)

    /**
     * @brief Direction horizontale vers laquelle pointe la vue.
     *
     * @details Projette le regard sur l'horizontale. Près de la verticale, cette projection disparaît : la direction est
     * alors déduite de l'axe droit de la vue. L'aplatissement de la Terre incline très peu cet axe d'un lieu à l'autre,
     * d'où la préférence donnée au regard, qui conserve exactement la position de la caméra.
     *
     * @param up verticale du lieu
     * @param dir direction du regard
     * @param right axe droit de la vue
     * @return un vecteur unitaire horizontal
     */
    static Vec3d horizontal(const Vec3d& up, const Vec3d& dir, const Vec3d& right) {
        const Vec3d h = dir - up * dot(dir, up);
        return normalize(length(h) > 0.002 ? h : cross(up, right));
    }
    /**
     * @brief Distance au premier obstacle dans une direction.
     *
     * @details Avance le long du rayon par pas de plus en plus longs, jusqu'à l'ellipsoïde ou, s'il est manqué, au-delà de
     * l'horizon où un sommet peut encore dépasser. Dès qu'un point passe sous le sol, la position exacte est trouvée par
     * dichotomie.
     *
     * @param eye origine (m, ECEF)
     * @param dir direction unitaire
     * @param ground altitude du sol
     * @param[out] distance distance à l'obstacle (m)
     * @return faux si le regard se perd dans le ciel
     */
    static bool hit(const Vec3d& eye, const Vec3d& dir, const Ground& ground, double& distance) {
        const auto below = [&](double t) {
            const Geodetic g = toGeodetic(eye + dir * t);
            return g.h <= ground(g.lat, g.lon);
        };
        double end = 0;
        const bool globe = intersectEllipsoid(eye, dir, end);
        if (!globe) end = qSqrt(2.0 * kWgsA * qMax(0.0, toGeodetic(eye).h)) + 400000.0;
        double before = 0;
        for (int i = 1; i <= 96; ++i) {
            const double s = i / 96.0, t = end * s * s;
            if (!below(t) && !(globe && i == 96)) { before = t; continue; }
            double lo = before, hi = t;
            for (int k = 0; k < 48; ++k) {
                const double mid = 0.5 * (lo + hi);
                (below(mid) ? hi : lo) = mid;
            }
            distance = hi;
            return true;
        }
        return false;
    }
    /**
     * @brief Place la caméra à une position et dans une direction données.
     *
     * @details Si le regard rencontre le sol sous un angle suffisant, ce point devient le point visé et la caméra passe en
     * orbite autour de lui. Sinon, passe en regard libre. Dans les deux cas, la position et la direction sont conservées :
     * seule leur description change, sans saut à l'écran.
     *
     * @param eye position (m, ECEF)
     * @param dir direction unitaire du regard
     * @param right axe horizontal de la vue, vers la droite
     * @param ground altitude du sol
     */
    void aim(const Vec3d& eye, const Vec3d& dir, const Vec3d& right, const Ground& ground) {
        const auto place = [&](const Geodetic& g, double height) {
            const Vec3d u = geodeticUp(g.lat, g.lon), e{-qSin(g.lon), qCos(g.lon), 0}, n = cross(u, e), h = horizontal(u, dir, right);
            lat = g.lat;
            lon = g.lon;
            targetHeight = height;
            heading = qAtan2(dot(h, e), dot(h, n));
            return qAtan2(dot(dir, h), -dot(dir, u));   // angle depuis la verticale basse
        };
        double distance = 0;
        if (hit(eye, dir, ground, distance) && distance >= 1.0 && distance <= kMaxRange) {
            const Geodetic g = toGeodetic(eye + dir * distance);
            const double angle = place(g, g.h);
            if (angle >= -1e-3 && angle <= kMaxTilt) {
                tilt = qMax(0.0, angle);
                range = distance;
                look = 0;
                return;
            }
        }
        const Geodetic g = toGeodetic(eye);
        const double floor = ground(g.lat, g.lon);
        look = qMax(1e-6, place(g, floor));
        tilt = 0;
        range = qMax(1.0, g.h - floor);
    }
};

} // namespace gf
