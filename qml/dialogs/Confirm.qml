import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "../components"

Popup {
    id: box
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    width: 484
    padding: 23
    property string heading
    property string body
    property string acceptLabel
    property var callback
    background: Card {
        radius: 17
    }
    Overlay.modal: Rectangle {
        color: win.colors.overlay
    }
    contentItem: ColumnLayout {
        spacing: 18
        PanelTitle {
            text: box.heading
            font.pixelSize: 18
        }
        LabelText {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: box.body
            elide: Text.ElideNone
            lineHeight: 1.4
            color: win.colors.secondary
            font.pixelSize: 13
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            Btn {
                visible: box.acceptLabel !== qsTr("完成")
                objectName: "confirmCancel"
                text: box.acceptLabel === qsTr("中断并退出") ? qsTr("继续任务") : qsTr("取消")
                onClicked: box.close()
            }
            Btn {
                objectName: "confirmAccept"
                text: box.acceptLabel
                kind: box.acceptLabel.includes(qsTr("删除")) || box.acceptLabel === qsTr("中断并退出") ? "danger" : "major"
                onClicked: {
                    box.close();
                    box.callback();
                }
            }
        }
    }
    enter: Transition {
        NumberAnimation {
            property: "scale"
            from: 0.96
            to: 1
            duration: win.motion ? 165 : 0
            easing.type: Easing.OutCubic
        }
    }
}
