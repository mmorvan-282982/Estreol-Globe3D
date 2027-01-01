/**
 * @file
 * @brief Base commune des panneaux semi-transparents posés sur la vue 3D.
 */
#pragma once
#include <QString>
#include <QWidget>

class GlobeWidget;
class QPushButton;
class QScrollArea;

/**
 * @brief Panneau latéral semi-transparent, repliable et défilant.
 *
 * Les panneaux forment une colonne à gauche de la vue ; un seul peut être déplié à la fois. Les classes dérivées
 * fournissent le contenu ; la base gère l'aspect, la position et l'opacité.
 */
class OverlayPanel : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Construit un panneau vide.
     *
     * @param globe vue pilotée, qui devient le parent
     * @param above panneau situé juste au-dessus, ou nullptr pour le premier de la colonne
     * @param title titre affiché sur le bouton
     * @param key nom sous lequel l'opacité est enregistrée
     */
    OverlayPanel(GlobeWidget* globe, OverlayPanel* above, const QString& title, const QString& key);
    /**
     * @brief Déplie ou replie le panneau.
     *
     * @details En le dépliant, replie les autres panneaux de la colonne.
     *
     * @param on vrai pour le déplier
     */
    void setExpanded(bool on);
    /** @brief Identifiant stable utilisé pour l'opacité et la restauration du panneau ouvert. */
    const QString& settingsKey() const { return m_key; }
    /**
     * @brief Indique si le panneau est déplié.
     *
     * @details Rend l'état enregistré par setExpanded().
     *
     * @return vrai s'il est déplié
     */
    bool isExpanded() const { return m_expanded; }

protected:
    /**
     * @brief Place le contenu dans la zone défilante.
     *
     * @param sections sections, de haut en bas ; le panneau en devient propriétaire
     */
    void setSections(const QList<QWidget*>& sections);
    /** @brief Dessine le fond semi-transparent. */
    void paintEvent(QPaintEvent*) override;
    /**
     * @brief Suit les changements de taille de la vue et du contenu.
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

    GlobeWidget* m_globe;   ///< Vue pilotée

private:
    /** @brief Ajuste la position et la taille de tous les panneaux de la colonne. */
    void arrange();
    /** @brief Met à jour l'état visuel sans recalculer la colonne. */
    void setExpandedState(bool on);
    /**
     * @brief Hauteur nécessaire pour tout montrer sans défilement.
     *
     * @return la hauteur (pixels), réduite au bouton de titre si le panneau est replié
     */
    int wantedHeight() const;

    QScrollArea* m_scroll = nullptr;   ///< Contenu défilant
    QPushButton* m_fold = nullptr;   ///< Bouton de titre, qui replie le panneau
    OverlayPanel* m_above = nullptr;   ///< Panneau du dessus dans la colonne
    OverlayPanel* m_below = nullptr;   ///< Panneau du dessous dans la colonne
    QString m_title;   ///< Titre
    QString m_key;   ///< Clé d'enregistrement de l'opacité
    int m_alpha = 165;   ///< Opacité du fond, de 0 à 255
    bool m_expanded = true;   ///< Vrai si le panneau est déplié
};
