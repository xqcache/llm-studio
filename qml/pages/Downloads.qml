import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import "../components"

ColumnLayout {
    spacing: win.gap
    RowLayout {
        ModelDownloadProxy {}
        LabelText {
            visible: library.sharedDownloads && (transfer.tasks.length > 0 || library.submitting)
            text: library.submitting ? "正在提交后台任务…" : "关闭窗口后，语言模型仍会继续下载"
            color: win.colors.secondary
        }
        Item { Layout.fillWidth: true }
        Btn { text: "推理工具"; onClicked: win.page = 7 }
    }
    Flickable {
        id: scroll
        Layout.fillWidth: true
        Layout.fillHeight: true
        contentHeight: stack.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        ColumnLayout {
            id: stack
            width: scroll.width - 12
            spacing: win.gap
            Repeater {
                model: toolsManager.jobs
                delegate: Card {
                    id: tool
                    required property var modelData
                    required property int index
                    visible: modelData.busy
                    Layout.fillWidth: true
                    Layout.preferredHeight: 112
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 18
                        RowLayout {
                            PanelTitle { Layout.fillWidth: true; text: toolsManager.engines[tool.index].name }
                            Pill { text: "推理工具" }
                            ToolActions { job: tool.modelData }
                        }
                        Meter {
                            label: tool.modelData.status + (tool.modelData.downloading && !tool.modelData.paused ? "    " + win.downloadSpeed(tool.modelData.speed) : "")
                            fraction: tool.modelData.progress
                            value: fraction > 0 ? Math.round(fraction * 100) + "%" : ""
                        }
                    }
                }
            }
            Repeater {
                model: transfer.tasks.concat(win.pictures.downloads)
                delegate: Card {
                    id: modelCard
                    required property var modelData
                    readonly property var task: modelData.status
                    readonly property bool paused: task.phase === "失败" || task.phase === "已暂停"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 143
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 18
                        RowLayout {
                            PanelTitle {
                                Layout.fillWidth: true
                                text: (modelCard.task.name || modelCard.task.id || "") + "  " + (modelCard.task.quant || "")
                                elide: Text.ElideMiddle
                            }
                            Pill { text: modelCard.task.phase || "" }
                            Btn {
                                enabled: modelCard.paused || modelCard.task.phase === "下载中"
                                text: modelCard.paused ? "继续" : "暂停"
                                onClicked: modelCard.paused ? modelCard.modelData.resume() : modelCard.modelData.pause()
                            }
                            Btn {
                                enabled: modelCard.task.phase !== "校验中" && modelCard.task.phase !== "安装中"
                                kind: "danger"
                                text: "取消"
                                onClicked: {
                                    const job = modelCard.modelData;
                                    const id = modelCard.task.id;
                                    win.ask("取消下载？", "仅删除这次任务的临时文件，保留已安装的模型。", "取消下载", function () {
                                        if (job && job.status.id === id) job.cancel();
                                    });
                                }
                            }
                        }
                        Meter {
                            label: win.downloadSize(modelCard.task.done) + " / " + win.downloadSize(modelCard.task.total)
                            fraction: modelCard.task.total ? modelCard.task.done / modelCard.task.total : 0
                            value: (fraction * 100).toFixed(1) + "%"
                        }
                        LabelText {
                            Layout.fillWidth: true
                            color: win.colors.muted
                            text: modelCard.task.error || "文件 " + Math.min(modelCard.task.index, modelCard.task.count) + " / " + modelCard.task.count +
                                (modelCard.task.phase === "下载中" ? "    " + win.downloadSpeed(modelCard.task.speed) : "") +
                                (modelCard.task.speed > 0 ? "    预计剩余 " + Math.ceil((modelCard.task.total - modelCard.task.done) / modelCard.task.speed) + " 秒" : "")
                        }
                    }
                }
            }
            Card {
                visible: !win.downloadCount
                Layout.fillWidth: true
                Layout.preferredHeight: 180
                PanelTitle {
                    anchors.centerIn: parent
                    text: library.busy ? "正在准备文件清单…" : "当前没有下载任务"
                }
            }
        }
    }
}
