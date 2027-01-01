import QtQuick
import QtQuick.Dialogs

/** @brief Données : catalogue, images, relief, bâtiments et fichiers locaux. */
Column {
    id: panel
    /** @brief Lien vers le moteur, un objet Backend. */
    required property var app
    /** @brief Vrai si le choix de fichiers ouvert concerne un relief. */
    property bool forRelief: false

    spacing: Theme.gap

    Card {
        title: qsTr("Images")
        Note { text: qsTr("La première couche est au-dessus. Glisse la poignée pour changer l'ordre ; clique sur un nom pour ses détails.") }
        Toggle {
            text: qsTr("Meilleure résolution automatique")
            hint: qsTr("À chaque endroit, la photo du sol la plus fine parmi les couches cochées passe devant. Décoché : seul l'ordre de la liste compte.")
            checked: panel.app.settings.meilleure_couche
            onToggled: panel.app.settings.meilleure_couche = checked
        }
        LayerList { layers: panel.app.imagery; ordered: true }
        Note { text: panel.app.imagery.summary }
        PushButton {
            width: parent.width
            text: qsTr("Ajouter une image...")
            shape: "M12 5 L12 19 M5 12 L19 12"
            onClicked: { panel.forRelief = false; files.open(); }
        }
    }
    Card {
        title: qsTr("Relief et ciel")
        Note { text: qsTr("Un seul relief à la fois ; sans relief coché, le globe est lisse.") }
        LayerList { layers: panel.app.relief }
        Toggle {
            text: qsTr("Étoiles")
            checked: panel.app.settings.etoiles
            onToggled: panel.app.settings.etoiles = checked
        }
        Toggle {
            text: qsTr("Atmosphère")
            checked: panel.app.settings.atmosphere
            onToggled: panel.app.settings.atmosphere = checked
        }
        PushButton {
            width: parent.width
            text: qsTr("Ajouter un relief...")
            shape: "M12 5 L12 19 M5 12 L19 12"
            onClicked: { panel.forRelief = true; files.open(); }
        }
    }
    Card {
        title: qsTr("Bâtiments 3D, végétation et relief fin")
        Note { text: qsTr("Ces données ne sont téléchargées et affichées qu'à partir du zoom indiqué") }
        LayerList { layers: panel.app.structures }
    }
    Card {
        title: qsTr("Catalogue")
        PushButton {
            width: parent.width
            text: qsTr("Ouvrir un catalogue de couches...")
            onClicked: catalog.open()
        }
        PushButton {
            width: parent.width
            text: qsTr("Revenir au catalogue d'origine")
            onClicked: panel.app.restoreCatalog()
        }
    }

    FileDialog {
        id: files
        title: panel.forRelief ? qsTr("Relief local") : qsTr("Imagerie locale")
        fileMode: FileDialog.OpenFiles
        nameFilters: panel.app.rasterFilters
        onAccepted: panel.app.addLocal(panel.forRelief, selectedFiles)
    }
    FileDialog {
        id: catalog
        title: qsTr("Catalogue")
        currentFolder: panel.app.catalogFolder
        nameFilters: [qsTr("JSON (*.json)")]
        onAccepted: panel.app.openCatalogFile(selectedFile)
    }
}
