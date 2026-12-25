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
        advanced = false;
        edit(m);
        open();
    }
    readonly property var service: win.pictures
    property int selectedEngine: 0
    property string selectedKind: ""
    property bool advanced: false
    property bool detected: false
    readonly property bool missing: !!kind.split && (!encoder.text || !vae.text)
    readonly property bool simple: detected && !advanced && !missing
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
        const m = service.suggest(weights.text, tool.id);
        detected = !!m.kind;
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
        weights.text = m.model || "";
        selectedEngine = Math.max(0, service.engines.findIndex(t => m.engine ? t.id === m.engine :
                                                                t.directory === weights.text.endsWith("/")));
        guess();
        if (!detected)
            selectedKind = m.kind || "";
        if (selectedKind === m.kind && m.encoder !== m.vae) {
            if (service.usableComponent(m.encoder || "", "encoder")) encoder.text = m.encoder;
            if (service.usableComponent(m.vae || "", "vae")) vae.text = m.vae;
        }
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
            if (!lib.visible || !weights.text)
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
            placeholderText: picker.dir ? qsTr("本地模型目录") : qsTr("选择本地文件")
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
            displayText: qsTr("已下载")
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
        RowLayout {
            PanelTitle {
                Layout.fillWidth: true
                text: lib.key ? qsTr("编辑生图模型") : qsTr("添加生图模型")
            }
            Btn {
                visible: lib.detected && !lib.missing
                text: lib.advanced ? qsTr("收起") : qsTr("高级设置")
                kind: "link"
                onClicked: lib.advanced = !lib.advanced
            }
        }
        Field {
            id: name
            placeholderText: qsTr("配置名称 · 用于工作台及 API")
            Layout.fillWidth: true
        }
        RowLayout {
            LabelText { text: qsTr("推理工具"); Layout.preferredWidth: 86 }
            LabelText {
                visible: lib.detected && !lib.advanced
                text: lib.tool.name || ""
                Layout.fillWidth: true
            }
            ChoiceBox {
                id: engine
                visible: !lib.detected || lib.advanced
                Layout.fillWidth: true
                model: lib.service.engines.map(e => e.name)
                currentIndex: lib.selectedEngine
                onActivated: i => {
                    lib.selectedEngine = i;
                    lib.guess();
                }
            }
        }
        Picker {
            id: weights
            role: "model"
            title: qsTr("主模型")
            visible: !lib.simple
            dir: !!lib.tool.directory
            onPicked: lib.guess()
        }
        RowLayout {
            visible: !!weights.text
            LabelText { text: qsTr("模型架构"); Layout.preferredWidth: 86 }
            LabelText {
                objectName: "detectedArchitecture"
                visible: lib.detected
                text: lib.kind.name || ""
            }
            Pill { visible: lib.detected; text: qsTr("自动识别") }
            Item { visible: lib.detected; Layout.fillWidth: true }
            ChoiceBox {
                id: type
                objectName: "manualArchitecture"
                visible: !lib.detected && !!weights.text
                Layout.fillWidth: true
                model: visible ? (lib.tool.kinds || []).map(k => k.name) : []
                currentIndex: (lib.tool.kinds || []).findIndex(k => k.id === lib.selectedKind)
                onActivated: i => {
                    const next = lib.tool.kinds[i].id;
                    if (next === lib.selectedKind)
                        return;
                    lib.selectedKind = next;
                    lib.matchLocal();
                }
                displayText: currentText || qsTr("未识别，请手动指定架构")
            }
        }
        Repeater {
            model: lib.simple ? [[qsTr("主模型"), weights.text], [qsTr("文本编码器"), encoder.text], ["VAE", vae.text]] : []
            delegate: RowLayout {
                required property var modelData
                visible: !!modelData[1]
                LabelText { text: modelData[0]; Layout.preferredWidth: 86 }
                LabelText {
                    Layout.fillWidth: true
                    text: modelData[1].replace(/\/$/, "").split("/").pop()
                    elide: Text.ElideMiddle
                    color: win.colors.secondary
                }
            }
        }
        Picker {
            id: encoder
            role: "encoder"
            visible: !!lib.kind.split && !lib.simple
            title: qsTr("文本编码器")
        }
        Picker {
            id: vae
            role: "vae"
            visible: !!lib.kind.split && !lib.simple
            title: "VAE"
        }
        LabelText {
            color: win.colors.muted
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: lib.missing || !lib.detected
            text: !weights.text ? qsTr("选择主模型后自动识别架构并匹配本地组件。") :
                  lib.missing ? qsTr("缺少配套文件。请在「发现模型 → 更新与组件」补齐，或选择本地文件。") :
                  qsTr("未能确定架构，请根据模型说明手动选择。")
        }
        RowLayout {
            visible: !!lib.kind.components && !lib.simple
            Btn {
                text: qsTr("重新匹配本地组件")
                objectName: "matchLocalComponents"
                onClicked: lib.matchLocal()
            }
        }
        RowLayout {
            Item {
                Layout.fillWidth: true
            }
            Btn {
                text: qsTr("取消")
                onClicked: lib.close()
            }
            Btn {
                text: qsTr("保存并使用")
                kind: "major"
                enabled: !!lib.kind.id && !!weights.text && !!name.text && !lib.missing
                onClicked: lib.save()
            }
        }
    }
}
