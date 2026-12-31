/**
 * @file
 * @brief Choix du moteur graphique : OpenGL du constructeur de la carte, ou Vulkan.
 *
 * Le rendu est écrit une seule fois, en OpenGL 4.6. En mode Vulkan, il passe par Zink, une partie du projet libre Mesa qui
 * traduit OpenGL en Vulkan : l'image et les effets sont les mêmes, seul le pilote utilisé change. Le choix se fait avant
 * l'ouverture de la fenêtre, donc il demande un redémarrage.
 */
#pragma once
#include <QString>
#include <QStringList>

/** @brief Moteur graphique. */
enum class GraphicsBackend {
    OpenGL,   ///< Pilote OpenGL de la carte graphique
    Vulkan    ///< Pilote Vulkan de la carte graphique, par Zink
};

/** @brief Résultat du choix fait au démarrage. */
struct GraphicsStart {
    GraphicsBackend backend = GraphicsBackend::OpenGL;   ///< Moteur préparé
    QString notice;   ///< Message à montrer si le moteur demandé n'a pas pu être retenu
};

/**
 * @brief Prépare le moteur graphique ; à appeler avant de créer QApplication.
 *
 * Demande une QCoreApplication temporaire, qui sert à trouver le dossier de l'application et la configuration.
 *
 * @param arguments arguments du programme ; --renderer opengl ou --renderer vulkan l'emporte sur le choix enregistré
 * @return le moteur retenu
 */
GraphicsStart prepareGraphics(const QStringList& arguments);

/**
 * @brief Moteur préparé pour ce lancement.
 *
 * @return la valeur rendue par prepareGraphics()
 */
GraphicsBackend preparedBackend();

/**
 * @brief Moteur choisi pour les prochains lancements.
 *
 * @return le choix enregistré
 */
GraphicsBackend savedBackend();

/**
 * @brief Enregistre le moteur des prochains lancements.
 *
 * @param backend moteur choisi
 */
void saveBackend(GraphicsBackend backend);

/** @brief Note que l'affichage fonctionne : le prochain lancement gardera ce moteur. */
void confirmGraphics();

/**
 * @brief Indique si le rendu passe vraiment par Vulkan.
 *
 * @param device description de la carte donnée par OpenGL
 * @return vrai si Zink est actif
 */
bool isVulkanDevice(const QString& device);

/**
 * @brief Indique si le mode Vulkan peut être choisi.
 *
 * @return faux sous Windows tant que les deux fichiers de Mesa ne sont pas installés
 */
bool vulkanAvailable();

/**
 * @brief Installe les deux fichiers de Mesa nécessaires sous Windows.
 *
 * @param directory dossier qui les contient, ou dont le sous-dossier x64 les contient
 * @param[out] error raison de l'échec
 * @return faux si un fichier manque, n'est pas en 64 bits ou ne peut pas être copié
 */
bool installVulkan(const QString& directory, QString& error);
