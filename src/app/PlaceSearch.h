/**
 * @file
 * @brief Recherche d'un lieu par son nom avec Nominatim, le service d'OpenStreetMap.
 */
#pragma once
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>

/** @brief Lieu trouvé. */
struct Place {
    QString name;   ///< Nom complet
    double lat = 0, lon = 0;   ///< Position (degrés)
    double range = 3000;   ///< Distance de caméra qui montre le lieu entier (m)
};

/**
 * @brief Recherche de lieux en ligne.
 *
 * Respecte les règles du serveur public : une requête par seconde au plus, jamais pendant la frappe, résultats gardés en
 * mémoire et application identifiée.
 */
class PlaceSearch : public QObject {
    Q_OBJECT
public:
    /**
     * @brief Crée la recherche.
     *
     * @param parent objet parent
     */
    explicit PlaceSearch(QObject* parent = nullptr);
    /**
     * @brief Lance une recherche.
     *
     * @param text nom ou adresse
     */
    void search(const QString& text);
    /**
     * @brief Lit la réponse du serveur.
     *
     * @param json réponse
     * @return les lieux, du plus au moins pertinent ; vide si la réponse est illisible
     */
    static QList<Place> decode(const QByteArray& json);

signals:
    /**
     * @brief Émis quand la recherche aboutit.
     *
     * @param places lieux trouvés, éventuellement aucun
     */
    void found(const QList<Place>& places);
    /**
     * @brief Émis si la recherche échoue.
     *
     * @param reason cause
     */
    void failed(const QString& reason);

private:
    QNetworkAccessManager m_net;   ///< Accès réseau
    QHash<QString, QList<Place>> m_known;   ///< Recherches déjà faites
    QElapsedTimer m_last;   ///< Temps écoulé depuis la dernière requête
    int m_ticket = 0;   ///< Rend caduques les réponses d'une recherche remplacée
};
