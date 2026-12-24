/**
 * @file
 * @brief Fenêtre principale.
 */
#pragma once
#include "GlobeWidget.h"
#include <QMainWindow>

class DataPanel;
class QLabel;
class QProgressBar;

/** @brief Fenêtre principale : menus, panneaux, réglages et attributions. */
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    /**
     * @brief Construit la fenêtre et charge un catalogue.
     *
     * @param catalogPath chemin du catalogue
     * @param config réglages de départ
     * @param procedural vrai pour cocher la planète procédurale au lieu des données en ligne
     */
    MainWindow(const QString& catalogPath, const gf::WorldWindConfig& config, bool procedural);

private:
    /**
     * @brief Charge un catalogue et affiche les erreurs éventuelles.
     *
     * @param path chemin du catalogue
     * @param procedural vrai pour cocher la planète procédurale au lieu des données en ligne
     */
    void openCatalog(const QString& path, bool procedural = false);
    /**
     * @brief Demande des fichiers à l'utilisateur, les ajoute et cadre la vue dessus.
     *
     * @param type relief ou imagerie
     */
    void addLocal(gf::LayerType type);
    /** @brief Ajoute l'avancement des téléchargements au bas de la fenêtre. */
    void buildDownloads();
    /** @brief Met à jour l'avancement des téléchargements. */
    void updateDownloads();
    /** @brief Affiche les mentions des sources visibles. */
    void updateCredits();
    /**
     * @brief Construit les réglages du relief et de la fusion.
     *
     * @return le panneau créé
     */
    QWidget* buildSettingsPanel();

    GlobeWidget* m_globe = nullptr;   ///< Vue 3D
    DataPanel* m_data = nullptr;   ///< Panneau des données
    QProgressBar* m_progress = nullptr;   ///< Avancement des téléchargements
    QLabel* m_downloads = nullptr;   ///< Détail des téléchargements
    qint64 m_lastReceived = 0;   ///< Volume reçu à la dernière mise à jour (octets)
    double m_rate = 0;   ///< Débit lissé (octets par seconde)
    QLabel* m_attribution = nullptr;   ///< Attributions des données
};
