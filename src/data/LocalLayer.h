/**
 * @file
 * @brief Fichiers locaux de résolutions quelconques, rendus en tuiles Mercator.
 *
 * Les fichiers de même résolution forment une mosaïque ; les mosaïques se superposent de la plus grossière à la
 * plus fine, avec des bords fondus.
 */
#pragma once
#include "Raster.h"

namespace gf {

/** @brief Emprise en coordonnées Mercator normalisées (0 à 1), avec ses niveaux utiles. */
struct Coverage {
    /** @brief Bords ouest, nord, est et sud. */
    double x0 = 0, y0 = 0, x1 = 1, y1 = 1;
    /** @brief Niveaux de zoom utiles. */
    int minLevel = 0, maxLevel = 0;
    /**
     * @brief Teste le recouvrement avec une tuile.
     *
     * @details Ramène la tuile en coordonnées normalisées de 0 à 1, puis compare les intervalles sur les deux axes
     * : les rectangles se recouvrent s'ils se recouvrent en x et en y.
     *
     * @param t tuile
     * @return vrai si les surfaces se recouvrent ; les niveaux ne sont pas pris en compte
     */
    bool intersects(const TileId& t) const {
        const double s = 1.0 / double(1ll << t.z);
        return t.x * s < x1 && (t.x + 1) * s > x0 && t.y * s < y1 && (t.y + 1) * s > y0;
    }
};

/** @brief Reliefs superposés d'une tuile ; la couche 0 est le fond, de poids 1. */
struct HeightStack {
    /** @brief Pixels par côté et nombre de couches. */
    int size = 0, count = 0;
    QList<float> heights, weights;   ///< Altitudes et poids, count × size × size valeurs
    /**
     * @brief Crée une pile vide.
     *
     * @details Enregistre la taille ; les tableaux restent vides jusqu'au premier push().
     *
     * @param n pixels par côté de tuile
     */
    explicit HeightStack(int n = 256) : size(n) {}
    /**
     * @brief Ajoute une couche au-dessus des autres.
     *
     * @details Ajoute les deux tableaux à la suite des précédents et incrémente le compteur. Les couches sont donc
     * contiguës en mémoire, comme l'attendent les noyaux C et CUDA.
     *
     * @param h altitudes (m), une par pixel
     * @param w poids de 0 à 1, un par pixel
     */
    void push(const QList<float>& h, const QList<float>& w) {
        heights.append(h);
        weights.append(w);
        ++count;
    }
};

/**
 * @brief Couche composée de fichiers locaux.
 *
 * Une fois les fichiers ajoutés, les méthodes constantes peuvent être appelées depuis plusieurs threads.
 */
class LocalLayer {
public:
    /** @brief Niveau de zoom maximal, et nombre maximal de résolutions superposées dans un relief. */
    static constexpr int kMaxLevel = 21, kMaxOverlays = 7;

    /**
     * @brief Ajoute un fichier à la couche.
     *
     * @param path chemin du fichier
     * @param o informations complémentaires
     * @param feather largeur du fondu des bords, en pixels du fichier
     * @param offset valeur ajoutée aux altitudes (m)
     * @param[out] error raison de l'échec
     * @return faux si le fichier est inutilisable
     */
    bool add(const QString& path, const RasterOptions& o, float feather, float offset, QString& error);
    /**
     * @brief Indique une couche sans fichier.
     *
     * @details Une couche contient au moins une mosaïque dès qu'un fichier a été accepté.
     *
     * @return vrai si aucun fichier n'a été ajouté
     */
    bool isEmpty() const { return m_groups.isEmpty(); }
    /**
     * @brief Emprises des fichiers.
     *
     * @return une emprise par fichier
     */
    QList<Coverage> coverage() const;
    /**
     * @brief Indique si un fichier couvre une tuile, à un niveau utile.
     *
     * @param id tuile
     * @return vrai si au moins un fichier est concerné
     */
    bool intersects(const TileId& id) const;
    /**
     * @brief Emprise totale, pour cadrer la vue.
     *
     * @param[out] lat latitude du centre (rad)
     * @param[out] lon longitude du centre (rad)
     * @param[out] sizeMeters plus grande dimension (m)
     */
    void extent(double& lat, double& lon, double& sizeMeters) const;
    /**
     * @brief Meilleure résolution disponible.
     *
     * @return la taille du plus petit pixel (m), ou 0 si la couche est vide
     */
    double finestResolution() const;   ///< M
    /**
     * @brief Résumé des fichiers, pour l'affichage.
     *
     * @return le nombre de fichiers, la résolution et les niveaux de chaque mosaïque
     */
    QString describe() const;

