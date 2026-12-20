import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import "../components"

ColumnLayout {
    id: discover
    objectName: "imageDiscover"
    readonly property var service: win.pictures
    property var chosen: []
    readonly property double bytes: chosen.reduce((n, e) => n + e.size, 0)
    function search() {
        service.search(term.text.trim(), ["image", "lora", "all"][type.currentIndex]);
    }
    Connections {
        target: discover.service
        function onFound() {
            discover.chosen = [];
        }
    }
    RowLayout {
        ChoiceBox {
            id: type
            model: ["图片生成", "LoRA", "全部类型"]
            Layout.preferredWidth: 130
        }
        Field {
            id: term
            placeholderText: "搜索模型、组件或直接输入 作者/仓库"
            Layout.fillWidth: true
            onAccepted: discover.search()
        }
        Btn {
            text: "搜索"
            kind: "major"
            onClicked: discover.search()
        }
        Btn {
            text: "配置本地模型"
            onClicked: win.imagePage(3)
        }
    }
    RowLayout {
        Layout.fillHeight: true
        spacing: 14
        Card {
            Layout.preferredWidth: Math.max(240, discover.width * 0.34)
            Layout.fillHeight: true
            ListView {
                anchors.fill: parent
                anchors.margins: 12
                clip: true
                model: discover.service.results
                ScrollBar.vertical: ScrollBar {}
                LabelText {
                    visible: !parent.count
                    anchors.centerIn: parent
                    text: "输入关键词查找仓库"
                    color: win.colors.muted
                }
                delegate: ItemDelegate {
                    required property string modelData
                    width: ListView.view.width
                    contentItem: LabelText {
                        text: modelData
                        wrapMode: Text.WrapAnywhere
                        maximumLineCount: 3
                    }
                    onClicked: discover.service.inspect(modelData)
                }
            }
        }
        Card {
            Layout.fillWidth: true
            Layout.fillHeight: true
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 16
                PanelTitle {
                    text: discover.service.candidates[0]?.repo || "选择仓库以查看可下载文件"
                    Layout.fillWidth: true
                }
                LabelText {
                    text: "分体模型按需选择权重和组件，目录模型需包含配置及分片。"
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                    color: win.colors.muted
                }
                RowLayout {
                    Field {
                        id: filter
                        placeholderText: "过滤文件名"
                        Layout.fillWidth: true
                    }
                    Btn {
                        text: "全选当前"
                        onClicked: discover.chosen = list.model.slice()
                    }
                    Btn {
                        text: "清空"
                        onClicked: discover.chosen = []
                    }
                }
                ListView {
                    id: list
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: discover.service.candidates.filter(e => e.file.toLowerCase().includes(filter.text.toLowerCase()))
                    ScrollBar.vertical: ScrollBar {}
                    delegate: CheckDelegate {
                        id: entry
                        required property var modelData
                        width: ListView.view.width
                        checked: discover.chosen.some(e => e.url === modelData.url)
                        contentItem: RowLayout {
                            LabelText {
                                Layout.fillWidth: true
                                text: entry.modelData.file
                                wrapMode: Text.WrapAnywhere
                                maximumLineCount: 3
                                font.pixelSize: 13
                            }
                            LabelText {
                                text: win.downloadSize(entry.modelData.size)
                                color: win.colors.muted
                            }
                        }
                        onClicked: discover.chosen = checked ? discover.chosen.concat([modelData]) : discover.chosen.filter(e => e.url !== modelData.url)
                    }
                }
                RowLayout {
                    LabelText {
                        Layout.fillWidth: true
                        text: discover.chosen.length + " 个文件 · " + win.downloadSize(discover.bytes) + " · " + discover.service.estimate(discover.bytes)
                        font.pixelSize: 13
                    }
                    Btn {
                        kind: "major"
                        text: "下载所选"
                        enabled: discover.chosen.length > 0
                        onClicked: discover.service.download(discover.chosen)
                    }
                }
            }
        }
    }
}
