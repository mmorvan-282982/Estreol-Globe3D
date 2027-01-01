import QtQuick

/** @brief Barre verticale des panneaux : une icône et un nom par panneau. */
Rectangle {
    id: rail
    /** @brief Panneaux, dans l'ordre : @c key, @c title et @c shape. */
    property var entries: []
    /** @brief Clé du panneau ouvert, vide si aucun ne l'est. */
    property string current: ""
    /**
     * @brief Émis quand l'utilisateur clique sur un panneau.
     *
     * @param key clé du panneau
     */
    signal picked(string key)

    implicitWidth: 76
    color: Theme.base

    Flickable {
        anchors.fill: parent
        contentHeight: column.height
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        Column {
            id: column
            width: parent.width
            topPadding: 6
            bottomPadding: 6
            spacing: 2
            Repeater {
                model: rail.entries
                Item {
                    id: entry
                    required property var modelData
                    /** @brief Ce panneau est ouvert. */
                    readonly property bool active: rail.current === modelData.key
                    width: rail.width
                    height: 54
                    activeFocusOnTab: true
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData.title
                    Accessible.onPressAction: rail.picked(modelData.key)
                    Keys.onReturnPressed: rail.picked(modelData.key)
                    Keys.onSpacePressed: rail.picked(modelData.key)
                    Rectangle {
                        anchors.fill: parent
                        anchors.leftMargin: 6
                        anchors.rightMargin: 6
                        radius: 9
                        color: entry.active ? Theme.card : area.containsMouse || entry.activeFocus ? Theme.surface : "transparent"
                        Behavior on color { ColorAnimation { duration: Theme.quick } }
                    }
                    Rectangle {
                        x: 0
                        anchors.verticalCenter: parent.verticalCenter
                        width: 3
                        height: entry.active ? 26 : 0
                        radius: 1.5
                        color: Theme.accent
                        Behavior on height { NumberAnimation { duration: Theme.quick } }
                    }
                    Icon {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 9
                        shape: entry.modelData.shape
                        color: entry.active ? Theme.accent : Theme.dim
                    }
                    Text {
                        y: 35
                        width: parent.width - 12
                        x: 6
                        horizontalAlignment: Text.AlignHCenter
                        text: entry.modelData.title
                        color: entry.active ? Theme.text : Theme.dim
                        elide: Text.ElideRight
                        font.pixelSize: 10
                    }
                    MouseArea {
                        id: area
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: rail.picked(entry.modelData.key)
                    }
                }
            }
        }
    }
}
