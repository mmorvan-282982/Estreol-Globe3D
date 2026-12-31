/**
 * @file
 * @brief Eaux et routes : d'une tuile vectorielle à une image que le terrain sait lire.
 */
#pragma once
#include "VectorTile.h"

namespace gf {

/** @brief Noms des couches d'une source, au schéma OpenMapTiles par défaut. Les attributs lus sont « class », « brunnel » et « intermittent ». */
struct RiverSchema {
    QByteArray areas = "water";   ///< Surfaces en eau
    QByteArray lines = "waterway";   ///< Axes des cours d'eau, dans le sens du courant
    QByteArray roads = "transportation";   ///< Voies, dont les ponts laissent l'eau dessous
};
/**
 * @brief Eau d'une tuile, sur une grille carrée.
 *
 * Alpha : distance à la rive, 0,5 sur la rive, 1 à @c range mètres au large, 0 à la même distance à terre. Un bord ainsi codé reste net quand on
 * s'approche. Rouge et vert : vitesse du courant vers l'est et le nord, 0,5 pour une eau immobile. Bleu : part cachée par un pont. Les trois couleurs
 * sont codées en sRGB, comme une photo, parce que la carte graphique les décode ainsi.
 */
struct RiverImage {
    static constexpr double kFastest = 2.0;   ///< Vitesse codée par 1 (m/s)
    static constexpr int kReach = 16;   ///< Distance codée par 1 (points)
    int side = 0;   ///< Côté (pixels)
    double range = 0;   ///< Distance codée par 1 (m)
    bool any = false;   ///< Vrai si la tuile a de l'eau
    QByteArray rgba;
};
/** @brief Côté de l'image d'une tuile : plus fin au dernier niveau, le seul vu de près. */
constexpr int riverSide(int level) { return level >= 14 ? 1024 : 512; }
/**
 * @brief Dessine l'eau d'une tuile.
 *
 * @param bytes tuile vectorielle, éventuellement compressée ; vide si la zone n'a rien
 * @param id adresse de la tuile
 * @param schema noms des couches
 * @param[out] out image ; minuscule et vide s'il n'y a pas d'eau
 * @return faux si la tuile est illisible
 */
bool paintRivers(const QByteArray& bytes, const TileId& id, const RiverSchema& schema, RiverImage& out);
/**
 * @brief Marque les points en eau d'une tuile, pour n'y planter ni arbre ni culture.
 *
 * @param tile tuile vectorielle décompressée
 * @param layer couche des surfaces en eau
 * @param side côté de la grille
 * @return un octet par point, 1 dans l'eau ; vide s'il n'y en a pas
 */
QByteArray waterMask(const QByteArray& tile, const QByteArray& layer, int side);

/**
 * @brief Routes et chemins d'une tuile, sur une grille carrée.
 *
 * Alpha : distance au bord de la chaussée, 0,5 sur le bord, 1 à kReach mètres vers l'intérieur. Rouge : matière / 8. Vert : distance parcourue le long de la voie,
 * modulo kPeriod. Bleu : distance à l'axe, 0,5 sur l'axe. Les couleurs sont codées en sRGB, comme pour l'eau.
 */
struct RoadImage {
    /** @brief Matière et marquage, repris de road.glsl. */
    enum Kind { None, Plain, Marked, Lanes, Track, Path };   ///< Goudron nu, à deux sens, à sens unique ; chemin de terre, sentier
    static constexpr int kSide = 1024;
    static constexpr double kReach = 8.0;   ///< Portée des distances (m)
    static constexpr double kPeriod = 26.0;   ///< Période du marquage (m) : deux tirets
    int side = 0;   ///< Côté (pixels)
    double texel = 0;   ///< Taille d'un point (m)
    bool any = false;   ///< Vrai si la tuile a une route
    QByteArray rgba;
};
/**
 * @brief Dessine les routes d'une tuile. La largeur vient de la classe de la voie : c'est une valeur courante, pas une mesure.
 *
 * @param bytes tuile vectorielle, éventuellement compressée
 * @param id adresse de la tuile
 * @param layer couche des voies, au schéma OpenMapTiles
 * @param[out] out image ; minuscule et vide sans route
 * @return faux si la tuile est illisible
 */
bool paintRoads(const QByteArray& bytes, const TileId& id, const QByteArray& layer, RoadImage& out);
/**
 * @brief Marque les points sur une chaussée, pour n'y mettre ni herbe ni culture.
 *
 * @param tile tuile vectorielle décompressée
 * @param layer couche des voies
 * @param side côté de la grille
 * @param metres taille d'un point (m)
 * @return un octet par point ; vide s'il n'y en a pas
 */
QByteArray roadMask(const QByteArray& tile, const QByteArray& layer, int side, double metres);

} // namespace gf
