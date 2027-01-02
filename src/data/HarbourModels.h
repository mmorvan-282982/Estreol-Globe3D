/**
 * @file
 * @brief Ports et côtes : phares, leurs feux, quais, jetées et appontements.
 *
 * Les phares connus sont des ouvrages de modelSites(), dessinés de loin. Ceux que la carte OpenStreetMap signale près du point visé reçoivent une tour générique. Les quais viennent des
 * tuiles déjà téléchargées pour les bâtiments : aucune requête supplémentaire.
 */
#pragma once
#include "OpenModels.h"
#include "VectorTile.h"

namespace gf {

/** @brief Nature d'un ouvrage portuaire, rangée dans BuildingTraits::quay. */
enum class Quay : quint8 { None, Pier, Mole };   ///< Appontement sur pieux ; quai ou jetée en maçonnerie

/** @brief Silhouette d'un phare. */
enum class TowerKind : quint8 { Round, Octagon, Rock, Spiral, Bands, Square, Cordouan };
/** @brief Dimensions et couleurs d'un phare. */
struct TowerPlan {
    TowerKind kind = TowerKind::Round;
    double height = 20;   ///< Du sol à la girouette (m)
    double foot = 0, head = 0;   ///< Rayons au pied et sous la galerie (m), 0 pour des valeurs courantes
    quint8 wall[3] = {236, 232, 222}, band[3] = {176, 40, 34}, cap[3] = {150, 34, 30};   ///< Fût, bandes, lanterne
};
/** @brief Construit un phare, lanterne comprise. */
void buildLighthouse(QList<ModelVertex>& out, const TowerPlan& plan);
/** @brief Hauteur de la lampe au-dessus du sol (m). */
double lampHeight(const TowerPlan& plan);

/** @brief Phares connus, à la suite des monuments. */
QList<ModelSite> lighthouseSites();
/** @brief Feux des phares connus, à la place que donne modelSites(), donc corrigée par data/monuments.json. */
QList<Beacon> knownBeacons();
/** @brief Angles des faisceaux d'une optique (rad), autour de la direction 0 ; huit au plus. */
int beamAngles(const Beacon& b, float out[8]);
/** @brief Direction du faisceau de référence à un instant (rad, du nord vers l'est). */
double beamTurn(const Beacon& b, double seconds);

/**
 * @brief Construit un quai ou un appontement.
 *
 * @param ring contour, en mètres, x vers l'est et y vers le nord ; sens quelconque
 * @param kind nature
 * @param[out] out triangles
 */
void buildQuay(const QList<RingPoint>& ring, Quay kind, QList<ModelVertex>& out);
/**
 * @brief Relève les quais et appontements d'une tuile vectorielle.
 *
 * OpenMapTiles : couche « transportation », classe « pier », et bassins « dock » de la couche « water », dont le bord reçoit un quai. BD TOPO : couches « construction_lineaire » et
 * « construction_surfacique », nature « Quai », « Jetée » ou « Ponton ». Ces noms ont été écrits de mémoire : à vérifier sur l'édition servie.
 *
 * @param tile tuile décompressée
 * @param id adresse de la tuile
 * @param extent côté de la tuile dans les unités des bâtiments
 * @param[in,out] list contours à compléter
 */
void readQuays(const QByteArray& tile, const TileId& id, double extent, QList<BuildingOutline>& list);

} // namespace gf
