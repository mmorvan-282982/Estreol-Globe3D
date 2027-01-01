/**
 * @file
 * @brief Langue de l'interface.
 */
#pragma once
#include <QList>
#include <QString>

/** @brief Langue proposée. */
struct Language {
    QString code;   ///< Code ISO 639-1
    QString name;   ///< Nom dans cette langue, jamais traduit
};
/** @brief Langues proposées, celle par défaut en premier. */
QList<Language> languages();
/** @brief Langue enregistrée, ou l'anglais si rien de valable n'est enregistré. */
QString savedLanguage();
/**
 * @brief Enregistre la langue ; installLanguage() l'applique.
 * @param code code ISO 639-1
 */
void saveLanguage(const QString& code);
/**
 * @brief Installe les traductions d'une langue, à la place des précédentes.
 *
 * @details Les textes du programme sont écrits en français. L'anglais et l'espagnol viennent de translations/estreol_*.ts, compilés par lrelease et intégrés
 * à l'exécutable. Les textes de Qt, par exemple ceux des choix de fichiers, ont leurs propres traductions. Les textes déjà affichés doivent être relus ensuite.
 *
 * @param code code ISO 639-1
 */
void installLanguage(const QString& code);
