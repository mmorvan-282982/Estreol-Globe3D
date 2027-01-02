/**
 * @file
 * @brief Cultures : codes des registres officiels, estimation d'après la couleur et le lieu, aspect à dessiner.
 *
 * L'estimation n'est pas un relevé : elle croise la couleur d'une parcelle avec les cultures courantes de la région, tirées de connaissances
 * générales. Une culture déclarée par l'exploitant l'emporte toujours.
 */
#pragma once
#include "Flora.h"

namespace gf {

/** @brief Culture ou couvert d'une parcelle. */
enum class Crop : quint8 {
    None, Lawn, Meadow, Wheat, Barley, Maize, Rapeseed, Sunflower, Soybean, Beet, Potato, Rice, Lavender, Cotton, SugarCane, Vegetables, Flax, Fallow, Count
};
/** @brief Teinte d'ensemble d'une parcelle. */
enum class FieldTone : quint8 { Unknown, FreshGreen, DeepGreen, Gold, Pale, Brown, BrightYellow, Violet, Mineral };

/**
 * @brief Nom français d'une culture.
 * @param crop culture
 * @return le nom, en UTF-8
 */
const char* cropName(Crop crop);
/**
 * @brief Classe la couleur moyenne d'une parcelle.
 *
 * @param r rouge, de 0 à 255
 * @param g vert
 * @param b bleu
 * @return la teinte ; Mineral pour une surface qui n'est ni végétale ni labourée
 */
FieldTone fieldTone(double r, double g, double b);
/**
 * @brief Dit si le riz est couramment cultivé dans un lieu, parmi les régions où l'estimation peut en proposer : Asie et sud des États-Unis.
 *
 * @param lat latitude (rad)
 * @param lon longitude (rad)
 * @return vrai dans une plaine, un delta ou un bassin rizicole
 */
bool riceGrows(double lat, double lon);
/**
 * @brief Estime la culture d'une parcelle non déclarée.
 *
 * @param lat latitude (rad)
 * @param lon longitude (rad)
 * @param tone teinte
 * @param random tirage de 0 à 1 propre à la parcelle
 * @param farmland vrai si la carte dit que c'est un champ ; sinon, jamais de riz
 * @return une culture plausible à cet endroit
 */
Crop estimateCrop(double lat, double lon, FieldTone tone, double random, bool farmland = true);
/**
 * @brief Culture déclarée dans un registre parcellaire.
 *
 * Reconnaît les codes du registre français (code_cultu, code_group) et les noms du registre néerlandais (gewas).
 *
 * @param code code ou nom de la culture
 * @param group code du groupe, éventuellement vide
 * @return la culture, None pour une vigne, un verger ou un couvert sans rapport
 */
Crop declaredCrop(const QByteArray& code, const QByteArray& group);
/**
 * @brief Plante à dessiner : une culture change d'aspect selon la saison de la photo.
 *
 * @param crop culture
 * @param tone teinte de la parcelle sur la photo
 * @return le numéro de l'espèce dans species(), -1 pour une terre nue
 */
int cropLook(Crop crop, FieldTone tone);
/** @brief Vrai pour une plante de culture ou une herbe, faux pour un arbre ou un arbuste. */
inline bool isCrop(int species) { return species >= kFirstCrop && species < kSpecies; }

} // namespace gf
