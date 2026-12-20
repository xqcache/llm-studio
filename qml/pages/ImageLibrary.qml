import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import "../components"

ColumnLayout {
    id: lib
    objectName: "imageLibrary"
    readonly property var service: win.pictures
    property int selectedEngine: 0
    property string selectedKind: ""
    readonly property var tool: service.engines[selectedEngine] || ({})
    readonly property var kind: tool.kinds?.find(k => k.id === selectedKind) || ({})
    property string key: ""
    property var target
    function choose(field, dir) {
        target = field;
        if (dir)
            folder.open();
        else
            file.open();
    }
    function assign(value) {
        target.text = value;
        if (target === weights)
            guess();
    }
    function guess() {
        let m = service.suggest(weights.text, tool.id);
        selectedKind = m.kind || "";
        vae.text = m.vae || "";
        encoder.text = m.encoder || "";
        if (!name.text)
            name.text = (tool.directory ? weights.text.replace(/\/$/, "").split("/").slice(-2).join(" · ") : weights.text.split("/").pop());
    }
    function edit(m) {
        key = m.id || "";
        name.text = m.name || "";
        selectedEngine = Math.max(0, service.engines.findIndex(t => t.id === m.engine));
        selectedKind = m.kind || "";
        weights.text = m.model || "";
        encoder.text = m.encoder || "";
        vae.text = m.vae || "";
    }
    function save() {
        const model = {
            id: key || ("image-" + Date.now()),
            name: name.text.trim(),
            model: weights.text,
            engine: tool.id,
            kind: kind.id,
            encoder: kind.split ? encoder.text : "",
            vae: kind.split ? vae.text : "",
            cfg: kind.cfg,
            steps: kind.steps
        };
        if (service.saveProfile(model)) {
            win.imageDraft = {
                profile: model.id
            };
            win.imagePage(9);
        }
    }
    Component.onCompleted: service.scan()
    Connections {
        target: lib.service
        function onCatalogChanged() {
            if (!weights.text)
                return;
            const match = lib.service.suggest(weights.text, lib.tool.id);
            if (match.kind !== lib.selectedKind)
                return;
            if (!encoder.text)
                encoder.text = match.encoder || "";
            if (!vae.text)
                vae.text = match.vae || "";
        }
    }
    FileDialog {
        id: file
        onAccepted: lib.assign(lib.service.local(selectedFile))
    }
    FolderDialog {
        id: folder
        onAccepted: lib.assign(lib.service.local(selectedFolder))
    }
    component Picker: RowLayout {
        id: picker
        property alias text: field.text
        property string title
        property bool dir: false
        signal picked
        LabelText {
            text: picker.title
            Layout.preferredWidth: 86
        }
        Field {
            id: field
            Layout.fillWidth: true
            placeholderText: picker.dir ? "本地模型目录" : "选择本地文件"
            onEditingFinished: picker.picked()
        }
        ChoiceBox {
            Layout.preferredWidth: 93
            displayText: "已下载"
            model: lib.service.files.filter(f => f.endsWith("/") === picker.dir)
            onActivated: i => {
                picker.text = model[i];
                picker.picked();
            }
        }
        Btn {
            glyph: "folder"
            onClicked: lib.choose(picker, picker.dir)
        }
    }
    RowLayout {
        Btn {
            text: "新建配置"
            onClicked: lib.edit({})
        }
        Btn {
            text: "刷新文件"
            onClicked: lib.service.scan()
        }
        Item {
            Layout.fillWidth: true
        }
        Btn {
            text: "推理工具"
            onClicked: win.imagePage(7)
        }
    }
    RowLayout {
        Layout.fillHeight: true
        spacing: 12
        Card {
            Layout.preferredWidth: Math.min(lib.width * 0.3, 285)
            Layout.fillHeight: true
            ListView {
                anchors.fill: parent
                anchors.margins: 12
                clip: true
                model: lib.service.profiles
                LabelText {
                    visible: !parent.count
                    anchors.centerIn: parent
                    text: "暂无生图配置"
                    color: win.colors.muted
                }
                delegate: ItemDelegate {
                    required property var modelData
                    width: ListView.view.width
                    contentItem: LabelText {
                        text: modelData.name + (lib.service.settings.selected === modelData.id ? "  · 当前" : "")
                        color: modelData.id === lib.key ? win.colors.accent : win.colors.text
                    }
                    onClicked: lib.edit(modelData)
                }
            }
        }
        Card {
            Layout.fillHeight: true
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 18
                spacing: 12
                PanelTitle {
                    text: lib.key ? "编辑配置" : "添加图片生成模型"
                }
                Field {
                    id: name
                    placeholderText: "配置名称 · 用于工作台及 API"
                    Layout.fillWidth: true
                }
                RowLayout {
                    ChoiceBox {
                        id: engine
                        Layout.fillWidth: true
                        model: lib.service.engines.map(e => e.name)
                        currentIndex: lib.selectedEngine
                        onActivated: i => {
                            lib.selectedEngine = i;
                            lib.guess();
                        }
                    }
                    ChoiceBox {
                        id: type
                        Layout.fillWidth: true
                        model: (lib.tool.kinds || []).map(k => k.name)
                        currentIndex: (lib.tool.kinds || []).findIndex(k => k.id === lib.selectedKind)
                        onActivated: i => lib.selectedKind = lib.tool.kinds[i].id
                        displayText: currentText || "手动选择架构"
                    }
                }
                Picker {
                    id: weights
                    title: "主模型"
                    dir: !!lib.tool.directory
                    onPicked: lib.guess()
                }
                Picker {
                    id: encoder
                    visible: !!lib.kind.split
                    title: "文本编码器"
                }
                Picker {
                    id: vae
                    visible: !!lib.kind.split
                    title: "VAE"
                }
                LabelText {
                    color: win.colors.muted
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: lib.tool.directory ? "选择引擎兼容的完整本地目录。不会自动下载缺少的权重。" : "匹配结果仅供参考，请确认组件版本和量化格式。同一权重可以保存多套配置。"
                }
                Btn {
                    text: "查找配套组件"
                    visible: !!lib.kind.components
                    onClicked: lib.service.components(lib.kind.id, false)
                }
                Btn {
                    text: "查找加速 LoRA"
                    visible: !!lib.kind.acceleration
                    onClicked: lib.service.components(lib.kind.id, true)
                }
                Item {
                    Layout.fillHeight: true
                }
                RowLayout {
                    Btn {
                        text: "移除配置"
                        visible: !!lib.key
                        kind: "danger"
                        onClicked: win.ask("移除配置？", "所有文件均会保留。", "移除", () => {
                            lib.service.saveProfile({
                                id: lib.key,
                                name: name.text,
                                remove: true
                            });
                            lib.edit({});
                        })
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    Btn {
                        text: "保存并使用"
                        kind: "major"
                        enabled: !!lib.kind.id && !!weights.text && !!name.text
                        onClicked: lib.save()
                    }
                }
            }
        }
    }
}
