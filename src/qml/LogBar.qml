import QtQuick
import QtQuick.Controls.Basic

/** @brief Barre du bas : état de la vue et des téléchargements, avec un journal dépliant. */
Rectangle {
    id: log
    /** @brief Lien vers le moteur, un objet Backend. */
    required property var app
    /** @brief Journal déplié. */
    property bool open: false

    implicitHeight: 54 + (open ? 150 : 0)
    color: Theme.base

    MouseArea {
        width: parent.width
        height: 54
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: log.open = !log.open
        Icon {
            id: arrow
            x: 14
            y: 8
            width: 14
            height: 14
            color: parent.containsMouse ? Theme.text : Theme.dim
            shape: "M5 15 L12 8 L19 15"
            rotation: log.open ? 180 : 0
            Behavior on rotation { NumberAnimation { duration: Theme.quick } }
        }
        Text {
            id: name
            x: 36
            y: 7
            text: qsTr("Journal")
            color: Theme.text
            font.pixelSize: Theme.smallSize + 1
            font.weight: Font.DemiBold
        }
        Text {
            anchors.left: name.right
            anchors.leftMargin: 14
            anchors.right: progress.left
            anchors.rightMargin: 14
            y: 7
            text: log.app.downloadText
            color: Theme.text
            elide: Text.ElideRight
            font.pixelSize: Theme.smallSize + 1
        }
        Meter {
            id: progress
            anchors.right: parent.right
            anchors.rightMargin: 16
            y: 12
            width: 140
            level: log.app.downloadPercent / 100
        }
        Text {
            x: 36
            y: 29
            width: parent.width - 52
            text: log.app.status
            color: Theme.dim
            elide: Text.ElideRight
            font.pixelSize: Theme.smallSize + 1
        }
    }
    Flickable {
        id: flick
        visible: log.open
        x: 36
        y: 54
        width: parent.width - 52
        height: 142
        contentHeight: details.height
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollBar.vertical: ScrollBar {}
        Column {
            id: details
            width: parent.width - 14
            spacing: 10
            Note { text: log.app.downloadDetails; color: Theme.text }
            Note { text: log.app.credits === "" ? "" : qsTr("Sources des données :\n") + log.app.credits }
        }
    }
}
