/**
 * @file
 * @brief Téléchargement, décodage et prétraitement des tuiles, hors du thread de rendu.
 */
#pragma once
#include "FetchQueue.h"
#include "LayerCatalog.h"
#include "core/Camera.h"
#include <QNetworkAccessManager>
#include <QObject>
#include <QThreadPool>
#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <functional>
#include <utility>

class QNetworkDiskCache;

class QNetworkReply;

/** @brief Fournit au moteur les tuiles qu'il demande. */
class TileFetcher : public QObject {
    Q_OBJECT
public:
    /**
     * @brief Construit le chargeur.
     *
     * @param relief moteur de calcul du relief ; doit survivre à cet objet
     * @param sink fonction recevant les tuiles, depuis un thread quelconque
     * @param parent objet parent
     */
    TileFetcher(gf::ReliefProcessor& relief, std::function<void(gf::TilePayload&&)> sink, QObject* parent = nullptr);
    /** @brief Attend la fin des threads de décodage. */
    ~TileFetcher() override;

    /**
     * @brief Remplace les sources ; les réponses en route sont ignorées.
     *
     * @param sources nouvelles couches
     */
    void setSources(const QList<LayerSource>& sources);
    /**
     * @brief Règle l'accès au réseau.
     *
     * @details Mémorise les valeurs, appliquées aux requêtes suivantes. Hors ligne, seules les tuiles déjà présentes dans
     * le cache disque sont disponibles.
     *
     * @param timeout délai sans réponse avant abandon (ms)
     * @param offline vrai pour n'utiliser que le cache disque
     */
    void setNetwork(int timeout, bool offline) { m_timeout = timeout; m_offline = offline; }
    /**
     * @brief Fixe la taille du cache disque.
     *
     * @details La réduire sous la taille occupée efface aussitôt les fichiers les plus anciens.
     *
     * @param bytes taille maximale (octets)
     */
    void setDiskCache(qint64 bytes);
    /** @brief Vrai si aucun serveur n'est interrogé : seul le cache disque répond. */
    bool isOffline() const { return m_offline; }
    /** @brief Occupation du cache disque (octets). */
    qint64 diskCacheUsed() const;
    /** @brief Dossier du cache disque. */
    QString diskCachePath() const;
    /** @brief Efface tout le cache disque. */
    void clearDiskCache();
    /**
     * @brief Ôte du cache disque la réponse d'une tuile, pour qu'elle soit téléchargée de nouveau.
     * @param key tuile illisible
     */
    void forget(const gf::TileKey& key);
    /**
     * @brief Lance les premières tuiles de la liste, dans la limite des téléchargements simultanés.
     *
     * @param wanted tuiles manquantes, par ordre de priorité
     */
    void update(const QList<gf::TileKey>& wanted, const gf::Camera& camera);
    /** @brief Avancement des téléchargements. */
    struct Progress {
        int active = 0;    ///< Tuiles en cours
        int waiting = 0;   ///< Tuiles en attente
        int percent = 100;   ///< Avancement de la série en cours
        int down = 0;      ///< Sources injoignables
        qint64 received = 0;   ///< Volume reçu du réseau depuis le lancement (octets)
    };
    /**
     * @brief Avancement des téléchargements.
     *
     * @return un instantané des compteurs
     */
    Progress progress();
    /**
     * @brief Dernière erreur d'une source.
     *
     * @details Le texte nomme le serveur et la cause ; il est effacé dès qu'une tuile arrive.
     *
     * @param source indice de la couche
     * @return la cause, ou un texte vide
     */
    QString lastError(int source) const { return m_errors.value(source); }

signals:
    /** @brief Émis quand une tuile a été remise au moteur. */
    void tileReady();
    /**
     * @brief Émis quand une source devient injoignable ou répond de nouveau.
     *
     * @param source indice de la couche
     * @param available vrai si la source répond
     */
    void sourceStatus(int source, bool available);

private:
    /**
     * @brief Lance la production d'une tuile : réseau ou fichiers locaux.
     *
     * @param key tuile
     */
    void start(const gf::TileKey& key);
    /**
     * @brief Envoie une requête, avec le cache disque en priorité.
     *
     * @param url adresse complète
     * @param fresh vrai pour préférer le réseau au cache
     * @return la réponse à venir
     */
    QNetworkReply* get(const QString& url, bool fresh = false);
    /**
     * @brief Adresse d'une tuile.
     *
     * @param pattern modèle avec {z} {x} {y} ou {bbox}
     * @param id tuile
     * @return l'adresse complète
     */
    static QString tileUrl(const QString& pattern, const gf::TileId& id);
    /**
     * @brief Demande l'adresse des tuiles d'une source qui la publie dans un document TileJSON.
     *
     * @param index indice de la couche
     */
    void resolve(int index);
    /** @brief Relief en cours d'assemblage : fond mondial et reliefs fins attendus. */
    struct ReliefJob;
    /**
     * @brief Télécharge le fond et les reliefs fins d'une tuile, puis les fond.
     *
     * @param key tuile
     * @param details reliefs fins qui la couvrent
     */
    void startDetailed(const gf::TileKey& key, const QList<ReliefDetail>& details);
    /**
     * @brief Termine un relief dont toutes les réponses sont arrivées.
     *
     * @param job relief assemblé
     */
    void finishDetailed(const QSharedPointer<ReliefJob>& job);
    /** @brief Réponses d'un groupe de requêtes : la première est indispensable, les autres sont des compléments. */
    struct Answers {
        QList<QByteArray> parts;   ///< Contenus, vides pour une adresse vide ou en panne
        bool failed = false, absent = false;   ///< Première requête en panne ; absente du serveur (404)
    };
    /**
     * @brief Envoie plusieurs requêtes et attend toutes les réponses.
     *
     * @param urls adresses complètes ; une adresse vide, ou un complément en panne, est ignorée
     * @param layer couche concernée, pour signaler les pannes
     * @param raw taille de grille attendue pour chaque réponse, 0 si elle n'est pas une grille de nombres
     * @param done fonction appelée avec les réponses, sauf si le catalogue a changé entre-temps
     */
    static constexpr int kLastPart = 6;   ///< Végétation : première tuile de la photo en couleurs ; toutes partagent la même santé
    void gather(const QStringList& urls, int layer, const QList<int>& raw, const std::function<void(const Answers&)>& done);
    /**
     * @brief Télécharge les bâtiments d'une tuile avec les mesures LiDAR de leurs toits.
     *
     * @param key tuile
     */
    void startBuildings(const gf::TileKey& key);
    using PlantsReady = std::function<void(const QSharedPointer<gf::VegetationMesh>&, bool absent)>;   ///< Plantation, nulle en cas d'échec
    /**
     * @brief Fournit la plantation d'une tuile, calculée une seule fois pour tous ceux qui la demandent.
     *
     * Le relief de surface en a besoin autant que l'affichage des arbres : c'est elle qui sait ce qu'il faut ôter.
     *
     * @param key tuile de végétation
     * @param ready fonction appelée quand elle est prête, aussitôt si elle l'est déjà
     */
    void withPlants(const gf::TileKey& key, const PlantsReady& ready);
    /** @brief Plantation calculée ou en cours. */
    struct PlantCell { QSharedPointer<gf::VegetationMesh> mesh; QList<PlantsReady> waiting; bool done = false; quint64 use = 0; };
    static constexpr int kPlantCells = 48;   ///< Plantations gardées en mémoire
    QHash<gf::TileKey, PlantCell> m_cells;   ///< Plantations récentes
    quint64 m_cellUse = 0;   ///< Compteur d'usage, pour oublier la plus ancienne
    /**
     * @brief Note la réponse d'un relief fin et signale un changement d'état.
     *
     * @param layer indice de la couche
     * @param ok vrai si le serveur a bien répondu
     * @param part numéro du complément, 0 pour la couche elle-même : chacun a sa propre santé
     */
    void noteDetail(int layer, bool ok, int part = 0);
    /**
     * @brief Indique si un relief fin peut être demandé.
     *
     * @param layer indice de la couche
     * @param part numéro du complément, 0 pour la couche elle-même
     * @return faux si le serveur est en panne et qu'un essai vient d'avoir lieu
     */
    bool detailUsable(int layer, int part = 0);
    /**
     * @brief Assemble une tuile à partir du fond et des fichiers locaux ; exécutée dans le pool de threads.
     *
     * @param source couche concernée
     * @param relief moteur de calcul du relief
     * @param base tuile dont provient le fond, éventuellement un ancêtre
     * @param rgba pixels du fond, vides s'il est absent
     * @param width largeur du fond (pixels)
     * @param height hauteur du fond (pixels)
     * @param[in,out] out tuile à compléter ; sa clé est déjà renseignée
     * @param fine reliefs fins à fondre par-dessus : altitudes et poids, un élément par source
     */
    static void assemble(const LayerSource& source, gf::ReliefProcessor& relief, const gf::TileId& base,
                         QByteArray&& rgba, int width, int height, gf::TilePayload& out,
                         const QList<std::pair<QList<float>, QList<float>>>& fine = {});
    /**
     * @brief Remet une tuile au moteur, depuis un thread de travail.
     *
     * @param payload tuile produite
     * @param generation catalogue pour lequel elle a été lancée
     */
    void deliver(gf::TilePayload&& payload, int generation);   ///< Depuis un thread de travail
    /**
     * @brief Signale l'échec d'une tuile.
     *
     * @param key tuile
     * @param permanent vrai s'il est inutile de réessayer
     */
    void fail(const gf::TileKey& key, bool permanent);

