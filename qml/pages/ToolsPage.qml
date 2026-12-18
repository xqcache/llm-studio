import QtQuick
import QtQuick.Layouts
import "../dialogs"
import "../components"

ColumnLayout {
    readonly property var openInstaller: toolsManager.engines[0]?.choices ? (function() {
        const row = toolsManager.engines.findIndex(item => win.canInstallTool(item));
        installer.show(Math.max(0, row));
    }) : null
    ToolInstaller { id: installer }
    spacing: win.gap
    Card {
        Layout.fillWidth: true
        Layout.preferredHeight: win.compact ? 52 : 66
        RowLayout {
            anchors.fill: parent
            anchors.margins: 20
            SourceSwitch {
                toolDownloads: true
            }
            Item {
                Layout.fillWidth: true
            }
            LabelText {
                text: toolsManager.platform
                font.pixelSize: 13
                color: "#687a90"
            }
        }
    }
    Repeater {
        model: toolsManager.engines
        delegate: Card {
            id: tool
            required property int index
            required property var modelData
            Layout.fillWidth: true
            property bool packages: !!modelData.choices
            Layout.preferredHeight: packages ? (win.compact ? 161 : 187) : 320
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: tool.packages ? 13 : 23
                spacing: tool.packages ? 6 : 14
                RowLayout {
                    spacing: 13
                    Glyph {
                        glyph: "logo"
                        side: 48
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        RowLayout {
                            PanelTitle {
                                text: tool.modelData.name
                                font.pixelSize: 21
                            }
                            Pill {
                                text: tool.modelData.current && tool.modelData.id === win.engineId ? "当前工具" : tool.modelData.current ? "已安装" : "未安装"
                            }
                            Pill {
                                visible: !!tool.modelData.available
                                text: "可更新"
                            }
                        }
                        LabelText {
                            text: tool.modelData.directory
                            font.pixelSize: 13
                            color: "#637591"
                        }
                    }
                    ChoiceBox {
                        visible: tool.packages
                        Layout.preferredWidth: 154
                        Layout.preferredHeight: 34
                        model: tool.modelData.choices || []
                        currentIndex: tool.modelData.choice || 0
                        enabled: !tool.modelData.active && !tool.modelData.custom
                        onActivated: index => toolsManager.variant(tool.index, index)
                    }
                    Btn {
                        text: "发布说明"
                        glyph: "external"
                        kind: "link"
                        onClicked: toolsManager.notes(tool.index)
                    }
                    Btn {
                        objectName: "checkTools"
                        text: "检查更新"
                        glyph: "restart"
                        enabled: !tool.modelData.active && !tool.modelData.custom
                        onClicked: toolsManager.check(tool.index)
                    }
                }
                Rule {}
                RowLayout {
                    LabelText {
                        text: "当前版本"
                        color: "#698099"
                    }
                    PanelTitle {
                        text: tool.modelData.current || "—"
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    LabelText {
                        text: tool.packages ? "匹配版本" : "最新稳定版"
                        color: "#698099"
                    }
                    PanelTitle {
                        text: tool.modelData.version || "未检查"
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    LabelText {
                        text: "本机备份"
                        color: "#698099"
                    }
                    PanelTitle {
                        text: tool.modelData.backup || "无"
                    }
                }
                Hint {
                    visible: !tool.packages
                    text: "更新前请停止服务。安装前会校验 SHA-256 和启动参数，保留模型、配置及上一个工具版本。"
                }
                RowLayout {
                    visible: !!tool.modelData.active
                    Meter {
                        label: tool.modelData.task.status + (tool.modelData.task.downloading && !tool.modelData.task.paused ? "    " + win.downloadSpeed(tool.modelData.task.speed) : "")
                        value: Math.round(tool.modelData.task.progress * 100) + "%"
                        fraction: tool.modelData.task.progress
                    }
                    ToolActions { job: tool.modelData.task }
                }
                RowLayout {
                    visible: !tool.packages || !tool.modelData.active
                    LabelText {
                        Layout.fillWidth: true
                        text: tool.packages && win.toolInUse(tool.modelData.id) ? "正在使用，停止服务后可更新或回退此工具。" :
                              tool.modelData.task.status || tool.modelData.hint || "更新来源  ·  " + tool.modelData.source
                        font.pixelSize: 13
                        color: "#60748d"
                    }
                    Btn {
                        objectName: "rollbackTool_" + tool.modelData.id
                        text: "回退版本"
                        enabled: win.canInstallTool(tool.modelData) && !!tool.modelData.backup && tool.modelData.backup !== tool.modelData.current
                        onClicked: win.ask("回退 " + tool.modelData.name, "恢复到 " + tool.modelData.backup + "，并将当前版本保留为备份。", "回退", function () {
                            toolsManager.install(tool.index, true);
                        })
                    }
                    Btn {
                        objectName: "installTool_" + tool.modelData.id
                        text: tool.modelData.current ? "下载并更新" : "下载安装"
                        glyph: "download"
                        kind: "major"
                        enabled: win.canInstallTool(tool.modelData) && (tool.packages || !!tool.modelData.available)
                        onClicked: if (tool.packages) installer.show(tool.index); else win.ask(text + " " + tool.modelData.name, "从 " + tool.modelData.source + " 下载 " + tool.modelData.version + (tool.modelData.size ? "（" + win.pretty(tool.modelData.size) + "）" : "") + "。校验 SHA-256 后安装，只保留上一版。", "确认安装", function () {
                            toolsManager.install(tool.index, false);
                        })
                    }
                    Btn {
                        text: "选择工具"
                        visible: !!tool.modelData.modelEntry?.id
                        enabled: win.canModify && !!tool.modelData.modelEntry?.id && tool.modelData.id !== win.engineId
                        onClicked: win.selectTool(tool.modelData.id)
                    }
                }
            }
        }
    }
    Item {
        Layout.fillHeight: true
    }
}
