import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

ColumnLayout {
    id: root
    required property var target
    required property bool available
    required property bool opened
    readonly property var tools: library.draftEngines()
    property int engineIndex: 0
    readonly property var engine: tools[engineIndex] || ({})
    property var groups: []
    property bool loading: false
    property string message: ""
    readonly property string modelId: target.id || ""
    readonly property var current: transfer.tasks.find(t => t.status.id === modelId)
    readonly property bool canBind: available && !library.submitting && !current &&
        (win.off || modelId !== studio.current.id)
    spacing: 10
    visible: opened && !!modelId && !!engine.id

    function search() {
        if (!visible || !modelId) return
        groups = []
        loading = true
        message = ""
        library.findDraftSources(modelId, engine.id, query.text, Qt.platform.pluginName === "offscreen")
    }
    function reset() {
        query.clear()
        engineIndex = Math.max(0, tools.findIndex(t => t.id === win.engineId))
        search()
    }
    onModelIdChanged: if (opened) Qt.callLater(reset)
    onOpenedChanged: if (opened) Qt.callLater(reset)
    function review(item) {
        const id = root.modelId
        if (item.status === "linked") {
            query.text = item.repo
            search()
            return
        }
        const prompt = [target.repo + " · " + target.quant, engine.name + " · " + engine.format,
                        (item.previous ? item.previous + " → " : "") + item.repo,
                        item.file + " · " + item.revision.slice(0,10),
                        qsTr("请确认模型与工具版本兼容。原组件文件会保留。")].join("\n")
        if (item.downloadBytes > 0)
            win.askDownload(qsTr("下载并关联 DFlash2"), prompt + "\n" + win.pretty(item.downloadBytes),
                            route => library.useDraftSource(id, item, route))
        else
            win.ask(qsTr("关联本地文件"), prompt, qsTr("确认关联"), () => library.useDraftSource(id, item, "direct"))
    }
    Connections {
        target: library
        function onSourcesFound(id, tool, result) {
            if (!root.opened || id !== root.modelId || tool !== root.engine.id) return
            root.loading = false
            const grouped = []
            for (const item of result.items || []) {
                let g = grouped.find(r => r.repo === item.repo)
                if (!g) {
                    g = {repo: item.repo, files: []}
                    grouped.push(g)
                }
                if (item.status === "linked" || item.status === "update") g.files.unshift(item)
                else g.files.push(item)
            }
            root.groups = grouped
            root.message = result.error ? qsTr("请检查仓库地址和所选工具") :
                !grouped.length && result.otherFormats?.length ?
                    qsTr("找到 %1，所选工具需要 %2").arg(result.otherFormats.join(" / ")).arg(root.engine.format) :
                result.partial ? qsTr("部分来源未能核实，请重试或输入完整仓库名") :
                grouped.length ? "" : qsTr("暂无匹配文件，请尝试完整仓库名")
        }
        function onChanged() {
            if (root.opened && root.visible) Qt.callLater(root.search)
        }
    }
    Rule {}
    RowLayout {
        PanelTitle { text: qsTr("DFlash2 草稿模型"); Layout.fillWidth: true }
        LabelText { text: qsTr("推理工具") }
        ChoiceBox {
            objectName: "draftEngine"
            Layout.preferredWidth: 232
            Layout.preferredHeight: 34
            model: root.tools.map(t => t.name + " · " + t.format)
            currentIndex: root.engineIndex
            onActivated: i => {
                root.engineIndex = i
                root.search()
            }
        }
    }
    RowLayout {
        Field {
            id: query
            objectName: "draftRepo"
            Layout.fillWidth: true
            placeholderText: qsTr("搜索 DFlash2 来源、作者或粘贴 Hugging Face 仓库地址")
            onAccepted: root.search()
        }
        Btn {
            kind: "link"
            visible: query.text.length > 0
            text: qsTr("显示全部")
            onClicked: { query.clear(); root.search() }
        }
        Btn { text: qsTr("搜索"); kind: "major"; glyph: "search"; onClicked: root.search() }
    }
    RowLayout {
        BusyIndicator { running: root.loading; visible: running; Layout.preferredWidth: 20; Layout.preferredHeight: 20 }
        LabelText {
            text: root.loading ? qsTr("正在查找来源…") : qsTr("可用来源") + " · " + root.groups.length
            font.weight: Font.Medium
        }
        LabelText {
            Layout.fillWidth: true
            color: win.colors.muted
            horizontalAlignment: Text.AlignRight
            text: root.current ? win.ui(root.current.status.phase) + " · " + win.pretty(root.current.status.done)
                               : root.message || (root.target.family || root.target.repo || "") + " · " + (root.engine.name || "")
        }
    }
    ListView {
        id: list
        objectName: "draftSources"
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(207, count * 69, Math.max(78,win.height-508))
        visible: count > 0
        ScrollBar.vertical: ScrollBar {}
        clip: true
        model: root.groups
        delegate: Rectangle {
            id: row
            required property var modelData
            property int selected: 0
            readonly property var files: modelData.files
            readonly property var item: files[selected] || files[0]
            readonly property bool bound: item.status === "linked" || item.status === "update"
            width: list.width - 10
            height: 68
            radius: 9
            color: bound ? win.colors.selected : win.colors.panel
            border.color: win.colors.border
            RowLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 9
                Pill { text: row.item.repo.slice(0,2).toUpperCase() }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 60
                    RowLayout {
                        LabelText { Layout.fillWidth: true; text: row.item.repo; font.weight: Font.DemiBold; elide: Text.ElideMiddle }
                        Pill {
                            visible: row.item.status !== "new" || row.item.compatibility === "unknown"
                            text: row.item.status === "installed" ? qsTr("已下载") : row.item.status === "update" ?
                                  qsTr("可更新") : row.bound ? qsTr("已关联") : qsTr("兼容性未知")
                        }
                    }
                    LabelText {
                        Layout.fillWidth: true
                        font.pixelSize: 12
                        color: win.colors.muted
                        elide: Text.ElideMiddle
                        text: row.item.format + " · " + win.pretty(row.item.bytes) + " · " + row.item.file
                    }
                }
                ChoiceBox {
                    objectName: "draftVariant"
                    Layout.preferredWidth: 128
                    Layout.preferredHeight: 31
                    visible: row.files.length > 1
                    model: row.files.map(f => f.quant && row.files.filter(t => t.quant === f.quant).length === 1 ? f.quant : f.file)
                    currentIndex: row.selected
                    onActivated: i => row.selected = i
                }
                Btn {
                    objectName: "draftAction"
                    kind: row.item.downloadBytes > 0 && row.item.status !== "linked" ? "major" : "soft"
                    text: row.item.status === "linked" ? qsTr("检查更新") : row.item.status === "update" ?
                          qsTr("更新并关联") : row.item.status === "installed" ? qsTr("关联本地文件") : qsTr("下载并关联")
                    tip: row.item.file + " · " + row.item.revision
                    enabled: row.item.status === "linked" || root.canBind
                    onClicked: root.review(row.item)
                }
            }
        }
    }
    LabelText {
        Layout.fillWidth: true
        font.pixelSize: 12
        color: win.colors.muted
        text: qsTr("仅为当前模型和所选工具关联草稿模型，不会切换正在运行的服务。")
    }
}
