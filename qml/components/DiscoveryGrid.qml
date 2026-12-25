import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

GridView {
    id: grid
    required property var feed
    required property bool filtered
    required property string owner
    property string parameterScale: ""
    required property int policyMode
    property bool initialized: false
    model: feed
    reuseItems: true
    cacheBuffer: cellHeight * 2
    // A pending page can take several seconds. Keep the list on its last
    // real row instead of bouncing through empty space while it arrives.
    boundsBehavior: feed.active && (feed.more || feed.loading) ? Flickable.StopAtBounds : Flickable.DragAndOvershootBounds
    readonly property bool navigating: moving || bar.pressed
    property bool pagingStarted: false
    property int requestedAt: -1
    property real previousY: 0
    function resetPaging() {
        pagingStarted = false
        requestedAt = -1
    }
    Timer {
        id: settle
        interval: 90
        onTriggered: grid.feed.setScrolling(false)
    }
    onNavigatingChanged: {
        if (!initialized) return
        if (navigating) {
            settle.stop()
            feed.setScrolling(true)
        } else {
            settle.restart()
        }
    }
    Component.onDestruction: if (initialized && feed) feed.setScrolling(false)
    function updateFilter() {
        if (!initialized) return
        retry.stop()
        resetPaging()
        feed.setFilter(owner, policyMode, parameterScale)
        recentOffset = downloadsOffset = 0
        positionViewAtBeginning()
    }
    onOwnerChanged: updateFilter()
    onPolicyModeChanged: updateFilter()
    onParameterScaleChanged: updateFilter()
    property bool expanded: false
    property var featuredModels: filtered ? [] : feed.picks
    property real savedOffset: -1
    property real downloadsOffset: 0
    property real recentOffset: 0
    property bool switching: false
    signal inspect(string repo)
    readonly property bool matching: retry.running
    property int compared: 0
    property int attempts: 0
    Timer {
        id: retry
        interval: 400
        onTriggered: grid.compare()
    }
    function cancelMatch() { retry.stop() }
    function matchAI() {
        if (matching) {
            retry.stop()
            return
        }
        attempts = 0
        compare()
    }
    function compare() {
        if (!enabled) return
        const candidates = Array.from(feed.active ? featuredModels : []).concat(Array.from(feed.candidates()))
        if (!candidates.length && !feed.loading) {
            win.msg(qsTr("当前筛选没有可比较的模型"))
            return
        }
        const result = studio.matchCatalog(win.imageMode, candidates)
        if (attempts++ < 20 && (!result.checked || (result.checked < Math.min(3, candidates.length) && attempts < 5))) {
            retry.restart()
            return
        }
        if (!result.ok) {
            win.msg(result.reason)
            return
        }
        // A cached inspection opens the picker synchronously. Manual opens never inherit this request.
        compared = result.checked
        inspect(result.repo)
        compared = 0
    }
    onEnabledChanged: if (!enabled) retry.stop()
    Layout.fillWidth: true
    Layout.fillHeight: true
    clip: true
    cellWidth: width / 2
    cellHeight: 174
    ScrollBar.vertical: ScrollBar { id: bar }

    Component.onCompleted: {
        initialized = true
        updateFilter()
        feed.ensure()
        Qt.callLater(positionViewAtBeginning)
    }
    function selectOrder(recent) {
        retry.stop()
        if (recent === feed.latest) return
        switching = true
        cancelFlick()
        const offset = Math.max(0, contentY - originY)
        if (feed.latest) recentOffset = offset
        else downloadsOffset = offset
        feed.selectOrder(recent)
        switching = false
    }
    function requestPage() {
        // Retrying an initial load or refresh is not a request for more pages.
        if (!feed.error) pagingStarted = true
        requestedAt = count
        const columns = Math.max(1, Math.floor(width / cellWidth))
        feed.next(Math.max(1, Math.ceil(height / cellHeight)) * columns)
    }
    function loadNearEnd() {
        if (!initialized || switching || contentHeight <= height || !feed.active ||
                !feed.more || feed.loading || feed.error || count <= requestedAt) return
        // Filtering alone must not start a scan. Once the user asks for more,
        // fill the ranking cache and warm versions up to two viewports ahead.
        if (filtered && !pagingStarted) return
        const distance = originY + contentHeight - contentY - height
        if (distance <= (pagingStarted ? 2 * height : cellHeight)) requestPage()
    }
    onContentYChanged: {
        const forward = contentY > previousY
        previousY = contentY
        if (forward && navigating) loadNearEnd()
    }
    onMovementEnded: if (atYEnd) loadNearEnd()
    Connections {
        target: grid.feed
        function onReset() {
            grid.resetPaging()
            grid.savedOffset = grid.switching ? (grid.feed.latest ? grid.recentOffset : grid.downloadsOffset) : -1
            grid.positionViewAtBeginning()
        }
        function onLoaded() {
            // Incremental inserts keep both the viewport and flick velocity.
            if (grid.savedOffset < 0) return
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
            PanelTitle { text: qsTr("精选推荐") }
            LabelText {
                Layout.fillWidth: true
                text: qsTr("也可以搜索其他 Hugging Face 仓库")
                font.pixelSize: 13
                color: win.colors.muted
            }
            Btn {
                objectName: "expandPicks"
                visible: grid.featuredModels.length > 3
                text: grid.expanded ? qsTr("收起") : qsTr("查看更多")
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
                                    text: win.ui(pick.modelData.title)
                                }
                                LabelText {
                                    Layout.fillWidth: true
                                    font.pixelSize: 12
                                    color: win.colors.muted
                                    text: pick.modelData.repo.split("/")[0] + "  ·  " + win.ui(pick.modelData.kind)
                                }
                            }
                        }
                        LabelText {
                            Layout.fillWidth: true
                            font.pixelSize: 12
                            color: win.colors.muted
                            text: win.ui(pick.modelData.hint) || pick.modelData.repo
                        }
                        RowLayout {
                            Pill { text: win.ui(pick.modelData.use) }
                            UncensoredPill { objectName: "featuredBadge"; marker: pick.modelData.marker || "" }
                            Item { Layout.fillWidth: true }
                            LabelText {
                                text: qsTr("选择版本 ›")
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
                        Accessible.name: win.ui(pick.modelData.title) + qsTr("，选择版本")
                        ToolTip.visible: hovered
                        ToolTip.delay: 550
                        ToolTip.text: pick.modelData.repo + (pick.modelData.marker ? "\n" + pick.modelData.marker + qsTr(" · 未实测") : "")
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
                PanelTitle { text: qsTr("热门模型") }
                LabelText {
                    Layout.fillWidth: true
                    font.pixelSize: 13
                    color: win.colors.muted
                    text: (grid.filtered ? qsTr("匹配 ") + grid.count + qsTr(" / 已加载 ") + grid.feed.totalCount :
                           qsTr("已加载 ") + grid.count + qsTr(" 个模型")) + (grid.feed.updated ? "  ·  " + grid.feed.updated + qsTr(" 更新") : "")
                }
                LabelText {
                    visible: grid.count > 0 && !!grid.feed.error
                    color: win.colors.warning
                    font.pixelSize: 12
                    text: win.ui(grid.feed.error)
                }
                Btn {
                    objectName: "refreshRanking"
                    text: grid.feed.refreshing ? qsTr("刷新中…") : qsTr("刷新")
                    kind: "link"
                    enabled: !grid.feed.loading
                    onClicked: {
                        grid.resetPaging()
                        grid.feed.refresh()
                    }
                }
                Segment {
                    objectName: "feedSort"
                    Layout.preferredWidth: 186
                    labels: [qsTr("下载最多"), qsTr("最近更新")]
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
            label: grid.feed.refreshing ? qsTr("正在刷新榜单…") : grid.count ? qsTr("正在加载更多…") : qsTr("正在加载模型…")
        }
        LabelText {
            visible: !grid.feed.loading && (!!grid.feed.error || !grid.count || !grid.feed.more)
            text: win.ui(grid.feed.error) || (!grid.count ? (grid.filtered ? qsTr("当前没有匹配项，可调整筛选") : qsTr("暂无模型")) : qsTr("已显示全部结果"))
            color: win.colors.muted
            font.pixelSize: 13
        }
        Btn {
            visible: !grid.feed.loading && (!!grid.feed.error || grid.feed.more)
            text: win.ui(grid.feed.error) ? qsTr("重试") : qsTr("加载更多")
            objectName: "loadMoreModels"
            kind: "link"
            onClicked: grid.requestPage()
        }
        Item { Layout.fillWidth: true }
    }
}
