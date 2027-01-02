/**
 * @file
 * @brief Sauvegarde de la configuration entre deux lancements.
 */
#pragma once
#include "LayerCatalog.h"
#include "render/GlobeRenderer.h"
#include <QList>
#include <QString>

/**
 * @brief Chemin du fichier de configuration.
 *
 * @return EstreolGlobe3D.ini dans le dossier de l'application, ou dans celui de l'utilisateur si le premier est protégé
 */
QString configPath();

/** @brief État d'une couche à retrouver au lancement suivant. */
struct LayerState {
    QString name;   ///< Nom, qui sert à retrouver la couche
    bool visible = true;   ///< Cochée ou non
    float opacity = 1.f;   ///< Opacité, de 0 à 1
};

/**
 * @brief Relève l'état des couches.
 *
 * @param sources couches
 * @param order ordre de dessin des images et de l'eau
 * @return les reliefs, puis les autres couches dans leur ordre de dessin
 */
QList<LayerState> layerStates(const QList<LayerSource>& sources, const QList<int>& order);

/**
 * @brief Rend aux couches l'état enregistré.
 *
 * @param[in,out] sources couches du catalogue
 * @param saved état enregistré
 * @return l'ordre de dessin à appliquer
 */
QList<int> applyLayerStates(QList<LayerSource>& sources, const QList<LayerState>& saved);

/**
 * @brief Parcourt les réglages du rendu à enregistrer.
 *
 * @details La même liste sert à l'écriture et à la lecture : un réglage ne peut pas être enregistré sans être relu. Chaque
 * nombre est accompagné de ses bornes, appliquées à la lecture car le fichier peut être modifié à la main.
 *
 * @param s réglages
 * @param number fonction appelée avec la clé, la valeur et ses bornes
 * @param flag fonction appelée avec la clé et la valeur d'une option
 */
template <class Number, class Flag>
void eachSetting(gf::RenderSettings& s, Number&& number, Flag&& flag) {
    number("exageration", s.exaggeration, 0.1f, 100.f);
    number("pentes", s.reliefShading, 0.f, 4.f);
    number("creux", s.skyOcclusion, 0.f, 1.f);
    number("teintes_altitude", s.hypsometry, 0.f, 1.f);
    number("altitude_min", s.elevationMin, -12000.f, 10000.f);
    number("altitude_max", s.elevationMax, -12000.f, 10000.f);
    number("carte_pentes", s.slopeOverlay, 0.f, 1.f);
    number("courbes", s.contours, 0.f, 1.f);
    number("equidistance", s.contourInterval, 1.f, 5000.f);
    number("exposition", s.exposure, 0.1f, 50.f);
    number("ombres_intensite", s.shadowStrength, 0.f, 1.f);
    number("ombres_flou", s.shadowSoftness, 0.f, 20.f);
    number("vagues_hauteur", s.waveHeight, 0.f, 12.f);
    number("vent_direction", s.windDirection, 0.f, 360.f);
    number("ecume", s.foam, 0.f, 2.f);
    number("limpidite", s.waterClarity, 1.f, 100.f);
    number("nettete_force", s.sharpness, 0.f, 1.f);
    number("vent_force", s.windStrength, 0.f, 1.f);
    number("arbres_densite", s.treeDensity, 0.f, 1.f);
    number("champs_distance", s.fieldRange, 0.f, 600.f);
    number("lumiere_indirecte", s.indirectLight, 0.f, 1.f);
    number("brume", s.haze, 0.f, 1.f);
    number("reflets", s.reflections, 0.f, 1.f);
    number("eclat", s.glow, 0.f, 1.f);
    number("sol_mouille", s.wetness, 0.f, 1.f);
    number("grain_sol", s.groundDetail, 0.f, 1.f);
    number("fenetres_nuit", s.nightLights, 0.f, 1.f);
    flag("ombres", s.shadows);
    flag("etoiles", s.stars);
    flag("atmosphere", s.atmosphere);
    flag("vagues_tout_zoom", s.wavesAtAnyZoom);
    flag("fil_de_fer", s.wireframe);
    flag("lissage", s.smoothEdges);
    flag("ombres_contact", s.contactShadows);
    flag("photo_toits", s.roofPhotos);
    flag("photo_facades", s.facadePhotos);
    flag("facades_relief", s.wallTextures);
    flag("monuments_lointains", s.farMonuments);
    flag("vegetation_clusters", s.clusteredVegetation);
    flag("meilleure_couche", s.bestLayer);
    flag("dlss5_neuronal", s.neural);
    flag("nettete", s.sharpen);
    flag("rayons", s.rayTracing);
    flag("textures_ia", s.fineTextures);
    flag("phares", s.lighthouses);
}
