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
    property bool inUse: !win.off && item.id === studio.current.id
    property bool openActions: !transfer.tasks.length && !library.busy && win.canModify
    RowLayout {
        Segment {
            objectName: "libraryTabs"
            visible: library.draftEngines().length > 0
            Layout.preferredWidth: 210
            labels: [qsTr("主模型"), qsTr("模型组件")]
            selected: win.showDrafts ? 1 : 0
            onPick: pos => win.showDrafts = pos === 1
        }
        Item { visible: win.showDrafts; Layout.fillWidth: true }
        Field {
            visible: !win.showDrafts
            id: keyword
            Layout.fillWidth: true
            placeholderText: qsTr("搜索本地模型、作者或量化版本")
        }
        Btn {
            text: qsTr("打开模型目录")
            glyph: "folder"
            onClicked: studio.reveal("models")
        }
    }
    Loader {
        Layout.fillWidth: true
        Layout.fillHeight: true
        visible: active
        active: win.showDrafts
        source: "DraftComponents.qml"
        onLoaded: if (libPage.item.id) item.targetId = libPage.item.id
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
                        text: qsTr("已安装")
                        Layout.fillWidth: true
                    }
                    LabelText {
                        text: libPage.filtered.length + qsTr(" 个模型")
                        font.pixelSize: 13
                        color: win.colors.muted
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
                        color: selected ? win.colors.selected : hover.hovered ? win.colors.hover : win.colors.panel
                        border.color: selected ? win.colors.strongBorder : "transparent"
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
                                    color: win.colors.muted
                                    font.pixelSize: 13
                                }
                                RowLayout {
                                    Pill {
                                        text: entry.modelData.quant
                                    }
                                    Pill {
                                        visible: studio.current.id === entry.modelData.id
                                        text: win.off ? qsTr("已选中") : win.ready ? qsTr("运行中") : qsTr("使用中")
                                        color: win.colors.positiveBg
                                        ink: win.colors.positive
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
                text: qsTr("没有匹配的模型")
                color: win.colors.muted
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
                        text: qsTr("更新与组件")
                        kind: "soft"
                        visible: !libPage.item.managedExternally
                        enabled: libPage.openActions
                        onClicked: win.showModelFiles(libPage.item.id)
                    }
                }
                LabelText {
                    Layout.fillWidth: true
                    text: libPage.item.repo || ""
                    font.pixelSize: 13
                    color: win.colors.accent
                }
                Rule {}
                RowLayout {
                    PanelTitle {
                        text: qsTr("文件与组件")
                        Layout.fillWidth: true
                        font.pixelSize: 14
                    }
                    Btn {
                        text: qsTr("校验 SHA-256")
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
                                    text: part.modelData.role === "vision" ? qsTr("视觉投影") : qsTr("权重分片 ") + (part.index + 1)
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
                                color: win.colors.muted
                                font.pixelSize: 12
                            }
                            Rule {}
                        }
                    }
                }
                LabelText { visible: !!libPage.item.draft || Object.keys(libPage.item.draftBindings || {}).length > 0; text: qsTr("DFlash2 · 已关联") }
                Hint {
                    text: libPage.item.managedExternally ? qsTr("从本机路径引用模型及组件，文件由现有工具管理。") : library.busy ? win.ui(library.notice) : libPage.inUse ? qsTr("当前模型正在使用中，停止服务后可更新或删除。") : qsTr("按分片核对版本，删除时保留共享文件。")
                }
                RowLayout {
                    Btn {
                        text: qsTr("删除模型")
                        glyph: "trash"
                        kind: "danger"
                        visible: !libPage.item.managedExternally
                        enabled: libPage.openActions && !libPage.inUse
                        onClicked: {
                            let m = libPage.item;
                            win.ask(qsTr("删除本地模型？"), m.repo + " · " + m.quant + qsTr("\n将移到废纸篓，共 ") + win.pretty(library.bytesToRemove(m.id)) + qsTr("。共享组件将保留。"), qsTr("确认删除"), function () {
                                library.remove(m.id);
                            });
                        }
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    Btn {
                        readonly property bool selectedModel: libPage.item.id === studio.current.id && !win.needsTool(libPage.item)
                        text: selectedModel ? qsTr("启动参数") : qsTr("切换模型")
                        kind: "soft"
                        enabled: win.canModify && !transfer.tasks.some(t => t.status.id === libPage.item.id)
                        onClicked: if (selectedModel)
                            win.page = 1
                        else
                            win.switchTo(libPage.item)
                    }
                }
            }
        }
    }
}
