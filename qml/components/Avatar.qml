import QtQuick

Rectangle {
    id: square
    property int side: 50
    implicitWidth: side
    implicitHeight: side
    color: win.colors.purpleBg
    radius: side * .25
    Canvas {
        anchors.fill: parent
        antialiasing: true
        onPaint: {
            const c = getContext("2d");
            c.reset();
            c.translate(width / 2, height / 2);
            c.scale(width / 83, height / 83);
            for (let i = 0; i < 3; i++) {
                c.beginPath();
                c.moveTo(-7, -5);
                c.lineTo(6, -28);
                c.lineTo(19, -28);
                c.lineTo(6, -5);
                c.lineTo(13, 7);
                c.lineTo(0, 7);
                c.closePath();
                c.fillStyle = "#8f77ff";
                c.fill();
                c.beginPath();
                c.moveTo(6, -5);
                c.lineTo(19, -28);
                c.lineTo(23, -20);
                c.lineTo(11, 1);
                c.lineTo(18, 13);
                c.lineTo(10, 13);
                c.closePath();
                c.fillStyle = "#574adc";
                c.fill();
                c.rotate(2 * Math.PI / 3);
            }
        }
    }
}
