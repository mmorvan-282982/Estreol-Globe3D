/**
 * @file
 * @brief Essences d'arbres et choix de celles qui poussent à un endroit.
 *
 * Le choix suit trois indices, du plus sûr au plus général : l'essence relevée sur place quand une carte forestière la donne, le type de
 * végétation (feuillus, conifères, haie...), puis la région du monde et l'altitude. Régions et étages sont des règles simplifiées, tirées de
 * connaissances générales : elles donnent un paysage ressemblant, pas un inventaire botanique.
 */
#pragma once
#include <QByteArray>
#include <QtGlobal>
#include <QtMath>

namespace gf {

/** @brief Silhouette d'une plante ; les deux dernières sont un carré d'herbe ou de culture. */
enum class TreeForm { Round, Oval, Cone, Column, Umbrella, Tuft, Weeping, Palm, Banana, Bush, Row, Patch, Furrows };
/** @brief Dessin du feuillage ; les valeurs sont les couches de la texture, la couche 0 étant l'écorce. */
enum class LeafKind { Bark = 0, Lobed, Oval, Small, Compound, ShortNeedle, LongNeedle, Scale, Frond, Broad, Vine, Grass, Ears, Corn, Blossom, Sunflower, Spikes, Bolls,
    Blade, Ear, Panicle, Rice, Paddy, Turf, TurfTop, Daisy, Water, Count };   ///< Feuille seule, épi barbu, panicule ; touffe de riz mûr, puis en herbe ; gazon de côté, puis vu d'en haut ; fleur des prés ; eau d'une rizière, que tree.frag reconnaît à son rang
/** @brief Type de végétation d'une zone. */
enum class Habitat : quint8 { None, Wood, Broadleaf, Needleleaf, Mixed, Open, Hedge, Scrub, Orchard, Vineyard, Poplar, Mangrove, Banana, Lone };

/** @brief Description d'une essence. */
struct Species {
    const char *name, *latin;   ///< Noms français et scientifique
    TreeForm form;
    LeafKind leaf;
    float low, high;   ///< Hauteurs courantes d'un arbre adulte (m)
    float spread;   ///< Largeur de la couronne rapportée à la hauteur
    float bare;   ///< Part du tronc sans branche
    float leafColor[3], barkColor[3];   ///< Part de lumière renvoyée : rouge, vert, bleu
};
/** @brief Numéros des essences, dans l'ordre de la table de Flora.cpp. */
enum SpeciesId {
    PedunculateOak, DownyOak, HolmOak, Beech, Chestnut, Hornbeam, Ash, Birch, LombardyPoplar, Plane, Lime, FieldMaple, Willow, Alder, BlackLocust,
    ScotsPine, MaritimePine, AleppoPine, StonePine, BlackPine, MountainPine, SilverFir, Spruce, Larch, Douglas, Cypress, Olive, Hazel, Gorse, Garrigue, Apple, GrapeVine,
    DatePalm, CoconutPalm, UmbrellaThorn, Baobab, Eucalyptus, RainforestTree, Mangrove, BananaPlant, SugarMaple, PonderosaPine, BlackSpruce, Sequoia, JapaneseCedar,
    Bamboo, Teak, Araucaria, SouthernBeech, Casuarina, DesertShrub, DwarfWillow,
    LawnGrass, MeadowGrass, CerealPlant, StubbleField, MaizePlant, RapeseedPlant, SunflowerPlant, RicePlant, LeafyPlant, LavenderPlant, CottonPlant, CanePlant, YoungCereal, PaddyPlant,
    kSpecies, kFirstCrop = LawnGrass
};
/**
 * @brief Description d'une essence.
 * @param id numéro, de 0 à kSpecies - 1
 * @return la description
 */
const Species& species(int id);

/** @brief Code une part de lumière renvoyée sur 8 bits : sa racine carrée, plus précise pour les teintes sombres ; 255 vaut 0,6. */
inline quint8 packTint(double part) { return quint8(qBound(0, qRound(qSqrt(qMax(0.0, part) / 0.6) * 255), 255)); }

/** @brief Région végétale. */
enum class FloraZone {
    Atlantic, Landes, Continental, Mediterranean, Boreal, AmericaEast, AmericaWest, AmericaBoreal, DrySubtropics, Savanna, Rainforest, Monsoon, EastAsia,
    Australia, SouthernTemperate, Mascarenes, Desert
};
/**
 * @brief Région végétale d'un lieu.
 *
 * @param lat latitude (rad)
 * @param lon longitude (rad)
 * @return la région
 */
FloraZone floraZone(double lat, double lon);
/**
 * @brief Altitude au-dessus de laquelle les arbres ne poussent plus.
 * @param lat latitude (rad)
 * @return l'altitude (m)
 */
double treeLine(double lat);
/**
 * @brief Reconnaît une essence nommée par la BD Forêt de l'IGN.
 *
 * @param label libellé, en UTF-8
 * @return un code à donner à chooseSpecies(), 0 si le libellé ne précise rien
 */
int essenceCode(const QByteArray& label);
/**
 * @brief Type de végétation d'après l'attribut d'une carte (IGN ou OpenStreetMap).
 *
 * @param nature valeur principale
 * @param detail valeur secondaire, éventuellement vide
 * @return le type, None si la zone n'a ni arbre ni arbuste
 */
Habitat habitatOf(const QByteArray& nature, const QByteArray& detail);
/**
 * @brief Choisit une essence plausible.
 *
 * @param zone région
 * @param lat latitude (rad), pour la limite des arbres
 * @param altitude altitude du sol (m)
 * @param habitat type de végétation
 * @param essence code rendu par essenceCode(), 0 s'il est inconnu
 * @param random tirage de 0 à 1 ; le même tirage donne toujours la même essence
 * @return le numéro de l'essence, -1 si rien ne pousse ici
 */
int chooseSpecies(FloraZone zone, double lat, double altitude, Habitat habitat, int essence, double random);

} // namespace gf
