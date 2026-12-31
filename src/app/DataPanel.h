/**
 * @file
 * @brief Panneau « Données » : visibilité, ordre et transparence des couches.
 */
#pragma once
#include "OverlayPanel.h"
#include "render/GlobeRenderer.h"
#include <QSet>
#include <QStringList>

class QLabel;
class QListWidget;
class QListWidgetItem;
class QSlider;

/**
 * @brief Panneau de gestion des données, première de la colonne de gauche.
 *
 * La liste montre les couches d'imagerie comme une pile vue de dessus : la première ligne est dessinée en dernier.
 */
class DataPanel : public OverlayPanel {
    Q_OBJECT
public:
    /**
     * @brief Construit le panneau.
     *
     * @param globe vue pilotée, qui devient le parent
     */
    explicit DataPanel(GlobeWidget* globe);
    /** @brief Reconstruit la liste à partir des sources de la vue. */
    void rebuild();
    /**
     * @brief Mentions des sources visibles, à afficher obligatoirement.
     *
     * @return une mention par couche visible, sans doublon
     */
    QStringList credits() const;

signals:
    /**
     * @brief Émis quand l'utilisateur veut ajouter des fichiers.
     *
     * @param type imagerie ou relief
     */
    void addRequested(gf::LayerType type);
    /** @brief Émis quand les couches visibles changent. */
    void visibilityChanged();

private:
    /**
     * @brief Construit la section de la liste et de ses commandes.
     *
     * @return la section créée
     */
    QWidget* buildList();
    /**
     * @brief Construit la section du relief et du ciel, qui n'ont ni ordre ni transparence.
     *
     * @return la section créée
     */
    QWidget* buildScene();
    /**
     * @brief Met à jour le texte et l'infobulle d'une ligne.
     *
     * @param item ligne de la liste
     */
    void describe(QListWidgetItem* item);
    /** @brief Reconstruit la liste des reliefs fins et des bâtiments. */
    void rebuildStructures();
    /** @brief Reconstruit la liste des reliefs d'après les sources de la vue. */
    void rebuildRelief();
    /** @brief Affiche le nombre de couches et de couches affichées. */
    void showCount();
    /** @brief Transmet l'ordre de la liste à la vue. */
    void syncOrder();
    /**
     * @brief Déplace la couche sélectionnée.
     *
     * @param step -1 pour la monter d'une ligne, 1 pour la descendre
     */
    void moveSelected(int step);
    /** @brief Adapte les commandes à la couche sélectionnée. */
    void showSelected();
    /**
     * @brief Note l'état d'une source et le montre dans la liste.
     *
     * @param layer indice de la couche
     * @param available vrai si la source répond
     */
    void setStatus(int layer, bool available);

    QListWidget* m_list = nullptr;   ///< Couches d'imagerie, celle du dessus en premier
    QSlider* m_transparency = nullptr;   ///< Transparence de la couche sélectionnée
    QLabel* m_transparencyText = nullptr;   ///< Nom et valeur correspondants
    QLabel* m_count = nullptr;   ///< Nombre de couches
    QListWidget* m_relief = nullptr;   ///< Reliefs, un seul coché à la fois
    QListWidget* m_structures = nullptr;   ///< Reliefs fins et bâtiments, cases indépendantes
    QSet<int> m_down;   ///< Sources injoignables
    bool m_loading = false;   ///< Vrai pendant une modification faite par le programme
};
