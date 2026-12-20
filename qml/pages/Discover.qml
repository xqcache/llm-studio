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
    readonly property var authors: ["全部作者"].concat(Array.from(new Set(library.results.map(r => r.repo.split("/")[0]))).sort((a,b) => a.localeCompare(b)))
    readonly property string owner: author.text.trim().toLowerCase()
    readonly property var scoped: library.results.filter(r => !owner || r.repo.split("/")[0].toLowerCase() === owner)
    readonly property int pending: scoped.filter(r => !r.marker && !r.checked && !r.failed).length
    readonly property int failed: scoped.filter(r => !!r.failed).length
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
    readonly property bool filtered: !!owner || policy.currentIndex !== 0
    function resetFilters() {
        authorDelay.stop()
        library.stopCards()
        win.languageOwner = ""
        win.languagePolicy = 0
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
            placeholderText: "搜索 Hugging Face 模型或输入作者/仓库"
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
                placeholderText: "输入或选择作者"
                onTextEdited: {
                    win.languageOwner = text
                    library.stopCards()
                    if (policy.currentIndex > 0) authorDelay.restart()
                }
                onAccepted: browse.search()
            }
        }
        ChoiceBox {
            id: policy
            objectName: "uncensoredFilter"
            Layout.preferredWidth: 146
            Layout.preferredHeight: 35
            model: ["全部模型","标注无审查","未标注"]
            currentIndex: win.languagePolicy
            onActivated: index => {
                win.languagePolicy = index
                browse.updateCards()
            }
            ToolTip.visible: hovered
            ToolTip.text: "按模型名和 README 关键词筛选，未标注不代表经过审查"
        }
        Btn {
            text: "搜索"
            kind: "major"
            glyph: "search"
            enabled: !library.busy
            onClicked: browse.search()
        }
    }
    RowLayout {
        visible: !library.feed.active || library.hasPrevious || library.busy || library.checkingCards || browse.filtered || !!library.notice
        SearchStatus {
            running: library.busy || library.checkingCards
            label: library.busy ? library.notice : library.cardsCoolingDown ? "镜像限流，等待自动重试…" : "正在核对模型说明…"
        }
        Item { Layout.fillWidth: true }
        LabelText {
            visible: browse.filtered
            text: "匹配 " + results.count + " / " + browse.scoped.length +
                  (policy.currentIndex && browse.pending ? " · 待查 " + browse.pending : "") +
                  (policy.currentIndex && browse.failed ? " · 失败 " + browse.failed : "")
            color: win.colors.accent
            font.pixelSize: 13
        }
        Btn {
            visible: policy.currentIndex > 0 && (browse.pending || browse.failed || library.checkingCards)
            text: library.checkingCards ? "停止核对" : browse.pending ? "恢复核对" : "重试失败项"
            kind: "link"
            enabled: !library.busy
            onClicked: library.checkingCards ? library.stopCards() : library.checkCards(browse.owner,!browse.pending)
        }
        Btn {
            objectName: "resetModelFilters"
            visible: browse.filtered || !!library.searchAuthor
            text: "重置筛选"
            kind: "link"
            enabled: !library.busy
            onClicked: browse.resetFilters()
        }
        Btn {
            visible: library.feed.active && library.hasPrevious && !browse.filtered
            text: "上次搜索"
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
            text: "返回推荐"
            kind: "link"
            enabled: !library.busy
            onClicked: {
                term.clear()
                author.clear()
                win.languageOwner = ""
                win.languagePolicy = 0
                policy.currentIndex = 0
                library.feed.selectOrder(false)
            }
        }
        LabelText {
            visible: !library.busy && !library.checkingCards && (!library.feed.active || !!library.notice)
            Layout.maximumWidth: browse.filtered ? 170 : 420
            Layout.minimumWidth: 0
            color: win.colors.muted
            text: library.notice || "HF Mirror  ·  GGUF"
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
        model: browse.scoped.filter(r => policy.currentIndex === 0 ||
            (policy.currentIndex === 1 ? !!r.marker : !!r.checked && !r.marker))
        delegate: Item {
            id: languageRow
            required property var modelData
            required property int index
            Component.onCompleted: library.feed.warmVersion(languageRow.modelData.repo)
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
                            text: library.models.some(m => m.repo === languageRow.modelData.repo) ? "已安装" : "可选版本"
                        }
                        UncensoredPill { marker: languageRow.modelData.marker || "" }
                        LabelText {
                            Layout.fillWidth: true
                            text: library.feed.active && library.feed.latest && languageRow.modelData.modified ? languageRow.modelData.modified : "下载  " + Number(languageRow.modelData.downloads).toLocaleString(Qt.locale("zh_CN"), "f", 0)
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
                            text: "选择权重与可选组件"
                            font.pixelSize: 12
                        }
                        Btn {
                            text: "选择版本"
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
                text: library.busy ? "正在查询 HF Mirror…" : library.checkingCards ? "正在核对模型说明…" : browse.filtered ?
                      "当前结果没有匹配项，可更换筛选条件或点击搜索" : "搜索要安装的 GGUF 模型"
                anchors.horizontalCenter: parent.horizontalCenter
            }
            Btn {
                anchors.horizontalCenter: parent.horizontalCenter
                text: browse.filtered ? "重置筛选" : "浏览热门模型"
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
            quants.positionViewAtBeginning()
            variants.open()
            if (variants.compared) variants.applyRecommendation()
        }
    }
    Popup {
        id: variants
        objectName: "modelVariants"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: 590
        property var advice: ({})
        property int compared: 0
        function applyRecommendation() {
            if (!advice.ok) return
            selectVersion(advice.index)
            vision = advice.vision
            draft = offerDraft && !!win.engine.supportsDraft && !!advice.draft
            projector = advice.projector
            quants.positionViewAtIndex(selected, ListView.Contain)
        }
        padding: 22
        property int selected: 0
        property var entry: library.variants[selected] || ({})
        property bool vision: true
        property int projector: 0
        property bool draft: false
        readonly property var projections: entry.projectors || []
        readonly property real selectionBytes: Number(entry.bytes || 0) + (vision ? Number(projections[projector]?.size || 0) : 0)
        readonly property bool offerDraft: !win.windows && !!entry.draft
        function selectVersion(i) {
            selected = i;
            projector = 0;
            vision = !!entry.image;
            draft = false;
        }
        background: Card {}
        contentItem: ColumnLayout {
            spacing: 10
            RowLayout {
                PanelTitle {
                    Layout.fillWidth: true
                    text: "选择量化版本"
                }
                Btn {
                    objectName: "matchLanguageVersion"
                    kind: "soft"
                    text: "AI匹配"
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
            ListView {
                id: quants
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(variants.offerDraft ? 186 : 230, count * 48)
                clip: true
                model: library.variants
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    id: variant
                    required property var modelData
                    required property int index
                    width: quants.width
                    height: 47
                    highlighted: index === variants.selected
                    background: Rectangle {
                        color: variant.highlighted ? win.colors.selected : variant.hovered ? win.colors.hover : win.colors.panel
                        radius: 9
                    }
                    contentItem: RowLayout {
                        Glyph {
                            glyph: variant.highlighted ? "check" : "cube"
                            tint: variant.highlighted ? "blue" : "grey"
                        }
                        LabelText {
                            Layout.fillWidth: true
                            text: variant.modelData.quant
                            font.weight: Font.Medium
                        }
                        Pill {
                            visible: !!variants.advice.ok && variant.index === variants.advice.index
                            text: "AI推荐"
                        }
                        Pill {
                            visible: !!variant.modelData.installed
                            text: "已安装"
                        }
                        LabelText {
                            font.pixelSize: 13
                            text: variant.modelData.parts + " 个分片　" + win.pretty(variant.modelData.bytes)
                        }
                    }
                    onClicked: {
                        variants.selectVersion(index);
                    }
                }
            }
            Option {
                Layout.fillWidth: true
                objectName: "downloadVision"
                enabled: !!variants.entry.image
                label: "附带视觉投影"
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
                label: "附带 Splash 草稿模型（DFlash2）"
                toggle: true
                value: variants.draft
                onEdited: v => variants.draft = v
            }
            LabelText {
                Layout.fillWidth: true
                text: "保存到  " + studio.settings.models + "/" + (variants.entry.repo || "")
                font.pixelSize: 12
                elide: Text.ElideMiddle
            }
            Hint {
                text: (variants.compared ? "已对比 " + variants.compared + " 个缓存仓库 · " : "") +
                      (variants.advice.ok ? "AI推荐 " + variants.advice.label + (variants.advice.context ? " · " + variants.advice.context + " Token" : "") + "\n" : "") +
                      (variants.advice.reason || "") + (variants.draft ? " · 草稿模型另计" : "")
            }
            RowLayout {
                LabelText {
                    Layout.fillWidth: true
                    text: "所选文件　" + win.pretty(variants.selectionBytes) + " · " + win.pictures.estimate(variants.selectionBytes)
                    font.pixelSize: 13
                }
                Btn {
                    text: variants.entry.installed ? "已安装" : "开始下载"
                    glyph: "download"
                    kind: "major"
                    objectName: "startDownload"
                    enabled: !!variants.entry.id && !variants.entry.installed && !transfer.tasks.some(t => t.status.id === variants.entry.id) && !library.busy
                    onClicked: {
                        library.install(variants.selected, variants.vision, variants.projector, variants.draft);
                        variants.close();
                        win.page = 5;
                    }
                }
            }
        }
    }
}
