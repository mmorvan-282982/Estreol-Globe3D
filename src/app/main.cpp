/**
 * @file
 * @brief Point d'entrée de l'application.
 */
#include "AppConfig.h"
#include "Backend.h"
#include "Language.h"
#include "data/OpenModels.h"
#include <QCommandLineParser>
#include <QDebug>
#include <QFile>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QUrl>
#include <QVariant>
#include <QWindow>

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
 * @details Lit les options et les réglages de worldwind.xml, choisit le catalogue à charger, puis ouvre l'interface QML, y place la
 * vue 3D et lance la boucle d'évènements. Vulkan démarre à la première apparition de la vue.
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
    QGuiApplication app(argc, argv);

    // Avant tout texte. L'oubli de la configuration vient en premier, car elle contient aussi la langue.
    if (QCoreApplication::arguments().contains(QStringLiteral("--reset"))) QFile::remove(configPath());
    installLanguage(savedLanguage());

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
    Backend backend(path, config, parser.isSet(catalog));
    int code = 1;
    {
        QQmlApplicationEngine engine;
        backend.setRetranslator([&engine] { engine.retranslate(); });
        engine.setInitialProperties({{QStringLiteral("app"), QVariant::fromValue(static_cast<QObject*>(&backend))}});
        engine.load(QUrl(QStringLiteral("qrc:/qt/qml/Estreol/Main.qml")));
        auto* window = engine.rootObjects().isEmpty() ? nullptr : qobject_cast<QWindow*>(engine.rootObjects().first());
        if (!window) qCritical() << "QML interface could not be loaded";
        else {
            backend.attach(window);
            code = QGuiApplication::exec();
        }
        backend.close();   // avant la fenêtre qui contient la vue
        backend.setRetranslator({});
    }
    return code;
}
