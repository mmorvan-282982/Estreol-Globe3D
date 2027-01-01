import QtQuick
import QtQuick.Controls.Basic

/**
 * @brief Cadre du panneau ouvert : titre, bouton de fermeture et contenu défilant.
 *
 * Le contenu apparaît en fondu. La largeur n'est pas animée : la fenêtre qui le porte devrait alors changer de taille à chaque étape.
 */
Rectangle {
    id: host
    /** @brief Titre du panneau. */
    property string title: ""
    /** @brief Contenu, recréé à chaque ouverture. */
    property Component content: null
    /** @brief Émis par le bouton de fermeture. */
    signal closed()

    implicitWidth: 312
    color: Theme.surface
    onContentChanged: { flick.contentY = 0; appear.restart(); }

    Text {
        x: 16
        width: parent.width - 60
        height: 48
        verticalAlignment: Text.AlignVCenter
        text: host.title
        color: Theme.text
        elide: Text.ElideRight
        font.pixelSize: 17
        font.weight: Font.DemiBold
    }
    PushButton {
        anchors.right: parent.right
        anchors.rightMargin: 10
        y: 8
        width: 32
        height: 32
        fill: "transparent"
        shape: "M6 6 L18 18 M18 6 L6 18"
        Accessible.name: qsTr("Fermer le panneau")
        onClicked: host.closed()
    }
    Flickable {
        id: flick
        anchors.fill: parent
        anchors.topMargin: 48
        contentWidth: width
        contentHeight: loader.height + 24
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollBar.vertical: ScrollBar { policy: flick.contentHeight > flick.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }
        Loader {
            id: loader
            x: 12
            width: flick.width - 26
            sourceComponent: host.content
        }
    }
    ParallelAnimation {
        id: appear
        NumberAnimation { target: loader; property: "opacity"; from: 0; to: 1; duration: 180 }
        NumberAnimation { target: loader; property: "y"; from: 14; to: 0; duration: 180; easing.type: Easing.OutCubic }
    }
}
