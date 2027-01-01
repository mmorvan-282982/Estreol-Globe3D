import QtQuick

/**
 * @brief Liste de couches à afficher ou masquer.
 *
 * Un clic sur une ligne montre ses détails. Une liste ordonnée accepte aussi le glisser par la poignée, et donne la transparence de chaque couche.
 */
Column {
    id: list
    /** @brief Couches, un objet LayerModel. */
    required property var layers
    /** @brief Liste ordonnée, avec transparence. */
    property bool ordered: false
    /** @brief Ligne dont les détails sont ouverts, -1 si aucune. */
    property int current: -1

    /**
     * @brief Déplace une ligne et garde ses détails ouverts.
     *
     * @param from ligne de départ
     * @param to ligne d'arrivée
     */
    function shift(from, to) {
        if (to < 0 || to >= rows.count || to === from) return;
        list.layers.move(from, to);
        if (list.current === from) list.current = to;
        else if (list.current >= 0) list.current = -1;
    }
    /**
     * @brief Déplace la ligne tenue par sa poignée, dès que le pointeur dépasse le milieu d'une voisine.
     *
     * @param row ligne tenue
     * @param y hauteur du pointeur dans la liste (pixels)
     */
    function drag(row, y) {
        const before = rows.itemAt(row - 1), after = rows.itemAt(row + 1);
        if (before && y < before.y + before.height / 2) list.shift(row, row - 1);
        else if (after && y > after.y + after.height / 2) list.shift(row, row + 1);
    }

    width: parent ? parent.width : 260
    spacing: 4
    move: Transition { NumberAnimation { properties: "y"; duration: Theme.quick; easing.type: Easing.OutCubic } }

    Repeater {
        id: rows
        model: list.layers
        Rectangle {
            id: row
            required property int index
            required property string name
            required property string note
            required property string warning
            required property string tip
            required property bool shown
            required property int transparency
            /** @brief Détails ouverts. */
            readonly property bool open: list.current === index

            width: list.width
            height: head.height + (open ? details.implicitHeight + 10 : 0)
            radius: 7
            clip: true
            color: open ? Theme.field : hover.containsMouse || grip.pressed ? Qt.lighter(Theme.card, 1.2) : "transparent"

            Item {
                id: head
                width: parent.width
                height: Math.max(36, texts.implicitHeight + 12)
                MouseArea {
                    id: hover
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: list.current = row.open ? -1 : row.index
                }
                Icon {
                    id: handle
                    visible: list.ordered
                    x: 2
                    anchors.verticalCenter: parent.verticalCenter
                    width: list.ordered ? 18 : 0
                    height: 18
                    shape: "M9 6 L9 6.1 M15 6 L15 6.1 M9 12 L9 12.1 M15 12 L15 12.1 M9 18 L9 18.1 M15 18 L15 18.1"
                    color: Theme.dim
                    MouseArea {
                        id: grip
                        anchors.fill: parent
                        anchors.margins: -6
                        preventStealing: true
                        cursorShape: Qt.SizeVerCursor
                        onPositionChanged: mouse => list.drag(row.index, mapToItem(list, mouse.x, mouse.y).y)
                    }
                }
                Column {
                    id: texts
                    anchors.verticalCenter: parent.verticalCenter
                    x: handle.width + 6
                    width: parent.width - x - box.width - 12
                    Text {
                        width: parent.width
                        text: row.name + (row.transparency > 0 ? "  (" + row.transparency + "\u00a0%)" : "")
                        color: row.shown ? Theme.text : Theme.dim
                        font.pixelSize: Theme.fontSize
                        wrapMode: Text.WordWrap
                    }
                    Note { text: row.note; font.pixelSize: Theme.smallSize }
                    Note { text: row.warning !== "" ? "⚠ " + row.warning : ""; color: Theme.danger; font.pixelSize: Theme.smallSize }
                }
                Toggle {
                    id: box
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.right: parent.right
                    anchors.rightMargin: 4
                    width: 36
                    checked: row.shown
                    Accessible.name: row.name
                    onToggled: list.layers.setShown(row.index, checked)
                }
            }
            Column {
                id: details
                visible: row.open
                x: 10
                y: head.height
                width: parent.width - 20
                spacing: 8
                Note { text: row.tip }
                ValueSlider {
                    visible: list.ordered
                    label: qsTr("Transparence")
                    shown: row.transparency + " %"
                    to: 100
                    step: 1
                    value: row.transparency
                    onMoved: value => list.layers.setTransparency(row.index, Math.round(value))
                }
                Row {
                    visible: list.ordered
                    spacing: 6
                    PushButton {
                        width: (details.width - 6) / 2
                        text: qsTr("Monter")
                        shape: "M5 15 L12 8 L19 15"
                        fill: Theme.hover
                        enabled: row.index > 0
                        onClicked: list.shift(row.index, row.index - 1)
                    }
                    PushButton {
                        width: (details.width - 6) / 2
                        text: qsTr("Descendre")
                        shape: "M5 9 L12 16 L19 9"
                        fill: Theme.hover
                        enabled: row.index < rows.count - 1
                        onClicked: list.shift(row.index, row.index + 1)
                    }
                }
            }
        }
    }
}
