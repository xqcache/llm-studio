import QtQuick
import QtQuick.Layouts

Rectangle {
    id: hint
    property string text
    Layout.fillWidth: true
    implicitHeight: desc.implicitHeight + 24
    color: win.colors.selected
    radius: 10
    Glyph {
        glyph: "info"
        tint: "blue"
        side: 16
        x: 12
        y: 13
    }
    LabelText {
        id: desc
        x: 38
        width: parent.width - 50
        anchors.verticalCenter: parent.verticalCenter
        text: hint.text
        color: win.colors.secondary
        font.pixelSize: 13
        wrapMode: Text.Wrap
    }
}
