/**
 * @file
 * @brief Panneau repliable d'une catégorie de réglages.
 */
#pragma once
#include "OverlayPanel.h"
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;

/**
 * @brief Cadran de lumière : dôme du ciel vu de dessus.
 *
 * L'angle donne l'orientation, la distance au centre l'inclinaison (centre = verticale, bord = horizon).
 */
class LightDial : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Construit le cadran.
     *
     * @param parent widget parent
     */
    explicit LightDial(QWidget* parent = nullptr);
    /**
     * @brief Place le soleil, sans émettre de signal.
     *
     * @param azimuth azimut (degrés)
     * @param elevation hauteur (degrés)
     */
    void setAngles(double azimuth, double elevation);   ///< Degrés
    /**
     * @brief Taille conseillée.
     *
     * @details Rend une taille fixe, utilisée par la mise en page de Qt.
     *
     * @return 150 × 150 pixels
     */
    QSize sizeHint() const override { return {150, 150}; }

signals:
    /**
     * @brief Émis quand l'utilisateur déplace le soleil.
     *
     * @param azimuth azimut (degrés)
     * @param elevation hauteur (degrés)
     */
    void anglesChanged(double azimuth, double elevation);

protected:
    /** @brief Dessine le cadran. */
    void paintEvent(QPaintEvent*) override;
    /**
     * @brief Place le soleil sous la souris.
     *
     * @param e évènement de souris
     */
    void mousePressEvent(QMouseEvent* e) override;
    /**
     * @brief Fait glisser le soleil.
     *
     * @param e évènement de souris
     */
    void mouseMoveEvent(QMouseEvent* e) override;

private:
    /**
     * @brief Convertit une position en angles et émet anglesChanged().
     *
     * @param p position dans le widget
     */
    void pick(const QPointF& p);
    /** @brief Position du soleil (degrés). */
    double m_azimuth = 315, m_elevation = 40;
};

/** @brief Panneau regroupant la lumière, l'ombrage et la capture vidéo. */
class ToolPanel : public OverlayPanel {
    Q_OBJECT
public:
    enum class Category { Light, Shading, Quality, Water, Vegetation, Capture };
    /**
     * @brief Construit un panneau de réglages au-dessus de la vue.
     *
     * @param globe vue pilotée, qui devient le parent
     * @param above panneau situé juste au-dessus, ou nullptr
     * @param category catégorie des réglages affichés
     */
    ToolPanel(GlobeWidget* globe, OverlayPanel* above, Category category);

public slots:
    /**
     * @brief Affiche le moteur graphique réellement actif.
     *
     * @param device description de la carte
     */
    void showDevice(const QString& device);
    /** @brief Démarre ou arrête l'enregistrement vidéo. */
    void toggleRecording();

private:
    static QString panelTitle(Category category);
    static QString panelKey(Category category);
    /**
     * @brief Construit la section « Lumière ».
     *
     * @return la section créée
     */
    QWidget* buildLight();
    /**
     * @brief Construit la section « Ombrage ».
     *
     * @return la section créée
     */
    QWidget* buildShading();
    /**
     * @brief Construit la section « Qualité d'image ».
     *
     * @return la section
     */
    QWidget* buildQuality();
    /**
     * @brief Construit la section « Eau ».
     *
     * @return la section créée
     */
    QWidget* buildWater();
    /**
     * @brief Construit la section « Végétation ».
     *
     * @return la section créée
     */
    QWidget* buildVegetation();
    /**
     * @brief Construit la section de LOD en grappes pour les arbres et cultures.
     *
     * @return la section créée
     */
    QWidget* buildVegetationLod();
    /**
     * @brief Construit la section « Moteur graphique ».
     *
     * @return la section créée
     */
    QWidget* buildBackend();
    /**
     * @brief Construit la section « Capture vidéo ».
     *
     * @return la section créée
     */
    QWidget* buildCapture();
    /**
     * @brief Applique un geste de l'utilisateur, et quitte le mode Soleil réel.
     *
     * @param azimuth azimut (degrés)
     * @param elevation hauteur (degrés)
     */
    void setLight(double azimuth, double elevation);    ///< Geste de l'utilisateur
    /**
     * @brief Met à jour l'affichage sans modifier la lumière.
     *
     * @param azimuth azimut (degrés)
     * @param elevation hauteur (degrés)
     */
    void showLight(double azimuth, double elevation);   ///< Simple affichage
    /** @brief Met à jour les boutons de capture selon l'état de l'enregistreur. */
    void updateCapture();

    QPushButton *m_record = nullptr, *m_browse = nullptr;   ///< Boutons : enregistrer, choisir le dossier
    LightDial* m_dial = nullptr;   ///< Cadran de lumière
    QSlider *m_azimuth = nullptr, *m_elevation = nullptr;   ///< Curseurs d'orientation et d'inclinaison
    /** @brief Valeurs des angles et état de la capture. */
    QLabel *m_azimuthText = nullptr, *m_elevationText = nullptr, *m_captureText = nullptr;
    QCheckBox* m_neural = nullptr;   ///< Rendu neuronal de DLSS 5
    QLabel* m_backendText = nullptr;   ///< Carte graphique et état de DLSS
    QCheckBox* m_realSun = nullptr;   ///< Mode Soleil réel
    QWidget* m_dateRow = nullptr;   ///< Réglage de la date, visible en mode Soleil réel
    QLineEdit* m_directory = nullptr;   ///< Dossier d'enregistrement
    QComboBox *m_format = nullptr, *m_fps = nullptr;   ///< Format et cadence de la vidéo
};
