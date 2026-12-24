/**
 * @file
 * @brief Vérifications minimales pour les tests, sans le module QtTest.
 */
#pragma once
#include <QString>
#include <QTextStream>

/**
 * @brief Compteur d'échecs.
 *
 * @details Rend une variable statique locale, unique pour tout le programme.
 *
 * @return une référence sur le compteur
 */
inline int& failures() { static int n = 0; return n; }
/**
 * @brief Écrit une ligne sur la sortie standard.
 *
 * @details Crée un flux temporaire sur stdout ; sa destruction vide le tampon, donc la ligne apparaît aussitôt.
 *
 * @param text texte
 */
inline void say(const QString& text) { QTextStream(stdout) << text << "\n"; }
/** @brief Vérifie une condition ; signale la ligne et compte un échec si elle est fausse. */
#define CHECK(c) do { if (!(c)) { say(QStringLiteral("ECHEC ligne %1 : %2").arg(__LINE__).arg(QString::fromLatin1(#c))); ++failures(); } } while (0)
/**
 * @brief Affiche le bilan des vérifications.
 *
 * @details Affiche le nombre d'échecs, ou un message de réussite, puis convertit ce nombre en code de sortie pour
 * CTest.
 *
 * @return le code de sortie du programme : 0 si tout est correct
 */
inline int report() {
    say(failures() ? QStringLiteral("%1 échec(s)").arg(failures()) : QStringLiteral("Tous les tests passent"));
    return failures() != 0;
}
