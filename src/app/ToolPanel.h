/**
 * @file
 * @brief Panneau d'outils semi-transparent, posé sur la vue 3D.
 */
#pragma once
#include <QWidget>

class GlobeWidget;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QSlider;
class QVBoxLayout;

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
class ToolPanel : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Construit le panneau au-dessus de la vue.
     *
     * @param globe vue pilotée, qui devient le parent
     */
    explicit ToolPanel(GlobeWidget* globe);
    /**
     * @brief Déplie ou replie le panneau.
     *
     * @param on vrai pour le déplier
     */
    void setExpanded(bool on);
    /**
     * @brief Indique si le panneau est déplié.
     *
     * @return vrai s'il est déplié
     */
    bool isExpanded() const { return m_expanded; }

public slots:
    /** @brief Démarre ou arrête l'enregistrement vidéo. */
    void toggleRecording();

protected:
    /** @brief Dessine le fond semi-transparent. */
    void paintEvent(QPaintEvent*) override;
    /**
     * @brief Suit les changements de taille de la vue.
     *
     * @param o objet surveillé
     * @param e évènement reçu
     * @return faux : l'évènement suit son cours
     */
    bool eventFilter(QObject* o, QEvent* e) override;
    /**
     * @brief Retient le clic : un geste sur le panneau ne doit pas bouger le globe.
     *
     * @param e évènement de souris
     */
    void mousePressEvent(QMouseEvent* e) override;
    /**
     * @brief Retient le déplacement de la souris.
     *
     * @param e évènement de souris
     */
    void mouseMoveEvent(QMouseEvent* e) override;
    /**
     * @brief Retient la molette.
     *
     * @param e évènement de molette
     */
    void wheelEvent(QWheelEvent* e) override;

private:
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
    /** @brief Ajuste la position et la taille du panneau. */
    void place();
    /** @brief Met à jour les boutons de capture selon l'état de l'enregistreur. */
    void updateCapture();

    GlobeWidget* m_globe;   ///< Vue pilotée
    QScrollArea* m_scroll = nullptr;   ///< Contenu défilant
    /** @brief Boutons : replier, enregistrer, choisir le dossier. */
    QPushButton *m_fold = nullptr, *m_record = nullptr, *m_browse = nullptr;
    LightDial* m_dial = nullptr;   ///< Cadran de lumière
    QSlider *m_azimuth = nullptr, *m_elevation = nullptr;   ///< Curseurs d'orientation et d'inclinaison
    /** @brief Valeurs des angles et état de la capture. */
    QLabel *m_azimuthText = nullptr, *m_elevationText = nullptr, *m_captureText = nullptr;
    QCheckBox* m_realSun = nullptr;   ///< Mode Soleil réel
    QWidget* m_dateRow = nullptr;   ///< Réglage de la date, visible en mode Soleil réel
    QLineEdit* m_directory = nullptr;   ///< Dossier d'enregistrement
    QComboBox *m_format = nullptr, *m_fps = nullptr;   ///< Format et cadence de la vidéo
    /** @brief Opacité du fond, de 0 à 255. */
    int m_alpha = 165;
    bool m_expanded = true;   ///< Vrai si le panneau est déplié
};
