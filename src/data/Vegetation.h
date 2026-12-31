/**
 * @file
 * @brief Plantation : des contours d'une carte aux arbres d'une tuile.
 */
#pragma once
#include "Fields.h"
#include "Greenery.h"
#include "VectorTile.h"
#include "core/Flora.h"

namespace gf {

/** @brief Noms des couches et attributs d'une tuile vectorielle de végétation. */
struct VegetationSchema {
    QByteArray layer = "landcover";   ///< Couche des zones
    QByteArray nature = "class";   ///< Attribut principal
    QByteArray detail = "subclass";   ///< Attribut secondaire, facultatif
    QByteArray buildings = "building";   ///< Couche des bâtiments : rien n'y pousse
    QByteArray roads = "transportation";   ///< Couche des voies, sans herbe ni culture
    QByteArray water = "water";   ///< Couche des surfaces en eau : rien n'y pousse non plus
};
/** @brief Peuplement dont l'essence a été relevée. Contours en fraction de la tuile, de 0 à 1, l'axe y vers le sud. */
struct ForestStand { int essence = 0; QList<QList<RingPoint>> rings; };

/**
 * @brief Lit les hauteurs de végétation envoyées par un serveur, en nombres flottants sur 32 bits.
 *
 * @param bytes réponse, carrée, du nord-ouest au sud-est
 * @param[out] out hauteurs ; vide si la réponse n'apporte rien
 * @return faux si la réponse n'est pas une grille carrée
 */
bool decodeCanopy(const QByteArray& bytes, CanopyGrid& out);

/** @brief Emplacement d'un arbre, avant de connaître l'altitude du sol et donc l'essence. */
struct TreeSpot {
    float pos[3];   ///< Position à l'altitude 0, relative au centre de la tuile (m, ECEF)
    quint16 place[2];   ///< Place dans la tuile, de 0 à 65535
    float measured;   ///< Hauteur mesurée (m), 0 si elle est inconnue
    Habitat habitat;
    quint8 essence;   ///< Code de essenceCode()
    quint16 random;   ///< Tirage propre à l'arbre
    float turn;   ///< Orientation (rad, de l'est vers le nord) ; celle du rang pour une vigne
    float width;   ///< Largeur mesurée du houppier (m), 0 si elle est inconnue
    quint8 shade[3];   ///< Couleur relevée sur la photo, rapportée à l'arbre moyen de la tuile, 128 pour 1
    quint8 found;   ///< 1 si l'arbre a été repéré à cette place, 0 si sa place est tirée au sort
};
/** @brief Arbre prêt à dessiner. */
struct GrownTree {
    float ground = 0;   ///< Altitude du sol (m)
    float height = 0, width = 0;   ///< Hauteur et largeur (m) ; hauteur nulle si rien ne pousse ici
    quint8 species = 0, variant = 0;   ///< Essence et forme
    quint8 tint[3] = {0, 0, 0};   ///< Nuance du feuillage : part de lumière renvoyée, codée par packTint()
    float turn = 0;   ///< Orientation (rad)
};
/** @brief Plantation d'une tuile. */
struct VegetationMesh {
    static constexpr int kChunks = 8;   ///< Carrés par côté de cellule, pour écarter vite ce qui est hors champ
    TileId id;
    Vec3d center, up;   ///< Origine des positions (m, ECEF) et verticale
    FloraZone zone = FloraZone::Atlantic;
    int side = kChunks;   ///< Carrés par côté de tuile
    QList<TreeSpot> spots;   ///< Rangés par carré, puis au hasard : les premiers d'un carré suffisent à le représenter de loin
    QList<int> first;   ///< Premier arbre de chaque carré, plus la fin
    QList<Vec3d> chunks;   ///< Centre de chaque carré, comme les positions
    double reach = 0;   ///< Demi-diagonale d'un carré (m)
    static constexpr int kCover = 512;   ///< Côté des deux images qui suivent
    QByteArray cover;   ///< Sous-bois à peindre sur la photo aérienne à la place des houppiers, RGBA ; vide si rien n'a été repéré
    enum Baked : quint8 { Trees = 1, Roofs = 2 };   ///< Ce qu'un relief de surface contient et que le moteur dessine lui-même
    QByteArray baked;   ///< Pour chaque point, ce qu'il faut ôter d'un relief de surface
    FieldMap fields;   ///< Champs et pelouses
};

/**
 * @brief Plante une tuile.
 *
 * @param tile tuile vectorielle, éventuellement compressée ; vide si la zone n'a rien
 * @param id adresse de la tuile
 * @param schema noms des couches et attributs
 * @param stands peuplements connus, éventuellement aucun
 * @param canopy hauteurs mesurées, éventuellement vide
 * @param view photos aériennes de la tuile, éventuellement vides
 * @param[out] out plantation
 * @param declared parcelles agricoles déclarées, éventuellement aucune
 * @return faux si la tuile est illisible
 */
bool plantTile(const QByteArray& tile, const TileId& id, const VegetationSchema& schema, const QList<ForestStand>& stands, const CanopyGrid& canopy, const AerialView& view, VegetationMesh& out,
               const QList<DeclaredField>& declared = {});
/**
 * @brief Fait pousser un arbre une fois l'altitude connue.
 *
 * @param mesh plantation
 * @param spot emplacement
 * @param altitude altitude du sol (m)
 * @return l'arbre ; toujours le même pour les mêmes données
 */
GrownTree growTree(const VegetationMesh& mesh, const TreeSpot& spot, double altitude);

/**
 * @brief Ôte d'un relief de surface les arbres et bâtiments que le moteur dessine lui-même.
 *
 * @param[in,out] heights altitudes de la surface, grille carrée
 * @param ground altitudes du sol, même grille
 * @param known poids du sol, nul là où il est inconnu
 * @param id tuile de relief, contenue dans celle de la plantation
 * @param mesh plantation, qui sait où sont arbres et bâtiments
 * @param what combinaison de VegetationMesh::Baked à ôter
 */
void clearSurface(QList<float>& heights, const QList<float>& ground, const QList<float>& known, const TileId& id, const VegetationMesh& mesh, int what);

} // namespace gf
