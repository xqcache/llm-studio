import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

RowLayout {
    id: field
    property string label
    property var values: []
    property var titles: values
    property var value
    property bool toggle: false
    property int boxWidth: 130
    signal edited(var selection)
    opacity: enabled ? 1 : 0.48
    LabelText {
        text: field.label
        Layout.fillWidth: true
    }
    ChoiceBox {
        objectName: field.objectName ? field.objectName + "Choice" : "optionChoice"
        Accessible.name: field.label || displayText
        visible: !field.toggle
        Layout.preferredWidth: field.boxWidth
        Layout.preferredHeight: 31
        model: field.titles
        currentIndex: field.values.indexOf(field.value)
        onActivated: function (index) {
            field.edited(field.values[index]);
        }
    }
    AbstractButton {
        id: sw
        objectName: field.objectName ? field.objectName + "Switch" : ""
        visible: field.toggle
        Layout.preferredWidth: 38
        Layout.preferredHeight: 22
        Accessible.name: field.label
        onClicked: field.edited(!field.value)
        background: Rectangle {
            radius: 12
            color: field.value ? "#21bb73" : win.colors.switchTrack
            border.color: sw.visualFocus ? win.colors.focus : "transparent"
            Behavior on color {
                ColorAnimation {
                    duration: 140
                }
            }
            Rectangle {
                height: 18
                width: 18
                radius: 9
                color: "white"
                anchors.verticalCenter: parent.verticalCenter
                x: field.value ? 18 : 2
                Behavior on x {
                    NumberAnimation {
                        duration: win.motion ? 190 : 0
                        easing.type: Easing.OutCubic
                    }
                }
            }
        }
    }
}
