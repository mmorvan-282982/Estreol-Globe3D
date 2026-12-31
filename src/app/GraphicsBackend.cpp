/**
 * @file
 * @brief Implémentation du choix du moteur graphique.
 */
#include "GraphicsBackend.h"
#include "AppConfig.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSettings>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

/** @brief Moteur préparé pour ce lancement. */
GraphicsBackend g_prepared = GraphicsBackend::OpenGL;

/** @brief Clé du choix enregistré. */
QString choiceKey() { return QStringLiteral("graphique/moteur"); }
/** @brief Clé vraie entre le lancement de Vulkan et la confirmation que l'affichage fonctionne. */
QString trialKey() { return QStringLiteral("graphique/essai_vulkan"); }
/** @brief Dossier des fichiers de Mesa, sous Windows. */
QString componentDir() { return QCoreApplication::applicationDirPath() + QStringLiteral("/vulkan"); }

/**
 * @brief Fichiers de Mesa : nom d'origine, puis nom installé.
 *
 * Le premier est renommé : Windows garde ainsi son propre opengl32.dll, dont le système a aussi besoin.
 */
const struct { const char* source; const char* target; } kFiles[] = {
    {"opengl32.dll", "opengl32vk.dll"}, {"libgallium_wgl.dll", "libgallium_wgl.dll"}};

/**
 * @brief Moteur demandé sur la ligne de commande.
 *
 * @details Accepte « --renderer vulkan » et « --renderer=vulkan ».
 *
 * @param arguments arguments du programme
 * @return le nom du moteur, vide s'il n'est pas précisé
 */
QString requested(const QStringList& arguments) {
    const QString option = QStringLiteral("--renderer");
    for (qsizetype i = 0; i < arguments.size(); ++i) {
        const QString& a = arguments.at(i);
        if (a == option) return i + 1 < arguments.size() ? arguments.at(i + 1) : QString();
        if (a.startsWith(option + QStringLiteral("="))) return a.mid(option.size() + 1);
    }
    return {};
}

/**
 * @brief Règle les variables d'environnement lues par Qt et par Mesa au chargement du pilote.
 *
 * @details Sous Windows, Qt charge la bibliothèque OpenGL nommée par QT_OPENGL_DLL ; son dossier est ajouté à la recherche des
 * bibliothèques. Sous Linux, Mesa choisit Zink d'après son propre réglage. Une marque permet au programme relancé en OpenGL
 * d'effacer les réglages hérités du lancement précédent, sans toucher à ceux que l'utilisateur aurait faits lui-même.
 *
 * @param backend moteur à préparer
 */
void applyEnvironment(GraphicsBackend backend) {
#ifdef Q_OS_WIN
    const struct { const char* name; const char* value; } settings[] = {{"QT_OPENGL_DLL", "opengl32vk.dll"}, {"GALLIUM_DRIVER", "zink"}};
#else
    const struct { const char* name; const char* value; } settings[] = {
        {"MESA_LOADER_DRIVER_OVERRIDE", "zink"}, {"GALLIUM_DRIVER", "zink"}, {"__GLX_VENDOR_LIBRARY_NAME", "mesa"}};
#endif
    const char* mark = "GLOBEFUSION_VULKAN";
    if (backend == GraphicsBackend::Vulkan) {
#ifdef Q_OS_WIN
        SetDllDirectoryW(reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(componentDir()).utf16()));
#endif
        for (const auto& s : settings) qputenv(s.name, QByteArray(s.value));
        qputenv(mark, QByteArray("1"));
    } else if (!qgetenv(mark).isEmpty()) {
        for (const auto& s : settings) qunsetenv(s.name);
        qunsetenv(mark);
    }
}

/**
 * @brief Vérifie qu'un fichier est un programme Windows 64 bits.
 *
 * @details L'en-tête du fichier donne la position d'une seconde signature, suivie du type de processeur ; 0x8664 désigne x64.
 *
 * @param path chemin du fichier
 * @return vrai s'il convient
 */
bool is64Bit(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    const QByteArray head = file.read(4096);
    if (head.size() < 64 || !head.startsWith("MZ")) return false;
    const qsizetype at = uchar(head.at(60)) | uchar(head.at(61)) << 8;
    if (at + 6 > head.size() || head.at(at) != 'P' || head.at(at + 1) != 'E') return false;
    return uchar(head.at(at + 4)) == 0x64 && uchar(head.at(at + 5)) == 0x86;
}

} // namespace

/**
 * @brief Indique si le mode Vulkan peut être choisi.
 *
 * @details Sous Windows, cherche les deux fichiers dans le dossier « vulkan » de l'application. Ailleurs, Zink fait partie de
 * Mesa, installé avec le système : son absence est constatée au lancement.
 *
 * @return faux si un fichier manque
 */
bool vulkanAvailable() {
#ifdef Q_OS_WIN
    for (const auto& f : kFiles)
        if (!QFile::exists(componentDir() + QStringLiteral("/") + QString::fromLatin1(f.target))) return false;
#endif
    return true;
}

/**
 * @brief Prépare le moteur graphique ; à appeler avant de créer QApplication.
 *
 * @details La ligne de commande l'emporte, puis le choix enregistré. Un pilote défaillant peut arrêter le programme avant tout
 * message : une marque est donc écrite avant l'essai de Vulkan, et effacée par confirmGraphics(). Si elle est encore là au
 * lancement suivant, l'essai a échoué et le programme revient à OpenGL.
 *
 * @param arguments arguments du programme
 * @return le moteur retenu
 */
