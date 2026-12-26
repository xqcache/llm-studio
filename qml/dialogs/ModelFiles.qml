import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import "../components"

Popup {
    id: panel
    objectName: "modelFiles"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(image ? 660 : 778, win.width - 40)
    padding: 22
    modal: true
    background: Card {}
    readonly property bool image: win.imageMode
    property bool fixedModel: false
    property string selection: ""
    readonly property var models: !visible ? [] : image ?
        win.imageInventory.filter(m => !m.part).map(m => Object.assign({}, win.pictures.describe(m.model), m)) :
        library.models.filter(m => !m.managedExternally)
    readonly property var target: models.find(m => m.id === selection || m.model === selection) || (!fixedModel && models[0]) || ({})
    readonly property var profile: image && target.model && !target.kind ? win.pictures.automaticProfile(target.model) : target
    readonly property var tool: image ? win.pictures.engines.find(e => e.id === profile.engine) : null
    readonly property var kind: tool?.kinds.find(k => k.id === profile.kind) || ({})
    readonly property var weights: (target.files || []).filter(f => f.role === "weight")
    readonly property var vision: (target.files || []).find(f => f.role === "vision")
    property bool checked: false
    onSelectionChanged: checked = false
    Connections {
        target: library
        function onModelChecked(id) { if (panel.target.id === id) panel.checked = true }
    }
    readonly property var update: image ? null : library.updates[target.id]
    readonly property bool available: win.canModify && !library.busy && !transfer.tasks.length
    function show(key) {
        selection = key || ""
        checked = false
        fixedModel = !image && win.page === 3 && !!key
        if (image) win.pictures.scan()
        open()
    }
    contentItem: ColumnLayout {
        spacing: panel.image ? 14 : 10
        RowLayout {
            PanelTitle { text: qsTr("更新与组件"); Layout.fillWidth: true }
            Btn { kind: "icon"; glyph: "close"; onClicked: panel.close() }
        }
        ChoiceBox {
            Layout.fillWidth: true
            visible: panel.models.length > 0 && !panel.fixedModel
            model: panel.models.map(m => panel.image ? m.name || m.model : m.repo + " · " + m.quant)
            currentIndex: panel.models.indexOf(panel.target)
            onActivated: i => panel.selection = panel.models[i].id || panel.models[i].model
        }
        LabelText {
            visible: !panel.target.id && !panel.target.model
            text: qsTr("暂无可更新的本地模型。请先在发现模型中选择版本。")
        }
        RowLayout {
            visible: panel.image && !!panel.target.model
            Btn {
                text: qsTr("查看仓库版本")
                visible: !!panel.target.repo
                enabled: !win.pictures.searching
                onClicked: {
                    const repo = panel.target.repo
                    panel.close()
                    win.pictures.inspect(repo, true)
                }
            }
            Btn {
                objectName: "checkImageComponents"
                text: qsTr("检查配套组件")
                kind: "major"
                visible: !!panel.kind.components
                enabled: !win.pictures.searching
                onClicked: {
                    const file = panel.target.model, kind = panel.kind.id
                    panel.close()
                    if (win.pictures.automaticProfile(file).kind === kind) win.pictures.completeLocal(file)
                    else win.pictures.components(kind, false)
                }
            }
            Btn {
                text: qsTr("查找加速 LoRA")
                visible: !!panel.kind.acceleration
                enabled: !win.pictures.searching
                onClicked: {
                    const kind = panel.kind.id
                    panel.close()
                    win.pictures.components(kind, true)
                }
            }
        }
        LabelText {
            visible: panel.image && !!panel.target.model
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: win.colors.muted
            text: panel.kind.components ? qsTr("优先复用已匹配的本地组件，确认后再下载缺少的文件。") :
                panel.kind.id ? qsTr("此模型无需单独匹配组件。") : qsTr("未识别架构，请先在本地模型中确认配置。")
        }
        RowLayout {
            visible: !panel.image && !!panel.target.id
            ColumnLayout {
                Layout.fillWidth: true
                RowLayout {
                    PanelTitle { text: panel.target.family || panel.target.repo || ""; Layout.fillWidth: true }
                    Pill { text: panel.target.quant || "" }
                }
                LabelText { Layout.fillWidth: true; text: panel.target.repo || ""; color: win.colors.muted }
            }
            Btn {
                kind: "soft"
                text: qsTr("检查更新")
                enabled: panel.available
                onClicked: { panel.checked = false; library.check(panel.target.id) }
            }
            LabelText {
                Layout.fillWidth: true
                visible: !!panel.update
                text: panel.update ? panel.update.names.length + qsTr(" 个文件有变化 · ") + win.pretty(panel.update.size) : win.ui(library.notice)
                elide: Text.ElideRight
            }
            Btn {
                text: qsTr("更新分片")
                visible: !!panel.update
                enabled: panel.available && (win.off || panel.target.id !== studio.current.id)
                onClicked: {
                    const id = panel.target.id
                    win.askDownload(qsTr("下载变化的分片"), panel.update.names.join("\n") + "\n" + win.pretty(panel.update.size), route => library.update(id,route))
                }
            }
        }
        Repeater {
            model: panel.image || !panel.target.id ? [] : [
                { title: qsTr("模型权重"), files: panel.weights },
                { title: qsTr("视觉投影"), files: panel.vision ? [panel.vision] : [] }
            ]
            delegate: RowLayout {
                required property var modelData
                visible: modelData.files.length > 0
                Layout.fillWidth: true
                LabelText { text: modelData.title }
                LabelText {
                    Layout.fillWidth: true
                    color: win.colors.muted
                    text: (modelData.files === panel.weights ? modelData.files.length + qsTr(" 个分片") :
                          (modelData.files[0]?.path || "").split("/").pop()) + " · " +
                          win.pretty(modelData.files.reduce((n,f) => n + Number(f.size || 0), 0))
                }
                LabelText {
                    color: win.colors.accent
                    text: panel.update && modelData.files.some(f => panel.update.names.includes(f.path.split("/").slice(2).join("/"))) ?
                          qsTr("可更新") : panel.checked ? qsTr("已是最新") : qsTr("未检查")
                }
            }
        }
        DraftAction {
            target: panel.image ? ({}) : panel.target
            available: panel.available
            opened: panel.visible && !panel.image
            Layout.fillWidth: true
        }
        Btn {
            visible: !panel.image
            Layout.alignment: Qt.AlignRight
            text: qsTr("完成")
            onClicked: panel.close()
        }
    }
}
