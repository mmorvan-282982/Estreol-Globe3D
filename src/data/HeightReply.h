/**
 * @file
 * @brief Hauteurs envoyées par un serveur : lecture des formats usuels et calcul d'une hauteur au-dessus du sol.
 */
#pragma once
#include <QByteArray>
#include <QList>
#include <QtGlobal>

namespace gf {

/** @brief Format d'une réponse. */
enum class HeightFormat : quint8 {
    Raw32,   ///< Nombres flottants sur 32 bits, sans en-tête
    Tiff,   ///< TIFF à un canal
    GsiPng   ///< Image de l'institut géographique japonais : centimètres sur 24 bits, codés en rouge, vert, bleu
};

/** @brief Valeur écrite là où la mesure manque : refusée par decodeRaw32() et par decodeCanopy(). */
constexpr float kNoHeight = -9999.f;

/**
 * @brief Lit un TIFF de hauteurs reçu du réseau.
 *
 * Le géoréférencement est ignoré : l'emprise est celle de la demande.
 *
 * @param bytes fichier
 * @param[out] raw hauteurs, au format Raw32 ; kNoHeight là où la mesure manque
 * @return le côté de la grille, 0 si le fichier est illisible, ou n'est ni carré ni à un canal
 */
int tiffHeights(const QByteArray& bytes, QByteArray& raw);
/**
 * @brief Convertit une image de hauteurs japonaise.
 *
 * @param rgba pixels
 * @param side côté de l'image
 * @param[out] raw hauteurs, au format Raw32
 * @return faux si la taille ne correspond pas
 */
bool gsiHeights(const QByteArray& rgba, int side, QByteArray& raw);
/**
 * @brief Calcule la hauteur de ce qui dépasse du sol : surface moins sol.
 *
 * Beaucoup de modèles de sol sont troués sous les bâtiments et les arbres : les trous sont d'abord comblés d'après leurs bords.
 *
 * @param surface altitudes de la surface, au format Raw32, grille carrée
 * @param ground altitudes du sol, au format Raw32, grille carrée de taille quelconque
 * @return les hauteurs au format Raw32, sur la grille de la surface ; vide si une grille est illisible
 */
QByteArray aboveGround(const QByteArray& surface, const QByteArray& ground);

} // namespace gf
