import QtQuick

/** @brief Végétation : vent, densité et distance d'affichage. */
Column {
    id: panel
    /** @brief Lien vers le moteur, un objet Backend. */
    required property var app
    /** @brief Réglages du rendu. */
    readonly property var s: app.settings

    spacing: Theme.gap

    Card {
        title: qsTr("Végétation")
        ValueSlider {
            label: qsTr("Vent")
            hint: qsTr("Force du vent dans les arbres. À 0, ils sont immobiles et l'image n'est plus recalculée en continu.")
            value: panel.s.vent_force
            onMoved: value => panel.s.vent_force = value
        }
        ValueSlider {
            label: qsTr("Densité")
            hint: qsTr("Part des arbres dessinés : à baisser si l'affichage ralentit")
            value: panel.s.arbres_densite
            onMoved: value => panel.s.arbres_densite = value
        }
        ValueSlider {
            label: qsTr("Herbe et champs")
            hint: qsTr("Distance jusqu'à laquelle l'herbe et les cultures sont dessinées en volume (m). À 0, seule la photo reste.")
            shown: Math.round(value) + " m"
            to: 600
            value: panel.s.champs_distance
            onMoved: value => panel.s.champs_distance = value
        }
    }
    Card {
        title: qsTr("LOD végétal avancé")
        Toggle {
            text: qsTr("Regrouper les arbres et cultures lointains")
            hint: qsTr("Regroupe les formes végétales les plus simples dans des cellules spatiales de 24 m lorsqu'elles occupent au plus 16 pixels. Réduit les instances au loin ; le rendu actuel reste inchangé par défaut.")
            checked: panel.s.vegetation_clusters
            onToggled: panel.s.vegetation_clusters = checked
        }
    }
}
