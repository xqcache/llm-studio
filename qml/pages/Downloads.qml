import QtQuick
import QtQuick.Layouts
import "../components"

ColumnLayout {
    id: downloads
    property var task: transfer.status
    property bool paused: task.phase === "失败" || task.phase === "已暂停"
    property real fraction: task.total ? task.done / task.total : 0
    spacing: win.gap
    RowLayout {
        SourceSwitch {}
        Item {
            Layout.fillWidth: true
        }
        Btn {
            text: "本地模型"
            glyph: "cube"
            onClicked: win.page = 3
        }
    }
    Card {
        Layout.fillWidth: true
        Layout.preferredHeight: 265
        ColumnLayout {
            visible: !!downloads.task.id
            anchors.fill: parent
            anchors.margins: 22
            spacing: 13
            RowLayout {
                Avatar {
                    side: 44
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    PanelTitle {
                        Layout.fillWidth: true
                        text: downloads.task.name || ""
                    }
                    LabelText {
                        color: "#6b7d98"
                        font.pixelSize: 13
                        text: (downloads.task.quant || "") + "　·　文件 " + Math.min(downloads.task.index, downloads.task.count) + " / " + downloads.task.count
                    }
                }
                Pill {
                    text: downloads.task.phase || ""
                }
            }
            Meter {
                label: win.pretty(downloads.task.done) + " / " + win.pretty(downloads.task.total)
                fraction: downloads.fraction
                value: (downloads.fraction * 100).toFixed(1) + "%"
            }
            RowLayout {
                LabelText {
                    Layout.fillWidth: true
                    color: "#687c94"
                    text: downloads.task.speed > 0 ? (downloads.task.speed / 1048576).toFixed(1) + " MiB/s　预计剩余 " + Math.ceil((downloads.task.total - downloads.task.done) / downloads.task.speed) + " 秒" : downloads.task.error || downloads.task.phase || ""
                }
                Btn {
                    enabled: downloads.task.phase !== "校验中"
                    text: downloads.paused ? "继续" : "暂停"
                    glyph: downloads.paused ? "play" : "pause"
                    onClicked: if (downloads.paused)
                        transfer.resume()
                    else
                        transfer.pause()
                }
                Btn {
                    enabled: downloads.task.phase !== "校验中"
                    kind: "danger"
                    text: "取消"
                    onClicked: win.ask("取消下载？", "仅删除这次任务的临时文件，保留已安装的模型。", "取消下载", function () {
                        transfer.cancel();
                    })
                }
            }
            Hint {
                text: downloads.task.error || "每个文件都将在安装前校验。更改代理后，暂停再继续即可切换下载连接。"
            }
        }
        Column {
            visible: !downloads.task.id
            anchors.centerIn: parent
            spacing: 15
            Glyph {
                glyph: "download"
                side: 36
                tint: "blue"
                anchors.horizontalCenter: parent.horizontalCenter
            }
            PanelTitle {
                text: library.busy ? "正在准备文件清单…" : "当前没有下载任务"
                anchors.horizontalCenter: parent.horizontalCenter
            }
            Btn {
                text: "发现模型"
                kind: "soft"
                onClicked: win.page = 4
                anchors.horizontalCenter: parent.horizontalCenter
            }
        }
    }
    Hint {
        text: "一次处理一个模型。意外退出后，重新选择同一仓库和版本会复用已有的部分文件。"
    }
    Item {
        Layout.fillHeight: true
    }
}
