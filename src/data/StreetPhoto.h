/**
 * @file
 * @brief Estimation des bâtiments d'après des photos de rue publiques.
 *
 * Entrée : les volumes d'une tuile et des photos dont la position et l'orientation sont connues. Sortie : pour les bâtiments vus, une
 * hauteur corrigée, la forme du toit et des photos de façades redressées. Aucune dépendance au réseau ni à l'interface.
 *
 * Ces résultats sont des estimations. Chaque hauteur porte une incertitude, tirée de la distance, de la précision du GPS et de l'accord
 * entre photos ; une photo en désaccord avec la carte est écartée.
 */
#pragma once
#include "VectorTile.h"
#include <QString>

namespace gf {

/** @brief Photo de rue, dans le repère local de la tuile. */
struct StreetPhoto {
    double east = 0, north = 0;   ///< Position (m), depuis le centre de la tuile
    double cameraHeight = 2.2;   ///< Hauteur supposée de l'appareil (m) : entre un piéton et un toit de voiture
    double azimuth = 0, pitch = 0, roll = 0;   ///< Orientation (rad) ; azimut depuis le nord, vers l'est
    double fieldOfView = 1.2;   ///< Angle horizontal (rad)
    bool panorama = false;   ///< Image à 360°, en projection équirectangulaire
    double accuracy = 4;   ///< Précision de la position (m)
    bool rough = false;   ///< Photo ordinaire : azimut approché, inclinaison inconnue. Elle ne sert qu'aux façades, jamais aux hauteurs
    double headingError = 0.35;   ///< Photo ordinaire : erreur possible de l'azimut (rad)
    int width = 0, height = 0;   ///< Taille (pixels)
    QByteArray rgb;   ///< Pixels, trois octets chacun, première ligne en haut

    /**
     * @brief Place d'un point de l'espace dans la photo.
     *
     * @param e position vers l'est (m)
     * @param n position vers le nord (m)
     * @param up hauteur au-dessus du sol (m)
     * @param[out] x colonne
     * @param[out] y ligne
     * @return faux si le point est derrière l'appareil
     */
    bool project(double e, double n, double up, double& x, double& y) const;
    /**
     * @brief Direction vue par un pixel.
     *
     * @param x colonne
     * @param y ligne
     * @param[out] heading azimut (rad)
     * @param[out] elevation angle au-dessus de l'horizon (rad)
     */
    void look(double x, double y, double& heading, double& elevation) const;
};

/** @brief Résultat de l'analyse d'une tuile. */
struct StreetResult {
    /** @brief Détail d'un bâtiment, pour les tests et l'affichage. */
    struct Estimate {
        int building = 0;
        double before = 0, after = 0, sigma = 0;   ///< Hauteur de la carte, hauteur retenue et son incertitude (m)
        int photos = 0;   ///< Photos en accord
    };
    QList<BuildingFix> fixes;
    QList<QByteArray> facades;   ///< Photos redressées, RGBA, kFacadeSide × kFacadeSide
    QList<Estimate> estimates;
    QList<int> used;   ///< Numéros des photos dont une façade est tirée
};

/**
 * @brief Position dans le repère local d'une tuile.
 *
 * @param mesh tuile
 * @param lat latitude (rad)
 * @param lon longitude (rad)
 * @param[out] east vers l'est (m)
 * @param[out] north vers le nord (m)
 */
void localPosition(const BuildingMesh& mesh, double lat, double lon, double& east, double& north);
/**
 * @brief Limite entre le ciel et le reste, colonne par colonne.
 *
 * @param photo photo
 * @return pour chaque colonne, la première ligne qui n'est plus du ciel ; -1 si le ciel n'est pas visible en haut de la colonne
 */
QList<int> skyline(const StreetPhoto& photo);
/**
 * @brief Analyse les photos d'une tuile.
 *
 * @param mesh bâtiments, avec leurs contours
 * @param photos photos ; leur azimut est corrigé si le contour des toits le permet
 * @param maxFacades nombre maximal de photos de façades
 * @return les améliorations
 */
StreetResult analyseStreet(const BuildingMesh& mesh, QList<StreetPhoto> photos, int maxFacades = 48);

} // namespace gf
