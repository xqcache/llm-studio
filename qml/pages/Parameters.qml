import QtQuick
import QtQuick.Layouts
import "../components"

ColumnLayout {
    spacing: win.gap
    RowLayout {
        PanelTitle {
            Layout.fillWidth: true
            text: win.has ? (win.editorTool.name || "未接入的工具") + "  ·  " + studio.current.family + "  ·  " + studio.current.quant : "尚未选择模型"
        }
        Segment {
            objectName: "profileTool"
            visible: toolsManager.engines.length > 1
            Layout.preferredWidth: 335
            labels: toolsManager.engines.map(e => e.name)
            selected: Math.max(0, toolsManager.engines.findIndex(e => e.id === win.editorId))
            onPick: index => win.parameterTab = toolsManager.engines[index].id
        }
    }
    RowLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: win.gap
        Repeater {
            model: 2
            Card {
                id: form
                required property int index
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.fillHeight: true
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: win.compact ? 15 : 21
                    spacing: win.compact ? 7 : 10
                    PanelTitle {
                        text: form.index === 0 ? (win.editorProfile.localWorker === false ? "服务要求" : "上下文与内存") : "推理与服务"
                    }
                    Rule {}
                    Repeater {
                        model: form.index === 0 ? (win.options?.memoryBudget === false ? ["maxContext"] : ["maxContext", "maxMemory"]) :
                                                 win.options?.hostResources && !win.editorProfile.mutablePort ? [] : ["port"]
                        RowLayout {
                            required property string modelData
                            LabelText {
                                text: ({
                                        maxContext: "上下文上限 (K)",
                                        maxMemory: "内存预算 (GiB)",
                                        port: "本地端口"
                                    })[modelData]
                                Layout.fillWidth: true
                            }
                            Field {
                                enabled: !win.externalService
                                Layout.preferredWidth: 135
                                objectName: "input_" + modelData
                                text: win.draft[modelData] === "" ? "" : parseInt(win.draft[modelData] || 0)
                                validator: IntValidator {
                                    bottom: modelData === "port" ? 1024 : modelData === "maxMemory" ? 8 : (win.options?.minContextK || 1)
                                    top: modelData === "port" ? 65535 : modelData === "maxMemory" ? 28 : (win.options?.maxContextK || 1024)
                                }
                                color: acceptableInput ? "#192333" : "#cc453f"
                                onTextEdited: {
                                    if (acceptableInput || win.options?.hostResources)
                                        win.edit(modelData, !text ? "" : modelData === "port" ? parseInt(text) :
                                                 parseInt(text) + (modelData === "maxContext" ? "K" : "G"));
                                }
                            }
                        }
                    }
                    RowLayout {
                        visible: form.index === 1 && !!win.options?.hostResources
                        LabelText { text: "模型 ID" }
                        Field {
                            objectName: "profileModelId"
                            enabled: !win.externalService
                            Layout.fillWidth: true
                            text: win.draft.modelId || ""
                            placeholderText: "服务公布的模型 ID"
                            maximumLength: 256
                            onTextEdited: win.edit("modelId", text)
                        }
                    }
                    LabelText {
                        visible: form.index === 1 && !!win.options?.hostResources
                        text: win.editorProfile.mutablePort ? "http://127.0.0.1:" + win.draft.port + "/v1" : win.editorProfile.apiBase || ""
                        color: "#637891"
                        Layout.fillWidth: true
                    }
                    Repeater {
                        model: win.options ? (form.index === 0 ? win.options.memoryFields : win.options.serviceFields) : []
                        OptionField {
                            required property string modelData
                            objectName: "profile_" + modelData
                            key: modelData
                            boxWidth: 135
                        }
                    }
                    Repeater {
                        model: form.index === 0 && win.options?.diskCache ? ["maxCacheDisk", "maxCacheDiskWrites"] : []
                        CacheLimit {
                            required property string modelData
                            key: modelData
                        }
                    }
                    Item {
                        visible: !!win.options?.hostResources
                        Layout.fillHeight: true
                    }
                    Hint {
                        visible: form.index === 0 && !!win.options?.memoryHint
                        text: win.options?.memoryHint || ""
                    }
                    Hint {
                        visible: form.index === 1 && !!win.options?.diskCache
                        text: "容量过低或写入额度耗尽可能缩短可用上下文。持久化开关控制重启后是否保留缓存。"
                    }
                    Hint {
                        visible: form.index === 1
                        text: win.options ? win.options.hint : ""
                    }
                }
            }
        }
    }
    Card {
        Layout.fillWidth: true
        Layout.preferredHeight: 100
        RowLayout {
            anchors.fill: parent
            anchors.margins: 15
            ColumnLayout {
                Layout.fillWidth: true
                LabelText {
                    text: win.externalService ? "已连接外部服务，可调整回复上限和温度" : win.editingOther ? "仅保存 " + win.editorTool.name + " 参数，不切换当前工具" : "按模型保存当前推理工具的启动配置"
                    font.weight: Font.Medium
                }
                Btn {
                    text: "查看启动配置"
                    kind: "link"
                    glyph: "log"
                    onClicked: win.dialogText("启动配置", JSON.stringify(win.draft, null, 2))
                }
            }
            Item {
                Layout.preferredWidth: 260
                Layout.fillHeight: true
                ApplyBar {
                    anchors.fill: parent
                }
            }
        }
    }
}
