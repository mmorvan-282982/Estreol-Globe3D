/**
 * @file
 * @brief Détection des arbres réels, en croisant la couleur des photos aériennes et les hauteurs LiDAR.
 */
#pragma once
#include <QByteArray>
#include <QList>
#include <QtGlobal>

namespace gf {

/** @brief Hauteur de ce qui dépasse du sol, sur une grille carrée ; vide si elle est inconnue. */
struct CanopyGrid {
    int size = 0;
    QList<float> heights;   ///< Hauteurs (m), du nord-ouest au sud-est
    QList<float> known;   ///< 0 là où la mesure manque
};
/** @brief Photo aérienne qui couvre exactement une tuile ; vide si elle est inconnue. */
struct AerialImage { int width = 0, height = 0; QByteArray rgba; };
/** @brief Photos d'une tuile, chacune facultative. */
struct AerialView {
    AerialImage infrared;   ///< Fausses couleurs : proche infrarouge, rouge, vert
    AerialImage color;   ///< Couleurs naturelles
};

/** @brief Arbre repéré. */
struct Crown {
    float x = 0, y = 0;   ///< Sommet, en fraction de la tuile
    float height = 0, width = 0;   ///< Hauteur et largeur du houppier (m)
    quint16 zone = 0;   ///< Valeur du masque sous le sommet
    qint8 leaf = 0;   ///< 1 si l'infrarouge indique un feuillu, -1 un conifère, 0 sans avis
    bool photo = false;   ///< Vrai s'il a été vu sur la photo seule, donc de hauteur estimée
    bool grouped = false;   ///< Vrai au milieu d'autres arbres
    quint8 shade[3] = {128, 128, 128};   ///< Couleur rapportée à l'arbre moyen de la tuile, 128 pour 1
};
/** @brief Résultat de la détection. */
struct Greenery {
    enum Verdict : quint8 { No, Yes, Unknown };
    int size = 0;   ///< Côté de la grille, 0 sans aucune mesure
    QList<quint8> verdicts;   ///< Arbre ou non, pour chaque point
    QList<int> owner;   ///< Numéro + 1 de l'arbre qui couvre chaque point, 0 si aucun
    QList<Crown> crowns;
    int shiftX = 0, shiftY = 0;   ///< Décalage corrigé entre photos et LiDAR (points)
};

/** @brief Ce que la carte dit d'un point du masque. */
enum class MapHint : quint8 { None, Trees, LowPlants, Building };

/**
 * @brief Cherche les arbres d'une tuile.
 *
 * @param mask valeurs de la carte, sur une grille carrée
 * @param side côté de cette grille
 * @param hints sens de chaque valeur du masque ; une valeur hors de la liste est un bâtiment
 * @param meters côté de la tuile (m)
 * @param canopy hauteurs LiDAR, éventuellement vides
 * @param view photos, éventuellement vides
 * @return les arbres
 */
Greenery findTrees(const QList<quint16>& mask, int side, const QList<MapHint>& hints, double meters, const CanopyGrid& canopy, const AerialView& view);

} // namespace gf
