/**
 * @file
 * @brief Textures de façades, calculées au démarrage : couleur, relief, vitrages.
 */
#pragma once
#include "core/Facades.h"
#include <QByteArray>

namespace gf {

constexpr int kFacadeCell = 256;   ///< Côté d'une texture (pixels) : une travée sur un étage
constexpr int kFacadeOver = 3;   ///< Finesse du suréchantillonnage : chaque pixel est la moyenne de 3 × 3 points peints
/** @brief Parties d'une façade, dans l'ordre des couches de chaque famille. */
enum FacadePart { GroundBay, GroundDoor, UpperBay, BlankWall, kFacadeParts };
constexpr int kFacadeLayers = int(FacadeStyle::Count) * kFacadeParts;
constexpr double kFacadeDepth = 0.45;   ///< Écart entre le point le plus en retrait et le plus saillant (m)
constexpr double kFacadeFront = 0.60;   ///< Niveau du nu du mur dans cet écart

/** @brief Une travée. */
struct FacadeCell {
    QByteArray color;   ///< Rouge, vert, bleu (sRGB), puis relief de 0 à 255
    QByteArray shape;   ///< Pente horizontale et verticale (128 = plat), vitrage, part peinte de la teinte du bâtiment
};
/**
 * @brief Peint une travée.
 *
 * Elle est peinte trois fois plus finement qu'affichée, son relief est lissé, puis le tout est réduit : arêtes nettes sans escalier, volumes sans facettes.
 */
FacadeCell paintFacade(FacadeStyle style, FacadePart part);

} // namespace gf
