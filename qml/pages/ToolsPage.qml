import QtQuick
import QtQuick.Layouts
import "../dialogs"
import "../components"

ColumnLayout {
    readonly property var openInstaller: toolsManager.engines[0]?.choices ? (function() {
        const row = toolsManager.engines.findIndex(item => win.canInstallTool(item));
        installer.show(Math.max(0, row));
    }) : null
    readonly property bool canMatch: toolsManager.engines.length > 0
    function matchAI() {
        const r = studio.matchTool(false, toolsManager.engines)
        if (!r.ok) return win.dialogText("AI推荐", r.reason)
        const title = "AI推荐 · " + r.name
        const modelId = studio.current.id
        const switching = r.id !== win.engineId
        const detail = r.platform + (modelId ? " · 上下文 " + r.context + " Token · " + (r.vision ? "图片输入开" : "图片输入关") : "") + "\n" + r.reason
        const item = toolsManager.engines[r.row]
        if (!r.installed) {
            if (!win.canInstallTool(item))
                return win.dialogText(title, detail + "\n当前工具暂时无法安装。")
            win.ask(title, detail + "\n将预选安装包，确认安装后才会下载。", "选择安装包", function() {
                if (win.canInstallTool(toolsManager.engines[r.row])) installer.selectPackage(r)
            })
            return
        }
        if (!win.off || !win.canModify || !studio.canEditProfile || r.exceeds || (switching && win.anyDirty))
            return win.dialogText(title, detail + (r.exceeds ? "\n请先选择更小的模型。" :
                "\n请先停止服务、结束任务并处理未保存的设置。"))
        const action = switching ? "切换工具" : modelId ? "填入参数" : "选择模型"
        win.ask(title, detail + (switching ? "\n将切换当前推理工具。" : "") +
                (modelId ? "\n上下文和图片输入将填入启动参数，保存后生效。" : "\n选择模型后可匹配上下文。"),
                action, function() {
            if (!win.off || !win.canModify || !studio.canEditProfile || studio.current.id !== modelId ||
                    (switching && win.anyDirty)) return win.msg("状态已改变，请重新匹配")
            const item = toolsManager.engines[r.row]
            if (!item.custom && item.choice !== r.choice) toolsManager.variant(r.row, r.choice)
            if (switching) studio.chooseTool(r.id)
            if (win.engineId !== r.id) return
            if (!modelId) { win.page = 3; return }
            if (studio.current.id !== modelId) return win.msg("模型已改变，请重新匹配")
            win.edit("maxContext", r.context)
            win.edit("vision", r.vision)
            win.page = 1
        })
    }
    ToolInstaller { id: installer }
    spacing: win.gap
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
                            color: win.colors.muted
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
                        color: win.colors.muted
                    }
                    PanelTitle {
                        text: tool.modelData.current || "—"
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    LabelText {
                        text: tool.packages ? "匹配版本" : "最新稳定版"
                        color: win.colors.muted
                    }
                    PanelTitle {
                        text: tool.modelData.version || "未检查"
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    LabelText {
                        text: "本机备份"
                        color: win.colors.muted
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
                        color: win.colors.muted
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
