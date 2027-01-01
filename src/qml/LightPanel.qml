import QtQuick

/** @brief Lumière : position du Soleil, libre ou réelle. */
Column {
    id: panel
    /** @brief Lien vers le moteur, un objet Backend. */
    required property var app
    /** @brief Réglages de la lumière, un objet LightControl. */
    readonly property var light: app.light

    spacing: Theme.gap

    Card {
        title: qsTr("Position du Soleil")
        LightDial {
            anchors.horizontalCenter: parent.horizontalCenter
            azimuth: panel.light.azimuth
            elevation: panel.light.elevation
            onPicked: (azimuth, elevation) => panel.light.place(azimuth, elevation)
        }
        ValueSlider {
            label: qsTr("Orientation")
            shown: Math.round(value) % 360 + "°"
            to: 359
            step: 1
            value: panel.light.azimuth
            onMoved: value => panel.light.place(value, panel.light.elevation)
        }
        ValueSlider {
            label: qsTr("Inclinaison")
            shown: Math.round(value) + "°"
            from: -15
            to: 90
            step: 1
            value: panel.light.elevation
            onMoved: value => panel.light.place(panel.light.azimuth, value)
        }
        Toggle {
            text: qsTr("Tourne avec la caméra")
            hint: qsTr("L'orientation est comptée depuis le haut de l'écran au lieu du nord")
            checked: panel.light.followCamera
            onToggled: panel.light.followCamera = checked
        }
    }
    Card {
        title: qsTr("Soleil réel")
        Toggle {
            text: qsTr("Suivre la date et l'heure UTC")
            checked: panel.light.realSun
            onToggled: panel.light.realSun = checked
        }
        Row {
            visible: panel.light.realSun
            width: parent.width
            spacing: 6
            PushButton { width: 34; shape: "M15 5 L8 12 L15 19"; Accessible.name: qsTr("Jour précédent"); onClicked: panel.light.addDays(-1) }
            TextBox {
                width: parent.width - 80
                horizontalAlignment: TextInput.AlignHCenter
                hint: qsTr("Date UTC, jj/mm/aaaa")
                text: panel.light.date
                onEditingFinished: {
                    panel.light.date = text;
                    text = Qt.binding(() => panel.light.date);   // la saisie avait remplacé le lien
                }
            }
            PushButton { width: 34; shape: "M9 5 L16 12 L9 19"; Accessible.name: qsTr("Jour suivant"); onClicked: panel.light.addDays(1) }
        }
        ValueSlider {
            visible: panel.light.realSun
            label: qsTr("Heure UTC")
            shown: String(Math.floor(value / 60)).padStart(2, "0") + ":" + String(value % 60).padStart(2, "0")
            to: 1439
            step: 1
            value: panel.light.minutes
            onMoved: value => panel.light.minutes = Math.round(value)
        }
    }
}
