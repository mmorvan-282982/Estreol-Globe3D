import QtQuick
import QtQuick.Controls.Basic

/** @brief Curseur avec son nom et sa valeur. */
Item {
    id: root
    /** @brief Nom du réglage. */
    property string label: ""
    /** @brief Valeur affichée à droite ; par défaut, un pourcentage de la plage. */
    property string shown: Math.round((slider.value - from) / (to - from) * 100) + " %"
    /** @brief Texte de l'infobulle, vide s'il n'y en a pas. */
    property string hint: ""
    /** @brief Plus petite valeur. */
    property real from: 0
    /** @brief Plus grande valeur. */
    property real to: 1
    /** @brief Pas ; 0 pour une valeur continue. */
    property real step: 0
    /** @brief Valeur du réglage, à relier à sa source. */
    property real value: 0
    /**
     * @brief Émis pendant que l'utilisateur déplace le curseur.
     *
     * @param value nouvelle valeur
     */
    signal moved(real value)

    width: parent ? parent.width : 200
    implicitHeight: name.height + slider.height
    opacity: enabled ? 1 : 0.45

    Text {
        id: name
        width: parent.width - number.width - 8
        text: root.label
        color: Theme.text
        elide: Text.ElideRight
        font.pixelSize: Theme.fontSize
    }
    Text {
        id: number
        anchors.right: parent.right
        text: root.shown
        color: Theme.dim
        font.pixelSize: Theme.fontSize
    }
    Slider {
        id: slider
        anchors.top: name.bottom
        width: parent.width
        height: 24
        padding: 0
        from: root.from
        to: root.to
        stepSize: root.step
        value: root.value
        Accessible.name: root.label
        onMoved: root.moved(value)
        background: Rectangle {
            x: 0
            y: (slider.height - height) / 2
            width: slider.width
            height: 4
            radius: 2
            color: Theme.field
            Rectangle {
                width: 8 + slider.visualPosition * (parent.width - 16)
                height: parent.height
                radius: 2
                color: Theme.accent
            }
        }
        handle: Rectangle {
            x: slider.visualPosition * (slider.width - width)
            y: (slider.height - height) / 2
            implicitWidth: 16
            implicitHeight: 16
            radius: 8
            color: Theme.accent
            border.width: 3
            border.color: Theme.solid
            scale: slider.pressed || slider.hovered || slider.visualFocus ? 1.25 : 1
            Behavior on scale { NumberAnimation { duration: Theme.quick } }
        }
        Hint { text: root.hint; visible: slider.hovered && !slider.pressed && root.hint !== "" }
    }
}
