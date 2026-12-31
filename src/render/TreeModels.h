/**
 * @file
 * @brief Formes d'arbres et dessins de feuillage, calculés au démarrage : le programme n'embarque aucun modèle ni aucune image.
 */
#pragma once
#include "core/Flora.h"
#include <QByteArray>
#include <QList>

namespace gf {

/** @brief Sommet d'un arbre, 24 octets. L'arbre fait 1 de haut et 1 de large. */
struct TreeVertex {
    float pos[3];   ///< Est, nord, hauteur
    qint8 normal[4];   ///< Orientation, puis souplesse de la feuille face au vent, sur 127
    quint16 uv[2];   ///< Place dans le dessin
    quint8 part[4];   ///< Couche du dessin, souplesse de la branche, rythme de son balancement, lumière reçue (0 au cœur du feuillage)
};

/** @brief Formes de toutes les essences, réunies dans deux tampons. */
struct TreeModels {
    static constexpr int kVariants = 2, kDetails = 3;   ///< Formes par essence ; niveaux de détail, du plus fin au plus simple
    static constexpr int kLeafSide = 256;   ///< Côté d'un dessin de feuillage (pixels)
    struct Range { int first = 0, count = 0; };   ///< Suite d'indices
    QList<TreeVertex> vertices;
    QList<quint32> indices;
    Range ranges[kSpecies][kVariants][kDetails];
    /** @brief Calcule les formes ; le résultat est toujours le même. */
    void build();
};
/**
 * @brief Dessine un rameau et ses feuilles, ou l'écorce.
 *
 * @param kind feuillage
 * @return une image de kLeafSide pixels de côté : clarté, transparence à la lumière, part de bois, présence
 */
QByteArray paintLeaves(LeafKind kind);

} // namespace gf
