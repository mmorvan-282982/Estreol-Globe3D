/**
 * @file
 * @brief Lecture des réglages d'un fichier worldwind.xml (NASA WorldWind Java).
 */
#pragma once
#include <QString>

namespace gf {

/** @brief Réglages de WorldWind utiles à Estreol Globe 3D ; les autres propriétés concernent ses classes Java. */
struct WorldWindConfig {
    double latitude = 38;   ///< Latitude de départ (degrés)
    double longitude = 0;   ///< Longitude de départ (degrés)
    bool hasLongitude = false;   ///< Vrai si le fichier fixe la longitude
    double altitude = 19.07e6;   ///< Altitude de départ de la caméra (m)
    double exaggeration = 1;   ///< Exagération du relief
    int readTimeout = 10000;   ///< Délai d'attente du réseau (ms)
    bool offline = false;   ///< N'utilise que le cache disque
    QString proxyHost;   ///< Serveur mandataire, vide s'il n'y en a pas
    int proxyPort = 0;   ///< Port du serveur mandataire
    QString layerList;   ///< Lien vers la liste de couches
    QString elevationModel;   ///< Fichier du modèle de relief

    /**
     * @brief Lit un fichier worldwind.xml.
     *
     * @param path chemin du fichier
     * @param[out] error raison de l'échec
     * @return faux si le fichier est illisible ; les valeurs par défaut sont alors conservées
     */
    bool load(const QString& path, QString& error);
};

} // namespace gf
