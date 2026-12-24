/**
 * @file
 * @brief Téléchargement, décodage et prétraitement des tuiles, hors du thread de rendu.
 */
#pragma once
#include "LayerCatalog.h"
#include <QNetworkAccessManager>
#include <QObject>
#include <QThreadPool>
#include <QHash>
#include <QSet>
#include <functional>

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
     * @brief Lance les premières tuiles de la liste, dans la limite des téléchargements simultanés.
     *
     * @param wanted tuiles manquantes, par ordre de priorité
     */
    void update(const QList<gf::TileKey>& wanted);
    /**
     * @brief Nombre de tuiles en cours.
     *
     * @details Rend la taille de l'ensemble des tuiles demandées ; une tuile en sort quand elle est remise ou en
     * échec.
     *
     * @return le nombre de tuiles demandées et pas encore remises
     */
    int inFlight() const { return int(m_inFlight.size()); }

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
     * @brief Lance la production d'une tuile : réseau, calcul procédural ou fichiers locaux.
     *
     * @param key tuile
     */
    void start(const gf::TileKey& key);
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
     */
    static void assemble(const LayerSource& source, gf::ReliefProcessor& relief, const gf::TileId& base,
                         QByteArray&& rgba, int width, int height, gf::TilePayload& out);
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
     * @brief Suit la santé d'une source et signale ses changements d'état.
     *
     * @param source indice de la couche
     * @param ok vrai si une tuile vient d'être reçue
     */
    void report(int source, bool ok);

    /** @brief Nombre maximal de tuiles en cours. */
    static constexpr int kMaxInFlight = 24;
    gf::ReliefProcessor& m_relief;   ///< Calcul du relief
    std::function<void(gf::TilePayload&&)> m_sink;   ///< Destination des tuiles
    QNetworkAccessManager m_net;   ///< Accès réseau et cache disque
    QThreadPool m_pool;   ///< Threads de décodage
    QList<LayerSource> m_sources;   ///< Sources actives
    int m_timeout = 10000;   ///< Délai sans réponse avant abandon (ms)
    bool m_offline = false;   ///< Vrai pour n'utiliser que le cache disque
    QHash<int, int> m_failures;   ///< Échecs consécutifs par source
    QSet<gf::TileKey> m_inFlight;   ///< Tuiles en cours
    int m_generation = 0;   ///< Rend caduques les réponses d'un ancien catalogue
};
