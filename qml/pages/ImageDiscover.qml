import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import "../components"

ColumnLayout {
    readonly property bool canMatch: grid.enabled
    readonly property bool matching: grid.matching
    function matchAI() { grid.matchAI() }
    id: discover
    objectName: "imageDiscover"
    readonly property var service: win.pictures
    readonly property bool recommended: service.feed.active
    function showRecommendations() {
        win.imageOwner = "";
        win.imageType = 0;
        win.imagePolicy = 0;
        term.clear();
        service.feed.selectOrder(false);
    }
    readonly property var authors: ["全部作者"].concat(Array.from(new Set(service.results.map(m => m.repo.split("/")[0]))).sort())
    readonly property string filterAuthor: win.imageOwner
    readonly property bool markedOnly: policy.currentIndex === 1
    readonly property var scoped: service.results.filter(m => !filterAuthor || m.repo.split("/")[0] === filterAuthor)
    readonly property int pending: scoped.filter(m => !m.marker && !m.checked && !m.failed).length
    readonly property int failed: scoped.filter(m => m.failed).length
    function updateCards() {
        if (markedOnly)
            service.checkCards(filterAuthor);
        else
            service.stopCards();
    }
    spacing: win.gap
    function search() {
        if (service.searching) return;
        if (!term.text.trim() && !type.currentIndex) {
            service.feed.selectOrder(false);
            return;
        }
        service.search(term.text.trim(), ["image", "lora", "all"][type.currentIndex]);
    }
    Connections {
        target: discover.service
        function onSearchCompleted() {
            grid.positionViewAtBeginning();
        }
        function onInspected(repo) {
            variants.show(repo);
        }
    }
    RowLayout {
        Field {
            id: term
            objectName: "imageSearch"
            Layout.fillWidth: true
            placeholderText: "搜索 Hugging Face 模型或输入作者/仓库"
            text: discover.service.queryTerm
            onAccepted: discover.search()
        }
        ChoiceBox {
            objectName: "imageAuthorFilter"
            Layout.preferredWidth: 145
            model: discover.authors
            currentIndex: Math.max(0, discover.authors.indexOf(discover.filterAuthor))
            onActivated: i => {
                win.imageOwner = i ? model[i] : "";
                discover.updateCards();
            }
        }
        ChoiceBox {
            id: type
            Layout.preferredWidth: 116
            enabled: !discover.service.searching
            model: ["图片生成", "LoRA", "全部类型"]
            currentIndex: win.imageType
            onActivated: i => {
                win.imageType = i;
                discover.search();
            }
        }
        ChoiceBox {
            id: policy
            objectName: "imageUncensoredFilter"
            Layout.preferredWidth: 134
            model: ["全部模型", "标注无审查"]
            currentIndex: win.imagePolicy
            onActivated: i => {
                win.imagePolicy = i;
                discover.updateCards();
            }
            ToolTip.visible: hovered
            ToolTip.text: "按仓库名、标签和模型说明中的无审查关键词筛选，仅标注 NSFW 不计入"
        }
        Btn {
            text: "搜索"
            glyph: "search"
            kind: "major"
            enabled: !discover.service.searching
            onClicked: discover.search()
        }
    }
    RowLayout {
        visible: !discover.recommended || discover.service.searching || discover.service.checkingCards ||
                 discover.markedOnly || !!discover.filterAuthor || !!discover.service.queryStatus
        Layout.minimumHeight: 22
        SearchStatus {
            running: discover.service.searching || discover.service.checkingCards
            label: discover.service.searching ? discover.service.queryStatus : discover.service.cardsCoolingDown ? "镜像限流，等待自动重试…" : "正在核对模型说明…"
        }
        LabelText {
            visible: !discover.service.searching
            Layout.fillWidth: true
            color: win.colors.muted
            font.pixelSize: 13
            elide: Text.ElideRight
            text: discover.service.queryStatus || (discover.markedOnly
                ? "匹配 " + grid.count + " / " + discover.scoped.length
                    + (discover.pending ? "  ·  待查 " + discover.pending : "")
                    + (discover.failed ? "  ·  失败 " + discover.failed : "")
                : (discover.recommended ? "" : "HF Mirror  ·  ") + grid.count + " 个仓库")
        }
        Btn {
            visible: discover.markedOnly && !discover.service.searching && (discover.pending || discover.failed || discover.service.checkingCards)
            text: discover.service.checkingCards ? "停止核对" : discover.pending ? "恢复核对" : "重试失败项"
            kind: "link"
            onClicked: discover.service.checkingCards ? discover.service.stopCards() : discover.service.checkCards(discover.filterAuthor, !discover.pending)
        }
        Item {
            visible: discover.service.searching
            Layout.fillWidth: true
        }
        Btn {
            objectName: "returnToImageRecommendations"
            visible: !discover.recommended || discover.markedOnly || !!discover.filterAuthor || !!discover.service.queryTerm || !!discover.service.queryStatus
            text: discover.recommended ? "重置筛选" : "返回推荐"
            kind: "link"
            enabled: !discover.service.searching
            onClicked: discover.showRecommendations()
        }
        Btn {
            kind: "link"
            glyph: "cube"
            text: "本地模型"
            onClicked: win.imagePage(3)
        }
    }
    DiscoveryGrid {
        id: grid
        feed: discover.service.feed
        filtered: discover.markedOnly || !!discover.filterAuthor
        featuredModels: feed.picks.filter(m => (!discover.markedOnly || !!m.marker) &&
                         (!discover.filterAuthor || m.repo.split("/")[0] === discover.filterAuthor))
        onInspect: repo => discover.service.inspect(repo)
        objectName: "imageResults"
        enabled: !discover.service.searching
        opacity: enabled ? 1 : 0.56
        model: discover.scoped.filter(m => !discover.markedOnly || !!m.marker)
        delegate: Item {
            id: entry
            required property var modelData
            required property int index
            Component.onCompleted: discover.service.feed.warmVersion(entry.repo)
            readonly property string repo: modelData.repo
            readonly property bool local: discover.service.files.some(f => f.startsWith("models/images/" + repo + "/"))
            width: grid.cellWidth
            height: grid.cellHeight
            Card {
                anchors.fill: parent
                anchors.leftMargin: entry.index % 2 === 0 ? 0 : 8
                anchors.rightMargin: entry.index % 2 === 0 ? 8 : 1
                anchors.bottomMargin: 15
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 17
                    spacing: 8
                    RowLayout {
                        RepositoryBadge { repo: entry.repo }
                        ColumnLayout {
                            Layout.fillWidth: true
                            PanelTitle {
                                text: entry.repo.split("/")[1]
                                Layout.fillWidth: true
                                elide: Text.ElideMiddle
                            }
                            LabelText {
                                text: entry.repo
                                color: win.colors.muted
                                font.pixelSize: 12
                                Layout.fillWidth: true
                                elide: Text.ElideMiddle
                            }
                        }
                    }
                    RowLayout {
                        Pill {
                            text: entry.modelData.kind
                            color: win.colors.track
                            ink: win.colors.muted
                        }
                        Pill {
                            text: entry.local ? "已下载文件" : "可选版本"
                        }
                        UncensoredPill { marker: entry.modelData.marker || "" }
                        LabelText {
                            Layout.fillWidth: true
                            text: discover.recommended && discover.service.feed.latest && entry.modelData.modified ? entry.modelData.modified
                                : "下载  " + Number(entry.modelData.downloads).toLocaleString(Qt.locale("zh_CN"), "f", 0)
                            horizontalAlignment: Text.AlignRight
                            color: win.colors.muted
                            font.pixelSize: 12
                        }
                    }
                    Rule {}
                    RowLayout {
                        LabelText {
                            Layout.fillWidth: true
                            text: entry.local ? "查看版本与组件" : "选择权重与配套文件"
                            color: win.colors.muted
                            elide: Text.ElideRight
                            font.pixelSize: 12
                        }
                        Btn {
                            text: discover.service.inspecting === entry.repo ? "读取中…" : "选择版本"
                            kind: "soft"
                            glyph: "plus"
                            onClicked: discover.service.inspect(entry.repo)
                        }
                    }
                }
            }
        }
        ColumnLayout {
            visible: !discover.recommended && !grid.count && !discover.service.searching && !discover.service.checkingCards
            anchors.centerIn: parent
            spacing: 12
            Glyph {
                Layout.alignment: Qt.AlignHCenter
                glyph: "search"
                side: 36
                tint: "blue"
            }
            PanelTitle {
                Layout.alignment: Qt.AlignHCenter
                text: discover.service.queryStatus || (discover.markedOnly && discover.scoped.length ? "当前未找到标注无审查的模型" : "查找图片生成模型")
            }
            LabelText {
                text: discover.markedOnly && discover.scoped.length
                    ? (discover.pending || discover.failed ? "可恢复已停止的核对，或重试失败项。" : "切回「全部模型」查看其他结果。")
                    : "按名称搜索，或输入作者/仓库直接查看版本。"
                color: win.colors.muted
            }
            Btn {
                Layout.alignment: Qt.AlignHCenter
                kind: "soft"
                text: "查看推荐模型"
                onClicked: discover.showRecommendations()
            }
        }
    }
    Popup {
        id: variants
        objectName: "imageVersions"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        focus: true
        padding: 22
        width: Math.min(710, win.width - 80)
        height: Math.min(602, win.height - 80)
        background: Card {}
        property var advice: ({})
        property int compared: 0
        function applyRecommendation() {
            if (!advice.ok) return
            filter.clear()
            chosen = advice.files.slice()
            const main = chosen[0].file
            versions.currentIndex = advice.directory ? 0 : bundles.findIndex(f => f.file === main) + 1
            list.positionViewAtIndex(entries.findIndex(f => f.file === main), ListView.Contain)
        }
        property var entries: []
        property var chosen: []
        property string repo
        readonly property var bundles: entries.filter(e => /\.(safetensors|gguf|sft|npz)$/i.test(e.file) && !/(^|\/)(clip|tokenizer|text_encoders?|text_encoder_2|vae|transformer)\//.test(e.file))
        readonly property bool directory: entries.some(e => e.file.startsWith("transformer/")) && entries.some(e => e.file.startsWith("tokenizer/"))
        readonly property double bytes: chosen.reduce((n, e) => n + e.size, 0)
        function show(name) {
            repo = name;
            entries = discover.service.candidates.slice();
            filter.clear();
            versions.currentIndex = 0;
            chosen = directory ? entries.slice() : bundles.length === 1 ? [bundles[0]] : [];
            grid.cancelMatch()
            compared = grid.compared
            advice = studio.matchVersions(true, entries)
            open()
            if (compared) applyRecommendation()
        }
        function pick(i) {
            if (i === 0) {
                chosen = directory ? entries.slice() : [];
                return;
            }
            const file = bundles[i - 1];
            const shard = file.file.match(/^(.*)-\d{5}-of-(\d{5})\./);
            chosen = shard ? bundles.filter(f => f.file.startsWith(shard[1] + "-") && f.file.includes("-of-" + shard[2] + ".")) : [file];
        }
        contentItem: ColumnLayout {
            spacing: 12
            RowLayout {
                PanelTitle {
                    Layout.fillWidth: true
                    text: "选择版本"
                    font.pixelSize: 18
                }
                Btn {
                    objectName: "matchImageVersion"
                    kind: "soft"
                    text: "AI匹配"
                    enabled: !!variants.advice.ok
                    onClicked: variants.applyRecommendation()
                }
            }
            LabelText {
                Layout.fillWidth: true
                text: variants.repo
                color: win.colors.accent
                elide: Text.ElideMiddle
            }
            ChoiceBox {
                id: versions
                Layout.fillWidth: true
                model: [variants.directory ? "完整目录 · 含分片、编码器、VAE 与配置" : "手动选择文件"].concat(variants.bundles.map(f => f.file + " · " + win.downloadSize(f.size)))
                onActivated: i => variants.pick(i)
            }
            RowLayout {
                Field {
                    id: filter
                    Layout.fillWidth: true
                    placeholderText: "筛选权重、编码器、VAE 或配置"
                }
                Btn {
                    text: "全选当前"
                    onClicked: variants.chosen = variants.chosen.concat(list.model.filter(e => !variants.chosen.some(c => c.url === e.url)))
                }
                Btn {
                    text: "清空"
                    onClicked: variants.chosen = []
                }
            }
            ListView {
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: variants.entries.filter(e => e.file.toLowerCase().includes(filter.text.toLowerCase()))
                ScrollBar.vertical: ScrollBar {}
                delegate: CheckDelegate {
                    id: file
                    required property var modelData
                    width: ListView.view.width
                    rightPadding: 16
                    checked: variants.chosen.some(e => e.url === modelData.url)
                    contentItem: RowLayout {
                        LabelText {
                            Layout.fillWidth: true
                            text: file.modelData.file
                            elide: Text.ElideMiddle
                            font.pixelSize: 13
                        }
                        LabelText {
                            Layout.rightMargin: file.indicator.width + 12
                            text: win.downloadSize(file.modelData.size)
                            color: win.colors.muted
                            font.pixelSize: 13
                        }
                    }
                    onClicked: variants.chosen = checked ? variants.chosen.concat([modelData]) : variants.chosen.filter(e => e.url !== modelData.url)
                }
            }
            Hint {
                text: (variants.compared ? "已对比 " + variants.compared + " 个缓存仓库 · " : "") +
                      (variants.advice.ok ? "AI推荐 " + variants.advice.label + "\n" : "") +
                      (variants.advice.reason || "") + "\n保存到  models/images/" + variants.repo
            }
            RowLayout {
                LabelText {
                    Layout.fillWidth: true
                    text: variants.chosen.length + " 个文件 · " + win.downloadSize(variants.bytes) + " · " + discover.service.estimate(variants.bytes)
                    font.pixelSize: 13
                }
                Btn {
                    text: "取消"
                    onClicked: variants.close()
                }
                Btn {
                    text: "开始下载"
                    kind: "major"
                    enabled: !!variants.chosen.length
                    onClicked: {
                        discover.service.download(variants.chosen);
                        variants.close();
                    }
                }
            }
        }
    }
}
