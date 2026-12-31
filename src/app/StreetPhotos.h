/**
 * @file
 * @brief Recherche de photos de rue publiques et amélioration des bâtiments proches.
 */
#pragma once
#include "compute/ReliefProcessor.h"
#include "core/Camera.h"
#include "data/StreetPhoto.h"
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QUrl>
#include <QThreadPool>
#include <functional>

class QNetworkReply;

/**
 * @brief Client de Panoramax, la base libre de photos de rue portée par l'IGN et OpenStreetMap France, et de Wikimedia Commons.
 *
 * Panoramax couvre les rues ordinaires. Commons montre surtout les lieux connus : les coordonnées du point de vue et son azimut aident à
 * replacer les photos prises à distance ; elles ne servent qu'aux façades.
 *
 * Quand la caméra est proche du sol, cherche les photos autour du point visé, les télécharge, les fait analyser par StreetPhoto.cpp dans un
 * autre thread et remet au moteur les bâtiments améliorés. Seul un petit carré de coordonnées est envoyé au service. Les visages et les
 * plaques sont floutés par Panoramax avant publication. Commons ne floute rien : le bas des murs, où passent les gens, n'est pas repris de ses photos.
 *
 * Toutes les méthodes s'appellent depuis le thread de l'interface.
 */
class StreetPhotos : public QObject {
    Q_OBJECT
public:
    static constexpr double kRange = 900;   ///< Distance de vue sous laquelle les photos sont cherchées (m)
    /**
     * @brief Prépare le client.
     *
     * @param sink fonction qui reçoit les bâtiments améliorés ; appelée depuis le thread de l'interface
     * @param parent parent Qt
     */
    explicit StreetPhotos(std::function<void(gf::TilePayload&&)> sink, QObject* parent = nullptr);
    /** @brief Attend la fin des analyses en cours. */
    ~StreetPhotos() override;
    /**
     * @brief Autorise ou interdit les recherches.
     * @param on vrai pour les autoriser
     */
    void setEnabled(bool on) { m_enabled = on; }
    /**
     * @brief Limite le client à son cache.
     * @param offline vrai pour ne rien demander au réseau
     */
    void setOffline(bool offline) { m_offline = offline; }
    /**
     * @brief Oublie tout, au changement de catalogue.
     */
    void clear();
    /**
     * @brief Enregistre les bâtiments d'une tuile qui vient d'être décodée.
     *
     * @param key tuile
     * @param mesh bâtiments, avec leurs contours
     */
    void addTile(const gf::TileKey& key, const QSharedPointer<gf::BuildingMesh>& mesh);
    /**
     * @brief Cherche des photos autour du point visé s'il est assez proche.
     * @param camera caméra
     */
    void update(const gf::Camera& camera);
    /**
     * @brief Auteurs et licences des photos utilisées.
     * @return une mention par auteur et licence
     */
    QStringList credits() const { return m_credits; }

signals:
    /** @brief Émis quand des bâtiments améliorés ont été remis au moteur. */
    void refined();
    /** @brief Émis quand la liste des auteurs change. */
    void creditsChanged();

private:
    static constexpr int kCell = 17;   ///< Niveau des carrés de recherche, environ 200 m de côté en France
    static constexpr int kPhotos = 16;   ///< Photos de rue analysées par carré
    static constexpr int kViews = 10;   ///< Photos de Wikimedia Commons analysées par carré
    static constexpr int kTiles = 64;   ///< Tuiles de bâtiments gardées en mémoire
    static constexpr int kTileFacades = 40;   ///< Photos de façades par tuile
    /** @brief Tuile de bâtiments et ce que les photos ont apporté. */
    struct Tile {
        gf::TileKey key;
        QSharedPointer<gf::BuildingMesh> mesh;   ///< Bâtiments d'origine
        QHash<int, gf::BuildingFix> fixes;   ///< Améliorations, par bâtiment
        QHash<int, double> sigma;   ///< Incertitude de la hauteur retenue (m), par bâtiment
        QList<QByteArray> facades;   ///< Photos redressées
    };
    /** @brief Photo annoncée par le service. */
    struct Found { gf::StreetPhoto photo; QString url, credit; double priority = 0; };
    /** @brief Recherche en cours sur un carré. */
    struct Job {
        gf::TileId cell;
        QList<Found> photos;
        QByteArray commons;   ///< Réponse de Wikimedia Commons, en attendant les orientations
        int left = 0;   ///< Réponses attendues
        int generation = 0;
    };
    /**
     * @brief Lit la réponse du service.
     *
     * @param json réponse, au format STAC
     * @param mesh tuile qui fixe le repère local
     * @return les photos utilisables : licence libre, orientation et angle connus
     */
    static QList<Found> parse(const QByteArray& json, const gf::BuildingMesh& mesh);
    /**
     * @brief Lit les photos trouvées sur Wikimedia Commons.
     *
     * @param pages réponse de la recherche : adresses, licences, données de prise de vue
     * @param entities réponse des données structurées : azimut de la vue, lieu représenté
     * @param mesh tuile qui fixe le repère local
     * @return les photos utilisables : licence libre, focale connue, azimut au moins approché
     */
    static QList<Found> parseCommons(const QByteArray& pages, const QByteArray& entities, const gf::BuildingMesh& mesh);
    /** @brief Cherche des photos de lieux connus sur Wikimedia Commons, puis leur orientation. */
    void searchCommons(const QSharedPointer<Job>& job);
    /** @brief Lance les téléchargements quand toutes les recherches ont répondu. */
    void searched(const QSharedPointer<Job>& job);
    /**
     * @brief Dit si une licence autorise l'usage et la modification, même commerciaux.
     * @param licence nom de la licence
     * @return faux en cas de doute
     */
    static bool isOpen(const QString& licence);
    friend class StreetPhotosTestAccess;
    /**
     * @brief Lance une requête.
     * @param url adresse
     * @return la réponse à venir
     */
    QNetworkReply* get(const QUrl& url);
    /**
     * @brief Tuile de bâtiments qui contient un carré.
     * @param cell carré
     * @return son rang, ou -1 si elle n'est pas chargée
     */
    int tileFor(const gf::TileId& cell) const;
    /** @brief Cherche les photos d'un carré. */
    void search(const gf::TileId& cell);
    /** @brief Télécharge les photos retenues. */
    void download(const QSharedPointer<Job>& job);
    /** @brief Analyse les photos dans un autre thread. */
    void analyse(const QSharedPointer<Job>& job);
    /**
     * @brief Ajoute un résultat à la tuile et la remet au moteur.
     *
     * @param job recherche
     * @param result améliorations trouvées
     */
    void merge(const QSharedPointer<Job>& job, const gf::StreetResult& result);
    /** @brief Refait les volumes d'une tuile et les remet au moteur. */
    void deliver(const Tile& tile);

    std::function<void(gf::TilePayload&&)> m_sink;   ///< Destination
    QNetworkAccessManager m_net;
    QThreadPool m_pool;   ///< Une analyse à la fois
    QList<Tile> m_tiles;   ///< Tuiles récentes, la dernière arrivée à la fin
    QSet<gf::TileId> m_asked;   ///< Carrés déjà cherchés
    QStringList m_credits;
    bool m_enabled = true, m_offline = false, m_busy = false;
    int m_generation = 0;   ///< Rend caduques les réponses d'un ancien catalogue
};
