/**
 * @file
 * @brief Fichiers raster locaux : lecture par fenêtre à plusieurs résolutions.
 */
#pragma once
#include "Projection.h"
#include <QByteArray>
#include <QList>
#include <QMutex>
#include <QSharedPointer>
#include <QString>

namespace gf {

/** @brief Informations fournies par l'utilisateur quand le fichier ne les contient pas. */
struct RasterOptions {
    int epsg = 0;               ///< Force le système de coordonnées si le fichier n'en a pas
    bool hasNodata = false;     ///< Force la valeur « pas de donnée »
    /** @brief Valeur « pas de donnée » imposée. */
    double nodata = 0;
};

/** @brief Fichier raster géoréférencé, lu par fenêtres. */
class RasterFile {
public:
    /** @brief Dimensions d'un niveau de résolution (pixels). */
    struct Level { int w = 0, h = 0; };

    /**
     * @brief Destructeur virtuel : la classe sert de base aux lecteurs.
     *
     * @details N'a rien à libérer lui-même, mais garantit que le destructeur du lecteur concret est appelé.
     */
    virtual ~RasterFile() = default;
    /**
     * @brief Lit une fenêtre d'un niveau de résolution.
     *
     * @details Méthode abstraite : chaque lecteur décode les blocs nécessaires et convertit les valeurs en
     * flottants.
     * Peut être appelé depuis plusieurs threads.
     *
     * @param level niveau, 0 pour la pleine résolution
     * @param x première colonne
     * @param y première ligne
     * @param w largeur (pixels)
     * @param h hauteur (pixels)
     * @param[out] out w × h × channels() valeurs, canaux entrelacés
     * @return faux si la fenêtre dépasse du niveau ou si la lecture échoue
     */
    virtual bool read(int level, int x, int y, int w, int h, float* out) = 0;
    /**
     * @brief Projette une position dans le système du fichier.
     *
     * @details Délègue à la projection intégrée. Le lecteur GDAL la redéfinit pour utiliser les transformations de
     * PROJ.
     *
     * @param lon longitude (rad)
     * @param lat latitude (rad)
     * @param[out] x abscisse dans le système du fichier
     * @param[out] y ordonnée dans le système du fichier
     * @return faux si la conversion est impossible
     */
    virtual bool project(double lon, double lat, double& x, double& y) const { m_proj.forward(lon, lat, x, y); return true; }
    /**
     * @brief Réciproque de project(), par la méthode de Newton.
     *
     * @param x abscisse dans le système du fichier
     * @param y ordonnée dans le système du fichier
     * @param[out] lon longitude (rad)
     * @param[out] lat latitude (rad)
     * @return faux si le calcul ne converge pas
     */
    virtual bool unproject(double x, double y, double& lon, double& lat) const;

    /** @brief Chemin du fichier et nom du format. */
    QString path, format;
    /** @brief Code EPSG du système de coordonnées. */
    int epsg = 0;
    QList<Level> levels;      ///< Du plus fin au plus grossier
    int colors = 1;                 ///< 1 (gris ou altitude) ou 3
    bool alpha = false;             ///< Un canal alpha suit les couleurs
    /** @brief Vrai pour des valeurs entières de 0 à 255. */
    bool is8bit = false;
    /** @brief Vrai si @ref nodata est définie. */
    bool hasNodata = false;
    /** @brief Valeur signalant une absence de donnée. */
    double nodata = 0;
    double geo[6] = {0, 1, 0, 0, 0, 1};   ///< Pixel -> coordonnées, convention GDAL
    /**
     * @brief Nombre de valeurs par pixel renvoyées par read().
     *
     * @details Ajoute le canal alpha éventuel au nombre de couleurs.
     *
     * @return les couleurs, plus un si l'alpha est présent
     */
    int channels() const { return colors + (alpha ? 1 : 0); }
    /**
     * @brief Devine si le fichier contient un relief.
     *
     * @details Un relief a presque toujours un seul canal en 16 ou 32 bits, alors qu'une image en niveaux de gris
     * est en 8 bits.
     *
     * @return vrai pour un seul canal d'une autre profondeur que 8 bits
     */
    bool looksLikeElevation() const { return colors == 1 && !is8bit; }

protected:
    /** @brief Projection utilisée par project() et unproject(). */
    Projection m_proj;
};

/**
 * @brief Ouvre un fichier avec le lecteur adapté.
 *
 * GeoTIFF et ASC sont lus par les lecteurs intégrés ; GDAL prend le relais s'il est compilé.
 *
 * @param path chemin du fichier
 * @param o informations complémentaires
 * @param[out] error raison de l'échec
 * @return le fichier ouvert, ou un pointeur nul
 */
QSharedPointer<RasterFile> openRaster(const QString& path, const RasterOptions& o, QString& error);
/**
 * @brief Ouvre un GeoTIFF avec le lecteur intégré.
 *
 * @param path chemin du fichier
 * @param o informations complémentaires
 * @param[out] error raison de l'échec
 * @return le fichier ouvert, ou un pointeur nul
 */
QSharedPointer<RasterFile> openTiff(const QString& path, const RasterOptions& o, QString& error);
/**
 * @brief Ouvre un TIFF reçu du réseau, gardé en mémoire.
 *
 * Le géoréférencement n'est pas lu : l'emprise est déjà connue de celui qui l'a demandé.
 *
 * @param bytes contenu du fichier
 * @param[out] error raison de l'échec
 * @return le fichier ouvert, ou un pointeur nul
 */
QSharedPointer<RasterFile> openTiffData(const QByteArray& bytes, QString& error);
/**
 * @brief Ouvre une grille ASCII ESRI, chargée entièrement en mémoire.
 *
 * @param path chemin du fichier
 * @param o informations complémentaires ; le code EPSG est obligatoire
 * @param[out] error raison de l'échec
 * @return le fichier ouvert, ou un pointeur nul
 */
QSharedPointer<RasterFile> openAsc(const QString& path, const RasterOptions& o, QString& error);
#ifdef GF_WITH_GDAL
/**
 * @brief Ouvre un fichier avec GDAL.
 *
 * @param path chemin du fichier
 * @param o informations complémentaires
 * @param[out] error raison de l'échec
 * @return le fichier ouvert, ou un pointeur nul
 */
QSharedPointer<RasterFile> openGdal(const QString& path, const RasterOptions& o, QString& error);
#endif

/**
 * @brief Décompresse un flux zlib (RFC 1950 et 1951), exposé pour les tests.
 *
 * Les entrées ne sont pas fiables : tous les accès sont bornés.
 *
 * @param in données compressées
 * @param n taille des données compressées (octets)
 * @param[out] out tampon de sortie
 * @param cap taille du tampon ; la décompression s'arrête quand il est plein
 * @return le nombre d'octets produits, ou -1 si le flux est invalide
 */
long inflateZlib(const quint8* in, size_t n, quint8* out, size_t cap);
/**
 * @brief Décompresse un flux LZW, variante TIFF, exposé pour les tests.
 *
 * Les entrées ne sont pas fiables : tous les accès sont bornés.
 *
 * @param in données compressées
 * @param n taille des données compressées (octets)
 * @param[out] out tampon de sortie
 * @param cap taille du tampon ; la décompression s'arrête quand il est plein
 * @return le nombre d'octets produits, ou -1 si le flux est invalide
 */
long decodeLzw(const quint8* in, size_t n, quint8* out, size_t cap);

} // namespace gf
