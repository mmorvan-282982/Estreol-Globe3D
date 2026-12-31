/**
 * @file
 * @brief Aspect des façades : matériau, étages et teinte d'un bâtiment d'après ses attributs et le lieu.
 *
 * Les attributs de la carte l'emportent (usage, matériau, date). Le reste vient de règles régionales simplifiées, tirées de connaissances générales : le
 * résultat ressemble au bâti du lieu, ce n'est pas un relevé.
 */
#pragma once
#include <QByteArray>
#include <QtGlobal>

namespace gf {

/** @brief Usage d'un bâtiment. */
enum class BuildingUse : quint8 { Unknown, Home, Office, Industry, Farm, Religious, Monument, Sport, Annex, Greenhouse };
/** @brief Matériau principal des murs. */
enum class WallMaterial : quint8 { Unknown, Stone, Concrete, Brick, Block, Wood, Other };
/** @brief Matériau de la toiture. */
enum class RoofMaterial : quint8 { Unknown, Tile, Slate, Zinc, Concrete, Other };
/** @brief Ce que la carte dit d'un bâtiment, en plus de sa forme. */
struct BuildingTraits {
    BuildingUse use = BuildingUse::Unknown;
    WallMaterial wall = WallMaterial::Unknown;
    RoofMaterial roof = RoofMaterial::Unknown;
    qint16 year = 0;   ///< Année de construction, 0 si elle est inconnue
    qint16 floors = 0;   ///< Étages, rez-de-chaussée compris, 0 si leur nombre est inconnu
    quint8 color[3] = {0, 0, 0};   ///< Couleur relevée des murs, noire si elle est inconnue
};

/** @brief Familles de façades ; chacune a ses propres textures. */
enum class FacadeStyle : quint8 {
    Render, Shutters, Stone, Brick, HalfTimber, Haussmann, Concrete, Modern, Glass, Metal, Barn, Church, Classical, Clapboard, Brownstone, JapanHouse, JapanFlats, Shop, Count
};
/** @brief Dimensions courantes d'une famille. */
struct FacadeModel {
    const char* name;
    float bay, storey;   ///< Largeur d'une travée et hauteur d'un étage (m)
};
/** @brief Dimensions d'une famille de façades. */
const FacadeModel& facadeModel(FacadeStyle style);

/** @brief Aspect retenu pour un bâtiment. */
struct FacadeLook {
    FacadeStyle style = FacadeStyle::Render;
    int storeys = 1;   ///< Étages dessinés
    bool shops = false;   ///< Vitrines au rez-de-chaussée
    quint8 wall[3] = {200, 190, 170};   ///< Teinte de l'enduit ou de la pierre, sRGB
    quint8 roof[3] = {120, 100, 90};   ///< Teinte du toit, si aucune photo aérienne ne le montre
};
/**
 * @brief Choisit l'aspect d'un bâtiment.
 *
 * @param traits attributs de la carte
 * @param lat latitude (rad)
 * @param lon longitude (rad)
 * @param area emprise au sol (m²)
 * @param height hauteur des murs (m)
 * @param seed graine propre au bâtiment ; la même graine donne toujours le même aspect
 */
FacadeLook chooseFacade(const BuildingTraits& traits, double lat, double lon, double area, double height, quint32 seed);

/** @brief Usage d'après les attributs « usage » et « nature » de la BD TOPO. */
BuildingUse buildingUse(const QByteArray& usage, const QByteArray& nature);
/** @brief Matériau des murs d'après le code des fichiers fonciers : deux chiffres, le principal d'abord. */
WallMaterial wallMaterial(const QByteArray& code);
/** @brief Matériau du toit d'après le code des fichiers fonciers. */
RoofMaterial roofMaterial(const QByteArray& code);

} // namespace gf
