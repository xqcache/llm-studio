import QtQuick
import QtQuick.Layouts
import QtQuick.Dialogs
import "../dialogs"
import "../components"

ColumnLayout {
    id: prefsPage
    spacing: win.gap
    property bool reduced: !!studio.settings.reduceMotion
    FolderDialog {
        id: picker
        title: "选择 LLM 工作目录"
        currentFolder: studio.homeUrl
        onAccepted: moveDialog.choose(selectedFolder)
    }
    WorkspaceDialog { id: moveDialog }
    Card {
        Layout.fillWidth: true
        Layout.fillHeight: true
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: win.compact ? 14 : 21
            spacing: win.compact ? 6 : 10
            PanelTitle {
                text: "本地目录与外观"
            }
            Rule {}
            RowLayout {
                LabelText { text: "外观"; Layout.preferredWidth: 144 }
                Segment {
                    objectName: "appearanceSelector"
                    Layout.preferredWidth: 270
                    labels: ["跟随系统", "浅色", "深色"]
                    readonly property var modes: ["system", "light", "dark"]
                    selected: Math.max(0, modes.indexOf(win.appearance))
                    onPick: pos => studio.setViewOption("appearance", modes[pos])
                }
            }
            RowLayout {
                LabelText { text: "LLM 工作目录"; Layout.preferredWidth: 144 }
                LabelText {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    elide: Text.ElideMiddle
                    text: studio.base
                    color: win.colors.muted
                }
                Btn {
                    kind: "link"
                    text: "恢复默认"
                    visible: !studio.homeOverridden
                    onClicked: moveDialog.choose("")
                }
                Btn {
                    objectName: "selectWorkspace"
                    text: studio.homeOverridden ? "环境变量指定" : "更改目录"
                    glyph: "folder"
                    enabled: !studio.homeOverridden
                    onClicked: picker.open()
                }
            }
            RowLayout {
                LabelText {
                    text: "当前工具目录"
                    Layout.preferredWidth: 144
                }
                LabelText {
                    text: win.engine.directory || "未选择推理工具"
                    color: win.colors.muted
                    Layout.fillWidth: true
                }
                Btn {
                    text: "打开目录"
                    glyph: "folder"
                    onClicked: studio.reveal("engine")
                }
            }
            RowLayout {
                LabelText {
                    text: "模型仓库"
                    Layout.preferredWidth: 144
                }
                Field {
                    readOnly: true
                    text: studio.settings.models || ""
                    Layout.fillWidth: true
                }
            }
            RowLayout {
                LabelText {
                    text: "持久化缓存"
                    Layout.preferredWidth: 144
                }
                Field {
                    id: cachePath
                    text: studio.settings.cache || ""
                    Layout.fillWidth: true
                }
            }
            Option {
                label: "减少动态效果"
                toggle: true
                value: prefsPage.reduced
                Layout.fillWidth: true
                onEdited: function (v) {
                    prefsPage.reduced = v;
                }
            }
            RowLayout {
                LabelText {
                    Layout.fillWidth: true
                    elide: Text.ElideMiddle
                    Layout.minimumWidth: 0
                    text: studio.nextHome !== studio.base ? "下次启动使用 " + studio.nextHome : "模型保存在工作目录的 models 下，缓存可单独设置。"
                    font.pixelSize: 12
                    color: win.colors.muted
                }
                Btn {
                    text: "保存偏好"
                    kind: "major"
                    onClicked: studio.preferences(cachePath.text.trim(), prefsPage.reduced)
                }
            }
        }
    }
}
