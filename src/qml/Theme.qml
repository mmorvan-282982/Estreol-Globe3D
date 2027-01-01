pragma Singleton
import QtQuick

/**
 * @brief Couleurs, tailles et durées communes à toute l'interface.
 *
 * Modifier une valeur ici change tous les panneaux.
 */
QtObject {
    /** @brief Fond de la fenêtre. */
    readonly property color base: "#0e131b"
    /** @brief Fond du panneau ouvert et des barres. */
    readonly property color surface: "#151c27"
    /** @brief Fond des cartes. */
    readonly property color card: "#1c2533"
    /** @brief Fond des champs et des boutons. */
    readonly property color field: "#263245"
    /** @brief Fond d'un élément survolé. */
    readonly property color hover: "#32415a"
    /** @brief Traits et contours. */
    readonly property color line: "#2b3749"
    /** @brief Texte principal. */
    readonly property color text: "#e8edf4"
    /** @brief Texte secondaire. */
    readonly property color dim: "#98a6ba"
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
