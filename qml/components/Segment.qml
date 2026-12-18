import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Rectangle {
    id: group
    property var labels
    property int selected: 0
    signal pick(int pos)
    implicitHeight: 32
    radius: 9
    color: win.colors.track
    Rectangle {
        width: (parent.width - 6) / group.labels.length
        x: 3 + width * group.selected
        y: 3
        height: parent.height - 6
        radius: 7
        color: win.colors.panel
        border.color: win.colors.border
        Behavior on x {
            NumberAnimation {
                duration: win.motion ? 220 : 0
                easing.type: Easing.OutCubic
            }
        }
    }
    RowLayout {
        anchors.fill: parent
        anchors.margins: 3
        spacing: 0
        Repeater {
            model: group.labels
            delegate: AbstractButton {
                required property int index
                required property string modelData
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.fillHeight: true
                onClicked: group.pick(index)
                contentItem: LabelText {
                    horizontalAlignment: Text.AlignHCenter
                    text: modelData
                    font.pixelSize: 12
                    color: group.selected === index ? win.colors.accent : win.colors.muted
                    font.weight: group.selected === index ? Font.DemiBold : Font.Normal
                }
            }
        }
    }
}
