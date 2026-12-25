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
        win.imageScale = "";
        term.clear();
        service.feed.selectOrder(false);
    }
    readonly property var authors: [qsTr("全部作者")].concat(Array.from(service.feed.authors))
    readonly property string filterAuthor: win.imageOwner
    readonly property bool markedOnly: policy.currentIndex === 1
    readonly property int scopedCount: service.feed.scopedCount
    readonly property int pending: service.feed.uncheckedCount
    readonly property int failed: service.feed.failedCount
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
        function onDependenciesReady(request, parts) {
            if (request !== variants.request || !variants.visible) return
            variants.request = 0
            variants.parts = parts.slice()
            if (variants.unresolved) dependencies.open()
            else if (variants.pending.length) variants.includeParts()
        }
        function onPlan(entries, description) {
            win.askDownload(qsTr("确认下载组件"), description, route => win.pictures.download(entries,route))
        }
        function onCatalogChanged() {
            if (variants.visible) variants.refreshLocal()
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
            placeholderText: qsTr("搜索 Hugging Face 模型或输入作者/仓库")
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
            model: [qsTr("图片生成"), "LoRA", qsTr("全部类型")]
            currentIndex: win.imageType
            onActivated: i => {
                win.imageType = i;
                discover.search();
            }
        }
        ModelScaleFilter {
            feed: discover.service.feed
            selected: win.imageScale
            onPicked: value => win.imageScale = value
        }
        ChoiceBox {
            id: policy
            objectName: "imageUncensoredFilter"
            Layout.preferredWidth: 134
            model: [qsTr("全部模型"), qsTr("标注无审查")]
            currentIndex: win.imagePolicy
            onActivated: i => {
                win.imagePolicy = i;
                discover.updateCards();
            }
            ToolTip.visible: hovered
            ToolTip.text: qsTr("按仓库名、标签和模型说明中的无审查关键词筛选，仅标注 NSFW 不计入")
        }
        Btn {
            text: qsTr("搜索")
            glyph: "search"
            kind: "major"
            enabled: !discover.service.searching
            onClicked: discover.search()
        }
    }
    RowLayout {
        visible: !discover.recommended || discover.service.searching || discover.service.checkingCards ||
                 discover.markedOnly || !!discover.filterAuthor || !!win.imageScale || !!win.ui(discover.service.queryStatus)
        Layout.minimumHeight: 22
        SearchStatus {
            running: discover.service.searching || discover.service.checkingCards
            label: discover.service.searching ? win.ui(discover.service.queryStatus) : discover.service.cardsCoolingDown ? qsTr("镜像限流，等待自动重试…") : qsTr("正在核对模型说明…")
        }
        LabelText {
            visible: !discover.service.searching
            Layout.fillWidth: true
            color: win.colors.muted
            font.pixelSize: 13
            elide: Text.ElideRight
            text: win.ui(discover.service.queryStatus) || (discover.markedOnly
                ? qsTr("匹配 ") + grid.count + " / " + discover.scopedCount
                    + (discover.pending ? qsTr("  ·  待查 ") + discover.pending : "")
                    + (discover.failed ? qsTr("  ·  失败 ") + discover.failed : "")
                : (discover.recommended ? "" : "HF Mirror  ·  ") + grid.count + qsTr(" 个仓库"))
        }
        Btn {
            visible: discover.markedOnly && !discover.service.searching && (discover.pending || discover.failed || discover.service.checkingCards)
            text: discover.service.checkingCards ? qsTr("停止核对") : discover.pending ? qsTr("恢复核对") : qsTr("重试失败项")
            kind: "link"
            onClicked: discover.service.checkingCards ? discover.service.stopCards() : discover.service.checkCards(discover.filterAuthor, !discover.pending)
        }
        Item {
            visible: discover.service.searching
            Layout.fillWidth: true
        }
        Btn {
            objectName: "returnToImageRecommendations"
            visible: !discover.recommended || discover.markedOnly || !!discover.filterAuthor || !!win.imageScale || !!discover.service.queryTerm || !!win.ui(discover.service.queryStatus)
            text: discover.recommended ? qsTr("重置筛选") : qsTr("返回推荐")
            kind: "link"
            enabled: !discover.service.searching
            onClicked: discover.showRecommendations()
        }
        Btn {
            kind: "link"
            glyph: "cube"
            text: qsTr("本地模型")
            onClicked: win.imagePage(3)
        }
    }
    DiscoveryGrid {
        id: grid
        feed: discover.service.feed
        filtered: discover.markedOnly || !!discover.filterAuthor || !!win.imageScale
        parameterScale: win.imageScale
        featuredModels: win.imageScale ? [] : feed.picks.filter(m => (!discover.markedOnly || !!m.marker) &&
                         (!discover.filterAuthor || m.repo.split("/")[0] === discover.filterAuthor))
        onInspect: repo => discover.service.inspect(repo)
        objectName: "imageResults"
        enabled: !discover.service.searching
        opacity: enabled ? 1 : 0.56
        owner: discover.filterAuthor
        policyMode: discover.markedOnly ? 1 : 0
        delegate: Item {
            id: entry
            required property var record
            readonly property var modelData: record
            required property int index
            Component.onCompleted: discover.service.feed.warmVersion(entry.repo)
            GridView.onReused: discover.service.feed.warmVersion(entry.repo)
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
                            text: entry.local ? qsTr("已下载文件") : qsTr("可选版本")
                        }
                        UncensoredPill { marker: entry.modelData.marker || "" }
                        LabelText {
                            Layout.fillWidth: true
                            text: discover.recommended && discover.service.feed.latest && entry.modelData.modified ? entry.modelData.modified
                                : qsTr("下载  ") + Number(entry.modelData.downloads).toLocaleString(Qt.locale("zh_CN"), "f", 0)
                            horizontalAlignment: Text.AlignRight
                            color: win.colors.muted
                            font.pixelSize: 12
                        }
                    }
                    Rule {}
                    RowLayout {
                        LabelText {
                            Layout.fillWidth: true
                            text: entry.local ? qsTr("查看版本与组件") : qsTr("选择权重与配套文件")
                            color: win.colors.muted
                            elide: Text.ElideRight
                            font.pixelSize: 12
                        }
                        Btn {
                            text: discover.service.inspecting === entry.repo ? qsTr("读取中…") : qsTr("选择版本")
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
                text: win.ui(discover.service.queryStatus) || (discover.markedOnly && discover.scopedCount ? qsTr("当前未找到标注无审查的模型") : qsTr("查找图片生成模型"))
            }
            LabelText {
                text: discover.markedOnly && discover.scopedCount
                    ? (discover.pending || discover.failed ? qsTr("可恢复已停止的核对，或重试失败项。") : qsTr("切回「全部模型」查看其他结果。"))
                    : qsTr("按名称搜索，或输入作者/仓库直接查看版本。")
                color: win.colors.muted
            }
            Btn {
                Layout.alignment: Qt.AlignHCenter
                kind: "soft"
                text: qsTr("查看推荐模型")
                onClicked: discover.showRecommendations()
            }
        }
    }
    Popup {
        id: variants
        onAboutToShow: downloadRoute.reset()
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
            const main = advice.files[0].file
            if (advice.directory) selectDirectory()
            else selectWeights(advice.files.slice(0, advice.mainCount))
            versions.currentIndex = advice.directory ? 0 : bundles.findIndex(f => f.file === main) + 1
            list.positionViewAtIndex(entries.findIndex(f => f.file === main), ListView.Contain)
        }
        property int request: 0
        property var parts: []
        property string primary: ""
        readonly property var pending: parts.filter(p => p.entry && !p.local && !containsFile(p.entry))
        readonly property bool unresolved: parts.some(p => !!p.error)
        readonly property double extraBytes: pending.reduce((n,p) => n + p.entry.size, 0)
        readonly property double bundledBytes: parts.reduce((n,p) =>
            n + (p.entry && !p.local && containsFile(p.entry) ? p.entry.size : 0), 0)
        readonly property string sources: Array.from(new Set(parts.filter(p => p.entry && !p.local &&
            containsFile(p.entry)).map(p => p.entry.repo))).join("、")
        readonly property double reuseBytes: parts.reduce((n,p) => n + (p.local ? p.entry.size : 0), 0)
        function containsFile(entry) {
            return chosen.some(e => e.url === entry.url)
        }
        function resetParts() {
            discover.service.cancelDependencies()
            request = 0
            parts = []
            primary = ""
        }
        onClosed: {
            dependencies.close()
            resetParts()
        }
        function selectWeights(items) {
            resetParts()
            chosen = items
            if (!items.length) versions.currentIndex = 0
            if (items.length) {
                request = discover.service.prepareDependencies(items[0])
                if (request) primary = items[0].url
            }
        }
        function selectDirectory() {
            resetParts()
            chosen = entries.slice()
        }
        function toggleFile(item, checked) {
            if (!checked) {
                if (item.url === primary) {
                    versions.currentIndex = 0
                    const extra = parts.filter(p => p.entry).map(p => p.entry.url)
                    chosen = chosen.filter(e => !extra.includes(e.url))
                    resetParts()
                }
                chosen = chosen.filter(e => e.url !== item.url)
                return
            }
            if (!primary || (!request && !parts.length)) {
                const id = discover.service.prepareDependencies(item)
                if (id) {
                    primary = item.url
                    request = id
                }
            }
            if (!containsFile(item)) chosen = chosen.concat([item])
        }
        function includeParts() {
            chosen = chosen.concat(pending.map(p => p.entry))
            dependencies.close()
        }
        property var entries: []
        property var chosen: []
        property var downloaded: new Set()
        function refreshLocal() {
            downloaded = new Set(Array.from(discover.service.downloadedCandidates()))
        }
        readonly property var missing: chosen.filter(e => !downloaded.has(e.rel))
        readonly property bool allLocal: chosen.length > 0 && !missing.length && !request
        property string repo
        readonly property var bundles: entries.filter(e => /\.(safetensors|gguf|sft|npz)$/i.test(e.file) && !/(^|\/)(clip|tokenizer|text_encoders?|text_encoder_2|vae|transformer)\//.test(e.file))
        readonly property bool directory: entries.some(e => e.file.startsWith("transformer/")) && entries.some(e => e.file.startsWith("tokenizer/"))
        readonly property double bytes: chosen.reduce((n, e) => n + e.size, 0)
        function show(name) {
            repo = name;
            entries = discover.service.candidates.slice();
            refreshLocal()
            filter.clear();
            versions.currentIndex = 0;
            resetParts()
            chosen = []
            grid.cancelMatch()
            compared = grid.compared
            advice = studio.matchVersions(true, entries)
            open()
            if (compared) applyRecommendation()
            else if (advice.ok && advice.directory && !bundles.length) selectDirectory()
            else if (bundles.length === 1) pick(1)
            else if (advice.ok && !advice.directory) applyRecommendation()
        }
        function pick(i) {
            versions.currentIndex = i
            if (i === 0) {
                if (directory) selectDirectory()
                else selectWeights([])
                return;
            }
            const file = bundles[i - 1];
            const shard = file.file.match(/^(.*)-\d{5}-of-(\d{5})\./);
            selectWeights(shard ? bundles.filter(f => f.file.startsWith(shard[1] + "-") &&
                          f.file.includes("-of-" + shard[2] + ".")) : [file])
        }
        contentItem: ColumnLayout {
            spacing: 12
            RowLayout {
                PanelTitle {
                    Layout.fillWidth: true
                    text: qsTr("选择版本")
                    font.pixelSize: 18
                }
                Btn {
                    objectName: "matchImageVersion"
                    kind: "soft"
                    text: qsTr("AI匹配")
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
                model: [variants.directory ? qsTr("完整目录 · 含分片、编码器、VAE 与配置") : qsTr("手动选择文件")].concat(variants.bundles.map(f =>
                        (variants.downloaded.has(f.rel) ? qsTr("已下载 · ") : "") + f.file + " · " + win.downloadSize(f.size)))
                onActivated: i => variants.pick(i)
            }
            RowLayout {
                Field {
                    id: filter
                    Layout.fillWidth: true
                    placeholderText: qsTr("筛选权重、编码器、VAE 或配置")
                }
                Btn {
                    text: qsTr("全选当前")
                    onClicked: {
                        const extra = list.model.filter(e => !variants.containsFile(e))
                        if (extra.length === 1) variants.toggleFile(extra[0], true)
                        else if (extra.length) win.ask(qsTr("勾选当前全部文件？"), qsTr("将加入 ") + extra.length +
                            qsTr(" 个文件，可能包含多个量化版本及配套组件。"), qsTr("全部勾选"),
                            () => variants.chosen = variants.chosen.concat(extra))
                    }
                }
                Btn {
                    text: qsTr("清空")
                    onClicked: variants.selectWeights([])
                }
            }
            ListView {
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: variants.entries.filter(e => e.file.toLowerCase().includes(filter.text.toLowerCase()))
                ScrollBar.vertical: ScrollBar {}
                delegate: StudioCheck {
                    id: file
                    rowStyle: true
                    Accessible.name: modelData.file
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
                        Pill {
                            visible: variants.downloaded.has(file.modelData.rel)
                            text: qsTr("已下载")
                            ink: win.colors.positive
                            color: win.colors.positiveBg
                        }
                        LabelText {
                            Layout.rightMargin: file.indicator.width + 12
                            text: win.downloadSize(file.modelData.size)
                            color: win.colors.muted
                            font.pixelSize: 13
                        }
                    }
                    onClicked: variants.toggleFile(modelData, checked)
                }
            }
            RowLayout {
                visible: variants.request > 0 || variants.parts.length > 0
                SearchStatus {
                    running: variants.request > 0
                    label: qsTr("正在核对依赖和本地文件…")
                }
                Repeater {
                    model: variants.parts
                    delegate: Btn {
                        required property var modelData
                        kind: "soft"
                        text: modelData.title + (modelData.local ? qsTr(" · 本地复用") : modelData.error ? qsTr(" · 待核对") :
                              variants.containsFile(modelData.entry) ? qsTr(" · 已勾选") : qsTr(" · 未勾选"))
                        glyph: modelData.entry && (modelData.local || variants.containsFile(modelData.entry)) ? "check" : ""
                        tip: modelData.local || (modelData.entry || modelData).file
                        onClicked: {
                            if (modelData.error || modelData.local || !variants.containsFile(modelData.entry)) dependencies.open()
                            else variants.toggleFile(modelData.entry, false)
                        }
                    }
                }
                Item { Layout.fillWidth: true }
                Btn {
                    kind: "link"
                    objectName: "showImageDependencies"
                    text: variants.request ? qsTr("跳过核对") : qsTr("查看依赖")
                    onClicked: variants.request ? variants.resetParts() : dependencies.open()
                }
            }
            Hint {
                text: (variants.bundledBytes ? qsTr("已含配套组件 ") + win.downloadSize(variants.bundledBytes) + " · " +
                             variants.sources + qsTr("（可取消勾选）\n") :
                       variants.directory && variants.chosen.length === variants.entries.length ?
                             qsTr("已选完整目录，包含分片、编码器和配置。\n") : "") +
                      (variants.compared ? qsTr("已对比 ") + variants.compared + qsTr(" 个缓存仓库 · ") : "") +
                      (variants.advice.ok ? qsTr("AI推荐 ") + variants.advice.label + "\n" : "") +
                      (win.ui(variants.advice.reason) || "") + qsTr("\n保存到  models/images/") + variants.repo
            }
            DownloadRoute { id: downloadRoute; visible: !variants.allLocal }
            RowLayout {
                LabelText {
                    Layout.fillWidth: true
                    text: variants.allLocal ? qsTr("所选文件已下载，无需重复下载")
                          : variants.missing.length < variants.chosen.length ?
                            qsTr("仅下载缺少的 ") + variants.missing.length + qsTr(" 个文件 · ") + win.downloadSize(variants.missing.reduce((n, e) => n + e.size, 0))
                          : variants.chosen.length + qsTr(" 个文件 · ") + win.downloadSize(variants.bytes) + " · " +
                          (variants.pending.length || variants.unresolved ? qsTr("依赖未选全") :
                           discover.service.estimate(variants.bytes + variants.reuseBytes))
                    font.pixelSize: 13
                }
                Btn {
                    text: qsTr("取消")
                    onClicked: variants.close()
                }
                Btn {
                    text: variants.allLocal ? qsTr("已下载") : variants.bundledBytes ? qsTr("下载模型和组件") : qsTr("开始下载")
                    kind: "major"
                    objectName: "imageDownload"
                    enabled: downloadRoute.valid && !!variants.missing.length && !variants.request
                    onClicked: {
                        discover.service.download(variants.chosen, downloadRoute.route);
                        variants.close();
                    }
                }
            }
        }
    }
    Popup {
        id: dependencies
        objectName: "imageDependencies"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(574, win.width - 80)
        padding: 22
        modal: true
        focus: true
        background: Card {}
        Overlay.modal: Rectangle { color: win.colors.overlay }
        contentItem: ColumnLayout {
            spacing: 13
            PanelTitle {
                text: variants.pending.length ? qsTr("是否同步下载模型依赖？") : qsTr("模型依赖")
                font.pixelSize: 18
            }
            LabelText {
                Layout.fillWidth: true
                text: qsTr("文生图需要以下组件。已校验的本地文件可以直接复用。")
                color: win.colors.muted
                font.pixelSize: 13
            }
            Repeater {
                model: variants.parts
                delegate: Rectangle {
                    id: part
                    required property var modelData
                    readonly property var source: modelData.entry || modelData
                    Layout.fillWidth: true
                    implicitHeight: 102
                    radius: 10
                    color: win.colors.track
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 4
                        RowLayout {
                            PanelTitle {
                                Layout.fillWidth: true
                                text: part.modelData.title
                                font.pixelSize: 14
                            }
                            Pill {
                                ink: win.ui(part.modelData.error) ? win.colors.warning : win.colors.accent
                                text: win.ui(part.modelData.error) || (part.modelData.local ? qsTr("本地已校验") :
                                    variants.containsFile(part.source) ? qsTr("已勾选") : win.downloadSize(part.source.size))
                            }
                        }
                        LabelText {
                            Layout.fillWidth: true
                            text: part.source.file
                            elide: Text.ElideMiddle
                            font.pixelSize: 13
                        }
                        LabelText {
                            Layout.fillWidth: true
                            text: part.modelData.local || part.source.repo
                            elide: Text.ElideMiddle
                            color: win.colors.muted
                            font.pixelSize: 12
                        }
                    }
                }
            }
            Hint {
                text: variants.unresolved ? qsTr("部分依赖无法核实，可重试或手动补齐。未核实的文件不会自动勾选。") :
                      qsTr("额外下载 ") + win.downloadSize(variants.extraBytes) + qsTr(" · 合计 ") +
                      win.downloadSize(variants.bytes + variants.extraBytes) +
                      qsTr("\n确认后先勾选文件，点击「开始下载」才会下载。")
            }
            RowLayout {
                Btn {
                    visible: variants.unresolved
                    kind: "link"
                    text: qsTr("重试")
                    onClicked: {
                        dependencies.close()
                        const file = variants.entries.find(e => e.url === variants.primary)
                        if (file) variants.request = discover.service.prepareDependencies(file)
                    }
                }
                Item { Layout.fillWidth: true }
                Btn {
                    objectName: "weightsOnly"
                    visible: variants.bundledBytes > 0
                    text: qsTr("只选主权重")
                    onClicked: {
                        const urls = variants.parts.filter(p => p.entry).map(p => p.entry.url)
                        variants.chosen = variants.chosen.filter(e => !urls.includes(e.url))
                        dependencies.close()
                    }
                }
                Btn {
                    objectName: "skipDependencies"
                    text: variants.pending.length ? qsTr("暂不勾选") : qsTr("关闭")
                    onClicked: dependencies.close()
                }
                Btn {
                    objectName: "includeDependencies"
                    visible: variants.pending.length > 0
                    text: variants.unresolved ? qsTr("勾选可用项") : qsTr("一并勾选")
                    kind: "major"
                    onClicked: variants.includeParts()
                }
            }
        }
    }
}
