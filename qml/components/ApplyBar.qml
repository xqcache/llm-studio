import QtQuick
import QtQuick.Layouts

ColumnLayout {
    Layout.fillWidth: true
    spacing: 7
    RowLayout {
        LabelText {
            color: win.dirty ? "#0974db" : "#71819a"
            font.pixelSize: 12
            text: win.dirty ? "参数尚未应用" : win.externalService ? "对话参数将在下次发送时生效" : "参数更改将在下次启动时生效"
            Layout.fillWidth: true
        }
        Btn {
            visible: win.dirty
            kind: "link"
            text: "撤销"
            onClicked: win.reset()
        }
    }
    Btn {
        Layout.fillWidth: true
        implicitHeight: 37
        objectName: "apply"
        text: win.editingOther || win.off || win.externalService ? "保存设置" : "应用并重启"
        kind: win.dirty ? "major" : "soft"
        enabled: win.canModify && win.dirty && win.has && studio.canEditProfile
        onClicked: win.apply()
    }
}
