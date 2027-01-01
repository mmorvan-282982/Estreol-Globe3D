import QtQuick

/** @brief Barre de remplissage. */
Rectangle {
    id: meter
    /** @brief Remplissage, de 0 à 1. */
    property real level: 0
    /** @brief Couleur de la partie remplie. */
    property color fill: Theme.accent

    implicitWidth: 120
    implicitHeight: 6
    radius: height / 2
    color: Theme.field
    Rectangle {
        width: Math.max(0, Math.min(1, meter.level)) * parent.width
        height: parent.height
        radius: parent.radius
        color: meter.fill
        Behavior on width { NumberAnimation { duration: 250; easing.type: Easing.OutCubic } }
    }
}
