import QtQuick
import QtQuick.Layouts

ColumnLayout {
    Layout.fillWidth: true
    spacing: 7
    RowLayout {
        LabelText {
            color: win.dirty ? win.colors.accent : win.colors.muted
            font.pixelSize: 12
            text: win.dirty ? qsTr("参数尚未应用") : win.externalService ? qsTr("对话参数将在下次发送时生效") : qsTr("参数更改将在下次启动时生效")
            Layout.fillWidth: true
        }
        Btn {
            visible: win.dirty
            kind: "link"
            text: qsTr("撤销")
            onClicked: win.reset()
        }
    }
    Btn {
        Layout.fillWidth: true
        implicitHeight: 37
        objectName: "apply"
        text: win.off || win.externalService ? qsTr("保存设置") : qsTr("应用并重启")
        kind: win.dirty ? "major" : "soft"
        enabled: win.canModify && win.dirty && win.has && studio.canEditProfile
        onClicked: win.apply()
    }
}
