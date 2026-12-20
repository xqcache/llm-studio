import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import "../components"

ColumnLayout {
    id: overview
    objectName: "imageOverview"
    readonly property var service: win.pictures
    readonly property var last: service.gallery[0]
    readonly property string today: Qt.formatDate(new Date(), "yyyy-MM-dd")
    function toggleApi() {
        service.listen(!service.listening, Number(port.text), lan.checked, key.text);
    }
    spacing: 12
    Card {
        Layout.fillWidth: true
        Layout.preferredHeight: 134
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 18
            RowLayout {
                PanelTitle {
                    Layout.fillWidth: true
                    text: overview.service.profiles.find(p => p.id === overview.service.settings.selected)?.name || "未选择图片模型"
                }
                Pill {
                    text: overview.service.active ? "正在生成" : overview.service.loaded ? "模型驻留" : "未加载"
                }
                Btn {
                    text: "释放"
                    enabled: overview.service.loaded && !overview.service.active
                    onClicked: overview.service.release()
                }
                Btn {
                    text: "配置模型"
                    onClicked: win.imagePage(3)
                }
                Btn {
                    text: "进入工作台"
                    kind: "major"
                    onClicked: win.imagePage(9)
                }
            }
            LabelText {
                text: overview.service.status + "   " + overview.service.progress
                Layout.fillWidth: true
                color: win.colors.secondary
            }
            RowLayout {
                LabelText {
                    text: "空闲释放"
                }
                ChoiceBox {
                    id: idle
                    property var minutes: [0, 5, 15, 30, -1]
                    Layout.preferredWidth: 132
                    model: ["立即", "5 分钟", "15 分钟", "30 分钟", "常驻"]
                    currentIndex: minutes.indexOf(overview.service.settings.idle ?? 5)
                    onActivated: i => overview.service.configure(Object.assign({}, overview.service.settings, {
                            idle: minutes[i]
                        }))
                }
                LabelText {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignRight
                    text: studio.resources.ramFree !== undefined ? "可用内存 " + win.pretty(studio.resources.ramFree) + " · 剩余显存 " + win.pretty(studio.resources.gpuFree) : studio.memory + " 统一内存"
                    color: win.colors.muted
                }
            }
        }
    }
    RowLayout {
        spacing: 10
        Repeater {
            model: [["今日 / 图库总数", overview.service.gallery.filter(m => m.date.startsWith(overview.today)).length + " / " + overview.service.gallery.length], ["最近耗时", overview.last ? win.imageDuration(overview.last.seconds) : "—"], ["平均速度（含加载）", overview.last ? (overview.last.steps / overview.last.seconds).toFixed(2) + " it/s" : "—"], ["生成期间整机估算", overview.last?.wh ? overview.last.wh.toFixed(3) + " Wh" : "—"]]
            delegate: Card {
                required property var modelData
                Layout.preferredWidth: 180
                Layout.fillWidth: true
                Layout.preferredHeight: 92
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 14
                    LabelText {
                        text: modelData[0]
                        font.pixelSize: 12
                        color: win.colors.muted
                    }
                    PanelTitle {
                        text: modelData[1]
                        font.pixelSize: 20
                    }
                }
            }
        }
    }
    Card {
        Layout.fillWidth: true
        Layout.fillHeight: true
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 16
            RowLayout {
                PanelTitle {
                    Layout.fillWidth: true
                    text: "生成队列 · " + overview.service.jobs.length
                }
                LabelText {
                    text: "单张耗时含模型加载，不含排队"
                    font.pixelSize: 12
                    color: win.colors.muted
                }
                Btn { text: "图片库"; kind: "link"; onClicked: win.imagePage(10) }
            }
            ListView {
                id: queue
                objectName: "imageQueue"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: overview.service.jobs.concat(overview.service.gallery.slice(0, 8))
                ScrollBar.vertical: ScrollBar {}
                LabelText {
                    visible: !queue.count
                    anchors.centerIn: parent
                    text: "暂无生成任务"
                    color: win.colors.muted
                }
                delegate: RowLayout {
                    id: row
                    required property var modelData
                    required property int index
                    readonly property bool finished: !!modelData.url
                    readonly property bool running: !finished && index === 0 && overview.service.active
                    width: queue.width - 12
                    height: 52
                    spacing: 12
                    Pill {
                        text: row.finished ? "已完成" : row.running ? "生成中" : "等待中"
                    }
                    Image {
                        Layout.preferredWidth: 38
                        Layout.preferredHeight: 38
                        visible: row.finished
                        source: row.modelData.url || ""
                        asynchronous: true
                        sourceSize.width: 96
                        fillMode: Image.PreserveAspectFit
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 48
                        spacing: 2
                        LabelText {
                            Layout.fillWidth: true
                            text: row.modelData.prompt || ""
                            maximumLineCount: 1
                        }
                        LabelText {
                            Layout.fillWidth: true
                            text: row.modelData.model?.name || ""
                            color: win.colors.muted
                            font.pixelSize: 12
                        }
                    }
                    LabelText {
                        objectName: "queueSize" + row.index
                        text: win.imageSize(row.modelData)
                        Layout.preferredWidth: 110
                        horizontalAlignment: Text.AlignRight
                    }
                    LabelText {
                        objectName: "queueTime" + row.index
                        Layout.preferredWidth: 135
                        horizontalAlignment: Text.AlignRight
                        color: row.running ? win.colors.accent : win.colors.text
                        text: row.finished ? win.imageDuration(row.modelData.seconds) :
                              row.running ? overview.service.progress :
                              "已等 " + Math.max(0, Math.floor((overview.service.queueTime - row.modelData.queuedAt) / 1000)) + " 秒"
                    }
                    RowLayout {
                        Layout.preferredWidth: 144
                        Item { Layout.fillWidth: true }
                        LabelText {
                            visible: row.finished
                            text: (row.modelData.date || "").slice(5)
                            font.pixelSize: 12
                            color: win.colors.muted
                        }
                        Btn {
                            visible: !row.finished && row.index > 1
                            text: "优先"
                            onClicked: overview.service.promote(row.index)
                        }
                        Btn {
                            visible: !row.finished
                            text: "取消"
                            onClicked: overview.service.cancel(row.index)
                        }
                    }
                }
            }
        }
    }
    Card {
        Layout.fillWidth: true
        Layout.preferredHeight: 148
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 16
            RowLayout {
                PanelTitle {
                    text: "图片生成 API"
                    Layout.fillWidth: true
                }
                LabelText {
                    text: "仅供外部应用调用，工作台可直接生成"
                    color: win.colors.muted
                    font.pixelSize: 13
                }
            }
            RowLayout {
                enabled: !overview.service.listening
                LabelText {
                    text: "端口"
                }
                Field {
                    id: port
                    objectName: "imagePort"
                    Layout.preferredWidth: 94
                    text: String(overview.service.settings.port || 8091)
                }
                StudioCheck {
                    id: lan
                    objectName: "imageLan"
                    text: "局域网"
                    checked: !!overview.service.settings.lan
                }
                Field {
                    id: key
                    visible: lan.checked
                    echoMode: TextInput.Password
                    placeholderText: "API Key · 至少 16 位"
                    Layout.fillWidth: true
                }
            }
            LabelText {
                text: lan.checked ? "仅在可信网络使用 HTTP，密钥只在本次会话使用。" : "http://127.0.0.1:" + port.text + "/v1/images/generations · 按需加载模型"
                Layout.fillWidth: true
                color: win.colors.secondary
            }
        }
    }
}
