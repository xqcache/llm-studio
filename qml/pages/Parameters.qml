import QtQuick
import QtQuick.Layouts
import "../components"

ColumnLayout {
    spacing: win.gap
    PanelTitle {
        objectName: "currentEngineTitle"
        Layout.fillWidth: true
        text: (win.engine.name || win.engineId) + "  ·  " + (win.has ? studio.current.family + "  ·  " + studio.current.quant : qsTr("尚未选择模型"))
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
                        text: form.index === 0 ? (win.editorProfile.localWorker === false ? qsTr("服务要求") : qsTr("上下文与内存")) : qsTr("推理与服务")
                    }
                    Rule {}
                    Repeater {
                        model: form.index === 0 ? (win.options?.memoryBudget === false ? ["maxContext"] : ["maxContext", "maxMemory"]) :
                                                 win.options?.hostResources && !win.editorProfile.mutablePort ? [] : ["port"]
                        RowLayout {
                            required property string modelData
                            LabelText {
                                text: ({
                                        maxContext: qsTr("上下文上限 (K)"),
                                        maxMemory: qsTr("内存预算 (GiB)"),
                                        port: qsTr("本地端口")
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
                                color: acceptableInput ? win.colors.text : win.colors.danger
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
                        LabelText { text: qsTr("模型 ID") }
                        Field {
                            objectName: "profileModelId"
                            enabled: !win.externalService
                            Layout.fillWidth: true
                            text: win.draft.modelId || ""
                            placeholderText: qsTr("服务公布的模型 ID")
                            maximumLength: 256
                            onTextEdited: win.edit("modelId", text)
                        }
                    }
                    LabelText {
                        visible: form.index === 1 && !!win.options?.hostResources
                        text: win.editorProfile.mutablePort ? "http://127.0.0.1:" + win.draft.port + "/v1" : win.editorProfile.apiBase || ""
                        color: win.colors.muted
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
                    RowLayout {
                        visible: form.index === 1 && win.engineId === "splash"
                        Option {
                            objectName: form.index === 1 ? "draftEnabled" : ""
                            Layout.fillWidth: true
                            enabled: !!studio.current.draft
                            toggle: true
                            label: qsTr("DFlash2 推测解码")
                            value: !!studio.current.draft && win.draft.draftEnabled !== false
                            onEdited: v => win.edit("draftEnabled", v)
                        }
                        Btn {
                            text: studio.current.draft ? qsTr("管理组件") : qsTr("关联组件")
                            kind: "link"
                            onClicked: { win.showDrafts = true; win.page = 3; }
                        }
                    }
                    Hint {
                        visible: form.index === 1 && !!win.options?.diskCache && !win.compact
                        text: qsTr("容量过低或写入额度耗尽可能缩短可用上下文。持久化开关控制重启后是否保留缓存。")
                    }
                    Hint {
                        visible: form.index === 1
                        text: win.options ? win.ui(win.options.hint) : ""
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
                    text: win.externalService ? qsTr("已连接外部服务，可调整回复上限和温度") : qsTr("按模型保存当前推理工具的启动配置")
                    font.weight: Font.Medium
                }
                Btn {
                    text: qsTr("查看启动配置")
                    kind: "link"
                    glyph: "log"
                    onClicked: win.dialogText(qsTr("启动配置"), JSON.stringify(win.draft, null, 2))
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
