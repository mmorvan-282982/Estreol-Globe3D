/**
 * @file
 * @brief Panneau des paramètres de l'application : langue et tailles des caches.
 */
#pragma once
#include "OverlayPanel.h"

class QComboBox;
class QLabel;

/** @brief Langue, et tailles du cache disque et du cache en mémoire graphique. */
class SettingsPanel final : public OverlayPanel {
    Q_OBJECT
public:
    /**
     * @brief Construit le panneau.
     *
     * @param globe vue pilotée
     * @param above panneau situé juste au-dessus
     */
    SettingsPanel(GlobeWidget* globe, OverlayPanel* above);

private:
    /** @brief Met à jour les occupations affichées. */
    void refresh();
    /**
     * @brief Applique la taille choisie pour le disque, après accord si des fichiers doivent être effacés.
     *
     * @param gigabytes taille maximale (Go)
     */
    void chooseDisk(int gigabytes);

    /**
     * @brief Enregistre la langue et propose de redémarrer.
     *
     * @param code code ISO 639-1
     */
    void chooseLanguage(const QString& code);

    QComboBox* m_language = nullptr;   ///< Langue de l'interface
    QComboBox* m_disk = nullptr;   ///< Taille du cache disque
    QLabel* m_diskUse = nullptr;   ///< Occupation du disque
    QLabel* m_imageUse = nullptr;   ///< Occupation de la mémoire graphique
};
