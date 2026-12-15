import QtQuick

Rectangle {
    id: box
    property string text
    property color ink: "#156fc9"
    implicitWidth: label.implicitWidth + 16
    implicitHeight: 23
    color: "#eaf3ff"
    radius: 7
    LabelText {
        id: label
        anchors.centerIn: parent
        text: box.text
        color: box.ink
        font.pixelSize: 12
        font.weight: Font.Medium
    }
}
