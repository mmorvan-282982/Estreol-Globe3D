/**
 * @file
 * @brief Point d'entrée de l'application.
 */
#include "MainWindow.h"
#include <QApplication>
#include <QCommandLineParser>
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
 * @details Demande un contexte OpenGL 4.6 avant de créer l'application, comme l'exige Qt. Lit les options, choisit
 * le catalogue à charger, puis ouvre la fenêtre et lance la boucle d'évènements.
 *
 * @param argc nombre d'arguments
 * @param argv arguments : @c --offline ou @c --catalog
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

    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("GlobeFusion"));
    QApplication::setApplicationName(QStringLiteral("GlobeFusion"));
    QApplication::setApplicationVersion(QStringLiteral("0.5.1"));

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption offline(QStringLiteral("offline"), QStringLiteral("Planète procédurale, sans réseau."));
    const QCommandLineOption catalog(QStringLiteral("catalog"), QStringLiteral("Catalogue de couches JSON."), QStringLiteral("fichier"));
    parser.addOptions({offline, catalog});
    parser.process(app);

    const QString data = QCoreApplication::applicationDirPath() + QStringLiteral("/data/");
    QString path = data + (parser.isSet(offline) ? QStringLiteral("offline.json") : QStringLiteral("worldwind.json"));
    if (parser.isSet(catalog)) path = parser.value(catalog);
    MainWindow window(path);
    window.show();
    return QApplication::exec();
}
