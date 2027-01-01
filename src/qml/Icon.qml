import QtQuick

/** @brief Icône au trait, décrite par un chemin SVG dans un carré de 24 × 24. */
Canvas {
    id: icon
    /** @brief Chemin SVG. */
    property string shape: ""
    /** @brief Couleur du trait. */
    property color color: Theme.text

    implicitWidth: 22
    implicitHeight: 22
    onShapeChanged: requestPaint()
    onColorChanged: requestPaint()
    onPaint: {
        const c = getContext("2d");
        c.reset();
        c.scale(width / 24, height / 24);
        c.strokeStyle = icon.color;
        c.lineWidth = 1.7;
        c.lineCap = "round";
        c.lineJoin = "round";
        c.path = icon.shape;
        c.stroke();
    }
}
