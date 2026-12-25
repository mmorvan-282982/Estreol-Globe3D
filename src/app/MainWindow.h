/**
 * @file
 * @brief Fenêtre principale.
 */
#pragma once
#include "GlobeWidget.h"
#include <QMainWindow>

class DataPanel;
class PlaceSearch;
class ToolPanel;
class QCloseEvent;
class QLabel;
class QLineEdit;
struct Place;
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
     * @param explicitCatalog vrai si le catalogue est imposé au lancement ; l'état enregistré des couches est alors ignoré
     */
    MainWindow(const QString& catalogPath, const gf::WorldWindConfig& config, bool procedural, bool explicitCatalog);
    /**
     * @brief Indique si le programme doit être relancé après la fermeture.
     *
     * @details Vrai après un changement de moteur graphique accepté par l'utilisateur, ou un échec de Vulkan.
     *
     * @return vrai pour relancer
     */
    bool restartWanted() const { return m_restart; }

protected:
    /**
     * @brief Enregistre la configuration à la fermeture.
     *
     * @param e évènement de fermeture
     */
    void closeEvent(QCloseEvent* e) override;

private:
    /** @brief Surveille le démarrage du moteur graphique et revient à OpenGL si Vulkan échoue. */
    void watchGraphics();
    /**
     * @brief Revient à OpenGL après un échec de Vulkan, et relance le programme.
     *
     * @param cause raison de l'échec
     */
    void leaveVulkan(const QString& cause);
    /** @brief Fichiers locaux ajoutés par l'utilisateur. */
    struct LocalFiles {
        gf::LayerType type;   ///< Relief ou imagerie
        QStringList files;   ///< Chemins
        int epsg;   ///< Projection imposée, 0 sinon
    };
    /** @brief Relit les réglages du rendu, la lumière et la vue ; à appeler avant de créer les panneaux. */
    void restoreSettings();
    /** @brief Relit les couches, les fichiers locaux et la fenêtre ; à appeler quand tout est créé. */
    void restoreLayers();
    /** @brief Écrit toute la configuration. */
    void saveConfig();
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
    /** @brief Ajoute la barre de recherche en haut de la fenêtre. */
    void buildSearch();
    /** @brief Va aux coordonnées saisies, ou lance la recherche du lieu. */
    void startSearch();
    /**
     * @brief Va au lieu trouvé, ou propose les lieux si plusieurs conviennent.
     *
     * @param places lieux trouvés
     */
    void showPlaces(const QList<Place>& places);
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
    ToolPanel* m_tools = nullptr;   ///< Panneau d'outils
    bool m_restart = false;   ///< Vrai s'il faut relancer le programme après la fermeture
    bool m_drawing = false;   ///< Vrai quand le moteur graphique a démarré
    QString m_defaultCatalog;   ///< Catalogue par défaut
    QString m_catalog;   ///< Catalogue affiché
    QList<LocalFiles> m_locals;   ///< Fichiers ajoutés depuis l'ouverture du catalogue
    PlaceSearch* m_search = nullptr;   ///< Recherche de lieux
    QLineEdit* m_place = nullptr;   ///< Champ de recherche
    bool m_searched = false;   ///< Vrai après une recherche : la mention d'OpenStreetMap est alors affichée
    QProgressBar* m_progress = nullptr;   ///< Avancement des téléchargements
    QLabel* m_downloads = nullptr;   ///< Détail des téléchargements
    qint64 m_lastReceived = 0;   ///< Volume reçu à la dernière mise à jour (octets)
    double m_rate = 0;   ///< Débit lissé (octets par seconde)
    QLabel* m_attribution = nullptr;   ///< Attributions des données
};
