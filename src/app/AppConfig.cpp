/**
 * @file
 * @brief Implémentation de la sauvegarde de la configuration.
 */
#include "AppConfig.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>

/**
 * @brief Chemin du fichier de configuration.
 *
 * @details Essaie d'ouvrir le fichier en écriture dans le dossier de l'application, seul moyen sûr de connaître les droits
 * sous Windows. Si ce dossier est protégé, comme « Program Files », utilise le dossier de configuration de l'utilisateur.
 * Le choix est fait une seule fois par lancement.
 *
 * @return « GlobeFusion.ini » dans le dossier de l'application, ou dans celui de l'utilisateur si le premier est protégé
 */
QString configPath() {
    static const QString path = [] {
        const QString name = QStringLiteral("/GlobeFusion.ini");
        const QString local = QCoreApplication::applicationDirPath() + name;
        QFile file(local);
        if (file.open(QIODevice::ReadWrite)) return local;
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
        QDir().mkpath(dir);
        return dir + name;
    }();
    return path;
}
