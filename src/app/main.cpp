/**
 * @file
 * @brief Point d'entrée de l'application.
 */
#include "AppConfig.h"
#include "Language.h"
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
 * @param argv arguments : @c --catalog, @c --worldwind ou @c --reset
 * @return le code de sortie
 */
int main(int argc, char** argv) {
    // Ces noms servent à trouver la configuration, lue dès maintenant.
    QCoreApplication::setOrganizationName(QStringLiteral("Estreol"));
    QCoreApplication::setApplicationName(QStringLiteral("Estreol Globe 3D"));
    QCoreApplication::setApplicationVersion(QStringLiteral(GF_VERSION));
    QApplication app(argc, argv);
    QApplication::setStyle(QStringLiteral("Fusion"));   // même apparence partout, lisible sur les panneaux sombres

    // Avant tout texte. L'oubli de la configuration vient en premier, car elle contient aussi la langue.
    if (QCoreApplication::arguments().contains(QStringLiteral("--reset"))) QFile::remove(configPath());
    installLanguage(app, savedLanguage());

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption catalog(QStringLiteral("catalog"), QCoreApplication::translate("main", "Catalogue de couches JSON."), QCoreApplication::translate("main", "fichier"));
    const QCommandLineOption settings(QStringLiteral("worldwind"), QCoreApplication::translate("main", "Réglages au format worldwind.xml."), QCoreApplication::translate("main", "fichier"));
    const QCommandLineOption reset(QStringLiteral("reset"), QCoreApplication::translate("main", "Oublie la configuration enregistrée."));
    parser.addOptions({catalog, settings, reset});
    parser.process(app);

    const QString data = QCoreApplication::applicationDirPath() + QStringLiteral("/data/");
    const QString path = parser.isSet(catalog) ? parser.value(catalog) : data + QStringLiteral("worldwind.json");
    gf::WorldWindConfig config;
    QString error;
    if (!config.load(parser.isSet(settings) ? parser.value(settings) : data + QStringLiteral("worldwind.xml"), error))
        qWarning().noquote() << error << "; réglages par défaut";
    QFile places(data + QStringLiteral("monuments.json"));   // avant toute tuile : place des monuments et des ponts ajourés
    if (places.open(QIODevice::ReadOnly)) gf::placeModels(places.readAll());
    MainWindow window(path, config, parser.isSet(catalog));
    window.show();
    return QApplication::exec();
}
