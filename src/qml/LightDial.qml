import QtQuick

/**
 * @brief Cadran de lumière : dôme du ciel vu de dessus.
 *
 * L'angle donne l'orientation, la distance au centre l'inclinaison : centre = verticale, bord = horizon.
 */
Item {
    id: dial
    /** @brief Orientation (degrés, 0 = nord, sens horaire). */
    property real azimuth: 315
    /** @brief Hauteur sur l'horizon (degrés). */
    property real elevation: 40
    /** @brief Rayon de l'horizon (pixels). */
    readonly property real reach: width / 2 - 20
    /** @brief Vrai si le Soleil est au-dessus de l'horizon. */
    readonly property bool up: elevation > 0
    /**
     * @brief Émis quand l'utilisateur déplace le Soleil.
     *
     * @param azimuth orientation (degrés)
     * @param elevation hauteur (degrés)
     */
    signal picked(real azimuth, real elevation)

    /**
     * @brief Convertit une position en angles.
     *
     * Tout près du centre, la direction n'a plus de sens : l'orientation est conservée.
     *
     * @param px position horizontale (pixels)
     * @param py position verticale (pixels)
     */
    function pick(px, py) {
        const dx = px - width / 2, dy = height / 2 - py;
        const d = Math.min(1, Math.hypot(dx, dy) / reach);
        const angle = d > 0.02 ? (Math.atan2(dx, dy) * 180 / Math.PI + 360) % 360 : azimuth;
        picked(angle, 90 * (1 - d));
    }

    implicitWidth: 190
    implicitHeight: 190

    Repeater {
        model: [1, 2 / 3, 1 / 3]   // horizon, 30° et 60°
        Rectangle {
            required property real modelData
            anchors.centerIn: parent
            width: 2 * dial.reach * modelData
            height: width
            radius: width / 2
            color: modelData === 1 ? Theme.field : "transparent"
            border.color: Theme.hover
        }
    }
    Repeater {
        model: [qsTr("N"), qsTr("E"), qsTr("S"), qsTr("O")]
        Text {
            required property int index
            required property string modelData
            x: dial.width / 2 + Math.sin(index * Math.PI / 2) * (dial.reach + 10) - width / 2
            y: dial.height / 2 - Math.cos(index * Math.PI / 2) * (dial.reach + 10) - height / 2
            text: modelData
            color: Theme.dim
            font.pixelSize: Theme.smallSize
            font.weight: Font.DemiBold
        }
    }
    Rectangle {   // rayon, du centre vers le Soleil
        x: dial.width / 2
        y: dial.height / 2 - height / 2
        width: Math.hypot(sun.dx, sun.dy)
        height: 2
        color: Theme.accent
        opacity: dial.up ? 0.5 : 0.2
        antialiasing: true
        transformOrigin: Item.Left
        rotation: dial.azimuth - 90
    }
    Rectangle {
        id: sun
        /** @brief Écart au centre, vers la droite. */
        readonly property real dx: Math.sin(dial.azimuth * Math.PI / 180) * away
        /** @brief Écart au centre, vers le bas. */
        readonly property real dy: -Math.cos(dial.azimuth * Math.PI / 180) * away
        /** @brief Distance au centre. */
        readonly property real away: Math.max(0, Math.min(1, 1 - dial.elevation / 90)) * dial.reach
        x: dial.width / 2 + dx - width / 2
        y: dial.height / 2 + dy - height / 2
        width: 18
        height: 18
        radius: 9
        color: dial.up ? Theme.accent : Theme.dim
        border.width: 4
        border.color: dial.up ? Qt.darker(Theme.accent, 1.7) : Theme.solid
        scale: area.pressed ? 1.25 : 1
        Behavior on scale { NumberAnimation { duration: Theme.quick } }
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.CrossCursor
        onPressed: mouse => dial.pick(mouse.x, mouse.y)
        onPositionChanged: mouse => { if (pressed) dial.pick(mouse.x, mouse.y); }
    }
    Hint { text: qsTr("Glisse le soleil : l'angle règle l'orientation, la distance au centre l'inclinaison"); visible: area.containsMouse && !area.pressed }
}
