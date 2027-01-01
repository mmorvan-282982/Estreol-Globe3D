import QtQuick

/**
 * @brief Morceau d'interface translucide posé sur la vue 3D.
 *
 * QML ne peut rien dessiner sur la vue, qui est une fenêtre native. Ce morceau est donc lui-même une petite fenêtre sans cadre, qui suit la fenêtre principale ;
 * le système mélange les deux à l'écran. Il ne couvre que sa propre surface : à côté, les gestes vont à la vue.
 *
 * Il attend host.ready : montré avant que la fenêtre principale n'existe pour le système, il ne lui serait pas rattaché et passerait derrière elle.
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
    transientParent: host
    visible: shown && host.ready && host.visible && host.visibility !== Window.Minimized
    onVisibleChanged: {
        if (!visible) return;
        Qt.callLater(raise);
        console.info("panel window", x, y, width, height);   // utile si un morceau reste invisible
    }
    onClosing: close => {
        close.accepted = false;   // Alt+F4 ferme le programme, pas ce seul morceau
        host.close();
    }
}
