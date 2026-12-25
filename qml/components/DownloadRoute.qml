import QtQuick
import QtQuick.Layouts

RowLayout {
    id: row
    property bool tool: false
    readonly property string route: mode.currentIndex === 2 ? address.text.trim() :
                                    mode.currentIndex === 1 ? "direct" : "system"
    readonly property bool valid: mode.currentIndex !== 2 ||
        (route.includes("://") && studio.validProxy(route))
    function reset() {
        address.clear()
        mode.currentIndex = !tool && studio.settings.modelDownloadProxy === false ? 1 : 0
    }
    spacing: 9
    Layout.fillWidth: true
    LabelText { text: qsTr("本次下载"); color: win.colors.secondary }
    ChoiceBox {
        id: mode
        objectName: "downloadRoute"
        Layout.preferredWidth: 124
        Layout.preferredHeight: 34
        model: [qsTr("系统默认"), qsTr("直连"), qsTr("指定代理")]
    }
    Field {
        id: address
        objectName: "downloadProxyAddress"
        visible: mode.currentIndex === 2
        Layout.fillWidth: true
        placeholderText: qsTr("http://127.0.0.1:7890 或 socks5://…")
        color: !text.length || row.valid ? win.colors.text : win.colors.danger
        selectByMouse: true
    }
    LabelText {
        Layout.fillWidth: true
        visible: mode.currentIndex !== 2
        text: mode.currentIndex === 1 ? qsTr("不使用代理") : qsTr("遵循系统代理和例外规则")
        elide: Text.ElideRight
        font.pixelSize: 12
        color: win.colors.muted
    }
}
