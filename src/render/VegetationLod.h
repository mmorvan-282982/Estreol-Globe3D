/**
 * @file
 * @brief Regroupement des instances d'arbres et de cultures éloignés.
 */
#pragma once
#include "../core/Geo.h"
#include <QList>

namespace gf {

/** @brief Données d'instance partagées par les arbres et les champs ; 36 octets pour Vulkan. */
struct VegetationInstance {
    float pos[3], height, width, turn;
    quint8 tint[4];
    float slope[2];
};

/**
 * @brief Fusionne les instances éloignées qui partagent une cellule stable dans l'espace terrestre.
 *
 * @param instances instances d'une forme végétale et d'une passe de rendu
 * @param camera position de la caméra en ECEF (m)
 * @param pixelsPerMeter échelle de l'image par mètre
 * @param maxPixels les instances plus grandes restent individuelles
 * @param cellSize largeur des cellules dans l'espace terrestre (m)
 * @return nombre d'instances supprimées
 */
qsizetype clusterVegetationInstances(QList<VegetationInstance>& instances, const Vec3d& camera, double pixelsPerMeter, double maxPixels = 16.0, double cellSize = 24.0);

} // namespace gf
