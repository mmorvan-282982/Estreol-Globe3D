import QtQuick
import QtQuick.Controls.Basic

/** @brief Bouton à texte, avec une icône facultative. */
Button {
    id: button
    /** @brief Texte de l'infobulle, vide s'il n'y en a pas. */
    property string hint: ""
    /** @brief Chemin SVG de l'icône, vide s'il n'y en a pas. */
    property string shape: ""
    /** @brief Action principale : fond de la couleur d'accent. */
    property bool primary: false
    /** @brief Couleur de fond au repos. */
    property color fill: primary ? Theme.accent : Theme.field
    /** @brief Couleur du texte et de l'icône. */
    property color ink: primary ? Theme.contrast : Theme.text

    implicitHeight: 34
    implicitWidth: (shape !== "" ? 17 : 0) + (text !== "" ? label.implicitWidth : 0) + (shape !== "" && text !== "" ? 7 : 0) + 24
    opacity: enabled ? 1 : 0.45
    Accessible.name: text

    contentItem: Item {
        Row {
            id: row
            anchors.centerIn: parent
            spacing: 7
            Icon {
                visible: button.shape !== ""
                width: 17
                height: 17
                anchors.verticalCenter: parent.verticalCenter
                shape: button.shape
                color: button.ink
            }
            Text {
                id: label
                visible: button.text !== ""
                width: Math.min(implicitWidth, button.width - (button.shape !== "" ? 46 : 16))
                anchors.verticalCenter: parent.verticalCenter
                text: button.text
                color: button.ink
                elide: Text.ElideRight
                font.pixelSize: Theme.fontSize
                font.weight: button.primary ? Font.DemiBold : Font.Normal
            }
        }
    }
    background: Rectangle {
        radius: 7
        color: !button.hovered || button.down ? button.fill : button.fill.a < 1 ? Theme.hover : Qt.lighter(button.fill, 1.08)
        border.width: button.visualFocus ? 2 : 0
        border.color: Theme.accent
        Behavior on color { ColorAnimation { duration: Theme.quick } }
    }

    Hint { text: button.hint; visible: button.hovered && button.hint !== "" }
}
