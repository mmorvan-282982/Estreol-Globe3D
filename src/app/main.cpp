/**
 * @file
 * @brief Point d'entrée de l'application.
 */
#include "MainWindow.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDebug>
#include <QSurfaceFormat>

#ifdef _WIN32
// Portables à double carte : demande la GeForce plutôt que le GPU intégré.
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

/**
 * @brief Lance l'application.
 *
 * @details Demande un contexte OpenGL 4.6 avant de créer l'application, comme l'exige Qt. Lit les options et les
 * réglages de worldwind.xml, choisit le catalogue à charger, puis ouvre la fenêtre et lance la boucle d'évènements.
 *
 * @param argc nombre d'arguments
 * @param argv arguments : @c --offline, @c --catalog ou @c --worldwind
 * @return le code de sortie
 */
int main(int argc, char** argv) {
    QSurfaceFormat format;
    format.setRenderableType(QSurfaceFormat::OpenGL);
    format.setVersion(4, 6);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setDepthBufferSize(0);   // le moteur a son propre tampon de profondeur
    format.setSwapInterval(1);
    QSurfaceFormat::setDefaultFormat(format);
    QCoreApplication::setAttribute(Qt::AA_UseDesktopOpenGL);

    QApplication::setStyle(QStringLiteral("Fusion"));   // même apparence partout, lisible sur les panneaux sombres
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("GlobeFusion"));
    QApplication::setApplicationName(QStringLiteral("GlobeFusion"));
    QApplication::setApplicationVersion(QStringLiteral("0.6.4"));

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption offline(QStringLiteral("offline"), QStringLiteral("Coche la planète procédurale au départ ; les couches en ligne restent disponibles."));
    const QCommandLineOption catalog(QStringLiteral("catalog"), QStringLiteral("Catalogue de couches JSON."), QStringLiteral("fichier"));
    const QCommandLineOption settings(QStringLiteral("worldwind"), QStringLiteral("Réglages au format worldwind.xml."), QStringLiteral("fichier"));
    parser.addOptions({offline, catalog, settings});
    parser.process(app);

    const QString data = QCoreApplication::applicationDirPath() + QStringLiteral("/data/");
    const QString path = parser.isSet(catalog) ? parser.value(catalog) : data + QStringLiteral("worldwind.json");
    gf::WorldWindConfig config;
    QString error;
    if (!config.load(parser.isSet(settings) ? parser.value(settings) : data + QStringLiteral("worldwind.xml"), error))
        qWarning().noquote() << error << "; réglages par défaut";
    MainWindow window(path, config, parser.isSet(offline));
    window.show();
    return QApplication::exec();
}
