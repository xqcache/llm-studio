import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import "../components"

Popup {
    id: lib
    objectName: "imageProfileEditor"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(670, win.width - 80)
    height: Math.min(contentItem.implicitHeight + 2 * padding, win.height - 80)
    padding: 22
    modal: true
    focus: true
    background: Card {}
    function show(m) {
        edit(m);
        if (!m.id && m.model) {
            selectedEngine = Math.max(0, service.engines.findIndex(t => t.directory === m.model.endsWith("/")));
            guess();
        }
        open();
    }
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
    function matchLocal() {
        const match = service.suggest(weights.text, tool.id, selectedKind);
        encoder.text = match.encoder || "";
        vae.text = match.vae || "";
    }
    function edit(m) {
        key = m.id || "";
        name.text = m.name || "";
        selectedEngine = Math.max(0, service.engines.findIndex(t => t.id === m.engine));
        selectedKind = m.kind || "";
        weights.text = m.model || "";
        encoder.text = m.encoder || "";
        vae.text = m.vae || "";
        if (kind.split && !encoder.text && !vae.text)
            matchLocal();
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
            close();
            win.imagePage(9);
        }
    }
    Connections {
        target: lib.service
        function onCatalogChanged() {
            if (!weights.text)
                return;
            const match = lib.service.suggest(weights.text, lib.tool.id, lib.selectedKind);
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
        required property string role
        property bool dir: false
        property bool dirty: false
        signal picked
        LabelText {
            text: picker.title
            Layout.preferredWidth: 86
        }
        Field {
            id: field
            Layout.fillWidth: true
            placeholderText: picker.dir ? "本地模型目录" : "选择本地文件"
            onEditingFinished: if (picker.dirty) {
                picker.dirty = false;
                picker.picked();
            }
            onTextEdited: picker.dirty = true
            onTextChanged: if (!activeFocus) picker.dirty = false
        }
        ChoiceBox {
            Layout.preferredWidth: 93
            objectName: "imagePicker_" + picker.role
            displayText: "已下载"
            enabled: count > 0
            popup.width: Math.min(480, lib.width - 110)
            popup.x: width - popup.width
            model: lib.service.files.filter(f => f.endsWith("/") === picker.dir && lib.service.selectable(f, picker.role))
            currentIndex: model.indexOf(picker.text)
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
    contentItem: ColumnLayout {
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
                onActivated: i => {
                    const next = lib.tool.kinds[i].id;
                    if (next === lib.selectedKind)
                        return;
                    lib.selectedKind = next;
                    lib.matchLocal();
                }
                displayText: currentText || "手动选择架构"
            }
        }
        Picker {
            id: weights
            role: "model"
            title: "主模型"
            dir: !!lib.tool.directory
            onPicked: lib.guess()
        }
        Picker {
            id: encoder
            role: "encoder"
            visible: !!lib.kind.split
            title: "文本编码器"
        }
        Picker {
            id: vae
            role: "vae"
            visible: !!lib.kind.split
            title: "VAE"
        }
        LabelText {
            color: win.colors.muted
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: lib.tool.directory ? "选择引擎兼容的完整本地目录。不会自动下载缺少的权重。" : "匹配结果仅供参考，请确认组件版本和量化格式。同一权重可以保存多套配置。"
        }
        RowLayout {
            visible: !!lib.kind.components
            Btn {
                text: "重新匹配本地组件"
                objectName: "matchLocalComponents"
                onClicked: lib.matchLocal()
            }
            Btn {
                text: "查找配套组件"
                onClicked: lib.service.components(lib.kind.id, false)
            }
        }
        Btn {
            text: "查找加速 LoRA"
            visible: !!lib.kind.acceleration
            onClicked: lib.service.components(lib.kind.id, true)
        }
        RowLayout {
            Item {
                Layout.fillWidth: true
            }
            Btn {
                text: "取消"
                onClicked: lib.close()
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
