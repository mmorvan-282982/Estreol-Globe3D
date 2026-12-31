/**
 * @file
 * @brief Point d'entrée de l'application.
 */
#include "AppConfig.h"
#include "MainWindow.h"
#include "data/OpenModels.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDebug>
#include <QFile>

#ifdef _WIN32
// Portables à double carte : demande la GeForce plutôt que le GPU intégré. Le moteur la choisit aussi de lui-même.
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

/**
 * @brief Lance l'application.
 *
 * @details Lit les options et les réglages de worldwind.xml, choisit le catalogue à charger, puis ouvre la fenêtre et lance la boucle
 * d'évènements. Vulkan démarre à la première apparition de la vue 3D.
 *
 * @param argc nombre d'arguments
 * @param argv arguments : @c --offline, @c --catalog, @c --worldwind ou @c --reset
 * @return le code de sortie
 */
int main(int argc, char** argv) {
    // Ces noms servent à trouver la configuration, lue dès maintenant.
    QCoreApplication::setOrganizationName(QStringLiteral("Estreol"));
    QCoreApplication::setApplicationName(QStringLiteral("Estreol Globe 3D"));
    QCoreApplication::setApplicationVersion(QStringLiteral(GF_VERSION));
    QApplication::setStyle(QStringLiteral("Fusion"));   // même apparence partout, lisible sur les panneaux sombres
    QApplication app(argc, argv);

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption offline(QStringLiteral("offline"), QStringLiteral("N'utilise que les données déjà présentes dans le cache disque."));
    const QCommandLineOption catalog(QStringLiteral("catalog"), QStringLiteral("Catalogue de couches JSON."), QStringLiteral("fichier"));
    const QCommandLineOption settings(QStringLiteral("worldwind"), QStringLiteral("Réglages au format worldwind.xml."), QStringLiteral("fichier"));
    const QCommandLineOption reset(QStringLiteral("reset"), QStringLiteral("Oublie la configuration enregistrée."));
    parser.addOptions({offline, catalog, settings, reset});
    parser.process(app);

    const QString data = QCoreApplication::applicationDirPath() + QStringLiteral("/data/");
    const QString path = parser.isSet(catalog) ? parser.value(catalog) : data + QStringLiteral("worldwind.json");
    gf::WorldWindConfig config;
    QString error;
    if (!config.load(parser.isSet(settings) ? parser.value(settings) : data + QStringLiteral("worldwind.xml"), error))
        qWarning().noquote() << error << "; réglages par défaut";
    QFile places(data + QStringLiteral("monuments.json"));   // avant toute tuile : place des monuments et des ponts ajourés
    if (places.open(QIODevice::ReadOnly)) gf::placeModels(places.readAll());
    if (parser.isSet(offline)) config.offline = true;
    if (parser.isSet(reset)) QFile::remove(configPath());
    MainWindow window(path, config, parser.isSet(catalog));
    window.show();
    return QApplication::exec();
}
