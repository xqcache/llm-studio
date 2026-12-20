import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import "../components"

ColumnLayout {
    id: tools
    objectName: "imageTools"
    readonly property var service: win.pictures
    spacing: 16
    Repeater {
        model: tools.service.engines
        delegate: Card {
            id: tool
            required property var modelData
            Layout.fillWidth: true
            Layout.preferredHeight: 148
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 20
                RowLayout {
                    PanelTitle {
                        text: tool.modelData.name
                    }
                    Pill {
                        text: tool.modelData.version
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    Btn {
                        text: "回退"
                        visible: tool.modelData.rollback
                        onClicked: win.ask("回退推理工具？", "保留当前版本以便恢复。", "回退", () => tools.service.manage(tool.modelData.id, false))
                    }
                    Btn {
                        text: "卸载"
                        kind: "danger"
                        visible: tool.modelData.installed
                        onClicked: win.ask("卸载当前版本？", "移入废纸篓，保留模型、历史和独立运行环境。", "卸载", () => tools.service.manage(tool.modelData.id, true))
                    }
                    Btn {
                        text: tool.modelData.installed ? "更新" : "安装"
                        enabled: !tools.service.installation
                        kind: "major"
                        onClicked: win.ask(text + " " + tool.modelData.name, tool.modelData.directory ? "从官方发行包安装 uv，管理独立 Python 环境及模型依赖。" : "从官方 GitHub 下载并校验适合此平台的发行包。", text, () => tools.service.install(tool.modelData.id))
                    }
                }
                LabelText {
                    text: tool.modelData.directory ? "Apple Silicon · MLX · 独立 Python 环境" : win.windows ? "Windows x64 · Vulkan" : "Apple Silicon · Metal"
                    color: win.colors.secondary
                }
                LabelText {
                    text: studio.base + "/engines/images/" + tool.modelData.id
                    color: win.colors.muted
                    Layout.fillWidth: true
                    elide: Text.ElideMiddle
                }
            }
        }
    }
    LabelText {
        text: tools.service.installation
        color: win.colors.accent
    }
    RowLayout {
        Btn {
            text: "管理生图模型"
            onClicked: win.imagePage(3)
        }
        Btn {
            text: "释放已加载模型"
            visible: tools.service.loaded
            enabled: !tools.service.active
            onClicked: tools.service.release()
        }
    }
    Item {
        Layout.fillHeight: true
    }
}
