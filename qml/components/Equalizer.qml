import QtQuick

Row {
    id: sound
    property color ink
    height: 22
    spacing: 2
    Repeater {
        model: [6, 15, 20, 11, 17, 9, 12]
        Rectangle {
            required property int index
            required property int modelData
            anchors.verticalCenter: parent.verticalCenter
            width: 3
            height: studio.state === "off" ? 3 : modelData
            color: sound.ink
            radius: 2
            SequentialAnimation on height {
                running: win.motion && studio.state !== "off"
                loops: Animation.Infinite
                NumberAnimation {
                    to: modelData
                    duration: studio.state === "waiting" ? 900 : 275 + index * 47
                    easing.type: Easing.InOutSine
                }
                NumberAnimation {
                    to: 4
                    duration: 330 + index * 15
                    easing.type: Easing.InOutSine
                }
                onRunningChanged: if (!running)
                    parent.height = studio.state === "off" ? 3 : modelData
            }
        }
    }
}
