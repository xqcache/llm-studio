import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

GridView {
    id: grid
    required property var feed
    required property bool filtered
    property bool expanded: false
    property var featuredModels: filtered ? [] : feed.picks
    property real savedOffset: -1
    property real downloadsOffset: 0
    property real recentOffset: 0
    property bool switching: false
    signal inspect(string repo)
    Layout.fillWidth: true
    Layout.fillHeight: true
    clip: true
    cellWidth: width / 2
    cellHeight: 174
    ScrollBar.vertical: ScrollBar { id: bar }

    Component.onCompleted: {
        feed.ensure()
        Qt.callLater(positionViewAtBeginning)
    }
    function selectOrder(recent) {
        if (recent === feed.latest) return
        switching = true
        cancelFlick()
        const offset = Math.max(0, contentY - originY)
        if (feed.latest) recentOffset = offset
        else downloadsOffset = offset
        feed.selectOrder(recent)
        switching = false
    }
    function loadNearEnd() {
        if (!switching && feed.active && feed.more && !feed.loading && !feed.error &&
                contentY + height >= originY + contentHeight - cellHeight)
            feed.next()
    }
    onContentYChanged: if (moving || bar.pressed) loadNearEnd()
    onMovementEnded: loadNearEnd()
    onFilteredChanged: {
        recentOffset = downloadsOffset = 0
        Qt.callLater(positionViewAtBeginning)
    }
    Connections {
        target: grid.feed
        function onReset() {
            grid.savedOffset = grid.switching ? (grid.feed.latest ? grid.recentOffset : grid.downloadsOffset) : -1
            grid.positionViewAtBeginning()
        }
        function onAppending() {
            grid.savedOffset = Math.max(0, grid.contentY - grid.originY)
        }
        function onLoaded() {
            const y = grid.savedOffset
            grid.savedOffset = -1
            grid.forceLayout()
            if (y <= 0) grid.positionViewAtBeginning()
            else grid.contentY = grid.originY + Math.min(y, Math.max(0, grid.contentHeight - grid.height))
        }
    }

    header: ColumnLayout {
        id: heading
        z: 3
        width: grid.width
        height: visible ? implicitHeight : 0
        visible: grid.feed.active
        spacing: 10
        readonly property bool featured: grid.featuredModels.length > 0
        RowLayout {
            visible: parent.featured
            PanelTitle { text: "精选推荐" }
            LabelText {
                Layout.fillWidth: true
                text: "也可以搜索其他 Hugging Face 仓库"
                font.pixelSize: 13
                color: win.colors.muted
            }
            Btn {
                objectName: "expandPicks"
                visible: grid.featuredModels.length > 3
                text: grid.expanded ? "收起" : "查看更多"
                kind: "link"
                onClicked: {
                    grid.expanded = !grid.expanded
                    Qt.callLater(grid.positionViewAtBeginning)
                }
            }
        }
        GridLayout {
            visible: parent.featured
            Layout.fillWidth: true
            columns: 3
            Layout.alignment: Qt.AlignLeft
            columnSpacing: 12
            rowSpacing: 10
            Repeater {
                model: grid.featuredModels.slice(0, grid.expanded ? grid.featuredModels.length : 3)
                delegate: Card {
                    id: pick
                    required property var modelData
                    Layout.preferredWidth: 1
                    Layout.maximumWidth: (grid.width - 24) / 3
                    Layout.fillWidth: true
                    Layout.preferredHeight: 114
                    border.color: action.hovered || action.visualFocus ? win.colors.accent : win.colors.border
                    color: action.hovered ? win.colors.selected : win.colors.panel
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 13
                        spacing: 5
                        RowLayout {
                            spacing: 9
                            Image {
                                source: "qrc:/resources/icons/art-" + pick.modelData.icon + ".svg"
                                sourceSize: Qt.size(76, 76)
                                Layout.preferredWidth: 38
                                Layout.preferredHeight: 38
                            }
                            ColumnLayout {
                                spacing: 2
                                Layout.fillWidth: true
                                PanelTitle {
                                    Layout.fillWidth: true
                                    font.pixelSize: 15
                                    text: pick.modelData.title
                                }
                                LabelText {
                                    Layout.fillWidth: true
                                    font.pixelSize: 12
                                    color: win.colors.muted
                                    text: pick.modelData.repo.split("/")[0] + "  ·  " + pick.modelData.kind
                                }
                            }
                        }
                        LabelText {
                            Layout.fillWidth: true
                            font.pixelSize: 12
                            color: win.colors.muted
                            text: pick.modelData.hint || pick.modelData.repo
                        }
                        RowLayout {
                            Pill { text: pick.modelData.use }
                            UncensoredPill { objectName: "featuredBadge"; marker: pick.modelData.marker || "" }
                            Item { Layout.fillWidth: true }
                            LabelText {
                                text: "选择版本 ›"
                                font.pixelSize: 12
                                color: win.colors.accent
                            }
                        }
                    }
                    AbstractButton {
                        id: action
                        anchors.fill: parent
                        objectName: "pick-" + pick.modelData.repo
                        hoverEnabled: true
                        Accessible.name: pick.modelData.title + "，选择版本"
                        ToolTip.visible: hovered
                        ToolTip.delay: 550
                        ToolTip.text: pick.modelData.repo + (pick.modelData.marker ? "\n" + pick.modelData.marker + " · 未实测" : "")
                        onClicked: grid.inspect(pick.modelData.repo)
                    }
                }
            }
        }
        Rectangle {
            id: toolbar
            objectName: "rankingToolbar"
            Layout.fillWidth: true
            implicitHeight: 48
            color: win.colors.window
            // Keep both order choices reachable while reading later pages.
            transform: Translate { y: Math.max(0, grid.contentY - heading.y - toolbar.y) }
            RowLayout {
                anchors.fill: parent
                spacing: 10
                PanelTitle { text: "热门模型" }
                LabelText {
                    Layout.fillWidth: true
                    font.pixelSize: 13
                    color: win.colors.muted
                    text: "Hugging Face" + (grid.feed.updated ? "  ·  " + grid.feed.updated + " 更新" : "")
                }
                LabelText {
                    visible: grid.count > 0 && !!grid.feed.error
                    color: win.colors.warning
                    font.pixelSize: 12
                    text: grid.feed.error
                }
                Btn {
                    objectName: "refreshRanking"
                    text: grid.feed.refreshing ? "刷新中…" : "刷新"
                    kind: "link"
                    enabled: !grid.feed.loading
                    onClicked: grid.feed.refresh()
                }
                Segment {
                    objectName: "feedSort"
                    Layout.preferredWidth: 186
                    labels: ["下载最多", "最近更新"]
                    selected: grid.feed.latest ? 1 : 0
                    onPick: pos => grid.selectOrder(pos === 1)
                }
            }
        }
    }
    footer: RowLayout {
        width: grid.width
        height: grid.feed.active ? 46 : 0
        visible: grid.feed.active
        Item { Layout.fillWidth: true }
        SearchStatus {
            running: grid.feed.loading
            label: grid.feed.refreshing ? "正在刷新榜单…" : grid.count ? "正在加载更多…" : "正在加载模型…"
        }
        LabelText {
            visible: !grid.feed.loading && (!!grid.feed.error || !grid.count || !grid.feed.more)
            text: grid.feed.error || (!grid.count ? (grid.filtered ? "当前没有匹配项，可调整筛选" : "暂无模型") : "已显示全部结果")
            color: win.colors.muted
            font.pixelSize: 13
        }
        Btn {
            visible: !grid.feed.loading && (!!grid.feed.error || grid.feed.more)
            text: grid.feed.error ? "重试" : "加载更多"
            objectName: "loadMoreModels"
            kind: "link"
            onClicked: grid.feed.next()
        }
        Item { Layout.fillWidth: true }
    }
}
