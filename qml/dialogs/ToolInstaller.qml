import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "../components"

Popup {
    id: box
    objectName: "toolInstaller"
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    width: 560
    onAboutToShow: downloadRoute.reset()
    padding: 23
    property int row: 0
    readonly property var item: toolsManager.engines[row] || ({})
    function selectPackage(r) {
        if (!r.ok) return win.msg(win.ui(r.reason))
        const target = toolsManager.engines[r.row]
        if (!win.canInstallTool(target)) return win.msg(qsTr("推荐工具暂时无法安装"))
        if (target.choice !== r.choice) toolsManager.variant(r.row, r.choice)
        show(r.row)
    }
    function show(index) {
        row = index;
        open();
        if (!item.custom && !item.version)
            toolsManager.check(row, visible ? downloadRoute.route : "system");
    }
    background: Card { radius: 17 }
    Overlay.modal: Rectangle { color: win.colors.overlay }
    contentItem: ColumnLayout {
        spacing: 16
        RowLayout {
            PanelTitle { text: qsTr("安装推理工具"); font.pixelSize: 18; Layout.fillWidth: true }
            Btn {
                text: qsTr("AI匹配")
                kind: "soft"
                enabled: !box.item.active
                onClicked: box.selectPackage(studio.matchTool(false, toolsManager.engines))
            }
        }
        RowLayout {
            ChoiceBox {
                objectName: "toolChoice"
                Layout.fillWidth: true
                Layout.preferredHeight: 36
                model: toolsManager.engines.map(t => t.name)
                currentIndex: box.row
                enabled: !box.item.active
                onActivated: index => box.show(index)
            }
            ChoiceBox {
                visible: !!box.item.choices
                Layout.preferredWidth: 190
                Layout.preferredHeight: 36
                model: box.item.choices || []
                currentIndex: box.item.choice || 0
                enabled: !box.item.active && !box.item.custom
                onActivated: index => {
                    toolsManager.variant(box.row, index);
                    toolsManager.check(box.row, downloadRoute.route);
                }
            }
        }
        LabelText {
            Layout.fillWidth: true
            text: "GitHub  ·  " + box.item.source + (box.item.version ? "  ·  " + box.item.version : "")
        }
        LabelText {
            Layout.fillWidth: true
            text: box.item.active ? win.ui(box.item.task?.status) || "" : box.item.custom ? (win.ui(box.item.hint) || qsTr("自定义路径由本机管理。")) :
                  box.item.packages ? box.item.packages.map(p => p.name).join("\n") : win.ui(box.item.task?.status) || ""
            wrapMode: Text.WrapAnywhere
            color: win.colors.secondary
            font.pixelSize: 13
        }
        DownloadRoute { id: downloadRoute; tool: true }
        Hint {
            text: win.toolInUse(box.item.id) ? box.item.name + qsTr(" 正在使用，停止服务后可更新此工具。") : box.item.custom ? qsTr("自定义路径由本机管理。") :
                  box.item.version && !box.item.available ? qsTr("已安装此版本。") :
                  box.item.directory + qsTr("\n校验 SHA-256 后安装，只保留上一版。\n") + (win.ui(box.item.hint) || "")
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            Btn { text: qsTr("取消"); onClicked: box.close() }
            Btn {
                text: qsTr("重新检查")
                enabled: downloadRoute.valid && !box.item.active && !box.item.custom
                onClicked: toolsManager.check(box.row, downloadRoute.route)
            }
            Btn {
                objectName: "confirmToolInstall"
                text: qsTr("确认安装")
                kind: "major"
                glyph: "download"
                enabled: downloadRoute.valid && win.canInstallTool(box.item) && !!box.item.available
                onClicked: {
                    box.close();
                    toolsManager.install(box.row, false, downloadRoute.route);
                }
            }
        }
    }
}
