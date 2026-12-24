/**
 * @file
 * @brief Fenêtre principale.
 */
#pragma once
#include "GlobeWidget.h"
#include <QMainWindow>

class DataPanel;
class QLabel;

/** @brief Fenêtre principale : menus, panneaux, réglages et attributions. */
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    /**
     * @brief Construit la fenêtre et charge un catalogue.
     *
     * @param catalogPath chemin du catalogue
     * @param config réglages de départ
     */
    MainWindow(const QString& catalogPath, const gf::WorldWindConfig& config);

private:
    /**
     * @brief Charge un catalogue et affiche les erreurs éventuelles.
     *
     * @param path chemin du catalogue
     */
    void openCatalog(const QString& path);
    /**
     * @brief Demande des fichiers à l'utilisateur, les ajoute et cadre la vue dessus.
     *
     * @param type relief ou imagerie
     */
    void addLocal(gf::LayerType type);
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
    QLabel* m_attribution = nullptr;   ///< Attributions des données
};
