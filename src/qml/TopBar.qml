import QtQuick

/** @brief Barre du haut : nom du programme, recherche et carte graphique. */
Rectangle {
    id: bar
    /** @brief Lien vers le moteur, un objet Backend. */
    required property var app
    /** @brief Émis quand une recherche de lieu part : ses résultats s'affichent dans le panneau des lieux. */
    signal searched()

    /** @brief Place le curseur dans le champ de recherche. */
    function focusSearch() {
        place.forceActiveFocus();
        place.selectAll();
    }
    /** @brief Va aux coordonnées saisies, ou lance la recherche. */
    function start() {
        if (place.text.trim() === "") return;
        if (!app.search(place.text)) searched();
    }

    implicitHeight: 52
    color: Theme.base

    Row {
        id: brand
        x: 16
        anchors.verticalCenter: parent.verticalCenter
        spacing: 9
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            color: Theme.accent
            shape: "M12 3 A9 9 0 1 1 11.99 3 M3 12 L21 12 M12 3 C7 8 7 16 12 21 C17 16 17 8 12 3"
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: "Estreol Globe 3D"
            color: Theme.text
            font.pixelSize: 15
            font.weight: Font.DemiBold
        }
    }
    TextBox {
        id: place
        anchors.verticalCenter: parent.verticalCenter
        x: Math.max(brand.x + brand.width + 20, 400)
        width: Math.max(120, Math.min(560, parent.width - x - buttons.width - 30))
        leftPadding: 36
        placeholderText: qsTr("Rechercher un lieu, une adresse ou des coordonnées GPS (48.8584, 2.2945)")
        hint: qsTr("Le texte est envoyé à nominatim.openstreetmap.org ; des coordonnées sont lues sans réseau")
        onAccepted: bar.start()
        Icon {
            x: 10
            anchors.verticalCenter: parent.verticalCenter
            width: 17
            height: 17
            color: Theme.dim
            shape: "M10.5 4 A6.5 6.5 0 1 1 10.49 4 M15.5 15.5 L20 20"
        }
    }
    Row {
        id: buttons
        anchors.left: place.right
        anchors.leftMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        spacing: 6
        PushButton { primary: true; text: qsTr("Rechercher"); onClicked: bar.start() }
        PushButton { text: "Google Maps"; onClicked: bar.app.openMaps(place.text) }
    }
    Text {
        anchors.right: parent.right
        anchors.rightMargin: 16
        anchors.verticalCenter: parent.verticalCenter
        width: Math.max(0, Math.min(implicitWidth, parent.width - buttons.x - buttons.width - 36))
        visible: width > 80
        text: bar.app.device
        color: Theme.dim
        elide: Text.ElideRight
        font.pixelSize: Theme.smallSize
    }
}
