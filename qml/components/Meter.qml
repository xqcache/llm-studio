import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id: meter
    property string label
    property string action
    signal activated
    property string value
    property color ink: win.colors.blueSeries
    property real fraction
    Layout.fillWidth: true
    spacing: 8
    RowLayout {
        Layout.fillWidth: true
        LabelText {
            text: meter.label
            font.pixelSize: 13
        }
        Btn {
            visible: !!meter.action
            objectName: meter.action ? "manageCache" : ""
            kind: "link"
            text: meter.action
            implicitHeight: 19
            onClicked: meter.activated()
        }
        Item {
            Layout.fillWidth: true
        }
        LabelText {
            text: meter.value
            font.pixelSize: 13
            color: win.colors.muted
        }
    }
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: 7
        radius: 4
        color: win.colors.track
        Rectangle {
            height: parent.height
            radius: 4
            color: meter.ink
            width: Math.min(1, Math.max(0, meter.fraction)) * parent.width
            Behavior on width {
                NumberAnimation {
                    duration: win.motion ? 420 : 0
                    easing.type: Easing.OutCubic
                }
            }
        }
    }
}
