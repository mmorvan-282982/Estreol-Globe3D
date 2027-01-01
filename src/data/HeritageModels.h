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

} // namespace gf
