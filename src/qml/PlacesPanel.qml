import QtQuick

/** @brief Lieux : résultats de la recherche et vues proposées. */
Column {
    id: panel
    /** @brief Lien vers le moteur, un objet Backend. */
    required property var app

    spacing: Theme.gap

    Card {
        title: qsTr("Résultats")
        visible: panel.app.places.length > 0 || panel.app.searchNote !== ""
        Note { text: panel.app.searchNote }
        Column {
            width: parent.width
            spacing: 6
            Repeater {
                model: panel.app.places
                PushButton {
                    required property int index
                    required property string modelData
                    width: parent.width
                    text: modelData
                    hint: modelData
                    onClicked: panel.app.goToPlace(index)
                }
            }
        }
        Note { text: qsTr("Recherche : Nominatim, © les contributeurs d'OpenStreetMap") }
    }
    Card {
        title: qsTr("Aller à")
        Column {
            width: parent.width
            spacing: 6
            Repeater {
                model: [
                    {name: qsTr("Vue globale"), lat: 30, lon: 5, range: 1.7e7},
                    {name: "Mont Blanc", lat: 45.8326, lon: 6.8652, range: 2.5e4},
                    {name: "Everest", lat: 27.9881, lon: 86.925, range: 4e4},
                    {name: "Grand Canyon", lat: 36.1, lon: -112.1, range: 4e4},
                    {name: "Piton de la Fournaise", lat: -21.244, lon: 55.708, range: 2e4}]
                PushButton {
                    required property var modelData
                    width: parent.width
                    text: modelData.name
                    onClicked: panel.app.flyTo(modelData.lat, modelData.lon, modelData.range)
                }
            }
        }
    }
    Card {
        title: qsTr("Recherche")
        Note { text: qsTr("Le texte est envoyé à nominatim.openstreetmap.org ; des coordonnées sont lues sans réseau") }
    }
    Card {
        title: qsTr("Commandes de la vue")
        Note {
            text: qsTr("Glisser gauche : déplacer\nGlisser droit : orienter la caméra\nGlisser central : tourner autour du point visé\nMolette, + et - : avancer ou reculer\nN : nord en haut\nEspace : vue verticale")
        }
    }
}
