/**
 * @file
 * @brief Point d'entrée de l'application.
 */
#include "AppConfig.h"
#include "GraphicsBackend.h"
#include "MainWindow.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDebug>
#include <QFile>
#include <QMessageBox>
#include <QProcess>
#include <QTimer>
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
 * @details Choisit d'abord le moteur graphique, car Qt charge le pilote en créant l'application. Demande ensuite un contexte
 * OpenGL 4.6, lit les options et les réglages de worldwind.xml, choisit le catalogue à charger, puis ouvre la fenêtre et lance
 * la boucle d'évènements. Un changement de moteur ferme la fenêtre et relance le programme avec les mêmes options.
 *
 * @param argc nombre d'arguments
 * @param argv arguments : @c --offline, @c --catalog, @c --worldwind, @c --renderer ou @c --reset
 * @return le code de sortie
 */
int main(int argc, char** argv) {
    // Ces noms servent à trouver la configuration, lue dès maintenant.
    QCoreApplication::setOrganizationName(QStringLiteral("GlobeFusion"));
    QCoreApplication::setApplicationName(QStringLiteral("GlobeFusion"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.10.0"));
    GraphicsStart graphics;
    {
        int count = argc;
        QCoreApplication probe(count, argv);   // temporaire : le dossier de l'application n'est pas connu sans elle
        graphics = prepareGraphics(QCoreApplication::arguments());
    }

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

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption offline(QStringLiteral("offline"), QStringLiteral("Coche la planète procédurale au départ ; les couches en ligne restent disponibles."));
    const QCommandLineOption catalog(QStringLiteral("catalog"), QStringLiteral("Catalogue de couches JSON."), QStringLiteral("fichier"));
    const QCommandLineOption settings(QStringLiteral("worldwind"), QStringLiteral("Réglages au format worldwind.xml."), QStringLiteral("fichier"));
    const QCommandLineOption reset(QStringLiteral("reset"), QStringLiteral("Oublie la configuration enregistrée."));
    const QCommandLineOption renderer(QStringLiteral("renderer"), QStringLiteral("Moteur graphique : opengl ou vulkan, pour ce lancement."), QStringLiteral("moteur"));
    parser.addOptions({offline, catalog, settings, reset, renderer});
    parser.process(app);

    const QString data = QCoreApplication::applicationDirPath() + QStringLiteral("/data/");
    const QString path = parser.isSet(catalog) ? parser.value(catalog) : data + QStringLiteral("worldwind.json");
    gf::WorldWindConfig config;
    QString error;
    if (!config.load(parser.isSet(settings) ? parser.value(settings) : data + QStringLiteral("worldwind.xml"), error))
        qWarning().noquote() << error << "; réglages par défaut";
    if (parser.isSet(reset)) QFile::remove(configPath());
    int code = 0;
    bool restart = false;
    {
        MainWindow window(path, config, parser.isSet(offline), parser.isSet(catalog));
        window.show();
        if (!graphics.notice.isEmpty())
            QTimer::singleShot(0, &window, [&window, &graphics] { QMessageBox::information(&window, QStringLiteral("Moteur graphique"), graphics.notice); });
        code = QApplication::exec();
        restart = window.restartWanted();
    }   // la fenêtre et le pilote sont libérés avant la relance
    if (restart) {
        QStringList again = QCoreApplication::arguments().mid(1);
        for (qsizetype i = again.size(); i-- > 0;) {   // le nouveau choix vient de la configuration
            const bool pair = again.at(i) == QStringLiteral("--renderer");
            if (pair && i + 1 < again.size()) again.removeAt(i + 1);
            if (pair || again.at(i).startsWith(QStringLiteral("--renderer=")) || again.at(i) == QStringLiteral("--reset")) again.removeAt(i);
        }
        QProcess::startDetached(QCoreApplication::applicationFilePath(), again);
    }
    return code;
}
