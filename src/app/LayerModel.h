/**
 * @file
 * @brief Listes de couches présentées à l'interface QML.
 */
#pragma once
#include <QAbstractListModel>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

class GlobeView;

/**
 * @brief Une liste de couches : images, reliefs, ou bâtiments, végétation et reliefs fins.
 *
 * Chaque ligne garde l'indice de sa couche, qui reste valable quel que soit l'ordre affiché.
 */
class LayerModel : public QAbstractListModel {
    Q_OBJECT
    /** @brief Nombre de lignes. */
    Q_PROPERTY(int count READ count NOTIFY summaryChanged)
    /** @brief Nombre de couches et de couches affichées, en toutes lettres. */
    Q_PROPERTY(QString summary READ summary NOTIFY summaryChanged)
public:
    /** @brief Couches montrées par la liste. */
    enum class Kind {
        Drape,       ///< Images et eau : ordonnées, celle du dessus en premier
        Relief,      ///< Reliefs mondiaux : un seul coché à la fois
        Structure    ///< Bâtiments, végétation, rivières, routes et reliefs fins : cases indépendantes
    };
    /** @brief Données d'une ligne, sous le nom utilisé en QML. */
    enum Role {
        NameRole = Qt::UserRole + 1,   ///< @c name : nom traduit
        NoteRole,           ///< @c note : zoom à partir duquel la couche s'affiche
        WarningRole,        ///< @c warning : cause de la panne, ou vide
        TipRole,            ///< @c tip : niveaux de zoom et mention de la source
        ShownRole,          ///< @c shown : couche cochée
        TransparencyRole    ///< @c transparency : de 0 à 100 %
    };
    /**
     * @brief Construit une liste vide ; rebuild() la remplit.
     *
     * @param globe vue pilotée
     * @param kind couches à montrer
     * @param parent objet parent
     */
    LayerModel(GlobeView* globe, Kind kind, QObject* parent);
    /**
     * @brief Nombre de lignes, pour Qt.
     * @param parent ligne parente, toujours invalide dans une liste
     * @return le nombre de lignes
     */
    int rowCount(const QModelIndex& parent = {}) const override;
    /**
     * @brief Donnée d'une ligne.
     * @param index ligne
     * @param role une valeur de Role
     * @return la donnée, ou une valeur invalide
     */
    QVariant data(const QModelIndex& index, int role) const override;
    /**
     * @brief Noms des données, tels qu'utilisés en QML.
     * @return la correspondance entre Role et nom
     */
    QHash<int, QByteArray> roleNames() const override;
    /**
     * @brief Nombre de lignes, pour QML.
     * @return le nombre de lignes
     */
    int count() const { return int(m_rows.size()); }
    /**
     * @brief Nombre de couches et de couches affichées.
     * @return un texte à afficher
     */
    QString summary() const;

    /** @brief Relit les couches de la vue ; les pannes connues sont oubliées. */
    void rebuild();
    /** @brief Fait relire toutes les lignes, par exemple après un changement de langue. */
    void refresh();
    /**
     * @brief Note l'état d'une source.
     *
     * @param layer indice de la couche
     * @param available vrai si la source répond
     */
    void setStatus(int layer, bool available);

    /**
     * @brief Coche ou décoche une ligne.
     *
     * @param row ligne
     * @param on vrai pour afficher la couche
     */
    Q_INVOKABLE void setShown(int row, bool on);
    /**
     * @brief Change la transparence d'une ligne.
     *
     * @param row ligne
     * @param percent de 0 à 100
     */
    Q_INVOKABLE void setTransparency(int row, int percent);
    /**
     * @brief Déplace une ligne et transmet le nouvel ordre à la vue.
     *
     * @param from ligne de départ
     * @param to ligne d'arrivée
     */
    Q_INVOKABLE void move(int from, int to);
    /**
     * @brief Transparence d'une ligne, lue directement.
     *
     * @param row ligne
     * @return de 0 à 100, ou 0 si la ligne n'existe pas
     */
    Q_INVOKABLE int transparencyAt(int row) const;
    /**
     * @brief Nom d'une ligne, lu directement.
     *
     * @param row ligne
     * @return le nom traduit, ou un texte vide
     */
    Q_INVOKABLE QString nameAt(int row) const;

signals:
    /** @brief Émis quand le nombre de lignes ou de couches affichées change. */
    void summaryChanged();
    /** @brief Émis quand l'utilisateur affiche ou masque une couche. */
    void visibilityChanged();

private:
    GlobeView* m_globe;   ///< Vue pilotée
    Kind m_kind;   ///< Couches montrées
    QList<int> m_rows;   ///< Indice de la couche de chaque ligne
    QSet<int> m_down;   ///< Sources injoignables
};
