import QtQuick
import QtQuick.Controls.Basic

TextField {
    id: box
    selectByMouse: true
    implicitHeight: 35
    leftPadding: 11
    rightPadding: 11
    color: "#223046"
    placeholderTextColor: "#8794aa"
    font.pixelSize: 13
    background: Rectangle {
        color: "white"
        radius: 8
        border.color: box.activeFocus ? "#349aff" : "#dde4ee"
    }
}
