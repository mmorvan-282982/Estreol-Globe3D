import QtQuick
import QtQuick.Controls.Basic

/** @brief Champ de saisie. */
TextField {
    id: field
    /** @brief Texte de l'infobulle, vide s'il n'y en a pas. */
    property string hint: ""

    width: parent ? parent.width : implicitWidth
    height: 34
    leftPadding: 10
    rightPadding: 10
    color: Theme.text
    placeholderTextColor: Theme.dim
    selectionColor: Theme.accent
    selectedTextColor: Theme.contrast
    selectByMouse: true
    font.pixelSize: Theme.fontSize
    opacity: enabled ? 1 : 0.45
    verticalAlignment: TextInput.AlignVCenter
    background: Rectangle {
        radius: 7
        color: Theme.field
        border.width: field.activeFocus ? 2 : 0
        border.color: Theme.accent
    }

    Hint { text: field.hint; visible: field.hovered && !field.activeFocus && field.hint !== "" }
}
