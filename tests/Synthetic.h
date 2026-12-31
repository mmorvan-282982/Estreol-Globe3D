/**
 * @file
 * @brief Planète inventée, pour des tests reproductibles sans réseau ; absente de l'application.
 */
#pragma once
#include "core/Geo.h"
#include <QByteArray>

namespace gf {
/** @brief Contenu d'une tuile procédurale : relief, imagerie ou lumières nocturnes. */
enum class SyntheticKind { Elevation, Imagery, Night };
/**
 * @brief Fabrique une tuile procédurale de 256 × 256 pixels.
 *
 * @param kind contenu voulu
 * @param id tuile
 * @return les pixels RGBA ; le relief est encodé au format Terrarium
 */
QByteArray syntheticTile(SyntheticKind kind, const TileId& id);
}
