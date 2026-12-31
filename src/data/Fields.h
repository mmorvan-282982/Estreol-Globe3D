/**
 * @file
 * @brief Champs et pelouses : découpage en parcelles, culture de chacune, puis semis.
 */
#pragma once
#include "Greenery.h"
#include "VectorTile.h"
#include "core/Crops.h"

namespace gf {

/** @brief Parcelle déclarée dans un registre agricole. Contours en fraction de la tuile, de 0 à 1, l'axe y vers le sud. */
struct DeclaredField { Crop crop = Crop::None; QList<QList<RingPoint>> rings; };
/** @brief Ce que la carte dit de l'usage du sol en un point. */
enum class GroundUse : quint8 { Unknown, Farmland, Grass, Park, Blocked };

/** @brief Parcelle d'une tuile. */
struct Parcel {
    Crop crop = Crop::None;
    bool declared = false;   ///< Vrai si la culture vient d'un registre, faux si elle est estimée
    qint16 look = -1;   ///< Espèce à dessiner, -1 pour une terre nue
    float angle = 0;   ///< Direction des rangs (rad, de l'est vers le sud)
    float height = 0;   ///< Hauteur moyenne des plantes (m)
};
/** @brief Parcelles d'une tuile, sur une grille carrée. */
struct FieldMap {
    int side = 0;   ///< Côté de la grille, 0 si la tuile n'a aucune parcelle
    QList<quint16> index;   ///< Numéro + 1 de la parcelle de chaque point, 0 hors des parcelles
    QByteArray color;   ///< Couleur de la photo, RVB, adoucie ; vide sans photo
    QList<Parcel> parcels;
    /**
     * @brief Parcelle en un point.
     *
     * @param x abscisse, en fraction de la tuile
     * @param y ordonnée, vers le sud
     * @return la parcelle, nulle s'il n'y en a pas
     */
    const Parcel* at(double x, double y) const;
};
/** @brief Carré d'herbe ou de culture, posé à plat. */
struct Tuft {
    float x, y;   ///< Centre, en fraction de la tuile
    float height, width, turn;   ///< Hauteur et largeur (m), orientation (rad, de l'est vers le nord)
    quint8 species, variant, random;
    quint8 tint[3];   ///< Voir packTint()
    quint8 sparse;   ///< 1 pour le quart des carrés qui suffit de loin, en les élargissant
};

/**
 * @brief Découpe une tuile en parcelles et choisit leur culture.
 *
 * @param use usage du sol, sur une grille carrée ; Blocked là où rien ne doit être semé : bâtiment, bois, arbre
 * @param side côté de cette grille
 * @param built part de bâti autour de chaque point, de 0 à 255, même grille : départage pelouse et prairie
 * @param declared parcelles déclarées
 * @param color photo en couleurs naturelles, éventuellement vide
 * @param meters côté de la tuile (m)
 * @param lat latitude du centre (rad)
 * @param lon longitude du centre (rad)
 * @param seed graine des tirages
 * @return les parcelles
 */
FieldMap findFields(const QList<quint8>& use, int side, const QByteArray& built, const QList<DeclaredField>& declared, const AerialImage& color, double meters, double lat, double lon, quint32 seed);

/** @brief Pas du semis (m) : la largeur d'un carré. */
constexpr double kTuftStep = 2.4;
/**
 * @brief Sème un carré de la tuile. Le résultat est toujours le même.
 *
 * @param map parcelles
 * @param x0 ouest du carré, en fraction de la tuile
 * @param y0 nord
 * @param size côté, en fraction de la tuile
 * @param meters côté de la tuile (m)
 * @return les carrés d'herbe et de culture
 */
QList<Tuft> sowTufts(const FieldMap& map, double x0, double y0, double size, double meters);

} // namespace gf
