/**
 * @file
 * @brief Catalogue de couches : lecture du JSON et ajout de fichiers locaux.
 */
#pragma once
#include "data/HeightReply.h"
#include "render/GlobeRenderer.h"
#include <QCoreApplication>
#include <QList>
#include <QString>
#include <QStringList>

/** @brief Relief fin et régional, servi en ligne, à fondre dans le relief mondial. */
struct ReliefDetail {
    int layer = 0;   ///< Indice de la couche d'origine, pour signaler ses pannes
    QString url;   ///< Adresse avec {bbox} ou {z} {x} {y}, altitudes au format @c format
    gf::HeightFormat format = gf::HeightFormat::Raw32;   ///< Format des réponses
    gf::Coverage area;   ///< Zone et niveaux servis
    bool surface = false;   ///< Contient les bâtiments et la végétation
    QString groundUrl;   ///< Surface : altitudes du sol nu, pour ôter ce que le moteur dessine lui-même ; facultatif
    int plants = -1;   ///< Surface : couche de végétation affichée qui sait où sont arbres et bâtiments, -1 si aucune
    int remove = 0;   ///< Surface : ce qu'il faut ôter, selon gf::VegetationMesh::Baked
};

/**
 * @brief Nom ou mention d'une couche dans la langue de l'interface.
 *
 * @details Le catalogue est écrit en français ; ses textes sont traduits seulement à l'affichage, car le nom d'une couche sert à la retrouver d'un lancement à
 * l'autre. Un texte inconnu, par exemple celui d'un fichier local, est rendu tel quel.
 *
 * @param text texte du catalogue
 * @return sa traduction
 */
inline QString layerText(const QString& text) { return text.isEmpty() ? text : QCoreApplication::translate("Layers", text.toUtf8().constData()); }

/** @brief Couche et origine de ses données. */
struct LayerSource {
    /** @brief Description transmise au moteur. */
    gf::LayerDesc desc;
    QString url;            ///< Avec {z} {x} {y}, {bbox} (WMS), ou {west} {south} {east} {north}
    QString tileJson;       ///< Bâtiments : document qui donne l'adresse des tuiles, si elle change à chaque édition
    bool landmarkSearch = false;   ///< Bâtiments : enrichissement OSM ponctuel autour du point visé
    gf::BuildingSchema schema;   ///< Bâtiments : noms des attributs
    gf::VegetationSchema plants;   ///< Végétation : noms des attributs
    QString canopyUrl;   ///< Végétation : hauteurs mesurées, facultatif ; adresse avec {bbox}, valeurs au format @c heightFormat
    QString canopyGroundUrl;   ///< Végétation : altitudes du sol, si canopyUrl donne celles de la surface au lieu de hauteurs ; facultatif
    QString cropsUrl;   ///< Végétation : parcelles agricoles déclarées, facultatif ; réponse GeoJSON en EPSG:3857
    QString standsUrl;   ///< Végétation : peuplements et essences, facultatif ; adresse avec {bbox}, réponse GeoJSON en EPSG:3857
    QString infraredUrl;   ///< Végétation : photo infrarouge fausses couleurs, facultatif ; adresse avec {bbox}
    QString colorUrl;   ///< Végétation : photo en couleurs naturelles, facultatif ; adresse avec {bbox}, ou {z} {x} {y} avec colorZoom
    int colorZoom = 0;   ///< Végétation : niveaux de plus demandés à colorUrl quand elle sert des tuiles, assemblées ensuite
    gf::HeightFormat heightFormat = gf::HeightFormat::Raw32;   ///< Format de toutes les hauteurs de la couche
    bool lidarSurface = false;   ///< Bâtiments : lidarUrl donne l'altitude de la surface ; groundUrl en est alors retranché
    QString lidarUrl;   ///< Bâtiments : hauteurs LiDAR au-dessus du sol, facultatif ; adresse avec {bbox}
    QString groundUrl;   ///< Bâtiments, relief de surface : altitudes du sol nu, facultatif ; adresse avec {bbox}
    bool surface = false;   ///< Relief fin : modèle de surface, avec bâtiments et végétation
    QList<ReliefDetail> details = {};   ///< Relief mondial : reliefs fins cochés, calculés par linkDetails()
    bool whiteIsTransparent = false;   ///< Rend transparent le blanc pur qui part du bord, remplissage hors zone
    bool blackIsTransparent = false;   ///< Rend transparents les pixels noirs, bords d'une mosaïque opaque
    /** @brief Mention à afficher, imposée par la licence des données. */
    QString attribution;
    /** @brief Codage des altitudes d'un relief en ligne. */
    gf::HeightEncoding encoding;
    QSharedPointer<gf::LocalLayer> local;   ///< Fichiers locaux, en plus ou à la place de l'url
};

/**
 * @brief Rattache les reliefs fins cochés à chaque relief mondial.
 *
 * À rappeler après tout changement des couches ou de leurs cases.
 *
 * @param[in,out] sources couches du catalogue
 */
void linkDetails(QList<LayerSource>& sources);

/**
 * @brief Lit un catalogue JSON.
 *
 * @param path chemin du catalogue
 * @param[out] error raison de l'échec
 * @param[in,out] warnings reçoit les fichiers locaux ignorés
 * @return les couches, ou une liste vide en cas d'échec
 */
QList<LayerSource> loadCatalog(const QString& path, QString& error, QStringList& warnings);

/**
 * @brief Ajoute des fichiers locaux.
 *
 * L'imagerie forme une nouvelle couche au-dessus des autres ; le relief se fond dans la couche de relief
 * existante.
 *
 * @param[in,out] sources couches à compléter
 * @param type relief ou imagerie
 * @param files chemins des fichiers
 * @param name nom d'une éventuelle nouvelle couche
 * @param options projection et valeur « pas de donnée » imposées
 * @param feather largeur du fondu des bords, en pixels du fichier
 * @param offset valeur ajoutée aux altitudes (m)
 * @param[in,out] warnings reçoit les fichiers ignorés
 * @return l'indice de la couche concernée, ou -1 si aucun fichier n'est utilisable
 */
int addLocalFiles(QList<LayerSource>& sources, gf::LayerType type, const QStringList& files, const QString& name,
                  const gf::RasterOptions& options, float feather, float offset, QStringList& warnings);
