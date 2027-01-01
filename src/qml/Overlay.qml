import QtQuick

/**
 * @brief Morceau d'interface translucide posé sur la vue 3D.
 *
 * QML ne peut rien dessiner sur la vue, qui est une fenêtre native. Ce morceau est donc lui-même une petite fenêtre sans cadre, qui suit la fenêtre principale ;
 * le système mélange les deux à l'écran. Il ne couvre que sa propre surface : à côté, les gestes vont à la vue.
 */
Window {
    id: overlay
    /** @brief Fenêtre principale, suivie dans ses déplacements. */
    required property var host
    /** @brief Écart avec le bord gauche de la fenêtre principale (pixels). */
    property int offsetX: 0
    /** @brief Écart avec son bord haut (pixels). */
    property int offsetY: 0
    /** @brief Faux pour cacher ce morceau. */
    property bool shown: true

    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.NoDropShadowWindowHint
    color: "transparent"
    x: host.x + offsetX
    y: host.y + offsetY
    visible: shown && host.visible && host.visibility !== Window.Minimized
    onClosing: close => {
        close.accepted = false;   // Alt+F4 ferme le programme, pas ce seul morceau
        host.close();
    }
}
