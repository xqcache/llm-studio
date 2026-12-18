import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import "../components"

ColumnLayout {
    id: libPage
    spacing: win.gap
    property string selection: studio.current.id || ""
    property var filtered: library.models.filter(x => (x.repo + " " + x.quant + " " + x.family).toLowerCase().includes(keyword.text.trim().toLowerCase()))
    property var item: filtered.find(x => x.id === selection) || filtered[0] || ({})
    property var update: library.updates[item.id] || null
    property bool inUse: !win.off && item.id === studio.current.id
    property bool openActions: !transfer.status.id && !library.busy && win.canModify
    RowLayout {
        Segment {
            objectName: "libraryTabs"
            visible: !win.windows
            Layout.preferredWidth: 210
            labels: ["主模型", "模型组件"]
            selected: win.showDrafts ? 1 : 0
            onPick: pos => win.showDrafts = pos === 1
        }
        Item { visible: win.showDrafts; Layout.fillWidth: true }
        Field {
            visible: !win.showDrafts
            id: keyword
            Layout.fillWidth: true
            placeholderText: "搜索本地模型、作者或量化版本"
        }
        Btn {
            text: "打开模型目录"
            glyph: "folder"
            onClicked: studio.reveal("models")
        }
    }
    Loader {
        Layout.fillWidth: true
        Layout.fillHeight: true
        visible: active
        active: win.showDrafts && !win.windows
        source: "DraftComponents.qml"
    }
    RowLayout {
        visible: !win.showDrafts
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: win.gap
        Card {
            Layout.fillHeight: true
            Layout.preferredWidth: Math.max(290, libPage.width * .34)
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 13
                spacing: 12
                RowLayout {
                    Layout.leftMargin: 5
                    Layout.rightMargin: 6
                    PanelTitle {
                        text: "已安装"
                        Layout.fillWidth: true
                    }
                    LabelText {
                        text: libPage.filtered.length + " 个模型"
                        font.pixelSize: 13
                        color: "#728296"
                    }
                }
                ListView {
                    id: localList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 6
                    model: libPage.filtered
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Rectangle {
                        id: entry
                        required property var modelData
                        property bool selected: libPage.item.id === modelData.id
                        width: localList.width
                        height: 100
                        radius: 10
                        color: selected ? "#ecf5ff" : hover.hovered ? "#f6f8fc" : "white"
                        border.color: selected ? "#bcdcff" : "transparent"
                        RowLayout {
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 10
                            Avatar {
                                side: 39
                                Layout.alignment: Qt.AlignTop
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                PanelTitle {
                                    Layout.fillWidth: true
                                    text: entry.modelData.family
                                    font.pixelSize: 15
                                }
                                LabelText {
                                    Layout.fillWidth: true
                                    text: entry.modelData.repo.split("/")[0] + "  ·  " + win.pretty(entry.modelData.files.filter(x => x.role === "weight").reduce((sum, x) => sum + Number(x.size), 0))
                                    color: "#657a92"
                                    font.pixelSize: 13
                                }
                                RowLayout {
                                    Pill {
                                        text: entry.modelData.quant
                                    }
                                    Pill {
                                        visible: studio.current.id === entry.modelData.id
                                        text: win.off ? "已选中" : win.ready ? "运行中" : "使用中"
                                        color: "#ddf7ed"
                                        ink: "#08845c"
                                    }
                                }
                            }
                        }
                        HoverHandler {
                            id: hover
                            cursorShape: Qt.PointingHandCursor
                        }
                        TapHandler {
                            onTapped: libPage.selection = entry.modelData.id
                        }
                    }
                }
            }
        }
        Card {
            Layout.fillWidth: true
            Layout.fillHeight: true
            LabelText {
                visible: !libPage.item.id
                anchors.centerIn: parent
                text: "没有匹配的模型"
                color: "#708198"
            }
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 20
                spacing: 12
                visible: !!libPage.item.id
                RowLayout {
                    PanelTitle {
                        text: libPage.item.family || ""
                        font.pixelSize: 19
                        Layout.fillWidth: true
                    }
                    Pill {
                        text: libPage.item.quant || ""
                    }
                    Btn {
                        text: "检查更新"
                        kind: "soft"
                        visible: !libPage.item.managedExternally
                        enabled: libPage.openActions
                        onClicked: library.check(libPage.item.id)
                    }
                }
                LabelText {
                    Layout.fillWidth: true
                    text: libPage.item.repo || ""
                    font.pixelSize: 13
                    color: "#1376dd"
                }
                Rule {}
                RowLayout {
                    PanelTitle {
                        text: "文件与组件"
                        Layout.fillWidth: true
                        font.pixelSize: 14
                    }
                    Btn {
                        text: "校验 SHA-256"
                        kind: "link"
                        visible: !libPage.item.managedExternally
                        enabled: libPage.openActions
                        onClicked: library.verify(libPage.item.id)
                    }
                }
                ListView {
                    id: files
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: libPage.item.files || []
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Item {
                        id: part
                        required property var modelData
                        required property int index
                        width: files.width
                        height: 67
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.topMargin: 7
                            anchors.bottomMargin: 6
                            spacing: 4
                            RowLayout {
                                LabelText {
                                    Layout.fillWidth: true
                                    font.weight: Font.Medium
                                    text: part.modelData.role === "vision" ? "视觉投影" : "权重分片 " + (part.index + 1)
                                }
                                LabelText {
                                    text: win.pretty(part.modelData.size)
                                    font.pixelSize: 13
                                }
                            }
                            LabelText {
                                Layout.fillWidth: true
                                text: (part.modelData.path || "").split("/").pop()
                                elide: Text.ElideMiddle
                                color: "#63758f"
                                font.pixelSize: 12
                            }
                            Rule {}
                        }
                    }
                }
                RowLayout {
                    visible: !!libPage.item.draft
                    LabelText {
                        text: "草稿模型"
                        font.weight: Font.Medium
                    }
                    LabelText {
                        Layout.fillWidth: true
                        text: libPage.item.draft || ""
                        font.pixelSize: 12
                        color: "#677890"
                    }
                    Pill {
                        text: "共享文件"
                        color: "#f0ecff"
                        ink: "#7750b9"
                    }
                }
                Hint {
                    text: libPage.item.managedExternally ? "从本机路径引用模型及组件，文件由现有工具管理。" : library.busy ? library.notice : libPage.update ? "发现 " + libPage.update.names.length + " 个变化文件，共 " + win.pretty(libPage.update.size) : libPage.inUse ? "当前模型正在使用中，停止服务后可更新或删除。" : "按分片核对版本，删除时保留共享文件。"
                }
                RowLayout {
                    Btn {
                        text: "删除模型"
                        glyph: "trash"
                        kind: "danger"
                        visible: !libPage.item.managedExternally
                        enabled: libPage.openActions && !libPage.inUse
                        onClicked: {
                            let m = libPage.item;
                            win.ask("删除本地模型？", m.repo + " · " + m.quant + "\n将移到废纸篓，共 " + win.pretty(library.bytesToRemove(m.id)) + "。共享组件将保留。", "确认删除", function () {
                                library.remove(m.id);
                            });
                        }
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    Btn {
                        text: "更新分片"
                        visible: !!libPage.update
                        enabled: libPage.openActions && !libPage.inUse
                        kind: "major"
                        onClicked: {
                            let m = libPage.item;
                            win.ask("下载变化的分片", libPage.update.names.join("\n") + "\n" + win.pretty(libPage.update.size), "更新", function () {
                                library.update(m.id);
                                win.page = 5;
                            });
                        }
                    }
                    Btn {
                        text: libPage.item.id === studio.current.id ? "启动参数" : "切换模型"
                        kind: "soft"
                        enabled: win.canModify && libPage.item.id !== transfer.status.id
                        onClicked: if (libPage.item.id === studio.current.id)
                            win.page = 1
                        else
                            win.switchTo(libPage.item)
                    }
                }
            }
        }
    }
}
