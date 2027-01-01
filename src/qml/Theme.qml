pragma Singleton
import QtQuick

/**
 * @brief Couleurs, tailles et durées communes à toute l'interface.
 *
 * Modifier une valeur ici change tous les panneaux.
 */
QtObject {
    /** @brief Opacité du fond des barres et des panneaux, de 0 à 1 ; les textes restent opaques. */
    property real glass: 0.78
    /** @brief Fond des barres. */
    readonly property color base: Qt.rgba(0.055, 0.075, 0.106, glass)
    /** @brief Fond du panneau ouvert. */
    readonly property color surface: Qt.rgba(0.082, 0.11, 0.153, glass)
    /** @brief Fond opaque des messages, listes et infobulles. */
    readonly property color solid: "#1c2533"
    /** @brief Fond des cartes. */
    readonly property color card: Qt.rgba(1, 1, 1, 0.06)
    /** @brief Fond des champs et des boutons. */
    readonly property color field: Qt.rgba(1, 1, 1, 0.11)
    /** @brief Fond d'un élément survolé. */
    readonly property color hover: Qt.rgba(1, 1, 1, 0.2)
    /** @brief Traits et contours. */
    readonly property color line: Qt.rgba(1, 1, 1, 0.14)
    /** @brief Texte principal. */
    readonly property color text: "#e8edf4"
    /** @brief Texte secondaire. */
    readonly property color dim: "#b4c0d0"
    /** @brief Couleur d'accent, celle du Soleil. */
    readonly property color accent: "#ffd166"
    /** @brief Texte posé sur la couleur d'accent. */
    readonly property color contrast: "#1b2230"
    /** @brief Enregistrement en cours et erreurs. */
    readonly property color danger: "#ff6b6b"
    /** @brief Arrondi des cartes (pixels). */
    readonly property int radius: 10
    /** @brief Espace courant entre deux éléments (pixels). */
    readonly property int gap: 10
    /** @brief Taille du texte courant (pixels). */
    readonly property int fontSize: 13
    /** @brief Taille des notes (pixels). */
    readonly property int smallSize: 11
    /** @brief Durée des animations (ms). */
    readonly property int quick: 140
}
