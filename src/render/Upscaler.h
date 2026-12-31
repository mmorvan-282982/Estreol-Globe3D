/**
 * @file
 * @brief Agrandissement et lissage par DLSS, au travers de NVIDIA Streamline.
 *
 * Deux étapes distinctes :
 * - la super-résolution DLSS (sl.dlss), publique : le moteur calcule moins de pixels et DLSS rend une image nette ;
 * - le rendu neuronal de DLSS 5 (sl.dlss_nr), qui retouche l'éclairage de l'image finie. Fin décembre 2026, NVIDIA ne distribue
 *   publiquement ni ce plugin, ni son en-tête, ni sa documentation. L'emplacement est prêt et reste inactif tant que Streamline ne
 *   déclare pas la fonction disponible.
 *
 * Sans Streamline, ou sur une carte d'une autre marque, tout ici répond « indisponible » et le moteur utilise temporal.frag.
 */
#pragma once
#include "../core/Camera.h"
#include "Vk.h"

namespace gf {

/** @brief Taille à laquelle la scène est calculée ; les valeurs sont enregistrées dans la configuration. */
enum class Upscale {
    Auto = 0,   ///< DLSS à pleine taille s'il est disponible, sinon aucun cumul
    Off = 1,   ///< Chaque image est indépendante
    Native = 2,   ///< Pleine taille, lissage par cumul (DLAA)
    Quality = 3,   ///< Deux tiers de la taille
    Balanced = 4,   ///< 58 %
    Performance = 5   ///< Moitié
};

/** @brief Point de vue d'une image, en double précision. */
struct ViewState {
    Vec3d position, right, up, forward;   ///< Position (m, ECEF) et axes unitaires
    double tanX = 1, tanY = 1, nearPlane = 1;   ///< Tangentes des demi-angles, plan proche (m)
};
/**
 * @brief Passage de l'écran d'un point de vue à l'écran d'un autre.
 *
 * @param from point de vue de départ
 * @param to point de vue d'arrivée
 * @param[out] out matrice 4 × 4, rangée par colonnes
 */
void clipToClip(const ViewState& from, const ViewState& to, float out[16]);

/** @brief Images et réglages donnés à DLSS pour une image. */
struct UpscaleFrame {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    const vk::Image *color = nullptr, *depth = nullptr, *motion = nullptr;   ///< À la taille de rendu, en lecture par les shaders
    const vk::Image* output = nullptr;   ///< À la taille de la fenêtre, en disposition GENERAL
    ViewState view, previous;   ///< Points de vue de cette image et de la précédente
    float jitter[2] = {0, 0};   ///< Décalage de l'image (pixels de rendu)
    bool reset = false;   ///< Vrai si l'image précédente n'a rien à voir
    Upscale mode = Upscale::Native;
};

/** @brief Accès à DLSS. */
class Upscaler {
public:
    /** @brief Crée un accès inactif. */
    Upscaler() = default;
    ~Upscaler();
    Q_DISABLE_COPY(Upscaler)
    /**
     * @brief Démarre Streamline ; à appeler avant toute fonction Vulkan.
     *
     * @param directory dossier des bibliothèques de Streamline
     * @return la bibliothèque Vulkan à charger à la place de celle du système, ou une chaîne vide sans Streamline
     */
    QString start(const QString& directory);
    /**
     * @brief Cherche ce que la carte sait faire ; à appeler une fois la carte ouverte.
     * @param context contexte Vulkan
     */
    void probe(vk::Context& context);
    /** @brief Super-résolution DLSS utilisable. */
    bool hasDlss() const { return m_dlss; }
    /** @brief Rendu neuronal de DLSS 5 utilisable. */
    bool hasNeural() const { return m_neural; }
    /** @brief État à montrer à l'utilisateur. */
    QString status() const { return m_status; }
    /**
     * @brief Taille de rendu conseillée.
     *
     * @param mode mode choisi
     * @param[in,out] width largeur de la fenêtre, puis du rendu
     * @param[in,out] height hauteur de la fenêtre, puis du rendu
     */
    void renderSize(Upscale mode, int& width, int& height);
    /**
     * @brief Enregistre la super-résolution dans les commandes de l'image.
     * @param f images et réglages
     * @return faux en cas d'échec : le moteur se sert alors de temporal.frag
     */
    bool evaluate(const UpscaleFrame& f);
    /**
     * @brief Enregistre le rendu neuronal de DLSS 5.
     *
     * @param f mêmes données ; @c color est ici l'image finie et @c output le résultat
     * @return faux s'il est indisponible ou en échec
     */
    bool evaluateNeural(const UpscaleFrame& f);
    /** @brief Arrête Streamline ; la carte doit être au repos et encore ouverte. */
    void stop();

private:
    bool m_started = false, m_dlss = false, m_neural = false;
    QString m_status = QStringLiteral("DLSS : non compilé dans cette version");
    struct Api;
    Api* m_api = nullptr;   ///< Fonctions de Streamline
};

} // namespace gf
