import QtQuick
import QtQuick.Layouts

RowLayout {
    id: row
    required property var modelEntry
    readonly property var match: library.draftMatches[modelEntry.id] || ({})
    readonly property bool loading: library.catalogStatus === "loading"
    readonly property bool failed: library.catalogStatus === "error"
    readonly property bool inUse: !win.off && modelEntry.id === studio.current.id
    readonly property var current: transfer.tasks.find(t => t.status.id === modelEntry.id)
    readonly property bool transferring: !!current
    readonly property bool linked: !!modelEntry.draft
    readonly property bool canChange: !row.inUse && !library.busy && !transfer.tasks.length && win.canModify
    Layout.fillWidth: true
    visible: !win.windows && !!modelEntry.id && !modelEntry.managedExternally
    LabelText {
        text: "DFlash2"
        font.weight: Font.DemiBold
    }
    LabelText {
        Layout.fillWidth: true
        font.pixelSize: 12
        color: win.colors.muted
        text: row.transferring ? win.ui(row.current.status.phase) + " · " + win.pretty(row.current.status.done) + " / " + win.pretty(row.current.status.total)
            : row.loading ? qsTr("正在匹配草稿模型…")
            : row.failed ? qsTr("版本查询失败，请检查网络连接")
            : !row.match.repo ? (row.linked ? qsTr("已关联 · 暂无可确认的自动更新") : qsTr("暂无可确认的匹配版本"))
            : row.match.current ? qsTr("已关联最新版本 · ") + row.match.revision.slice(0, 8)
            : row.inUse ? qsTr("已匹配，停止该模型后可操作")
            : row.match.local ? qsTr("本地已有匹配版本，可直接复用")
            : row.match.target + " · " + row.match.revision.slice(0, 8)
    }
    Btn {
        objectName: "autoDraft"
        visible: row.failed || !!row.match.repo || row.transferring
        enabled: !row.loading && (row.transferring || row.failed || row.match.current || row.canChange)
        kind: row.match.current ? "link" : "soft"
        text: row.transferring ? qsTr("下载管理") : row.failed ? qsTr("重新匹配") : row.match.current ? qsTr("检查更新")
            : row.linked ? qsTr("一键更新") : row.match.local ? qsTr("一键关联") : qsTr("下载并关联")
        onClicked: {
            if (row.transferring) win.page = 5;
            else if (row.failed || row.match.current) library.refreshCatalog();
            else if (row.match.local) library.syncDraft(row.modelEntry.id);
            else {
                const key = row.modelEntry.id
                win.askDownload(qsTr("下载并关联 DFlash2"), row.match.repo, route => library.syncDraft(key,route))
            }
        }
    }
}
