import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

AbstractButton {
    id: control
    property string kind: "plain"
    property string glyph: ""
    property string tip: ""
    property bool major: kind === "major"
    property bool compact: kind === "link" || kind === "icon"
    property color ink: major ? "white" : kind === "danger" ? "#cb4141" : kind === "plain" ? "#253145" : kind === "icon" ? "#627087" : "#0773e8"
    padding: compact ? 5 : 13
    implicitHeight: compact ? 29 : 34
    implicitWidth: contentItem.implicitWidth + 2 * padding
    opacity: enabled ? 1 : 0.48
    scale: pressed ? 0.96 : 1
    Behavior on scale {
        NumberAnimation {
            duration: 120
        }
    }
    ToolTip.visible: hovered && tip.length > 0
    ToolTip.delay: 550
    ToolTip.text: tip
    Accessible.name: text || tip
    hoverEnabled: true
    background: Rectangle {
        radius: 8
        border.color: control.visualFocus ? "#369cf9" : kind === "plain" ? "#dce2ec" : "transparent"
        color: control.major ? (control.hovered ? "#0065dc" : "#0879eb") : kind === "danger" ? (control.hovered ? "#ffdcdc" : "#ffebeb") : kind === "soft" ? "#e9f3ff" : control.hovered ? "#edf2fa" : control.compact ? "transparent" : "white"
        Behavior on color {
            ColorAnimation {
                duration: 140
            }
        }
    }
    contentItem: Item {
        implicitWidth: inner.implicitWidth
        implicitHeight: inner.implicitHeight
        Row {
            id: inner
            anchors.centerIn: parent
            spacing: 6
            Glyph {
                visible: glyph !== ""
                glyph: control.glyph
                side: 16
                tint: control.major ? "white" : control.kind === "danger" ? "red" : control.kind === "plain" || control.kind === "icon" ? "grey" : "blue"
                anchors.verticalCenter: parent.verticalCenter
            }
            LabelText {
                visible: text.length > 0
                text: control.text
                font.pixelSize: 13
                font.weight: Font.Medium
                color: control.ink
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
}
