import QtQuick

/** @brief Qualité d'image et moteur graphique. */
Column {
    id: panel
    /** @brief Lien vers le moteur, un objet Backend. */
    required property var app
    /** @brief Réglages du rendu. */
    readonly property var s: app.settings

    spacing: Theme.gap

    Card {
        title: qsTr("Qualité d'image")
        Toggle {
            text: qsTr("Lissage des contours")
            hint: qsTr("Supprime l'effet d'escalier sur les toits, les murs et les crêtes")
            checked: panel.s.lissage
            onToggled: panel.s.lissage = checked
        }
        Toggle {
            text: qsTr("Ombres de contact")
            hint: qsTr("Assombrit le pied des murs, les cours et les rues étroites, en vue proche")
            checked: panel.s.ombres_contact
            onToggled: panel.s.ombres_contact = checked
        }
        Toggle {
            text: qsTr("Netteté")
            hint: qsTr("Renforce le détail déjà présent dans l'image, sans en inventer")
            checked: panel.s.nettete
            onToggled: panel.s.nettete = checked
        }
        ValueSlider { label: qsTr("Force"); enabled: panel.s.nettete; value: panel.s.nettete_force; onMoved: value => panel.s.nettete_force = value }
    }
    Card {
        title: qsTr("Bâtiments")
        Toggle {
            text: qsTr("Photo aérienne sur les toits")
            hint: qsTr("Remplace la teinte arbitraire des toits par la photo affichée au sol, si elle est assez détaillée")
            checked: panel.s.photo_toits
            onToggled: panel.s.photo_toits = checked
        }
        Toggle {
            text: qsTr("Grands monuments et ponts visibles de loin")
            hint: qsTr("Tour Eiffel, Taj Mahal, Golden Gate, Stonehenge... restent affichés quand les bâtiments voisins ne le sont plus")
            checked: panel.s.monuments_lointains
            onToggled: panel.s.monuments_lointains = checked
        }
        Toggle {
            text: qsTr("Vraies photos sur les façades")
            hint: qsTr("De près, cherche des photos libres sur Panoramax et Wikimedia Commons pour habiller les façades et corriger hauteurs et toits. Les coordonnées de la zone affichée sont envoyées au service.")
            checked: panel.s.photo_facades
            onToggled: panel.s.photo_facades = checked
        }
        Toggle {
            text: qsTr("Façades en relief selon le bâtiment et le lieu")
            hint: qsTr("Matériau, fenêtres et teinte choisis d'après l'usage, la date, les matériaux et la région. C'est un aspect plausible, pas un relevé.")
            checked: panel.s.facades_relief
            onToggled: panel.s.facades_relief = checked
        }
    }
    Card {
        title: qsTr("Moteur graphique")
        Choice {   // même ordre que gf::Upscale
            label: qsTr("Taille de rendu")
            hint: qsTr("Taille à laquelle la scène est calculée avant d'être agrandie par DLSS, ou par le cumul temporel d'Estreol Globe 3D si DLSS est absent")
            options: [qsTr("Automatique"), qsTr("Sans cumul d'images"), qsTr("Pleine taille (DLAA)"), qsTr("Qualité (67 %)"), qsTr("Équilibré (58 %)"), qsTr("Performance (50 %)")]
            index: panel.s.taille
            onChosen: index => panel.s.taille = index
        }
        Toggle {
            text: qsTr("Rendu neuronal DLSS 5")
            hint: qsTr("Demande le plugin sl.dlss_nr de NVIDIA. Il invente de la lumière et de la matière : à ne pas utiliser pour analyser une image.")
            enabled: panel.app.neural
            checked: panel.s.dlss5_neuronal
            onToggled: panel.s.dlss5_neuronal = checked
        }
        Note { text: panel.app.device === "" ? qsTr("Démarrage du rendu...") : panel.app.device + "\n" + panel.app.upscaler }
        PushButton { width: parent.width; text: qsTr("Recharger les shaders"); hint: "F5"; onClicked: panel.app.reloadShaders() }
    }
}
