import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import "../components"

Popup {
    id: panel
    objectName: "modelFiles"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(660, win.width - 40)
    padding: 22
    modal: true
    background: Card {}
    readonly property bool image: win.imageMode
    property bool advanced: false
    property string selection: ""
    readonly property var models: !visible ? [] : image ?
        win.imageInventory.filter(m => !m.part).map(m => Object.assign({}, win.pictures.describe(m.model), m)) :
        library.models.filter(m => !m.managedExternally)
    readonly property var target: models.find(m => m.id === selection || m.model === selection) || models[0] || ({})
    readonly property var profile: image && target.model && !target.kind ? win.pictures.automaticProfile(target.model) : target
    readonly property var tool: image ? win.pictures.engines.find(e => e.id === profile.engine) : null
    readonly property var kind: tool?.kinds.find(k => k.id === profile.kind) || ({})
    readonly property var preview: library.draftPreview
    readonly property var update: image ? null : library.updates[target.id]
    readonly property bool available: win.canModify && !library.busy && !transfer.tasks.length
    function show(key) {
        selection = key || ""
        advanced = false
        if (image) win.pictures.scan()
        else if (!win.windows && library.models.length && Qt.platform.pluginName !== "offscreen")
            library.refreshCatalog()
        open()
    }
    Connections {
        target: library
        function onDraftResults(repos) {
            if (!panel.visible || !panel.advanced) return
            results.model = repos;
            results.positionViewAtBeginning();
            chooser.open();
        }
    }
    Popup {
        id: chooser
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: 540
        height: 425
        padding: 18
        background: Card {}
        contentItem: ColumnLayout {
            RowLayout {
                PanelTitle { text: qsTr("选择 DFlash2 仓库"); Layout.fillWidth: true }
                Btn { kind: "icon"; glyph: "close"; onClicked: chooser.close() }
            }
            ListView {
                id: results
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    required property string modelData
                    width: results.width - 10
                    height: 42
                    contentItem: LabelText { text: modelData }
                    onClicked: {
                        repo.text = modelData;
                        chooser.close();
                        library.inspectDraft(repo.text);
                    }
                }
            }
        }
    }
    contentItem: ColumnLayout {
        spacing: 14
        RowLayout {
            PanelTitle { text: qsTr("更新与组件"); Layout.fillWidth: true }
            Btn { kind: "icon"; glyph: "close"; onClicked: panel.close() }
        }
        ChoiceBox {
            Layout.fillWidth: true
            visible: panel.models.length > 0
            model: panel.models.map(m => panel.image ? m.name || m.model : m.repo + " · " + m.quant)
            currentIndex: panel.models.indexOf(panel.target)
            onActivated: i => panel.selection = panel.models[i].id || panel.models[i].model
        }
        LabelText {
            visible: !panel.models.length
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
            Btn {
                text: qsTr("检查更新")
                enabled: panel.available
                onClicked: library.check(panel.target.id)
            }
            LabelText {
                Layout.fillWidth: true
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
        ColumnLayout {
            visible: !panel.image && !win.windows
            Layout.fillWidth: true
            spacing: 10
            Rule {}
            DraftAction { modelEntry: panel.image ? ({}) : panel.target }
            RowLayout {
                visible: !panel.image && panel.advanced
                Field {
                    id: repo
                    objectName: "draftRepo"
                    Layout.fillWidth: true
                    placeholderText: qsTr("输入模型关键词或作者/仓库，留空浏览 DFlash2")
                    onAccepted: if (panel.available) library.searchDrafts(text)
                }
                Btn {
                    text: library.busy ? qsTr("处理中…") : repo.text.includes("/") ? qsTr("查询版本") : qsTr("搜索")
                    kind: "major"
                    enabled: panel.available
                    onClicked: library.searchDrafts(repo.text)
                }
            }
            RowLayout {
                visible: !panel.image && panel.advanced && !!panel.preview.repo && panel.preview.repo === repo.text.trim()
                LabelText {
                    Layout.fillWidth: true
                    text: qsTr("最新版本  ") + (panel.preview.revision || "").slice(0, 10) + "   ·   " + win.pretty(panel.preview.bytes || 0) + "   ·   config.json + model.safetensors"
                }
                Btn {
                    text: panel.preview.installed ? qsTr("已安装") : qsTr("下载此版本")
                    enabled: panel.available && !panel.preview.installed
                    kind: "soft"
                    onClicked: {
                        win.askDownload(qsTr("下载草稿模型"),panel.preview.repo, route => library.installDraft(route));
                    }
                }
            }
            Btn {
                text: panel.advanced ? qsTr("收起搜索") : qsTr("搜索 DFlash2 仓库")
                kind: "link"
                onClicked: panel.advanced = !panel.advanced
            }
        }
    }
}
