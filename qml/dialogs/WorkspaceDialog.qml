import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "../components"

Popup {
    id: box
    objectName: "workspaceDialog"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 500
    padding: 24
    modal: true
    focus: true
    closePolicy: studio.movingHome ? Popup.NoAutoClose : Popup.CloseOnEscape
    property url folder
    property string phase
    property string error
    property int progress: 0
    function choose(url) {
        folder = url
        error = ""
        progress = 0
        phase = "choose"
        open()
    }
    function apply(migrate) {
        if (win.pictures.busy) {
            error = qsTr("请先完成图片任务和下载，在运行总览中释放图片模型并关闭图片 API")
            return
        }
        if (toolsManager.busy || transfer.tasks.length) {
            error = qsTr("请先完成下载或安装任务")
            return
        }
        error = ""
        studio.chooseHome(folder, migrate)
        if (studio.movingHome) phase = "copy"
        else if (!error) close()
    }
    Connections {
        target: studio
        function onMoveProgress(percent) { box.progress = percent }
        function onMoveResult(reason, finalStep) {
            box.error = reason
            box.phase = finalStep ? "end" : reason ? "choose" : "done"
        }
    }
    background: Card { radius: 17 }
    Overlay.modal: Rectangle { color: win.colors.overlay }
    contentItem: ColumnLayout {
        spacing: 16
        PanelTitle {
            text: ({choose:qsTr("同时迁移文件吗？"), copy:qsTr("正在复制并校验"), done:qsTr("迁移成功，删除旧目录吗？"),
                    trash:qsTr("正在清理旧目录"), end:qsTr("新目录已保存")})[box.phase] || ""
        }
        LabelText {
            Layout.fillWidth: true
            wrapMode: Text.WrapAnywhere
            elide: Text.ElideNone
            text: (box.phase === "done" ? qsTr("旧目录  ") + studio.base : qsTr("新目录  ") + studio.folderPath(box.folder))
        }
        LabelText {
            Layout.fillWidth: true
            visible: !!text
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            lineHeight: 1.45
            color: win.colors.muted
            text: box.phase === "choose" ? qsTr("迁移会复制模型、引擎、独立运行时、生成图片、配置、缓存和历史记录到空文件夹。只切换会使用目标目录已有的数据。工作目录外的文件保持原位。\n下次启动生效。")
                : box.phase === "done" ? qsTr("仅将已迁移的原数据移到废纸篓，保留源码、应用及其他文件。选择后应用将退出，下次启动使用新目录。") : ""
        }
        LabelText {
            visible: box.phase === "copy"
            text: box.progress + "%"
            Layout.alignment: Qt.AlignRight
        }
        ProgressBar {
            Layout.fillWidth: true
            visible: box.phase === "copy" || box.phase === "trash"
            indeterminate: box.phase === "trash" || !box.progress
            value: box.progress / 100
        }
        LabelText {
            Layout.fillWidth: true
            visible: !!text
            text: win.ui(box.error)
            color: win.colors.danger
            wrapMode: Text.Wrap
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            visible: box.phase === "choose"
            Btn { text: qsTr("取消"); onClicked: box.close() }
            Btn { text: qsTr("只切换"); onClicked: box.apply(false) }
            Btn { text: qsTr("同时迁移"); kind: "major"; onClicked: box.apply(true) }
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            visible: box.phase === "done"
            Btn { text: qsTr("移到废纸篓"); kind: "danger"; onClicked: { box.phase = "trash"; studio.finishMove(true) } }
            Btn { text: qsTr("保留旧目录"); kind: "major"; onClicked: studio.finishMove(false) }
        }
        Btn {
            Layout.alignment: Qt.AlignRight
            visible: box.phase === "copy" || box.phase === "end"
            text: box.phase === "copy" ? qsTr("取消迁移") : qsTr("退出应用")
            onClicked: box.phase === "copy" ? studio.cancelMove() : studio.finishMove(false)
        }
    }
}
