import QtQuick

/** @brief Paramètres : langue et tailles des caches. */
Column {
    id: panel
    /** @brief Lien vers le moteur, un objet Backend. */
    required property var app
    /** @brief Caches, un objet CacheControl. */
    readonly property var cache: app.cache
    /** @brief Tailles proposées pour le disque (Go), avec celle en vigueur si elle a été écrite à la main dans la configuration. */
    readonly property var diskSizes: sizes([1, 2, 5, 10, 20, 50, 100], cache.disk)
    /** @brief Tailles proposées pour les images (Mo). */
    readonly property var imageSizes: sizes([1024, 2048, 3072, 4096, 5120], cache.images)
    /**
     * @brief Demande l'accord de l'utilisateur.
     *
     * @param title titre de la question
     * @param text question
     * @param action fonction appelée en cas d'accord
     * @param refused fonction appelée en cas de refus
     */
    signal question(string title, string text, var action, var refused)

    /**
     * @brief Complète une liste de tailles avec la valeur en vigueur.
     *
     * @param list tailles proposées
     * @param current valeur en vigueur
     * @return la liste triée, sans doublon
     */
    function sizes(list, current) { return list.includes(current) ? list : list.concat([current]).sort((a, b) => a - b); }
    /**
     * @brief Applique la taille du cache disque, après accord si des fichiers doivent être effacés.
     *
     * @param size taille (Go)
     */
    function chooseDisk(size) {
        const text = cache.diskQuestion(size);
        if (text === "") cache.setDisk(size);
        else question(qsTr("Cache disque"), text, () => cache.setDisk(size), () => disk.reset());
    }

    spacing: Theme.gap

    Card {
        title: qsTr("Interface")
        Choice {
            label: qsTr("Langue")
            options: panel.app.languages.map(l => l.name)
            index: panel.app.languages.findIndex(l => l.code === panel.app.language)
            onChosen: index => panel.app.chooseLanguage(panel.app.languages[index].code)
        }
        Toggle {
            text: qsTr("Panneaux posés sur le globe (F8)")
            hint: qsTr("Translucides et posés sur la vue, ou opaques et rangés à côté")
            checked: panel.app.floating
            onToggled: panel.app.floating = checked
        }
        ValueSlider {
            enabled: panel.app.floating
            label: qsTr("Opacité de l'interface")
            shown: Math.round(value * 100) + " %"
            from: 0.4
            value: panel.app.glass
            onMoved: value => panel.app.glass = value
        }
        Note { text: "Estreol Globe 3D " + panel.app.version }
    }
    Card {
        title: qsTr("Rendu avancé (NVIDIA RTX)")
        Toggle {
            text: qsTr("Éclairage par lancer de rayons")
            hint: qsTr("Ombres exactes au pied des murs, lumière renvoyée d'une façade à l'autre, reflets de ce qui est hors de l'écran. Les arbres gardent leurs ombres habituelles.")
            enabled: panel.app.rays
            checked: panel.app.settings.rayons
            onToggled: panel.app.settings.rayons = checked
        }
        Note {
            visible: panel.app.device !== "" && !panel.app.rays
            text: qsTr("Cette carte ou son pilote ne sait pas lancer de rayons : il faut une GeForce RTX, une Radeon RX 6000 ou une Arc, avec un pilote récent.")
        }
        Toggle {
            text: qsTr("Textures affinées par IA")
            hint: qsTr("De près, un petit réseau de neurones redresse les contours des photos du sol. C'est une estimation : à décocher pour analyser une image.")
            checked: panel.app.settings.textures_ia
            onToggled: panel.app.settings.textures_ia = checked
        }
        Toggle {
            text: qsTr("Faisceaux des phares")
            hint: qsTr("La nuit, les phares s'allument et leurs faisceaux tournent. Rythmes approchés : ne pas s'en servir pour naviguer.")
            checked: panel.app.settings.phares
            onToggled: panel.app.settings.phares = checked
        }
    }
    Card {
        title: qsTr("Cache disque")
        Choice {
            id: disk
            label: qsTr("Taille maximale")
            hint: qsTr("Images et relief déjà téléchargés, gardés d'un lancement à l'autre.\nDossier : %1").arg(panel.cache.folder)
            options: panel.diskSizes.map(v => qsTr("%1 Go").arg(v))
            index: panel.diskSizes.indexOf(panel.cache.disk)
            onChosen: index => panel.chooseDisk(panel.diskSizes[index])
        }
        Meter { width: parent.width; level: panel.cache.diskFill }
        Note { text: panel.cache.diskUse }
        PushButton {
            width: parent.width
            text: qsTr("Vider le cache disque")
            onClicked: panel.question(qsTr("Cache disque"), qsTr("Effacer toutes les images et tout le relief déjà téléchargés ? Ils devront être téléchargés de nouveau."),
                                      () => panel.cache.clearDisk(), () => {})
        }
    }
    Card {
        title: qsTr("Mémoire graphique")
        Choice {
            label: qsTr("Taille maximale")
            hint: qsTr("Images prêtes à l'affichage. Plus grand : moins d'images floues à l'horizon et moins de rechargements.\nLimité à 60 % de la mémoire de la carte ; le relief et les bâtiments s'y ajoutent.")
            options: panel.imageSizes.map(v => qsTr("%1 Go").arg(Math.round(v / 102.4) / 10))
            index: panel.imageSizes.indexOf(panel.cache.images)
            onChosen: index => panel.cache.images = panel.imageSizes[index]
        }
        Meter { width: parent.width; level: panel.cache.imageFill }
        Note { text: panel.cache.imageUse }
    }

    Timer {
        interval: 1000
        running: true
        repeat: true
        onTriggered: panel.cache.refresh()
    }
}
