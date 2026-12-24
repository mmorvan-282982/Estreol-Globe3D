/**
 * @file
 * @brief Sélection des tuiles visibles : quadtree, erreur écran, champ de vision, horizon.
 */
#pragma once
#include "Camera.h"
#include <QList>
#include <functional>

namespace gf {

/** @brief Altitudes extrêmes d'une tuile (m), exagération déjà appliquée. */
struct HeightRange { double lo = 0, hi = 0; };   // déjà multipliée par l'exagération

/** @brief Tuile retenue pour l'affichage, avec sa sphère englobante. */
struct VisibleTile {
    TileId id;   ///< Adresse de la tuile
    /** @brief Centre de la sphère englobante (m, ECEF). */
    Vec3d center;
    /** @brief Rayon de la sphère et distance de la caméra à sa surface (m). */
    double radius = 0, distance = 0;
};

/** @brief Paramètres de sélection des tuiles. */
struct SelectParams {
    /** @brief Repère de vue. */
    CameraFrame cam;
    /** @brief Hauteur de la vue (pixels). */
    double viewportH = 1080;
    double texelError = 1.4;   ///< Taille écran max d'un texel (pixels)
    /** @brief Niveaux de zoom extrêmes. */
    int minLevel = 3, maxLevel = 16;
    /** @brief Altitudes connues d'une tuile ; facultatif, 0 à défaut. */
    std::function<HeightRange(const TileId&)> heights;
    std::function<int(const TileId&)> maxLevelAt;   // facultatif : finesse disponible dans cette zone
};

/** @brief Volume éclairé d'une cascade d'ombre : boîte orientée selon la lumière. */
struct ShadowBox {
    Vec3d center, x, y, z;                 ///< Z pointe vers la lumière
    double shiftX = 0, shiftY = 0;         ///< Calage sur la grille de texels
    /** @brief Demi-largeur, puis profondeur derrière et devant le centre (m). */
    double radius = 1, behind = 1, ahead = 1;
    double cellSize = 1;                   ///< Maille de terrain visée (m)
};
/**
 * @brief Tuiles pouvant projeter une ombre dans une cascade, même hors du champ de vision.
 *
 * @param box volume de la cascade
 * @param p niveaux et altitudes disponibles ; la caméra n'est pas utilisée
 * @return les tuiles à dessiner dans la carte d'ombre
 */
QList<TileId> selectShadowTiles(const ShadowBox& box, const SelectParams& p);

/**
 * @brief Sphère englobante d'une tuile.
 *
 * @param id tuile
 * @param h altitudes extrêmes (m)
 * @return la tuile avec son centre et son rayon ; la distance n'est pas renseignée
 */
VisibleTile tileBounds(const TileId& id, const HeightRange& h);
/**
 * @brief Choisit les tuiles à afficher.
 *
 * Les tuiles retenues ne se recouvrent jamais.
 *
 * @param p vue, niveaux et altitudes disponibles
 * @return les tuiles visibles, de la plus proche à la plus lointaine
 */
QList<VisibleTile> selectTiles(const SelectParams& p);

} // namespace gf
