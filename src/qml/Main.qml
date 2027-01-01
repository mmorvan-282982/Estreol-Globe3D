import QtQuick

/**
 * @brief Fenêtre principale : barre du haut, panneaux à gauche, vue 3D et journal.
 *
 * La vue 3D est une fenêtre native que Backend étend sur la zone @c view. L'interface est posée dessus, dans des fenêtres
 * translucides (voir Overlay), ou rangée autour : F8 passe de l'une à l'autre.
 */
Window {
    id: root
    /** @brief Lien vers le moteur, un objet Backend donné au chargement. */
    required property var app
    /** @brief Clé du panneau ouvert, vide si aucun ne l'est. */
    property string panel: app.window.panel
    /** @brief Dernière place de la fenêtre quand elle n'est ni agrandie ni réduite. */
    property rect normal: Qt.rect(x, y, width, height)
    /** @brief Vrai quand la fenêtre existe pour le système : les fenêtres qui en dépendent peuvent alors s'y rattacher. */
    property bool ready: false
    /** @brief Question en cours : titre, texte et suites à donner. */
    property var asked: null
    /** @brief Panneaux, dans l'ordre de la barre. */
    readonly property var panels: [
        {key: "donnees", title: qsTr("Données"), content: dataPanel, shape: "M12 3 L21 8 L12 13 L3 8 Z M3 12.5 L12 17.5 L21 12.5 M3 16.5 L12 21.5 L21 16.5"},
        {key: "lieux", title: qsTr("Lieux"), content: placesPanel, shape: "M12 21 C7 15 5 12.5 5 9.5 A7 7 0 0 1 19 9.5 C19 12.5 17 15 12 21 Z M12 7 A2.5 2.5 0 1 1 11.99 7"},
        {key: "lumiere", title: qsTr("Lumière"), content: lightPanel, shape: "M12 8 A4 4 0 1 1 11.99 8 M12 2.5 L12 4.5 M12 19.5 L12 21.5 M2.5 12 L4.5 12 M19.5 12 L21.5 12 M5.3 5.3 L6.7 6.7 M17.3 17.3 L18.7 18.7 M5.3 18.7 L6.7 17.3 M17.3 6.7 L18.7 5.3"},
        {key: "ombrage", title: qsTr("Ombrage"), content: shadingPanel, shape: "M12 3 A9 9 0 1 1 11.99 3 M12 3 L12 21 M12 7.5 L19.5 7.5 M12 12 L21 12 M12 16.5 L19.5 16.5"},
        {key: "qualite", title: qsTr("Qualité"), content: qualityPanel, shape: "M4 7 L13 7 M19 7 L20 7 M16 4.5 L16 9.5 M4 12 L6 12 M12 12 L20 12 M9 9.5 L9 14.5 M4 17 L12 17 M18 17 L20 17 M15 14.5 L15 19.5"},
        {key: "eau", title: qsTr("Eau"), content: waterPanel, shape: "M3 8 C6 5 9 5 12 8 C15 11 18 11 21 8 M3 13 C6 10 9 10 12 13 C15 16 18 16 21 13 M3 18 C6 15 9 15 12 18 C15 21 18 21 21 18"},
        {key: "vegetation", title: qsTr("Végétation"), content: vegetationPanel, shape: "M12 21 L12 14 M12 3 L18 10 L15 10 L19.5 15.5 L4.5 15.5 L9 10 L6 10 Z"},
        {key: "relief", title: qsTr("Relief"), content: reliefPanel, shape: "M2.5 19 L9 7 L13 14 L15.5 10.5 L21.5 19 Z"},
        {key: "capture", title: qsTr("Vidéo"), content: capturePanel, shape: "M3 7 L15 7 L15 17 L3 17 Z M15 11 L21 7.5 L21 16.5 L15 13"},
        {key: "parametres", title: qsTr("Paramètres"), content: settingsPanel, shape: "M12 8.5 A3.5 3.5 0 1 1 11.99 8.5 M12 2.5 L13.5 5.5 L16.5 4.5 L17 7.5 L20 8 L19 11 L21.5 12.5 L19 14.5 L19.5 17.5 L16.5 17.5 L15 20.5 L12 19 L9 20.5 L7.5 17.5 L4.5 17.5 L5 14.5 L2.5 12.5 L5 11 L4 8 L7 7.5 L7.5 4.5 L10.5 5.5 Z"}]
    /** @brief Description du panneau ouvert, ou rien. */
    readonly property var opened: panels.find(p => p.key === panel) || null

    /**
     * @brief Ouvre un panneau, ou le ferme s'il l'est déjà.
     *
     * @param key clé du panneau
     */
    function toggle(key) { panel = panel === key ? "" : key; }
    /** @brief Transmet au moteur la place de la vue 3D. */
    function place() { app.placeView(view.x, view.y, view.width, view.height); }
    /** @brief Retient la place de la fenêtre, sauf si elle est agrandie ou réduite. */
    function remember() { if (visibility === Window.Windowed) normal = Qt.rect(x, y, width, height); }
    /**
     * @brief Indique si la barre de titre d'une fenêtre serait visible sur un écran.
     *
     * @param left bord gauche (pixels)
     * @param top bord haut (pixels)
     * @param wide largeur (pixels)
     * @return faux si l'écran qui la contenait a été débranché
     */
    function reachable(left, top, wide) {
        return Qt.application.screens.some(s => left + wide > s.virtualX + 80 && left < s.virtualX + s.width - 80 && top >= s.virtualY - 10 && top < s.virtualY + s.height - 80);
    }

    title: "Estreol Globe 3D " + app.version + (app.device === "" ? "" : " - " + app.device)
    width: 1500
    height: 900
    minimumWidth: 900
    minimumHeight: 560
    color: "#0e131b"

    onXChanged: Qt.callLater(remember)
    onYChanged: Qt.callLater(remember)
    onWidthChanged: Qt.callLater(remember)
    onHeightChanged: Qt.callLater(remember)
    onClosing: {
        app.save({x: normal.x, y: normal.y, width: normal.width, height: normal.height, maximized: visibility === Window.Maximized, panel: panel});
        Qt.callLater(Qt.quit);
    }
    Component.onCompleted: {
        const w = app.window;
        if (w.width > 0 && reachable(w.x, w.y, w.width)) {
            x = w.x;
            y = w.y;
            width = w.width;
            height = w.height;
        }
        if (w.maximized) showMaximized();
        else show();
        Qt.callLater(() => ready = true);
    }

    // Places des morceaux de l'interface quand ils sont rangés autour de la vue. Chacun passe de là à sa fenêtre translucide selon app.floating.
    Item { id: dockTop; width: parent.width; height: header.implicitHeight }
    Item { id: dockBottom; width: parent.width; height: log.implicitHeight; anchors.bottom: parent.bottom }
    Item { id: dockSide; width: rail.implicitWidth; anchors.top: dockTop.bottom; anchors.bottom: dockBottom.top }
    Item { id: dockPanel; width: root.opened ? frame.implicitWidth : 0; anchors.left: dockSide.right; anchors.top: dockTop.bottom; anchors.bottom: dockBottom.top }
    Item {
        id: view
        x: root.app.floating ? 0 : dockPanel.x + dockPanel.width
        y: root.app.floating ? 0 : dockTop.height
        width: root.width - x
        height: root.height - y - (root.app.floating ? 0 : dockBottom.height)
        onXChanged: Qt.callLater(root.place)
        onYChanged: Qt.callLater(root.place)
        onWidthChanged: Qt.callLater(root.place)
        onHeightChanged: Qt.callLater(root.place)
    }
    Binding { target: Theme; property: "glass"; value: root.app.floating ? root.app.glass : 1 }

    Overlay { id: overTop; host: root; shown: root.app.floating; width: root.width; height: dockTop.height }
    Overlay { id: overBottom; host: root; shown: root.app.floating; offsetY: root.height - height; width: root.width; height: dockBottom.height }
    Overlay { id: overSide; host: root; shown: root.app.floating; offsetY: dockTop.height; width: dockSide.width; height: root.height - dockTop.height - dockBottom.height }
    Overlay {
        id: overPanel
        host: root
        shown: root.app.floating && root.opened !== null
        offsetX: dockSide.width
        offsetY: dockTop.height
        width: frame.implicitWidth
        height: overSide.height
    }

    TopBar {
        id: header
        parent: root.app.floating ? overTop.contentItem : dockTop
        anchors.fill: parent
        app: root.app
        onSearched: root.panel = "lieux"
    }
    NavRail {
        id: rail
        parent: root.app.floating ? overSide.contentItem : dockSide
        anchors.fill: parent
        entries: root.panels
        current: root.panel
        onPicked: key => root.toggle(key)
    }
    PanelHost {
        id: frame
        parent: root.app.floating ? overPanel.contentItem : dockPanel
        anchors.fill: parent
        visible: root.opened !== null
        title: root.opened ? root.opened.title : ""
        content: root.opened ? root.opened.content : null
        onClosed: root.panel = ""
    }
    LogBar {
        id: log
        parent: root.app.floating ? overBottom.contentItem : dockBottom
        anchors.fill: parent
        app: root.app
    }

    Component { id: dataPanel; DataPanel { app: root.app } }
    Component { id: placesPanel; PlacesPanel { app: root.app } }
    Component { id: lightPanel; LightPanel { app: root.app } }
    Component { id: shadingPanel; ShadingPanel { app: root.app } }
    Component { id: qualityPanel; QualityPanel { app: root.app } }
    Component { id: waterPanel; WaterPanel { app: root.app } }
    Component { id: vegetationPanel; VegetationPanel { app: root.app } }
    Component { id: reliefPanel; ReliefPanel { app: root.app } }
    Component { id: capturePanel; CapturePanel { app: root.app } }
    Component {
        id: settingsPanel
        SettingsPanel {
            app: root.app
            onQuestion: (title, text, action, refused) => root.asked = {title: title, text: text, action: action, refused: refused}
        }
    }

    AskWindow {
        title: root.app.messageTitle
        body: root.app.messageText
        visible: root.ready && root.app.messageText !== ""
        onAccepted: root.app.dismissMessage()
        onRejected: root.app.dismissMessage()
    }
    AskWindow {
        /**
         * @brief Ferme la question et donne la suite choisie.
         *
         * @param next nom de la suite : @c action ou @c refused
         */
        function finish(next) {
            const asked = root.asked;
            root.asked = null;
            if (asked) asked[next]();
        }
        title: root.asked ? root.asked.title : ""
        body: root.asked ? root.asked.text : ""
        visible: root.asked !== null
        acceptText: qsTr("Oui")
        cancelText: qsTr("Non")
        onAccepted: finish("action")
        onRejected: finish("refused")
    }
    AskWindow {
        title: qsTr("Projection")
        body: qsTr("Code EPSG des fichiers (2154 = Lambert-93, 4326 = lat/lon) :")
        visible: root.app.crsNeeded
        numeric: true
        number: 2154
        cancelText: qsTr("Annuler")
        onAccepted: value => root.app.answerCrs(value)
        onRejected: root.app.answerCrs(0)
    }

    Shortcut { sequence: "F5"; context: Qt.ApplicationShortcut; onActivated: root.app.reloadShaders() }
    Shortcut { sequence: "F8"; context: Qt.ApplicationShortcut; onActivated: root.app.floating = !root.app.floating }
    Shortcut { sequence: "F9"; context: Qt.ApplicationShortcut; onActivated: root.app.capture.toggle() }
    Shortcut { sequence: "P"; context: Qt.ApplicationShortcut; onActivated: root.toggle("lumiere") }
    Shortcut { sequence: "D"; context: Qt.ApplicationShortcut; onActivated: root.toggle("donnees") }
    Shortcut { sequence: "Ctrl+F"; context: Qt.ApplicationShortcut; onActivated: { (root.app.floating ? overTop : root).requestActivate(); header.focusSearch(); } }
    Shortcut { sequence: "Ctrl+Q"; context: Qt.ApplicationShortcut; onActivated: root.close() }
}