    /**
     * @brief Rend une tuile d'imagerie.
     *
     * @param id tuile
     * @param n pixels par côté
     * @return les pixels RGBA, transparents hors des fichiers ; vide si rien n'est à afficher
     */
    QByteArray imagery(const TileId& id, int n = 256) const;    ///< RGBA ; vide si rien à afficher
    /**
     * @brief Ajoute les reliefs locaux d'une tuile à une pile.
     *
     * @param id tuile
     * @param[in,out] stack pile à compléter
     * @return vrai si au moins un relief a été ajouté
     */
    bool heights(const TileId& id, HeightStack& stack) const;             ///< Vrai si au moins un relief ajouté

private:
    /** @brief Vignette en mémoire d'un fichier, construite au premier besoin. */
    struct Quicklook { QMutex lock; bool done = false, ok = false; int factor = 1; RasterFile::Level level; QList<float> data; };
    /** @brief Fichier avec son emprise et ses réglages. */
    struct Item {
        QSharedPointer<RasterFile> file;   ///< Fichier ouvert
        Coverage cover;   ///< Emprise et niveaux utiles
        double resolution = 1;   ///< Taille d'un pixel (m)
        float feather = 0, offset = 0;   ///< Fondu (pixels du fichier) et décalage d'altitude (m)
        float lo = 0, hi = 255;            ///< Étirement vers 8 bits
        QSharedPointer<Quicklook> quick;   ///< Vignette, partagée entre les copies
    };
    /** @brief Mosaïque de fichiers de même résolution. */
    struct Group { double resolution = 1; QList<Item> items; };

    /**
     * @brief Indique si un pixel contient une donnée.
     *
     * @param it fichier d'origine
     * @param px valeurs du pixel
     * @return faux pour un pixel vide, transparent ou aberrant
     */
    static bool valid(const Item& it, const float* px);
    /**
     * @brief Construit la vignette si ce n'est pas déjà fait.
     *
     * @param it fichier concerné
     */
    static void buildQuicklook(const Item& it);
    /**
     * @brief Échantillonne une mosaïque sur une tuile et sa marge.
     *
     * @param g mosaïque
     * @param id tuile
     * @param n pixels par côté de tuile
     * @param apron marge ajoutée de chaque côté (pixels)
     * @param channels 1 pour un relief, 3 pour une image
     * @param[out] values valeurs des (n + 2·apron)² pixels
     * @param[out] mask 1 pour chaque pixel couvert, 0 sinon
     * @return faux si aucun pixel n'est couvert
     */
    bool sample(const Group& g, const TileId& id, int n, int apron, int channels, QList<float>& values, QList<quint8>& mask) const;
    /**
     * @brief Poids du fondu, d'après la distance au bord des données.
     *
     * @param mask pixels couverts, marge comprise
     * @param n pixels par côté de tuile
     * @param apron marge (pixels)
     * @param width largeur du fondu (pixels)
     * @return n × n poids de 0 à 1
     */
    static QList<float> featherWeights(const QList<quint8>& mask, int n, int apron, double width);

    QList<Group> m_groups;   ///< De la résolution la plus grossière à la plus fine
};

/**
 * @brief Agrandit la partie d'une tuile ancêtre qui correspond à une tuile.
 *
 * @param src altitudes de l'ancêtre, n × n
 * @param n pixels par côté
 * @param ancestor tuile d'origine
 * @param id tuile voulue
 * @return les altitudes interpolées, n × n
 */
QList<float> upsampleFromAncestor(const QList<float>& src, int n, const TileId& ancestor, const TileId& id);

} // namespace gf
