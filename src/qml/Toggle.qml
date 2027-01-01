import QtQuick
import QtQuick.Controls.Basic

/** @brief Interrupteur précédé de son texte, sur toute la largeur. */
Switch {
    id: toggle
    /** @brief Texte de l'infobulle, vide s'il n'y en a pas. */
    property string hint: ""

    width: parent ? parent.width : implicitWidth
    padding: 0
    topPadding: 4
    bottomPadding: 4
    opacity: enabled ? 1 : 0.45
    Accessible.name: text

    contentItem: Text {
        text: toggle.text
        rightPadding: 46
        color: Theme.text
        font.pixelSize: Theme.fontSize
        wrapMode: Text.WordWrap
        verticalAlignment: Text.AlignVCenter
    }
    indicator: Rectangle {
        implicitWidth: 36
        implicitHeight: 20
        x: toggle.width - width
        y: (toggle.height - height) / 2
        radius: 10
        color: toggle.checked ? Theme.accent : Theme.field
        border.width: toggle.visualFocus ? 2 : 1
        border.color: toggle.visualFocus ? Theme.text : toggle.checked ? Theme.accent : Theme.hover
        Behavior on color { ColorAnimation { duration: Theme.quick } }
        Rectangle {
            x: toggle.checked ? parent.width - width - 3 : 3
            anchors.verticalCenter: parent.verticalCenter
            width: 14
            height: 14
            radius: 7
            color: toggle.checked ? Theme.contrast : Theme.dim
            Behavior on x { NumberAnimation { duration: Theme.quick; easing.type: Easing.OutCubic } }
        }
    }

    Hint { text: toggle.hint; visible: toggle.hovered && toggle.hint !== "" }
}
