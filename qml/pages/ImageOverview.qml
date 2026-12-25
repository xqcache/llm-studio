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
                    text: overview.service.profiles.find(p => p.id === overview.service.settings.selected)?.name || qsTr("未选择图片模型")
                }
                Pill {
                    text: overview.service.active ? qsTr("正在生成") : overview.service.loaded ? qsTr("模型驻留") : qsTr("未加载")
                }
                Btn {
                    text: qsTr("释放")
                    enabled: overview.service.loaded && !overview.service.active
                    onClicked: overview.service.release()
                }
                Btn {
                    text: qsTr("配置模型")
                    onClicked: win.imagePage(3)
                }
                Btn {
                    text: qsTr("进入工作台")
                    kind: "major"
                    onClicked: win.imagePage(9)
                }
            }
            LabelText {
                text: win.ui(overview.service.status) + "   " + win.ui(overview.service.progress)
                Layout.fillWidth: true
                color: win.colors.secondary
            }
            RowLayout {
                LabelText {
                    text: qsTr("空闲释放")
                }
                ChoiceBox {
                    id: idle
                    property var minutes: [0, 5, 15, 30, -1]
                    Layout.preferredWidth: 132
                    model: [qsTr("立即"), qsTr("5 分钟"), qsTr("15 分钟"), qsTr("30 分钟"), qsTr("常驻")]
                    currentIndex: minutes.indexOf(overview.service.settings.idle ?? 5)
                    onActivated: i => overview.service.configure(Object.assign({}, overview.service.settings, {
                            idle: minutes[i]
                        }))
                }
                LabelText {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignRight
                    text: studio.resources.ramFree !== undefined ? qsTr("可用内存 ") + win.pretty(studio.resources.ramFree) + qsTr(" · 剩余显存 ") + win.pretty(studio.resources.gpuFree) : studio.memory + qsTr(" 统一内存")
                    color: win.colors.muted
                }
            }
        }
    }
    RowLayout {
        spacing: 10
        Repeater {
            model: [[qsTr("今日 / 图库总数"), overview.service.gallery.filter(m => m.date.startsWith(overview.today)).length + " / " + overview.service.gallery.length], [qsTr("最近耗时"), overview.last ? win.imageDuration(overview.last.seconds) : "—"], [qsTr("平均速度（含加载）"), overview.last ? (overview.last.steps / overview.last.seconds).toFixed(2) + " it/s" : "—"], [qsTr("生成期间整机估算"), overview.last?.wh ? overview.last.wh.toFixed(3) + " Wh" : "—"]]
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
                    text: qsTr("生成队列 · ") + overview.service.jobs.length
                }
                LabelText {
                    text: qsTr("单张耗时含模型加载，不含排队")
                    font.pixelSize: 12
                    color: win.colors.muted
                }
                Btn { text: qsTr("图片库"); kind: "link"; onClicked: win.imagePage(10) }
            }
            // The header owns column geometry. Only the prompt column stretches.
            component Heading: LabelText {
                font.pixelSize: 12
                color: win.colors.muted
                horizontalAlignment: Text.AlignRight
            }
            Row {
                id: columns
                visible: queue.count > 0
                Layout.fillWidth: true
                Layout.rightMargin: 12
                Layout.preferredWidth: 0
                spacing: 12
                Heading { id: stateColumn; width: 56; text: qsTr("状态"); horizontalAlignment: Text.AlignHCenter }
                Heading { id: previewColumn; width: 38; text: qsTr("预览"); horizontalAlignment: Text.AlignHCenter }
                Heading {
                    id: promptColumn
                    objectName: "queuePromptHeader"
                    width: Math.max(0, columns.width - stateColumn.width - previewColumn.width -
                                    sizeColumn.width - timeColumn.width - actionColumn.width - 5 * columns.spacing)
                    text: qsTr("提示词 / 模型")
                    horizontalAlignment: Text.AlignLeft
                }
                Heading { id: sizeColumn; objectName: "queueSizeHeader"; width: 108; text: qsTr("分辨率") }
                Heading { id: timeColumn; objectName: "queueTimeHeader"; width: 126; text: qsTr("耗时") }
                Heading { id: actionColumn; objectName: "queueActionHeader"; width: 148; text: qsTr("完成时间 / 操作") }
            }
            Rule { visible: columns.visible }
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
                    text: qsTr("暂无生成任务")
                    color: win.colors.muted
                }
                delegate: Item {
                    id: row
                    required property var modelData
                    required property int index
                    readonly property bool finished: !!modelData.url
                    readonly property bool running: !finished && index === 0 && overview.service.active
                    width: columns.width
                    height: 52
                    Pill {
                        x: stateColumn.x
                        width: stateColumn.width
                        anchors.verticalCenter: parent.verticalCenter
                        text: row.finished ? qsTr("已完成") : row.running ? qsTr("生成中") : qsTr("等待中")
                    }
                    Image {
                        x: previewColumn.x
                        width: previewColumn.width
                        height: width
                        anchors.verticalCenter: parent.verticalCenter
                        visible: row.finished
                        source: row.modelData.url || ""
                        asynchronous: true
                        sourceSize.width: 96
                        fillMode: Image.PreserveAspectFit
                    }
                    Column {
                        x: promptColumn.x
                        width: promptColumn.width
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 2
                        LabelText {
                            objectName: "queuePrompt" + row.index
                            width: parent.width
                            text: row.modelData.prompt || ""
                            maximumLineCount: 1
                        }
                        LabelText {
                            width: parent.width
                            text: row.modelData.model?.name || ""
                            color: win.colors.muted
                            font.pixelSize: 12
                            maximumLineCount: 1
                        }
                    }
                    LabelText {
                        objectName: "queueSize" + row.index
                        x: sizeColumn.x
                        width: sizeColumn.width
                        anchors.verticalCenter: parent.verticalCenter
                        text: win.imageSize(row.modelData)
                        horizontalAlignment: Text.AlignRight
                    }
                    LabelText {
                        objectName: "queueTime" + row.index
                        x: timeColumn.x
                        width: timeColumn.width
                        anchors.verticalCenter: parent.verticalCenter
                        horizontalAlignment: Text.AlignRight
                        color: row.running ? win.colors.accent : win.colors.text
                        text: row.finished ? win.imageDuration(row.modelData.seconds) :
                              row.running ? win.ui(overview.service.progress) :
                              qsTr("已等 ") + Math.max(0, Math.floor((overview.service.queueTime - row.modelData.queuedAt) / 1000)) + qsTr(" 秒")
                    }
                    RowLayout {
                        objectName: "queueAction" + row.index
                        x: actionColumn.x
                        width: actionColumn.width
                        anchors.verticalCenter: parent.verticalCenter
                        Item { Layout.fillWidth: true }
                        LabelText {
                            visible: row.finished
                            text: (row.modelData.date || "").slice(5)
                            font.pixelSize: 12
                            color: win.colors.muted
                        }
                        Btn {
                            visible: !row.finished && row.index > 1
                            text: qsTr("优先")
                            onClicked: overview.service.promote(row.index)
                        }
                        Btn {
                            visible: !row.finished
                            text: qsTr("取消")
                            onClicked: overview.service.cancel(row.index)
                        }
                    }
                    Rule {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        visible: row.index < queue.count - 1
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
                    text: qsTr("图片生成 API")
                    Layout.fillWidth: true
                }
                LabelText {
                    text: qsTr("仅供外部应用调用，工作台可直接生成")
                    color: win.colors.muted
                    font.pixelSize: 13
                }
            }
            RowLayout {
                enabled: !overview.service.listening
                LabelText {
                    text: qsTr("端口")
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
                    text: qsTr("局域网")
                    checked: !!overview.service.settings.lan
                }
                Field {
                    id: key
                    visible: lan.checked
                    echoMode: TextInput.Password
                    placeholderText: qsTr("API Key · 至少 16 位")
                    Layout.fillWidth: true
                }
            }
            LabelText {
                text: lan.checked ? qsTr("仅在可信网络使用 HTTP，密钥只在本次会话使用。") : "http://127.0.0.1:" + port.text + qsTr("/v1/images/generations · 按需加载模型")
                Layout.fillWidth: true
                color: win.colors.secondary
            }
        }
    }
}
