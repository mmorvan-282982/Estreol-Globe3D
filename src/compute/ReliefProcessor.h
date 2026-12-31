/**
 * @file
 * @brief Calcul du relief : CUDA si disponible, sinon C, avec repli après une erreur GPU.
 */
#pragma once
#include "../data/LocalLayer.h"
#include "../data/Vegetation.h"
#include "relief.h"
#include <QAtomicInt>
#include <QByteArray>
#include <QList>
#include <QMutex>
#include <QString>
#include <QtEndian>
#include <QtMath>

namespace gf {

/** @brief Tuile décodée et prête à être envoyée au GPU. */
struct TilePayload {
    /** @brief Source et adresse de la tuile. */
    TileKey key;
    /** @brief Faux si la tuile n'a pas pu être produite. */
    bool ok = false;
    bool permanentFailure = false;      ///< Ex. 404 : inutile de réessayer
    /** @brief Dimensions (pixels). */
    int width = 0, height = 0;
    QByteArray rgba;            ///< Imagerie
    QList<float> heights;         ///< Élévation (m)
    QList<float> derived;         ///< Pentes, vue du ciel, courbure
    QSharedPointer<BuildingMesh> buildings;   ///< Bâtiments en volume
    QSharedPointer<VegetationMesh> plants;   ///< Arbres et arbustes
    bool refined = false;   ///< Bâtiments améliorés par des photos de rue : remplacent ceux déjà chargés
    int baked = 0;   ///< Relief de surface : arbres et bâtiments encore présents, selon VegetationMesh::Baked
    /** @brief Altitudes extrêmes (m). */
    float minHeight = 0, maxHeight = 0;
};

/** @brief Codage des altitudes dans une tuile RGB : altitude = R·r + V·g + B·b + offset. */
struct HeightEncoding {
    float r = 256.f, g = 1.f, b = 1.f / 256.f, offset = -32768.f;   ///< Terrarium
    bool raw16 = false;   ///< Altitudes brutes sur 16 bits (BIL) au lieu de couleurs
    /**
     * @brief Codage BIL : une altitude entière par pixel, format des serveurs de WorldWind.
     *
     * @details Active la lecture brute ; les coefficients de couleur sont alors ignorés.
     *
     * @return le codage correspondant
     */
    static HeightEncoding bil16() { HeightEncoding e; e.raw16 = true; return e; }
    /**
     * @brief Côté d'une tuile BIL carrée, déduit de sa taille.
     *
     * @details Le format ne contient aucun en-tête : le nombre d'octets est la seule information. Une réponse qui n'est
     * pas un carré exact est donc refusée, ce qui écarte les messages d'erreur renvoyés par un serveur.
     *
     * @param bytes taille des données (octets)
     * @return le nombre de pixels par côté, ou 0 si les données ne forment pas un carré
     */
    static int rawSide(qsizetype bytes) {
        const int side = qRound(qSqrt(double(bytes) / 2.0));
        return side >= 2 && qsizetype(side) * side * 2 == bytes ? side : 0;
    }
    /**
     * @brief Décode des altitudes BIL sur 16 bits, octet faible en premier.
     *
     * @details Les valeurs impossibles sur Terre signalent une absence de donnée et sont remplacées par 0, le niveau de
     * la mer.
     *
     * @param bytes données brutes
     * @return une altitude (m) par pixel
     */
    static QList<float> decodeRaw16(const QByteArray& bytes) {
        QList<float> heights(bytes.size() / 2);
        const char* p = bytes.constData();
        for (float& h : heights) {
            const qint16 v = qFromLittleEndian<qint16>(p);
            h = v < -11500 || v > 9000 ? 0.f : float(v);
            p += 2;
        }
        return heights;
    }
    /**
     * @brief Codage Terrain-RGB, l'autre format courant.
     *
     * @details Rend les coefficients qui reproduisent la formule -10000 + (R·65536 + V·256 + B)·0,1.
     *
     * @return les coefficients correspondants
     */
    static HeightEncoding terrainRgb() { HeightEncoding e; e.r = 6553.6f; e.g = 25.6f; e.b = 0.1f; e.offset = -10000.f; return e; }
    /**
     * @brief Décode les altitudes d'une tuile.
     *
     * @details Les données brutes sont confiées à decodeRaw16(). Sinon, parcourt les pixels quatre octets par quatre et applique la combinaison linéaire des trois couleurs
     * ; l'alpha est ignoré.
     *
     * @param pixels pixels RGBA
     * @return une altitude (m) par pixel
     */
    QList<float> decode(const QByteArray& pixels) const {
        if (raw16) return decodeRaw16(pixels);
        QList<float> heights(pixels.size() / 4);
        const uchar* rgba = reinterpret_cast<const uchar*>(pixels.constData());
        for (float& h : heights) { h = rgba[0] * r + rgba[1] * g + rgba[2] * b + offset; rgba += 4; }
        return heights;
    }
};

/**
 * @brief Lit une grille d'altitudes flottantes sur 32 bits (BIL petit-boutiste), avec ses trous.
 *
 * @details Les valeurs absurdes, et le zéro exact que certains serveurs rendent hors de leur zone, comptent comme absentes. Le
 * poids croît de 0 à 1 en s'éloignant des trous, sur 16 pixels, pour un raccord sans marche avec le relief mondial. Le bord de
 * la tuile n'est pas un trou.
 *
 * @param bytes réponse du serveur
 * @param n côté attendu de la grille
 * @param[out] heights altitudes (m)
 * @param[out] weights poids de 0 à 1
 * @param[out] any vrai si au moins une altitude est présente
 * @return faux si la réponse n'a pas la taille attendue
 */
bool decodeRaw32(const QByteArray& bytes, int n, QList<float>& heights, QList<float>& weights, bool& any);

/** @brief Fusionne les reliefs d'une tuile et en calcule les grandeurs dérivées. */
class ReliefProcessor {
public:
    /** @brief Détecte la carte CUDA et l'active si elle est présente. */
    ReliefProcessor();
    /**
     * @brief Nom du moteur de calcul actif, pour l'affichage.
     *
     * @return « CUDA (carte) » ou « C (CPU) »
     */
    QString backendName() const;
    /**
     * @brief Indique si une carte CUDA est utilisable.
     *
     * @details Rend le résultat de la détection faite dans le constructeur.
     *
     * @return vrai si elle a été détectée au démarrage
     */
    bool hasCuda() const { return m_cudaPresent; }
    /**
     * @brief Active ou désactive CUDA ; sans effet s'il est absent.
     *
     * @details Écrit un entier atomique, lu par les threads de calcul au début de chaque tuile. La demande est
     * ignorée si aucune carte n'a été détectée.
     *
     * @param on vrai pour calculer sur le GPU
     */
    void setUseCuda(bool on) { m_useCuda.storeRelaxed(on && m_cudaPresent ? 1 : 0); }
    /**
     * @brief Fusionne les reliefs et calcule pentes, vue du ciel et courbure.
     *
     * Peut être appelé depuis plusieurs threads.
     *
     * @param stack reliefs superposés, du plus grossier au plus fin
     * @param id tuile, dont dépend la taille des pixels au sol
     * @param[out] out tuile à compléter
     * @return faux si les données sont inutilisables
     */
    bool process(const HeightStack& stack, const TileId& id, TilePayload& out);

    /**
     * @brief Réglages du sondage d'horizon.
     *
     * @details Rend des constantes choisies comme compromis entre qualité et temps de calcul : 192 lectures par
     * pixel.
     *
     * @return 16 azimuts, 12 échantillons, portée de 40 pixels
     */
    static GfReliefParams defaults() { return {16, 12, 40.f, 0.f}; }

private:
    /** @brief Nom de la carte CUDA. */
    QString m_device;
    /** @brief Carte CUDA détectée. */
    bool m_cudaPresent = false;
    /** @brief Vaut 1 si le calcul se fait sur le GPU. */
    mutable QAtomicInt m_useCuda{0};
    QMutex m_gpuLock;   ///< Les tampons GPU servent à une tuile à la fois
};

} // namespace gf
