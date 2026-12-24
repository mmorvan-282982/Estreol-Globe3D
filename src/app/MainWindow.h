/**
 * @file
 * @brief Fenêtre principale.
 */
#pragma once
#include "GlobeWidget.h"
#include <QMainWindow>

class QLabel;
class QVBoxLayout;

/** @brief Fenêtre principale : menus, couches, réglages et attributions. */
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    /**
     * @brief Construit la fenêtre et charge un catalogue.
     *
     * @param catalogPath chemin du catalogue
     */
    explicit MainWindow(const QString& catalogPath);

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
    /**
     * @brief Reconstruit la liste des couches et les attributions.
     *
     * @param sources couches à présenter
     */
    void buildLayerPanel(const QList<LayerSource>& sources);
    /**
     * @brief Construit les réglages du relief et de la fusion.
     *
     * @return le panneau créé
     */
    QWidget* buildSettingsPanel();

    GlobeWidget* m_globe = nullptr;   ///< Vue 3D
    QVBoxLayout* m_layerBox = nullptr;   ///< Section des couches
    QWidget* m_layerRows = nullptr;   ///< Lignes des couches, reconstruites à chaque changement
    QLabel* m_attribution = nullptr;   ///< Attributions des données
};
