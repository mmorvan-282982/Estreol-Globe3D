/**
 * @file
 * @brief Implémentation de la sauvegarde de la configuration.
 */
#include "AppConfig.h"
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QStandardPaths>

/**
 * @brief Chemin du fichier de configuration.
 *
 * @details Reprend les anciens réglages GlobeFusion.ini, puis essaie d'ouvrir le nouveau fichier dans le dossier de
 * l'application. Si ce dossier est protégé, utilise le dossier de configuration de l'utilisateur. Le choix est fait une fois.
 *
 * @return EstreolGlobe3D.ini dans le dossier de l'application, ou dans celui de l'utilisateur si le premier est protégé
 */
QString configPath() {
    static const QString path = [] {
        const QString name = QStringLiteral("/EstreolGlobe3D.ini");
        const QString legacyName = QStringLiteral("/GlobeFusion.ini");
        const auto migrate = [](const QString& from, const QString& to) {
            if (!QFile::exists(to) && QFile::exists(from) && !QFile::copy(from, to))
                qWarning().noquote() << "Impossible de migrer la configuration :" << from << "vers" << to;
        };

        const QString local = QCoreApplication::applicationDirPath() + name;
        const QString legacyLocal = QCoreApplication::applicationDirPath() + legacyName;
        migrate(legacyLocal, local);
        QFile file(local);
        if (file.open(QIODevice::ReadWrite)) return local;

        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
        QDir().mkpath(dir);
        const QString fallback = dir + name;
        migrate(legacyLocal, fallback);
        if (!QFile::exists(fallback)) {
            const QString organization = QCoreApplication::organizationName();
            const QString application = QCoreApplication::applicationName();
            QCoreApplication::setOrganizationName(QStringLiteral("GlobeFusion"));
            QCoreApplication::setApplicationName(QStringLiteral("GlobeFusion"));
            const QString legacyDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
            QCoreApplication::setOrganizationName(organization);
            QCoreApplication::setApplicationName(application);
            migrate(legacyDir + legacyName, fallback);
        }
        return fallback;
    }();
    return path;
}
