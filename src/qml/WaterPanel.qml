import QtQuick

/** @brief Eau : vagues, vent, écume et limpidité. */
Column {
    id: panel
    /** @brief Lien vers le moteur, un objet Backend. */
    required property var app
    /** @brief Réglages du rendu. */
    readonly property var s: app.settings

    spacing: Theme.gap

    Card {
        title: qsTr("Vagues")
        ValueSlider {
            label: qsTr("Hauteur")
            shown: value.toFixed(1) + " m"
            to: 12
            value: panel.s.vagues_hauteur
            onMoved: value => panel.s.vagues_hauteur = value
        }
        Note { text: qsTr("Mer %1").arg(panel.app.seaState(panel.s.vagues_hauteur)) }
        Toggle {
            text: qsTr("Même rendu à tout zoom")
            hint: qsTr("Les vagues grandissent avec l'altitude pour rester visibles ; sinon, elles gardent leur taille réelle")
            checked: panel.s.vagues_tout_zoom
            onToggled: panel.s.vagues_tout_zoom = checked
        }
        ValueSlider {
            label: qsTr("Vent")
            hint: qsTr("Direction d'où vient le vent, comptée depuis le nord vers l'est")
            shown: Math.round(value) + "°"
            to: 360
            value: panel.s.vent_direction
            onMoved: value => panel.s.vent_direction = value
        }
    }
    Card {
        title: qsTr("Aspect")
        ValueSlider { label: qsTr("Écume"); to: 2; value: panel.s.ecume; onMoved: value => panel.s.ecume = value }
        ValueSlider { label: qsTr("Limpidité"); from: 3; to: 60; value: panel.s.limpidite; onMoved: value => panel.s.limpidite = value }
    }
}