    /**
     * @brief Termine une tuile et signale un changement d'état de sa source.
     *
     * @param key tuile
     * @param outcome résultat
     */
    void finish(const gf::TileKey& key, FetchQueue::Outcome outcome);

    gf::ReliefProcessor& m_relief;   ///< Calcul du relief
    std::function<void(gf::TilePayload&&)> m_sink;   ///< Destination des tuiles
    QNetworkAccessManager m_net;   ///< Accès réseau et cache disque
    QNetworkDiskCache* m_disk = nullptr;   ///< Cache disque, qui appartient à m_net
    QThreadPool m_pool;   ///< Threads de décodage
    QList<LayerSource> m_sources;   ///< Sources actives
    int m_timeout = 10000;   ///< Délai sans réponse avant abandon (ms)
    bool m_offline = false;   ///< Vrai pour n'utiliser que le cache disque
    gf::Camera m_camera;   ///< Vue utilisée pour limiter la recherche de détails OSM
    FetchQueue m_queue;   ///< Tuiles en cours, places par serveur et pannes
    QStringList m_hosts;   ///< Serveur de chaque source, vide si elle n'est pas en ligne
    QHash<int, QString> m_errors;   ///< Dernière erreur de chaque source
    /** @brief Santé du serveur d'un relief fin. */
    struct DetailHealth {
        int failures = 0;   ///< Échecs consécutifs
        QElapsedTimer probe;   ///< Temps écoulé depuis le dernier essai en panne
    };
    QHash<int, DetailHealth> m_details;   ///< Santé de chaque relief fin, et des compléments de la végétation
    int m_waiting = 0;   ///< Tuiles demandées mais pas encore lancées
    qint64 m_received = 0;   ///< Volume reçu du réseau (octets)
    int m_generation = 0;   ///< Rend caduques les réponses d'un ancien catalogue
};
