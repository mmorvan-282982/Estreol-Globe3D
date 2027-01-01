import QtQuick

/** @brief Ombrage : ombres, exposition et effets de lumière. */
Column {
    id: panel
    /** @brief Lien vers le moteur, un objet Backend. */
    required property var app
    /** @brief Réglages du rendu. */
    readonly property var s: app.settings

    spacing: Theme.gap

    Card {
        title: qsTr("Ombres")
        Toggle { text: qsTr("Ombres portées"); checked: panel.s.ombres; onToggled: panel.s.ombres = checked }
        ValueSlider { label: qsTr("Intensité"); enabled: panel.s.ombres; value: panel.s.ombres_intensite; onMoved: value => panel.s.ombres_intensite = value }
        ValueSlider { label: qsTr("Flou"); enabled: panel.s.ombres; from: 0.5; to: 6; value: panel.s.ombres_flou; onMoved: value => panel.s.ombres_flou = value }
    }
    Card {
        title: qsTr("Relief et exposition")
        ValueSlider { label: qsTr("Pentes"); to: 4; value: panel.s.pentes; onMoved: value => panel.s.pentes = value }
        ValueSlider { label: qsTr("Creux"); value: panel.s.creux; onMoved: value => panel.s.creux = value }
        ValueSlider { label: qsTr("Exposition"); from: 1; to: 12; shown: value.toFixed(1); value: panel.s.exposition; onMoved: value => panel.s.exposition = value }
    }
    Card {
        title: qsTr("Lumière avancée")
        ValueSlider {
            label: qsTr("Rebonds")
            hint: qsTr("Lumière renvoyée par les façades, les rues et les pelouses voisines")
            value: panel.s.lumiere_indirecte
            onMoved: value => panel.s.lumiere_indirecte = value
        }
        ValueSlider {
            label: qsTr("Brume et rayons")
            hint: qsTr("Air trouble près du sol, où l'ombre des arbres et des immeubles découpe des rayons")
            value: panel.s.brume
            onMoved: value => panel.s.brume = value
        }
        ValueSlider {
            label: qsTr("Reflets")
            hint: qsTr("Reflet des arbres et des bâtiments dans l'eau, les vitres et les flaques")
            value: panel.s.reflets
            onMoved: value => panel.s.reflets = value
        }
        ValueSlider {
            label: qsTr("Éclat")
            hint: qsTr("Halo autour des points très clairs : Soleil sur l'eau, fenêtres la nuit")
            value: panel.s.eclat
            onMoved: value => panel.s.eclat = value
        }
        ValueSlider {
            label: qsTr("Sol mouillé")
            hint: qsTr("Rues sombres et flaques, comme après la pluie. Ne suit pas la météo réelle.")
            value: panel.s.sol_mouille
            onMoved: value => panel.s.sol_mouille = value
        }
        ValueSlider {
            label: qsTr("Grain du sol")
            hint: qsTr("De près, ajoute à la photo un grain d'herbe, de terre ou de bitume, déduit de sa couleur")
            value: panel.s.grain_sol
            onMoved: value => panel.s.grain_sol = value
        }
        ValueSlider {
            label: qsTr("Fenêtres la nuit")
            hint: qsTr("Une partie des fenêtres s'éclaire après le coucher du Soleil")
            value: panel.s.fenetres_nuit
            onMoved: value => panel.s.fenetres_nuit = value
        }
    }
}
