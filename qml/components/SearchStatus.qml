import QtQuick
import QtQuick.Layouts

RowLayout {
    id: status
    objectName: "searchStatus"
    property bool running: false
    property string label
    visible: running
    spacing: 7
    Item {
        id: wheel
        objectName: "searchSpinner"
        Layout.preferredWidth: 21
        Layout.preferredHeight: 21
        readonly property bool running: status.visible && win.motion
        visible: running
        Repeater {
            model: 10
            Item {
                required property int index
                anchors.fill: parent
                rotation: index * 36
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 2.5
                    height: 5.5
                    radius: 1.25
                    color: win.colors.accent
                    opacity: (index + 1) / 10
                    antialiasing: true
                }
            }
        }
        RotationAnimation on rotation {
            from: 0
            to: 360
            duration: 900
            loops: Animation.Infinite
            running: wheel.running
        }
    }
    LabelText {
        font.pixelSize: 13
        text: status.label
        color: win.colors.accent
    }
}
