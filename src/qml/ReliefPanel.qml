import QtQuick

/** @brief Relief : géométrie, teintes d'altitude et analyses. */
Column {
    id: panel
    /** @brief Lien vers le moteur, un objet Backend. */
    required property var app
    /** @brief Réglages du rendu. */
    readonly property var s: app.settings
    /** @brief Résultat du dernier calage des altitudes. */
    property string fitted: ""

    /**
     * @brief Change l'altitude basse de l'échelle, en gardant la haute au-dessus.
     *
     * @param value altitude (m)
     */
    function setLow(value) {
        if (value >= s.altitude_max) s.altitude_max = value + 1;
        s.altitude_min = value;
    }
    /**
     * @brief Change l'altitude haute de l'échelle, en gardant la basse en dessous.
     *
     * @param value altitude (m)
     */
    function setHigh(value) {
        if (value <= s.altitude_min) s.altitude_min = value - 1;
        s.altitude_max = value;
    }

    spacing: Theme.gap

    Card {
        title: qsTr("Relief")
        ValueSlider { label: qsTr("Exagération"); from: 1; to: 5; shown: "× " + value.toFixed(1); value: panel.s.exageration; onMoved: value => panel.s.exageration = value }
        Toggle {
            text: qsTr("Calcul CUDA")
            hint: qsTr("Calcule le relief sur une carte graphique NVIDIA compatible.")
            enabled: panel.app.hasCuda
            checked: panel.app.cuda
            onToggled: panel.app.cuda = checked
        }
    }
    Card {
        title: qsTr("Élévation")
        ValueSlider { label: qsTr("Intensité des teintes"); value: panel.s.teintes_altitude; onMoved: value => panel.s.teintes_altitude = value }
        Choice {
            label: qsTr("Palette")
            options: [qsTr("Relief classique"), "Viridis", qsTr("Niveaux de gris"), "Inferno"]
            index: panel.s.palette_altitude
            onChosen: index => {
                panel.s.palette_altitude = index;
                if (panel.s.teintes_altitude === 0) panel.s.teintes_altitude = 1;   // sinon, le choix resterait invisible
            }
        }
        ValueSlider {
            label: qsTr("Minimum")
            shown: Math.round(value) + " m"
            from: -12000
            to: 9999
            step: 1
            value: panel.s.altitude_min
            onMoved: value => panel.setLow(Math.round(value))
        }
        ValueSlider {
            label: qsTr("Maximum")
            shown: Math.round(value) + " m"
            from: -11999
            to: 10000
            step: 1
            value: panel.s.altitude_max
            onMoved: value => panel.setHigh(Math.round(value))
        }
        PushButton { width: parent.width; text: qsTr("Caler sur la vue actuelle"); onClicked: panel.fitted = panel.app.fitElevation() }
        Note { text: panel.fitted }
    }
    Card {
        title: qsTr("Analyse du relief")
        ValueSlider { label: qsTr("Carte des pentes"); value: panel.s.carte_pentes; onMoved: value => panel.s.carte_pentes = value }
        ValueSlider { label: qsTr("Courbes de niveau"); value: panel.s.courbes; onMoved: value => panel.s.courbes = value }
        ValueSlider {
            label: qsTr("Équidistance")
            shown: Math.round(value) + " m"
            from: 10
            to: 500
            step: 5
            value: panel.s.equidistance
            onMoved: value => panel.s.equidistance = value
        }
        Toggle { text: qsTr("Fil de fer"); checked: panel.s.fil_de_fer; onToggled: panel.s.fil_de_fer = checked }
    }
}
