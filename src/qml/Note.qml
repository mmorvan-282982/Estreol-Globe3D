import QtQuick

/** @brief Texte secondaire, sur plusieurs lignes ; disparaît s'il est vide. */
Text {
    width: parent ? parent.width : implicitWidth
    visible: text !== ""
    color: Theme.dim
    font.pixelSize: Theme.smallSize + 1
    lineHeight: 1.15
    wrapMode: Text.Wrap
}
