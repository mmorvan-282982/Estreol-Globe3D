import QtQuick
import QtQuick.Controls.Basic

/** @brief Liste déroulante, avec un nom facultatif au-dessus. */
Item {
    id: root
    /** @brief Nom du réglage. */
    property string label: ""
    /** @brief Texte de l'infobulle, vide s'il n'y en a pas. */
    property string hint: ""
    /** @brief Textes proposés. */
    property var options: []
    /** @brief Rang du choix, à relier à sa source. */
    property int index: 0
    /** @brief Nombre de choix utilisables, à partir du premier ; les suivants sont grisés. */
    property int usable: options.length
    /**
     * @brief Émis quand l'utilisateur choisit.
     *
     * @param index rang du choix
     */
    signal chosen(int index)
    /** @brief Remet la liste sur le choix en vigueur, par exemple après un refus. */
    function reset() { box.currentIndex = root.index; }

    width: parent ? parent.width : 200
    implicitHeight: (label !== "" ? name.height + 5 : 0) + box.height
    opacity: enabled ? 1 : 0.45
    onIndexChanged: reset()

    Text {
        id: name
        visible: root.label !== ""
        width: parent.width
        text: root.label
        color: Theme.text
        elide: Text.ElideRight
        font.pixelSize: Theme.fontSize
    }
    ComboBox {
        id: box
        anchors.bottom: parent.bottom
        width: parent.width
        height: 34
        model: root.options
        Accessible.name: root.label
        onModelChanged: Qt.callLater(root.reset)   // changer la liste, même pour la traduire, la ramène au premier choix
        Component.onCompleted: root.reset()
        onActivated: root.chosen(currentIndex)
        contentItem: Text {
            leftPadding: 10
            rightPadding: 30
            text: box.displayText
            color: Theme.text
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
            font.pixelSize: Theme.fontSize
        }
        indicator: Icon {
            x: box.width - width - 9
            y: (box.height - height) / 2
            width: 14
            height: 14
            shape: "M5 9 L12 16 L19 9"
            color: Theme.dim
        }
        background: Rectangle {
            radius: 7
            color: box.hovered ? Theme.hover : Theme.field
            border.width: box.visualFocus ? 2 : 0
            border.color: Theme.accent
        }
        delegate: ItemDelegate {
            id: line
            required property int index
            required property string modelData
            width: box.width
            height: 32
            enabled: index < root.usable
            highlighted: box.highlightedIndex === index
            contentItem: Text {
                text: line.modelData
                color: line.index === box.currentIndex ? Theme.accent : Theme.text
                opacity: line.enabled ? 1 : 0.4
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
                font.pixelSize: Theme.fontSize
            }
            background: Rectangle { color: line.highlighted ? Theme.hover : "transparent"; radius: 5 }
        }
        popup: Popup {
            y: box.height + 4
            width: box.width
            height: Math.min(contentItem.implicitHeight + 8, 260)
            padding: 4
            contentItem: ListView {
                clip: true
                implicitHeight: contentHeight
                model: box.popup.visible ? box.delegateModel : null
                currentIndex: box.highlightedIndex
            }
            background: Rectangle { color: Theme.solid; border.color: Theme.line; radius: 8 }
        }
        Hint { text: root.hint; visible: box.hovered && !box.popup.visible && root.hint !== "" }
    }
}
