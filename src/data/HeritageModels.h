/**
 * @file
 * @brief Biens de la Liste du patrimoine mondial de l'UNESCO construits en mètres.
 *
 * Les sites retenus sont ceux qu'un contour et une hauteur ne peuvent pas décrire : statues, mégalithes, coques, tour penchée, colonnades sans toit, ponts. Les autres biens gardent les
 * formes générales de VectorTile.cpp, choisies par landmarkOf() et knownLandmark().
 */
#pragma once
#include "OpenModels.h"

namespace gf {

/** @brief Biens modélisés, à la suite des ouvrages d'OpenModels.cpp. */
QList<ModelSite> heritageSites();
/**
 * @brief Remplace le tracé estimé de la Grande Muraille. À appeler avant la première tuile.
 *
 * @param east abscisses vers l'est, par rapport au centre (m)
 * @param north ordonnées vers le nord (m)
 * @return faux si le tracé a moins de deux points ou s'étend à plus de 4 km du centre ; l'ancien est alors gardé
 */
bool setWallTrace(const QList<double>& east, const QList<double>& north);

} // namespace gf
