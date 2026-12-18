import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import "../components"

ColumnLayout {
    id: panel
    objectName: "draftComponents"
    spacing: win.gap
    property bool advanced: false
    readonly property var models: library.models.filter(m => !m.managedExternally)
    property string targetId: studio.current.id || ""
    readonly property var target: models.find(m => m.id === targetId) || models[0] || ({})
    readonly property var drafts: library.drafts
    readonly property var preview: library.draftPreview
    readonly property bool available: win.canModify && !library.busy && !transfer.tasks.length
    readonly property bool canBind: available && !!target.id && (win.off || target.id !== studio.current.id)
    Component.onCompleted: library.refreshDrafts()
    Connections {
        target: library
        function onDraftResults(repos) {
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
                PanelTitle { text: "选择 DFlash2 仓库"; Layout.fillWidth: true }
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
    Card {
        Layout.fillWidth: true
        Layout.preferredHeight: sourceBox.implicitHeight + 36
        ColumnLayout {
            id: sourceBox
            anchors.fill: parent
            anchors.margins: 18
            spacing: 10
            RowLayout {
                PanelTitle { text: "DFlash2 草稿模型" }
                Pill { text: "Splash" }
                Item { Layout.fillWidth: true }
                Btn {
                    objectName: "draftAdvanced"
                    text: panel.advanced ? "收起高级选项" : "高级选项"
                    kind: "link"
                    onClicked: panel.advanced = !panel.advanced
                }
                Btn {
                    text: "刷新"
                    kind: "link"
                    enabled: panel.available
                    onClicked: { library.refreshDrafts(); library.refreshCatalog(); }
                }
            }
            RowLayout {
                LabelText { text: "关联目标" }
                ChoiceBox {
                    objectName: "draftTarget"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 32
                    model: panel.models.map(m => m.repo + " · " + m.quant)
                    currentIndex: panel.models.findIndex(m => m.id === panel.target.id)
                    displayText: currentText || "尚未安装主模型，仍可独立下载组件"
                    onActivated: i => panel.targetId = panel.models[i].id
                }
                Btn {
                    visible: !!panel.target.draft
                    text: "解除关联"
                    enabled: panel.canBind
                    onClicked: {
                        const id = panel.target.id;
                        win.ask("解除 DFlash2 关联？", panel.target.repo + " · " + panel.target.quant + "\n共享文件和其他模型的关联将保留。", "解除关联", () => library.bindDraft(id, ""));
                    }
                }
            }
            DraftAction { modelEntry: panel.target }
            RowLayout {
                visible: panel.advanced
                Field {
                    id: repo
                    objectName: "draftRepo"
                    Layout.fillWidth: true
                    placeholderText: "输入模型关键词或作者/仓库，留空浏览 DFlash2"
                    onAccepted: if (panel.available) library.searchDrafts(text)
                }
                Btn {
                    text: library.busy ? "处理中…" : repo.text.includes("/") ? "查询版本" : "搜索"
                    kind: "major"
                    enabled: panel.available
                    onClicked: library.searchDrafts(repo.text)
                }
            }
            RowLayout {
                visible: panel.advanced && !!panel.preview.repo && panel.preview.repo === repo.text.trim()
                LabelText {
                    Layout.fillWidth: true
                    text: "最新版本  " + (panel.preview.revision || "").slice(0, 10) + "   ·   " + win.pretty(panel.preview.bytes || 0) + "   ·   config.json + model.safetensors"
                }
                Btn {
                    text: panel.preview.installed ? "已安装" : "下载此版本"
                    enabled: panel.available && !panel.preview.installed
                    kind: "soft"
                    onClicked: {
                        library.installDraft();
                        if (transfer.status.id) win.page = 5;
                    }
                }
            }
            LabelText {
                Layout.fillWidth: true
                font.pixelSize: 12
                color: win.colors.muted
                text: panel.advanced ? "手动安装仅供已确认兼容的组件，可在下方切换或回退版本。"
                    : "自动匹配所选主模型，校验通过后关联。更新保留旧版，不影响其他模型。回退或手动选择请打开高级选项。"
            }
        }
    }
    ListView {
        id: list
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        spacing: 10
        model: panel.drafts
        ScrollBar.vertical: ScrollBar {}
        LabelText {
            anchors.centerIn: parent
            visible: !list.count
            color: win.colors.muted
            text: "暂无 DFlash2 组件，在上方查询仓库即可下载"
        }
        delegate: Card {
            id: row
            required property var modelData
            readonly property bool bound: panel.target.draft === modelData.folder
            width: ListView.view.width - 12
            height: details.implicitHeight + 32
            ColumnLayout {
                id: details
                anchors.fill: parent
                anchors.margins: 16
                spacing: 8
                RowLayout {
                    PanelTitle { Layout.fillWidth: true; text: row.modelData.name }
                    Pill { visible: row.bound; text: "当前关联" }
                    LabelText { text: !row.modelData.ready ? "文件不完整" : (row.modelData.revision || "").slice(0,10) || "本地导入" }
                    LabelText { text: win.pretty(row.modelData.bytes) }
                }
                LabelText {
                    Layout.fillWidth: true
                    color: win.colors.muted
                    font.pixelSize: 12
                    wrapMode: Text.WrapAnywhere
                    text: row.modelData.references.length ? "引用模型  " + row.modelData.references.join("、") : "暂无模型引用"
                }
                RowLayout {
                    Btn {
                        text: "校验文件"
                        enabled: panel.available && row.modelData.ready
                        onClicked: library.verifyDraft(row.modelData.folder)
                    }
                    Btn {
                        visible: panel.advanced
                        text: "检查更新"
                        enabled: panel.available && !!row.modelData.repo
                        onClicked: { repo.text = row.modelData.repo; library.inspectDraft(repo.text); }
                    }
                    Btn {
                        text: "移到废纸篓"
                        kind: "danger"
                        enabled: panel.available && !row.modelData.references.length
                        onClicked: {
                            const folder = row.modelData.folder;
                            win.ask("移除未引用组件？", folder + "\n将移到废纸篓，释放空间需清空废纸篓。", "移到废纸篓", () => library.removeDraft(folder));
                        }
                    }
                    Item { Layout.fillWidth: true }
                    Btn {
                        objectName: "bindDraft"
                        visible: panel.advanced
                        text: row.bound ? "已关联" : panel.target.draft ? "更换为此版本" : "关联到所选模型"
                        kind: "major"
                        enabled: panel.canBind && row.modelData.ready && !row.bound
                        onClicked: {
                            const id = panel.target.id, folder = row.modelData.folder;
                            win.ask("确认组件兼容？", panel.target.repo + " · " + panel.target.quant + "\n" + row.modelData.name + "  " + row.modelData.revision.slice(0,10) + "\n请确认该草稿模型适用于所选主模型。关联仅影响 Splash。", "确认关联", () => library.bindDraft(id, folder));
                        }
                    }
                }
            }
        }
    }
}
