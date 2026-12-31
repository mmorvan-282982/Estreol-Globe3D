/**
 * @file
 * @brief Toits réels des bâtiments, reconstruits en pans nets à partir du LiDAR.
 */
#pragma once
#include "Greenery.h"
#include "VectorTile.h"

namespace gf {

/** @brief Mesures LiDAR qui couvrent exactement une tuile. */
struct RoofSurvey {
    CanopyGrid heights;   ///< Hauteur au-dessus du sol
    CanopyGrid ground;   ///< Altitude du sol, éventuellement vide : le terrain est alors supposé plat sous chaque bâtiment
};

/**
 * @brief Donne à chaque bâtiment le toit que le LiDAR a mesuré, puis refait les volumes.
 *
 * @param[in,out] mesh tuile décodée ; un bâtiment mal mesuré ou caché par des arbres garde sa forme d'origine
 * @param survey mesures
 * @return le nombre de bâtiments améliorés
 */
int raiseRoofs(BuildingMesh& mesh, const RoofSurvey& survey);

} // namespace gf
