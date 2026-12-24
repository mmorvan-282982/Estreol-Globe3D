/**
 * @file
 * @brief Projections courantes, sans dépendance.
 *
 * WGS84, ETRS89 et RGF93 sont confondus (écart inférieur au mètre), ce qui suffit à l'affichage, pas à la
 * topographie.
 */
#pragma once
#include "core/Geo.h"

namespace gf {

/** @brief Projection cartographique identifiée par son code EPSG. */
class Projection {
public:
    /**
     * @brief Prépare une projection à partir de son code EPSG.
     *
     * @details Compare le code à des plages connues et remplit les paramètres correspondants. Pour l'UTM, le
     * numéro de fuseau se déduit du code et donne le méridien central ; l'hémisphère sud ajoute 10 000 km aux
     * ordonnées. Les coniques CC42 à CC50 ont des paramètres réguliers, calculés à partir du numéro de zone.
     * Reconnaît 4326 et équivalents, 3857, UTM (326xx, 327xx, 258xx), Lambert-93 (2154) et les coniques conformes
     * françaises CC42 à CC50 (3942 à 3950).
     *
     * @param epsg code EPSG
     * @param[out] p projection obtenue
     * @return faux si le code n'est pas géré
     */
    static bool fromEpsg(int epsg, Projection& p) {
        p = {};
        if (epsg == 4326 || epsg == 4258 || epsg == 4171 || epsg == 4269) { p.m_kind = Geographic; return true; }
        if (epsg == 3857 || epsg == 3785 || epsg == 900913) { p.m_kind = Mercator; return true; }
        int zone = 0;
        if (epsg > 32600 && epsg <= 32660) zone = epsg - 32600;
        else if (epsg > 32700 && epsg <= 32760) { zone = epsg - 32700; p.m_y0 = 1.0e7; }
        else if (epsg >= 25828 && epsg <= 25838) zone = epsg - 25800;
        if (zone) {
            p.m_kind = Utm;
            p.m_lon0 = (zone * 6 - 183) * kDeg;
            p.m_x0 = 500000;
            return true;
        }
        if (epsg == 2154) { p.setLambert(46.5, 3, 44, 49, 700000, 6600000); return true; }
        if (epsg >= 3942 && epsg <= 3950) {
            const int n = epsg - 3900;
            p.setLambert(n, 3, n - 0.75, n + 0.75, 1700000, (n - 41) * 1.0e6 + 200000);
            return true;
        }
        return false;
    }

