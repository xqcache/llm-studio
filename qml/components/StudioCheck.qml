import QtQuick
import QtQuick.Controls.Basic

CheckBox {
    id: box
    property bool rowStyle: false
    hoverEnabled: true
    font.pixelSize: 13
    spacing: 8
    padding: rowStyle ? 12 : 4
    implicitHeight: rowStyle ? 42 : 30
    implicitWidth: 2 * padding + (text ? contentItem.implicitWidth : indicator.width)
    opacity: enabled ? 1 : 0.48
    indicator: Rectangle {
        width: 18
        height: 18
        radius: 5
        x: box.rowStyle ? box.width - box.rightPadding - width : box.leftPadding
        y: Math.round((box.height - height) / 2)
        color: box.checked ? (box.hovered ? win.colors.primaryHover : win.colors.primary) :
               box.down ? win.colors.pressed : win.colors.panel
        border.color: box.checked ? color : box.hovered ? win.colors.focus : win.colors.muted
        Glyph {
            anchors.centerIn: parent
            side: 16
            visible: box.checked
            glyph: "check"
            tint: "white"
        }
    }
    background: Rectangle {
        radius: 8
        color: box.rowStyle && box.checked ? win.colors.selected : box.hovered ? win.colors.hover : "transparent"
        border.color: box.visualFocus ? win.colors.focus : "transparent"
    }
    contentItem: LabelText {
        text: box.text
        font: box.font
        leftPadding: box.indicator.width + box.spacing
        verticalAlignment: Text.AlignVCenter
    }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
