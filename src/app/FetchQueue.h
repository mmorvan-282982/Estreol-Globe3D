/**
 * @file
 * @brief Répartition des téléchargements entre les serveurs et suivi de leur avancement.
 */
#pragma once
#include "core/Quadtree.h"
#include <QHash>
#include <QString>

/**
 * @brief Décide quelles tuiles peuvent partir et tient les comptes.
 *
 * Un serveur en panne garde ses requêtes ouvertes jusqu'au délai d'attente. Chaque serveur a donc sa propre limite, pour
 * qu'il ne bloque jamais les autres. La classe ne touche pas au réseau.
 */
class FetchQueue {
public:
    static constexpr int kTotal = 48;     ///< Tuiles en cours, tous serveurs confondus
    static constexpr int kPerHost = 6;    ///< Requêtes simultanées par serveur, comme Qt en HTTP/1.1
    static constexpr int kDownAfter = 4;  ///< Échecs consécutifs avant de déclarer une source injoignable

    /** @brief Résultat d'une tuile. */
    enum class Outcome {
        Received,   ///< Reçue et utilisable
        Failed,     ///< Erreur passagère : réseau, délai, réponse illisible
        Absent      ///< Le serveur répond, mais n'a pas cette tuile
    };

    /**
     * @brief Demande à lancer une tuile, et la compte si elle est acceptée.
     *
     * @details Refuse une tuile déjà en cours, ou une limite atteinte. Une source injoignable n'a droit qu'à une requête à
     * la fois : assez pour remarquer son retour, sans occuper les places des autres.
     *
     * @param key tuile
     * @param host serveur, vide pour une tuile calculée ou lue sur le disque
     * @return vrai si elle peut partir
     */
    bool admit(const gf::TileKey& key, const QString& host) {
        if (full() || m_active.contains(key)) return false;
        if (!host.isEmpty()) {
            if (m_hosts.value(host) >= kPerHost) return false;
            if (isDown(key.source) && m_perSource.value(key.source) > 0) return false;
            ++m_hosts[host];
        }
        ++m_perSource[key.source];
        m_active.insert(key, host);
        return true;
    }
    /**
     * @brief Libère la place d'une tuile sur son serveur, dès la fin de la requête.
     *
     * @details Le décodage peut continuer : la tuile reste comptée en cours jusqu'à finish().
     *
     * @param key tuile
     */
    void release(const gf::TileKey& key) {
        const auto it = m_active.find(key);
        if (it == m_active.end() || it.value().isEmpty()) return;
        --m_hosts[it.value()];
        it.value() = QString();
    }
    /**
     * @brief Termine une tuile et met à jour la santé de sa source.
     *
     * @details Un succès remet le compteur d'échecs à zéro ; une tuile absente ne compte pas comme une panne.
     *
     * @param key tuile
     * @param outcome résultat
     * @return 1 si la source répond de nouveau, -1 si elle vient d'être déclarée injoignable, 0 sinon
     */
    int finish(const gf::TileKey& key, Outcome outcome) {
        if (!m_active.contains(key)) return 0;
        release(key);
        m_active.remove(key);
        --m_perSource[key.source];
        ++m_done;
        if (outcome == Outcome::Absent) return 0;
        const bool before = isDown(key.source);
        int& failures = m_failures[key.source];
        failures = outcome == Outcome::Received ? 0 : failures + 1;
        const bool after = isDown(key.source);
        return before == after ? 0 : after ? -1 : 1;
    }
    /**
     * @brief Indique si une source est considérée comme injoignable.
     *
     * @details Compare ses échecs consécutifs à la limite.
     *
     * @param source indice de la couche
     * @return vrai après trop d'échecs de suite
     */
    bool isDown(int source) const { return m_failures.value(source) >= kDownAfter; }
    /**
     * @brief Indique si une tuile est en cours.
     *
     * @details Consulte la table des tuiles acceptées.
     *
     * @param key tuile
     * @return vrai si elle est en cours
     */
    bool contains(const gf::TileKey& key) const { return m_active.contains(key); }
    /**
     * @brief Indique si la limite globale est atteinte.
     *
     * @details Évite de parcourir pour rien une longue liste de demandes.
     *
     * @return vrai si aucune tuile ne peut partir
     */
    bool full() const { return active() >= kTotal; }
    /**
     * @brief Nombre de tuiles en cours.
     *
     * @details Compte les requêtes et les décodages.
     *
     * @return le nombre de tuiles
     */
    int active() const { return int(m_active.size()); }
    /**
     * @brief Avancement de la série en cours.
     *
     * @details Rapporte les tuiles terminées à l'ensemble des tuiles connues. Quand tout est fini, la série est remise à
     * zéro : le prochain déplacement repart de 0 %.
     *
     * @param waiting tuiles demandées mais pas encore lancées
     * @return un pourcentage de 0 à 100
     */
    int percent(int waiting) {
        const int left = active() + waiting;
        if (left == 0) { m_done = 0; return 100; }
        return int(qint64(100) * m_done / (m_done + left));
    }
    /**
     * @brief Oublie tout, au changement de catalogue.
     *
     * @details Remet l'objet dans son état initial.
     */
    void clear() { *this = FetchQueue(); }

private:
    QHash<gf::TileKey, QString> m_active;   ///< Tuiles en cours et serveur occupé, vide une fois la réponse reçue
    QHash<QString, int> m_hosts;   ///< Requêtes ouvertes par serveur
    QHash<int, int> m_perSource;   ///< Tuiles en cours par source
    QHash<int, int> m_failures;   ///< Échecs consécutifs par source
    int m_done = 0;   ///< Tuiles terminées dans la série
};
