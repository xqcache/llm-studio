import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import "../components"

import "../dialogs"

ColumnLayout {
    id: lib
    objectName: "imageLibrary"
    function openEditor() {
        editor.show(current);
    }
    readonly property var service: win.pictures
    property bool parts: false
    function roleLabel(role) {
        return role === "encoder" ? "文本编码器" : role === "vae" ? "VAE" : "模型组件"
    }
    property string selection: service.settings.selected || ""
    readonly property var inventory: win.imageInventory.map(m => Object.assign({}, service.describe(m.model), m))
    readonly property var items: inventory.filter(m => m.part === parts && [m.name, m.repo, m.format, m.part ? roleLabel(m.componentRole) : ""].join(" ").toLowerCase().includes(term.text.trim().toLowerCase()))
    readonly property var current: items.find(m => (m.id || m.file) === selection) || items[0] || ({})
    readonly property var tool: service.engines.find(e => e.id === current.engine)
    readonly property var detail: {
        const all = [];
        for (const [key, label] of [["model", parts ? roleLabel(current.componentRole) : "主模型"], ["encoder", "文本编码器"], ["vae", "VAE"]]) {
            if (current[key])
                all.push(Object.assign({
                    label
                }, service.describe(current[key])));
        }
        return all;
    }
    spacing: win.gap
    Component.onCompleted: service.scan()
    ImageProfileEditor {
        id: editor
    }
    function choose() {
        if (!current.id) {
            editor.show(current);
            return;
        }
        win.imageDraft = {
            profile: current.id
        };
        service.configure(Object.assign({}, service.settings, {
            selected: current.id
        }));
        win.imagePage(9);
    }
    RowLayout {
        Segment {
            Layout.preferredWidth: 210
            labels: ["主模型", "模型组件"]
            selected: lib.parts ? 1 : 0
            onPick: pos => lib.parts = pos === 1
        }
        Field {
            id: term
            placeholderText: "搜索本地模型、作者或量化版本"
            Layout.fillWidth: true
        }
        Btn {
            glyph: "plus"
            text: "导入本地"
            onClicked: editor.show({})
        }
        Btn {
            glyph: "folder"
            text: "打开模型目录"
            onClicked: studio.reveal("models")
        }
    }
    RowLayout {
        Layout.fillHeight: true
        spacing: win.gap
        Card {
            Layout.fillHeight: true
            Layout.preferredWidth: lib.width * 0.34
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 14
                spacing: 12
                RowLayout {
                    PanelTitle {
                        text: lib.parts ? "模型组件" : "已安装"
                        Layout.fillWidth: true
                    }
                    LabelText {
                        text: lib.items.length + (lib.parts ? " 个组件" : " 个模型")
                        color: win.colors.muted
                    }
                    Btn {
                        glyph: "restart"
                        kind: "icon"
                        tip: "刷新文件"
                        onClicked: lib.service.scan()
                    }
                }
                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 8
                    model: lib.items
                    ScrollBar.vertical: ScrollBar {}
                    LabelText {
                        anchors.centerIn: parent
                        text: term.text ? "没有匹配项" : lib.parts ? "暂无已下载组件" : "暂无生图模型"
                        visible: !parent.count
                        color: win.colors.muted
                    }
                    delegate: Rectangle {
                        id: row
                        required property var modelData
                        readonly property bool selected: (modelData.id || modelData.file) === (lib.current.id || lib.current.file)
                        width: ListView.view.width
                        height: 106
                        radius: 12
                        color: selected ? win.colors.selected : mouse.containsMouse ? win.colors.hover : "transparent"
                        border.color: selected ? win.colors.focus : "transparent"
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
                                PanelTitle {
                                    text: lib.parts ? lib.roleLabel(row.modelData.componentRole) + " · " + row.modelData.name : row.modelData.name
                                    Layout.fillWidth: true
                                    elide: Text.ElideMiddle
                                }
                                LabelText {
                                    text: (row.modelData.repo.split("/")[0] || "本地导入") + "  ·  " + win.downloadSize(row.modelData.size)
                                    color: win.colors.muted
                                    font.pixelSize: 12
                                    Layout.fillWidth: true
                                }
                                RowLayout {
                                    Pill {
                                        text: row.modelData.format
                                    }
                                    Pill {
                                        visible: !!row.modelData.id && row.modelData.id === lib.service.settings.selected
                                        text: "已选中"
                                        color: win.colors.positiveBg
                                        ink: win.colors.positive
                                    }
                                }
                            }
                        }
                        MouseArea {
                            id: mouse
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: lib.selection = row.modelData.id || row.modelData.file
                        }
                    }
                }
            }
        }
        Card {
            Layout.fillWidth: true
            Layout.fillHeight: true
            ColumnLayout {
                visible: !lib.items.length
                anchors.centerIn: parent
                spacing: 12
                Avatar {
                    Layout.alignment: Qt.AlignHCenter
                    side: 58
                }
                PanelTitle {
                    Layout.alignment: Qt.AlignHCenter
                    text: term.text ? "没有匹配的文件" : lib.parts ? "管理生图组件" : "添加图片生成模型"
                    font.pixelSize: 19
                }
                LabelText {
                    text: lib.parts ? "在发现模型中下载编码器、VAE 或 LoRA" : "从模型仓库下载，或导入已有的权重和模型目录"
                    color: win.colors.muted
                    font.pixelSize: 13
                }
                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    Btn {
                        text: "导入本地"
                        visible: !lib.parts
                        onClicked: editor.show({})
                    }
                    Btn {
                        text: "发现模型"
                        glyph: "search"
                        kind: "major"
                        onClicked: win.imagePage(4)
                    }
                }
            }
            ColumnLayout {
                visible: !!lib.items.length
                anchors.fill: parent
                anchors.margins: 20
                spacing: 14
                RowLayout {
                    PanelTitle {
                        text: lib.current.name || ""
                        font.pixelSize: 20
                        Layout.fillWidth: true
                        elide: Text.ElideMiddle
                    }
                    Pill {
                        text: lib.current.format || ""
                    }
                    Btn {
                        text: "检查更新"
                        visible: !!lib.current.repo
                        kind: "soft"
                        enabled: !lib.service.searching
                        onClicked: lib.service.inspect(lib.current.repo, true)
                    }
                }
                LabelText {
                    text: lib.current.repo || "本地导入"
                    color: win.colors.accent
                    Layout.fillWidth: true
                    elide: Text.ElideMiddle
                }
                Rule {}
                RowLayout {
                    PanelTitle {
                        Layout.fillWidth: true
                        text: "文件与组件"
                    }
                    Pill {
                        visible: !!lib.tool
                        text: lib.tool?.name || ""
                    }
                }
                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: lib.detail
                    delegate: ColumnLayout {
                        required property var modelData
                        width: ListView.view.width
                        height: 80
                        RowLayout {
                            LabelText {
                                Layout.fillWidth: true
                                text: modelData.label
                                font.weight: Font.DemiBold
                            }
                            LabelText {
                                text: modelData.exists ? win.downloadSize(modelData.size) : "文件缺失"
                                color: modelData.exists ? win.colors.secondary : win.colors.danger
                            }
                        }
                        LabelText {
                            text: modelData.file
                            elide: Text.ElideMiddle
                            Layout.fillWidth: true
                            color: win.colors.muted
                            font.pixelSize: 12
                        }
                        Rule {}
                    }
                }
                SearchStatus {
                    running: lib.service.searching
                    label: lib.service.queryStatus
                }
                Hint {
                    text: lib.parts ? (lib.current.componentRole === "encoder" ? "文本编码器负责理解提示词。请在「主模型」中配置生图模型。"
                        : lib.current.componentRole === "vae" ? "VAE 负责在图像和潜在表示之间转换，生成时将结果解码为图片。"
                        : "在模型配置或工作台高级参数中选择此组件。") : lib.current.id ? "切换生图模型不会停止正在运行的语言服务。" : "请确认推理工具、模型架构和配套文件。"
                }
                RowLayout {
                    visible: !lib.parts
                    Btn {
                        visible: !!lib.current.id
                        text: "移除配置"
                        kind: "danger"
                        onClicked: {
                            const m = lib.current;
                            win.ask("移除模型配置？", "保留权重与全部组件。", "移除", () => lib.service.saveProfile({
                                    id: m.id,
                                    name: m.name,
                                    remove: true
                                }));
                        }
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    Btn {
                        visible: !!lib.current.id
                        text: "编辑配置"
                        onClicked: editor.show(lib.current)
                    }
                    Btn {
                        text: !lib.current.id ? "配置模型" : lib.current.id === lib.service.settings.selected ? "进入工作台" : "切换模型"
                        kind: "major"
                        onClicked: lib.choose()
                    }
                }
            }
        }
    }
    Connections {
        target: lib.service
        function onInspected(repo) {
            if (lib.current.repo !== repo)
                return;
            if (lib.service.candidates.some(e => lib.current.file === e.rel || lib.current.file.endsWith("/") && e.rel.startsWith(lib.current.file))) {
                win.msg("仓库版本已是最新");
            } else
                win.ask("仓库有新版本", "可在发现模型中查看并选择新版文件。现有文件将保留。", "查看版本", () => {
                    win.imagePage(4);
                    win.pictures.inspect(repo);
                });
        }
    }
}