    /**
     * @brief Projette une position géographique.
     *
     * @details Choisit la formule selon la famille. Géographique : simple conversion en degrés. Mercator : formule
     * sphérique. UTM : latitude conforme, puis série de Krüger d'ordre 4 et facteur d'échelle 0,9996. Lambert : le
     * rayon et l'angle sur le cône dépendent de la latitude isométrique et de l'écart au méridien d'origine.
     *
     * @param lon longitude (rad)
     * @param lat latitude (rad)
     * @param[out] x abscisse (m, ou degrés si le système est géographique)
     * @param[out] y ordonnée (m, ou degrés si le système est géographique)
     */
    void forward(double lon, double lat, double& x, double& y) const {
        switch (m_kind) {
            case Geographic: x = lon / kDeg; y = lat / kDeg; return;
            case Mercator: x = kWgsA * lon; y = kWgsA * std::asinh(qTan(lat)); return;
            case Utm: {
                // Série de Krüger d'ordre 4 : précision millimétrique dans le fuseau.
                const double n = kWgsF / (2 - kWgsF), n2 = n * n, n3 = n2 * n, n4 = n2 * n2;
                const double A = kWgsA / (1 + n) * (1 + n2 / 4 + n4 / 64);
                const double a[4] = {n / 2 - 2 * n2 / 3 + 5 * n3 / 16 + 41 * n4 / 180, 13 * n2 / 48 - 3 * n3 / 5 + 557 * n4 / 1440,
                                     61 * n3 / 240 - 103 * n4 / 140, 49561 * n4 / 161280};
                const double e = qSqrt(kWgsE2), s = qSin(lat), d = std::remainder(lon - m_lon0, 2 * kPi);
                const double t = std::sinh(std::atanh(s) - e * std::atanh(e * s));
                const double xi = qAtan2(t, qCos(d)), eta = std::asinh(qSin(d) / qHypot(t, qCos(d)));
                double u = xi, v = eta;
                for (int k = 1; k <= 4; ++k) {
                    u += a[k - 1] * qSin(2 * k * xi) * std::cosh(2 * k * eta);
                    v += a[k - 1] * qCos(2 * k * xi) * std::sinh(2 * k * eta);
                }
                x = m_x0 + 0.9996 * A * v;
                y = m_y0 + 0.9996 * A * u;
                return;
            }
            case Lambert: {
                const double r = m_c * qExp(-m_n * iso(lat)), g = m_n * std::remainder(lon - m_lon0, 2 * kPi);
                x = m_x0 + r * qSin(g);
                y = m_y0 + m_r0 - r * qCos(g);
                return;
            }
        }
    }
    /**
     * @brief Longitude de départ de l'inversion numérique.
     *
     * @details Rend le méridien d'origine pour l'UTM et le Lambert, afin que la méthode de Newton démarre près de
     * la solution ; 0 pour les autres familles.
     *
     * @return une longitude (rad) proche de la zone d'emploi
     */
    double seedLon() const { return m_kind == Utm || m_kind == Lambert ? m_lon0 : 0; }
    /**
     * @brief Latitude de départ de l'inversion numérique.
     *
     * @details Rend la latitude d'origine en Lambert, environ ±29° en UTM selon l'hémisphère, et 0 pour les autres
     * familles.
     *
     * @return une latitude (rad) proche de la zone d'emploi
     */
    double seedLat() const { return m_kind == Lambert ? m_lat0 : (m_kind == Utm && m_y0 > 0 ? -0.5 : (m_kind == Utm ? 0.5 : 0)); }
    /**
     * @brief Indique un système en degrés plutôt qu'en mètres.
     *
     * @details Teste la famille de projection enregistrée par fromEpsg().
     *
     * @return vrai pour un système géographique
     */
    bool isGeographic() const { return m_kind == Geographic; }

private:
    /** @brief Familles de projections gérées. */
    enum Kind { Geographic, Mercator, Utm, Lambert };
    /**
     * @brief Latitude isométrique.
     *
     * @details Applique la formule atanh(sin φ) - e·atanh(e·sin φ), qui redresse les parallèles pour rendre la
     * projection conforme.
     *
     * @param lat latitude (rad)
     * @return la latitude isométrique sur l'ellipsoïde WGS84
     */
    static double iso(double lat) {
        const double e = qSqrt(kWgsE2), s = qSin(lat);
        return std::atanh(s) - e * std::atanh(e * s);
    }
    /**
     * @brief Prépare une conique conforme de Lambert à deux parallèles.
     *
     * @details Calcule les constantes du cône à partir des deux parallèles automécoïques, le long desquels
     * l'échelle est exacte : l'exposant n, la constante C et le rayon R0 à la latitude d'origine. Ces valeurs
     * évitent de refaire le calcul à chaque point.
     *
     * @param lat0 latitude d'origine (degrés)
     * @param lon0 longitude d'origine (degrés)
     * @param p1 premier parallèle (degrés)
     * @param p2 second parallèle (degrés)
     * @param x0 abscisse de l'origine (m)
     * @param y0 ordonnée de l'origine (m)
     */
    void setLambert(double lat0, double lon0, double p1, double p2, double x0, double y0) {
        m_kind = Lambert;
        m_lat0 = lat0 * kDeg; m_lon0 = lon0 * kDeg; m_x0 = x0; m_y0 = y0;
        auto N = [](double l) { return kWgsA / qSqrt(1 - kWgsE2 * qSin(l) * qSin(l)); };
        const double a = p1 * kDeg, b = p2 * kDeg;
        m_n = qLn(N(b) * qCos(b) / (N(a) * qCos(a))) / (iso(a) - iso(b));
        m_c = N(a) * qCos(a) / m_n * qExp(m_n * iso(a));
        m_r0 = m_c * qExp(-m_n * iso(m_lat0));
    }
    /** @brief Famille de projection. */
    Kind m_kind = Geographic;
    /** @brief Origine (rad), décalages (m) et constantes de la conique. */
    double m_lon0 = 0, m_lat0 = 0, m_x0 = 0, m_y0 = 0, m_n = 0, m_c = 0, m_r0 = 0;
};

} // namespace gf