GraphicsStart prepareGraphics(const QStringList& arguments) {
    GraphicsStart start;
    QSettings file(configPath(), QSettings::IniFormat);
    const QString wish = requested(arguments);
    const bool forced = !wish.isEmpty();
    const bool reset = arguments.contains(QStringLiteral("--reset"));
    const QString name = forced ? wish : reset ? QString() : file.value(choiceKey()).toString();
    if (name == QStringLiteral("vulkan")) start.backend = GraphicsBackend::Vulkan;
    else if (forced && name != QStringLiteral("opengl")) start.notice = QStringLiteral("Moteur graphique inconnu : « %1 ». Valeurs possibles : opengl, vulkan.").arg(name);

    if (start.backend == GraphicsBackend::Vulkan) {
        if (!vulkanAvailable()) {
            start.notice = QStringLiteral("Vulkan demande deux fichiers de Mesa, absents du dossier « vulkan ». Le panneau Outils permet de les installer. OpenGL est utilisé.");
            start.backend = GraphicsBackend::OpenGL;
        } else if (!forced && file.value(trialKey(), false).toBool()) {
            start.notice = QStringLiteral("L'affichage n'a pas démarré avec Vulkan au lancement précédent. Estreol Globe 3D est revenu à OpenGL.");
            start.backend = GraphicsBackend::OpenGL;
            file.setValue(choiceKey(), QStringLiteral("opengl"));
        }
    }
    file.setValue(trialKey(), start.backend == GraphicsBackend::Vulkan);
    file.sync();   // écrit tout de suite : le programme peut s'arrêter dans le pilote
    applyEnvironment(start.backend);
    g_prepared = start.backend;
    return start;
}

/**
 * @brief Moteur préparé pour ce lancement.
 *
 * @details Rend la valeur mémorisée par prepareGraphics().
 *
 * @return le moteur
 */
GraphicsBackend preparedBackend() { return g_prepared; }

/**
 * @brief Moteur choisi pour les prochains lancements.
 *
 * @details Lit la configuration ; OpenGL en l'absence de choix.
 *
 * @return le choix enregistré
 */
GraphicsBackend savedBackend() {
    const QSettings file(configPath(), QSettings::IniFormat);
    return file.value(choiceKey()).toString() == QStringLiteral("vulkan") ? GraphicsBackend::Vulkan : GraphicsBackend::OpenGL;
}

/**
 * @brief Enregistre le moteur des prochains lancements.
 *
 * @details Efface aussi la marque d'essai : un nouveau choix a droit à un nouvel essai.
 *
 * @param backend moteur choisi
 */
void saveBackend(GraphicsBackend backend) {
    QSettings file(configPath(), QSettings::IniFormat);
    file.setValue(choiceKey(), backend == GraphicsBackend::Vulkan ? QStringLiteral("vulkan") : QStringLiteral("opengl"));
    file.setValue(trialKey(), false);
}

/**
 * @brief Note que l'affichage fonctionne.
 *
 * @details Efface la marque d'essai posée par prepareGraphics().
 */
void confirmGraphics() { QSettings(configPath(), QSettings::IniFormat).setValue(trialKey(), false); }

/**
 * @brief Indique si le rendu passe vraiment par Vulkan.
 *
 * @details Zink se nomme lui-même dans la description de la carte, sous la forme « zink Vulkan 1.4 (carte) ».
 *
 * @param device description de la carte donnée par OpenGL
 * @return vrai si Zink est actif
 */
bool isVulkanDevice(const QString& device) { return device.startsWith(QStringLiteral("zink")); }

/**
 * @brief Installe les deux fichiers de Mesa nécessaires sous Windows.
 *
 * @details Cherche les fichiers dans le dossier, puis dans son sous-dossier x64, comme dans l'archive de Mesa. Contrôle qu'ils
 * sont en 64 bits avant toute copie, pour ne jamais laisser une installation à moitié faite.
 *
 * @param directory dossier choisi
 * @param[out] error raison de l'échec
 * @return faux en cas d'échec
 */
bool installVulkan(const QString& directory, QString& error) {
    QString from = directory;
    if (!QFile::exists(from + QStringLiteral("/libgallium_wgl.dll"))) from += QStringLiteral("/x64");
    for (const auto& f : kFiles) {
        const QString path = from + QStringLiteral("/") + QString::fromLatin1(f.source);
        if (!QFile::exists(path)) { error = QStringLiteral("Fichier introuvable : %1").arg(QDir::toNativeSeparators(path)); return false; }
        if (!is64Bit(path)) { error = QStringLiteral("Ce fichier n'est pas une bibliothèque Windows 64 bits : %1").arg(QDir::toNativeSeparators(path)); return false; }
    }
    if (!QDir().mkpath(componentDir())) { error = QStringLiteral("Impossible de créer le dossier %1").arg(QDir::toNativeSeparators(componentDir())); return false; }
    for (const auto& f : kFiles) {
        const QString target = componentDir() + QStringLiteral("/") + QString::fromLatin1(f.target);
        if (QFile::exists(target)) QFile::remove(target);
        if (!QFile::copy(from + QStringLiteral("/") + QString::fromLatin1(f.source), target)) {
            error = QStringLiteral("Copie impossible vers %1. Le dossier est peut-être protégé, ou Vulkan est en cours d'utilisation.").arg(QDir::toNativeSeparators(target));
            return false;
        }
    }
    return true;
}
