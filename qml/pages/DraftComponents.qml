import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import "../components"

ColumnLayout {
    id: panel
    objectName: "draftComponents"
    spacing: win.gap
    readonly property var models: library.models.filter(m => !m.managedExternally)
    property string targetId: studio.current.id || ""
    readonly property var target: models.find(m => m.id === targetId) || models[0] || ({})
    readonly property var drafts: library.drafts
    readonly property bool available: win.canModify && !library.busy && !transfer.tasks.length
    readonly property bool canBind: available && !!target.id && (win.off || target.id !== studio.current.id)
    Component.onCompleted: library.refreshDrafts()
    Card {
        Layout.fillWidth: true
        Layout.preferredHeight: sourceBox.implicitHeight + 36
        ColumnLayout {
            id: sourceBox
            anchors.fill: parent
            anchors.margins: 18
            spacing: 10
            RowLayout {
                PanelTitle { text: qsTr("DFlash2 草稿模型") }
                Pill { text: "Splash" }
                Item { Layout.fillWidth: true }
                Btn {
                    text: qsTr("更新与组件")
                    kind: "soft"
                    onClicked: win.showModelFiles(panel.target.id || "")
                }
                Btn {
                    text: qsTr("刷新")
                    kind: "link"
                    enabled: panel.available
                    onClicked: library.refreshDrafts()
                }
            }
            RowLayout {
                LabelText { text: qsTr("关联目标") }
                ChoiceBox {
                    objectName: "draftTarget"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 32
                    model: panel.models.map(m => m.repo + " · " + m.quant)
                    currentIndex: panel.models.findIndex(m => m.id === panel.target.id)
                    displayText: currentText || qsTr("尚未安装主模型")
                    onActivated: i => panel.targetId = panel.models[i].id
                }
                Btn {
                    visible: !!panel.target.draft
                    text: qsTr("解除关联")
                    enabled: panel.canBind
                    onClicked: {
                        const id = panel.target.id;
                        win.ask(qsTr("解除 DFlash2 关联？"), panel.target.repo + " · " + panel.target.quant + qsTr("\n共享文件和其他模型的关联将保留。"), qsTr("解除关联"), () => library.bindDraft(id, ""));
                    }
                }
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
            text: qsTr("暂无 DFlash2 组件，请在「发现模型」中获取")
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
                    Pill { visible: row.bound; text: qsTr("当前关联") }
                    LabelText { text: !row.modelData.ready ? qsTr("文件不完整") : (row.modelData.revision || "").slice(0,10) || qsTr("本地导入") }
                    LabelText { text: win.pretty(row.modelData.bytes) }
                }
                LabelText {
                    Layout.fillWidth: true
                    color: win.colors.muted
                    font.pixelSize: 12
                    wrapMode: Text.WrapAnywhere
                    text: row.modelData.references.length ? qsTr("引用模型  ") + row.modelData.references.join("、") : qsTr("暂无模型引用")
                }
                RowLayout {
                    Btn {
                        text: qsTr("校验文件")
                        enabled: panel.available && row.modelData.ready
                        onClicked: library.verifyDraft(row.modelData.folder)
                    }
                    Btn {
                        text: qsTr("移到废纸篓")
                        kind: "danger"
                        enabled: panel.available && !row.modelData.references.length
                        onClicked: {
                            const folder = row.modelData.folder;
                            win.ask(qsTr("移除未引用组件？"), folder + qsTr("\n将移到废纸篓，释放空间需清空废纸篓。"), qsTr("移到废纸篓"), () => library.removeDraft(folder));
                        }
                    }
                    Item { Layout.fillWidth: true }
                    Btn {
                        objectName: "bindDraft"
                        text: row.bound ? qsTr("已关联") : panel.target.draft ? qsTr("更换为此版本") : qsTr("关联到所选模型")
                        kind: "major"
                        enabled: panel.canBind && row.modelData.ready && !row.bound
                        onClicked: {
                            const id = panel.target.id, folder = row.modelData.folder;
                            win.ask(qsTr("确认组件兼容？"), panel.target.repo + " · " + panel.target.quant + "\n" + row.modelData.name + "  " + row.modelData.revision.slice(0,10) + qsTr("\n请确认该草稿模型适用于所选主模型。关联仅影响 Splash。"), qsTr("确认关联"), () => library.bindDraft(id, folder));
                        }
                    }
                }
            }
        }
    }
}
