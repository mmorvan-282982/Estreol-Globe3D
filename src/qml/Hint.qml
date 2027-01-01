import QtQuick
import QtQuick.Controls.Basic

/**
 * @brief Infobulle, jamais plus large que l'élément qu'elle décrit.
 *
 * La vue 3D est une fenêtre native posée sur l'interface : une infobulle qui déborderait du panneau passerait dessous.
 */
ToolTip {
    id: hint
    delay: 500
    x: 0
    y: parent ? parent.height + 4 : 0
    margins: 4
    padding: 8
    width: parent ? Math.min(implicitWidth, Math.max(120, parent.width)) : implicitWidth
    contentItem: Text {
        text: hint.text
        color: Theme.text
        font.pixelSize: Theme.smallSize + 1
        wrapMode: Text.WordWrap
    }
    background: Rectangle {
        color: Theme.solid
        border.color: Theme.line
        radius: 6
    }
}
