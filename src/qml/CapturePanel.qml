import QtQuick
import QtQuick.Dialogs

/** @brief Capture vidéo : dossier, format, cadence et enregistrement. */
Column {
    id: panel
    /** @brief Lien vers le moteur, un objet Backend. */
    required property var app
    /** @brief Réglages de la capture, un objet CaptureControl. */
    readonly property var capture: app.capture

    spacing: Theme.gap

    Card {
        PushButton {
            width: parent.width
            height: 42
            text: panel.capture.recording ? qsTr("Arrêter") + "  " + panel.clock(panel.capture.seconds)
                : panel.capture.busy ? qsTr("Finalisation...") : qsTr("Enregistrer (F9)")
            shape: panel.capture.recording ? "M7 7 L17 7 L17 17 L7 17 Z" : "M12 7 A5 5 0 1 1 11.99 7 Z"
            fill: panel.capture.recording ? Theme.danger : Theme.accent
            ink: Theme.contrast
            enabled: panel.capture.recording || !panel.capture.busy
            onClicked: panel.capture.toggle()
        }
        Note { text: panel.capture.result }
    }
    Card {
        title: qsTr("Dossier d'enregistrement")
        TextBox {
            enabled: !panel.capture.busy
            text: panel.capture.directory
            onEditingFinished: {
                if (text !== panel.capture.directory) panel.capture.directory = text;
                text = Qt.binding(() => panel.capture.directory);   // la saisie avait remplacé le lien
            }
        }
        Row {
            width: parent.width
            spacing: 6
            PushButton { width: (parent.width - 6) / 2; text: qsTr("Choisir..."); enabled: !panel.capture.busy; onClicked: folder.open() }
            PushButton { width: (parent.width - 6) / 2; text: qsTr("Ouvrir"); onClicked: panel.capture.openDirectory() }
        }
    }
    Card {
        title: qsTr("Format")
        Choice {   // même ordre que VideoRecorder::Format
            enabled: !panel.capture.busy
            options: [qsTr("AVI (intégré)"), qsTr("MP4 H.264"), qsTr("MP4 H.264, carte NVIDIA")]
            usable: panel.capture.ffmpeg ? 3 : 1
            index: panel.capture.format
            onChosen: index => panel.capture.format = index
        }
        Note { text: panel.capture.ffmpeg ? "" : qsTr("MP4 : installe ffmpeg et ajoute-le au PATH pour activer ce format.") }
        Choice {
            enabled: !panel.capture.busy
            options: [qsTr("30 img/s"), qsTr("60 img/s")]
            index: panel.capture.fps === 60 ? 1 : 0
            onChosen: index => panel.capture.fps = index === 1 ? 60 : 30
        }
    }

    /**
     * @brief Écrit une durée en minutes et secondes.
     *
     * @param seconds durée (s)
     * @return la durée, mm:ss
     */
    function clock(seconds) { return String(Math.floor(seconds / 60)).padStart(2, "0") + ":" + String(seconds % 60).padStart(2, "0"); }

    FolderDialog {
        id: folder
        title: qsTr("Dossier d'enregistrement")
        onAccepted: panel.capture.chooseDirectory(selectedFolder)
    }
}
