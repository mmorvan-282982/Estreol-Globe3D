import QtQuick

/**
 * @brief Carte titrée qui empile ses éléments.
 *
 * Un clic sur le titre la replie. Les éléments déclarés à l'intérieur prennent toute sa largeur.
 */
Rectangle {
    id: card
    /** @brief Titre ; sans titre, la carte ne se replie pas. */
    property string title: ""
    /** @brief Carte dépliée. */
    property bool open: true
    /** @brief Éléments de la carte. */
    default property alias content: body.data

    width: parent ? parent.width : 280
    implicitHeight: (title !== "" ? header.height : 12) + (open ? body.implicitHeight + 14 : 0)
    radius: Theme.radius
    color: Theme.card
    clip: true
    Behavior on implicitHeight { NumberAnimation { duration: Theme.quick; easing.type: Easing.OutCubic } }

    Item {
        id: header
        visible: card.title !== ""
        width: parent.width
        height: 40
        Text {
            anchors.verticalCenter: parent.verticalCenter
            x: 14
            width: parent.width - 48
            text: card.title
            color: Theme.text
            elide: Text.ElideRight
            font.pixelSize: Theme.fontSize
            font.weight: Font.DemiBold
        }
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: parent.right
            anchors.rightMargin: 12
            width: 14
            height: 14
            shape: "M5 9 L12 16 L19 9"
            color: Theme.dim
            rotation: card.open ? 180 : 0
            Behavior on rotation { NumberAnimation { duration: Theme.quick } }
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            onClicked: card.open = !card.open
        }
    }
    Column {
        id: body
        x: 14
        y: card.title !== "" ? header.height : 12
        width: parent.width - 28
        spacing: Theme.gap
        enabled: card.open
    }
}
