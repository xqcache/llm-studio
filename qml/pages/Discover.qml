import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import "../components"

ColumnLayout {
    readonly property bool canMatch: results.enabled
    readonly property bool matching: results.matching
    function matchAI() { results.matchAI() }
    id: browse
    spacing: win.gap
    readonly property var authors: [qsTr("全部作者")].concat(Array.from(library.feed.authors))
    readonly property string owner: author.text.trim().toLowerCase()
    readonly property int scopedCount: library.feed.scopedCount
    readonly property int pending: library.feed.uncheckedCount
    readonly property int failed: library.feed.failedCount
    Timer {
        id: authorDelay
        interval: 350
        onTriggered: browse.updateCards()
    }
    function updateCards() {
        authorDelay.stop()
        if (policy.currentIndex > 0) library.checkCards(owner)
        else library.stopCards()
    }
    readonly property bool filtered: !!owner || policy.currentIndex !== 0 || !!win.languageScale
    function resetFilters() {
        authorDelay.stop()
        library.stopCards()
        win.languageOwner = ""
        win.languagePolicy = 0
        win.languageScale = ""
        author.clear()
        policy.currentIndex = 0
        if (library.searchAuthor)
            library.search(library.searchTerm)
    }
    function search() {
        if (library.busy) return
        authorDelay.stop()
        let s = term.text.trim();
        if (/^([a-zA-Z0-9_.-]+)\/[a-zA-Z0-9_.-]+$/.test(s))
            library.inspect(s);
        else if (!s && !owner)
            library.feed.selectOrder(false)
        else
            library.search(s, author.text);
    }
    RowLayout {
        Field {
            id: term
            objectName: "search"
            text: library.searchTerm
            placeholderText: qsTr("搜索 Hugging Face 模型或输入作者/仓库")
            Layout.fillWidth: true
            onAccepted: browse.search()
        }
        ChoiceBox {
            id: authorsBox
            objectName: "authorChoices"
            Layout.preferredWidth: 192
            Layout.preferredHeight: 35
            model: browse.authors
            currentIndex: Math.max(0,browse.authors.indexOf(author.text))
            displayText: ""
            onActivated: index => {
                win.languageOwner = index ? browse.authors[index] : ""
                author.text = win.languageOwner
                if (!index && library.searchAuthor) library.search(library.searchTerm)
                else browse.updateCards()
            }
            Field {
                id: author
                objectName: "authorFilter"
                anchors.fill: parent
                anchors.rightMargin: 32
                background: null
                text: win.languageOwner
                placeholderText: qsTr("输入或选择作者")
                onTextEdited: {
                    win.languageOwner = text
                    library.stopCards()
                    if (policy.currentIndex > 0) authorDelay.restart()
                }
                onAccepted: browse.search()
            }
        }
        ModelScaleFilter {
            feed: library.feed
            selected: win.languageScale
            onPicked: value => win.languageScale = value
        }
        ChoiceBox {
            id: policy
            objectName: "uncensoredFilter"
            Layout.preferredWidth: 146
            Layout.preferredHeight: 35
            model: [qsTr("全部模型"),qsTr("标注无审查"),qsTr("未标注")]
            currentIndex: win.languagePolicy
            onActivated: index => {
                win.languagePolicy = index
                browse.updateCards()
            }
            ToolTip.visible: hovered
            ToolTip.text: qsTr("按模型名和 README 关键词筛选，未标注不代表经过审查")
        }
        Btn {
            text: qsTr("搜索")
            kind: "major"
            glyph: "search"
            enabled: !library.busy
            onClicked: browse.search()
        }
    }
    RowLayout {
        visible: !library.feed.active || library.hasPrevious || library.busy || library.checkingCards || browse.filtered || !!win.ui(library.notice)
        SearchStatus {
            running: library.busy || library.checkingCards
            label: library.busy ? win.ui(library.notice) : library.cardsCoolingDown ? qsTr("镜像限流，等待自动重试…") : qsTr("正在核对模型说明…")
        }
        Item { Layout.fillWidth: true }
        LabelText {
            visible: browse.filtered
            text: qsTr("匹配 ") + results.count + " / " + browse.scopedCount +
                  (policy.currentIndex && browse.pending ? qsTr(" · 待查 ") + browse.pending : "") +
                  (policy.currentIndex && browse.failed ? qsTr(" · 失败 ") + browse.failed : "")
            color: win.colors.accent
            font.pixelSize: 13
        }
        Btn {
            visible: policy.currentIndex > 0 && (browse.pending || browse.failed || library.checkingCards)
            text: library.checkingCards ? qsTr("停止核对") : browse.pending ? qsTr("恢复核对") : qsTr("重试失败项")
            kind: "link"
            enabled: !library.busy
            onClicked: library.checkingCards ? library.stopCards() : library.checkCards(browse.owner,!browse.pending)
        }
        Btn {
            objectName: "resetModelFilters"
            visible: browse.filtered || !!library.searchAuthor
            text: qsTr("重置筛选")
            kind: "link"
            enabled: !library.busy
            onClicked: browse.resetFilters()
        }
        Btn {
            visible: library.feed.active && library.hasPrevious && !browse.filtered
            text: qsTr("上次搜索")
            kind: "link"
            enabled: !library.busy
            onClicked: {
                library.restoreSearch()
                term.text = library.searchTerm
                author.text = library.searchAuthor
            }
        }
        Btn {
            objectName: "returnToLanguageRecommendations"
            visible: !library.feed.active
            text: qsTr("返回推荐")
            kind: "link"
            enabled: !library.busy
            onClicked: {
                term.clear()
                author.clear()
                win.languageOwner = ""
                win.languagePolicy = 0
                win.languageScale = ""
                policy.currentIndex = 0
                library.feed.selectOrder(false)
            }
        }
        LabelText {
            visible: !library.busy && !library.checkingCards && (!library.feed.active || !!win.ui(library.notice))
            Layout.maximumWidth: browse.filtered ? 170 : 420
            Layout.minimumWidth: 0
            color: win.colors.muted
            text: win.ui(library.notice) || "HF Mirror  ·  GGUF"
            font.pixelSize: 13
        }
    }
    DiscoveryGrid {
        id: results
        feed: library.feed
        filtered: browse.filtered
        onInspect: repo => library.inspect(repo)
        enabled: !library.busy
        opacity: library.busy ? 0.55 : 1
        objectName: "discoveryResults"
        owner: browse.owner
        parameterScale: win.languageScale
        policyMode: policy.currentIndex
        delegate: Item {
            id: languageRow
            required property var record
            readonly property var modelData: record
            required property int index
            Component.onCompleted: library.feed.warmVersion(languageRow.modelData.repo)
            GridView.onReused: library.feed.warmVersion(languageRow.modelData.repo)
            width: results.cellWidth
            height: results.cellHeight
            Card {
                anchors.fill: parent
                anchors.rightMargin: languageRow.index % 2 === 0 ? 8 : 1
                anchors.leftMargin: languageRow.index % 2 === 0 ? 0 : 8
                anchors.bottomMargin: 15
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 18
                    spacing: 9
                    RowLayout {
                        RepositoryBadge { repo: languageRow.modelData.repo }
                        ColumnLayout {
                            Layout.fillWidth: true
                            PanelTitle {
                                Layout.fillWidth: true
                                text: languageRow.modelData.family || languageRow.modelData.repo.split("/").pop()
                            }
                            LabelText {
                                Layout.fillWidth: true
                                text: languageRow.modelData.repo
                                color: win.colors.muted
                                font.pixelSize: 12
                                elide: Text.ElideMiddle
                            }
                        }
                    }
                    RowLayout {
                        Pill {
                            text: "GGUF"
                            color: win.colors.hover
                            ink: win.colors.muted
                        }
                        Pill {
                            text: library.models.some(m => m.repo === languageRow.modelData.repo) ? qsTr("已安装") : qsTr("可选版本")
                        }
                        UncensoredPill { marker: languageRow.modelData.marker || "" }
                        LabelText {
                            Layout.fillWidth: true
                            text: library.feed.active && library.feed.latest && languageRow.modelData.modified ? languageRow.modelData.modified : qsTr("下载  ") + Number(languageRow.modelData.downloads).toLocaleString(Qt.locale("zh_CN"), "f", 0)
                            color: win.colors.muted
                            horizontalAlignment: Text.AlignRight
                            font.pixelSize: 12
                        }
                    }
                    Rule {}
                    RowLayout {
                        LabelText {
                            Layout.fillWidth: true
                            color: win.colors.muted
                            text: qsTr("选择权重与可选组件")
                            font.pixelSize: 12
                        }
                        Btn {
                            text: qsTr("选择版本")
                            kind: "soft"
                            glyph: "plus"
                            enabled: !library.busy
                            onClicked: library.inspect(languageRow.modelData.repo)
                        }
                    }
                }
            }
        }
        Column {
            anchors.centerIn: parent
            visible: !results.count && !library.feed.active
            spacing: 16
            Glyph {
                glyph: "search"
                side: 38
                tint: "blue"
                anchors.horizontalCenter: parent.horizontalCenter
            }
            PanelTitle {
                text: library.busy ? qsTr("正在查询 HF Mirror…") : library.checkingCards ? qsTr("正在核对模型说明…") : browse.filtered ?
                      qsTr("当前结果没有匹配项，可更换筛选条件或点击搜索") : qsTr("搜索要安装的 GGUF 模型")
                anchors.horizontalCenter: parent.horizontalCenter
            }
            Btn {
                anchors.horizontalCenter: parent.horizontalCenter
                text: browse.filtered ? qsTr("重置筛选") : qsTr("浏览热门模型")
                kind: "link"
                enabled: !library.busy
                onClicked: if (browse.filtered) browse.resetFilters(); else { term.clear(); library.feed.selectOrder(false) }
            }
        }
    }
    Connections {
        target: library
        function onSearchCompleted() {
            results.positionViewAtBeginning()
        }
        function onShowVariants() {
            results.cancelMatch()
            variants.compared = results.compared
            variants.advice = studio.matchVersions(false, library.variants)
            variants.selectVersion(0)
            quants.reveal(0)
            variants.open()
            if (variants.compared) variants.applyRecommendation()
        }
    }
    Popup {
        id: variants
        onAboutToShow: downloadRoute.reset()
        objectName: "modelVariants"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(966, win.width - 44)
        property var advice: ({})
        property int compared: 0
        function applyRecommendation() {
            if (!advice.ok) return
            selectVersion(advice.index)
            vision = !local && advice.vision
            draft = offerDraft && !!win.engine.supportsDraft && !!advice.draft
            projector = advice.projector
            quants.reveal(selected)
        }
        padding: 22
        property int selected: 0
        property var entry: library.variants[selected] || ({})
        property bool vision: true
        property int projector: 0
        property bool draft: false
        readonly property var projections: entry.projectors || []
        readonly property real selectionBytes: Number(entry.bytes || 0) + (vision ? Number(projections[projector]?.size || 0) : 0)
        readonly property bool local: !!entry.installed || !!entry.localStatus
        readonly property bool addVision: !!entry.canAddVision && vision
        readonly property bool offerDraft: !local && !win.windows && !!entry.draft
        function selectVersion(i) {
            selected = i;
            projector = 0;
            vision = !local && !!entry.image;
            draft = false;
        }
        background: Card {}
        contentItem: ColumnLayout {
            spacing: 10
            RowLayout {
                PanelTitle {
                    Layout.fillWidth: true
                    text: qsTr("选择量化版本")
                }
                Btn {
                    objectName: "matchLanguageVersion"
                    kind: "soft"
                    text: qsTr("AI匹配")
                    enabled: !!variants.advice.ok
                    onClicked: variants.applyRecommendation()
                }
                Btn {
                    kind: "icon"
                    glyph: "close"
                    onClicked: variants.close()
                }
            }
            LabelText {
                text: variants.entry.repo || ""
                Layout.fillWidth: true
                font.pixelSize: 13
                color: win.colors.muted
                elide: Text.ElideMiddle
            }
            QuantizationTable {
                id: quants
                entries: library.variants
                chosen: variants.selected
                recommended: variants.advice.ok ? variants.advice.index : -1
                compact: variants.offerDraft
                onPick: i => variants.selectVersion(i)
            }
            Option {
                Layout.fillWidth: true
                objectName: "downloadVision"
                visible: !variants.local || !!variants.entry.canAddVision
                enabled: !!variants.entry.image
                label: variants.local ? qsTr("补充视觉投影（复用已下载的权重）") : qsTr("附带视觉投影")
                toggle: true
                value: variants.vision
                onEdited: function (v) {
                    variants.vision = v;
                }
            }
            ChoiceBox {
                Layout.fillWidth: true
                Layout.preferredHeight: 31
                visible: variants.vision && variants.projections.length > 0
                model: variants.projections.map(f => f.path.split("/").slice(2).join("/"))
                currentIndex: variants.projector
                onActivated: i => variants.projector = i
            }
            Option {
                Layout.fillWidth: true
                visible: variants.offerDraft
                label: qsTr("附带 Splash 草稿模型（DFlash2）")
                toggle: true
                value: variants.draft
                onEdited: v => variants.draft = v
            }
            LabelText {
                Layout.fillWidth: true
                text: qsTr("保存到  ") + studio.settings.models + "/" + (variants.entry.repo || "")
                font.pixelSize: 12
                elide: Text.ElideMiddle
            }
            Hint {
                text: (variants.compared ? qsTr("已对比 ") + variants.compared + qsTr(" 个缓存仓库 · ") : "") +
                      (variants.advice.ok ? qsTr("AI推荐 ") + variants.advice.label + (variants.advice.context ? " · " + variants.advice.context + " Token" : "") + "\n" : "") +
                      (win.ui(variants.advice.reason) || "") + (variants.draft ? qsTr(" · 草稿模型另计") : "")
            }
            DownloadRoute { id: downloadRoute; visible: !variants.local || variants.addVision }
            RowLayout {
                LabelText {
                    Layout.fillWidth: true
                    text: variants.entry.localStatus ? win.ui(variants.entry.localStatus) + qsTr("，请在本地模型中检查更新")
                          : variants.addVision ? qsTr("仅补充视觉投影　") + win.pretty(variants.projections[variants.projector].size)
                          : variants.entry.installed ? qsTr("主权重已下载，无需重复下载")
                          : qsTr("所选文件　") + win.pretty(variants.selectionBytes) + " · " + win.pictures.estimate(variants.selectionBytes)
                    font.pixelSize: 13
                }
                Btn {
                    text: variants.addVision ? qsTr("补充投影") : variants.entry.installed ? qsTr("已下载") : variants.entry.localStatus ? qsTr("已登记") : qsTr("开始下载")
                    glyph: "download"
                    kind: "major"
                    objectName: "startDownload"
                    enabled: downloadRoute.valid && !!variants.entry.id && (!variants.local || variants.addVision) && !transfer.tasks.some(t => t.status.id === variants.entry.id) && !library.busy
                    onClicked: {
                        library.install(variants.selected, variants.vision, variants.projector, variants.draft, downloadRoute.route);
                        variants.close();
                    }
                }
            }
        }
    }
}
