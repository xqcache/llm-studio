import QtQuick

Row {
    id: sound
    property color ink
    property bool active: studio.state !== "off"
    property bool waiting: studio.state === "waiting"
    height: 22
    spacing: 2
    Repeater {
        model: [6, 15, 20, 11, 17, 9, 12]
        Rectangle {
            required property int index
            required property int modelData
            anchors.verticalCenter: parent.verticalCenter
            width: 3
            height: sound.active ? modelData : 3
            color: sound.ink
            radius: 2
            SequentialAnimation on height {
                running: win.motion && sound.active
                loops: Animation.Infinite
                NumberAnimation {
                    to: modelData
                    duration: sound.waiting ? 900 : 275 + index * 47
                    easing.type: Easing.InOutSine
                }
                NumberAnimation {
                    to: 4
                    duration: 330 + index * 15
                    easing.type: Easing.InOutSine
                }
                onRunningChanged: if (!running)
                    parent.height = sound.active ? modelData : 3
            }
        }
    }
}
