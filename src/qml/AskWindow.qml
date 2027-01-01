import QtQuick

/**
 * @brief Petite fenêtre de message ou de question.
 *
 * C'est une vraie fenêtre, et non un calque QML : elle passe ainsi au-dessus de la vue 3D.
 */
Window {
    id: ask
    /** @brief Texte du message ou de la question. */
    property string body: ""
    /** @brief Nom du bouton principal. */
    property string acceptText: "OK"
    /** @brief Nom du bouton de refus ; sans nom, il est caché. */
    property string cancelText: ""
    /** @brief Demande un nombre entier. */
    property bool numeric: false
    /** @brief Nombre proposé au départ. */
    property int number: 0
    /**
     * @brief Émis par le bouton principal.
     *
     * @param value nombre saisi, ou 0
     */
    signal accepted(int value)
    /** @brief Émis par le bouton de refus, la touche Échap et la fermeture. */
    signal rejected()

    /** @brief Valide, si le nombre demandé est correct. */
    function accept() {
        const value = numeric ? parseInt(input.text) : 0;
        if (numeric && !(value >= 1 && value <= 999999)) return;
        accepted(value);
    }

    width: 430
    height: column.implicitHeight + 40
    minimumWidth: width
    maximumWidth: width
    minimumHeight: height
    maximumHeight: height
    flags: Qt.Dialog | Qt.WindowTitleHint | Qt.WindowCloseButtonHint
    modality: Qt.ApplicationModal
    color: Theme.surface
    onClosing: close => {
        close.accepted = false;   // c'est la réponse qui cache la fenêtre : un autre message peut suivre
        rejected();
    }
    onVisibleChanged: if (visible) { input.text = number; (numeric ? input : content).forceActiveFocus(); }

    Item {
        id: content
        anchors.fill: parent
        focus: true
        Keys.onEscapePressed: ask.rejected()
        Keys.onReturnPressed: ask.accept()
        Keys.onEnterPressed: ask.accept()
        Column {
            id: column
            x: 20
            y: 20
            width: parent.width - 40
            spacing: 16
            Text {
                width: parent.width
                text: ask.body
                color: Theme.text
                font.pixelSize: Theme.fontSize + 1
                lineHeight: 1.2
                wrapMode: Text.Wrap
            }
            TextBox {
                id: input
                visible: ask.numeric
                inputMethodHints: Qt.ImhDigitsOnly
                onAccepted: ask.accept()
            }
            Row {
                anchors.right: parent.right
                spacing: 8
                PushButton { visible: ask.cancelText !== ""; text: ask.cancelText; onClicked: ask.rejected() }
                PushButton { primary: true; text: ask.acceptText; onClicked: ask.accept() }
            }
        }
    }
}
