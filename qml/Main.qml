import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "components"
import "dialogs"

ApplicationWindow {
    id: win
    width: 1260
    height: 800
    minimumWidth: 1060
    minimumHeight: 710
    visible: true
    title: "ModelIsle"
    flags: Qt.Window | Qt.ExpandedClientAreaHint | Qt.NoTitleBarBackgroundHint
    readonly property string appearance: studio.viewSettings.appearance || "system"
    readonly property bool darkMode: appearance === "dark" ||
        (appearance === "system" && Application.styleHints.colorScheme === Qt.ColorScheme.Dark)
    readonly property StudioColors colors: StudioColors { dark: win.darkMode }
    color: win.colors.window
    palette.window: colors.window
    palette.windowText: colors.text
    palette.base: colors.panel
    palette.alternateBase: colors.subtle
    palette.text: colors.text
    palette.button: colors.panel
    palette.buttonText: colors.text
    palette.placeholderText: colors.muted
    palette.highlight: colors.primary
    palette.highlightedText: "white"
    palette.link: colors.accent
    palette.toolTipBase: colors.panel
    palette.toolTipText: colors.text
    property int page: 0
    property bool showDrafts: false
    readonly property var pictures: studio.pictures
    property bool imageMode: false
    // Discovery pages are unloaded on navigation. Keep checks and their filters alive.
    property string languageScale: ""
    property string imageScale: ""
    property int languagePolicy: 0
    property string languageOwner: library.searchAuthor
    property int imagePolicy: 0
    property string imageOwner: ""
    property int imageType: 0
    Connections {
        target: library
        function onSearchCompleted() {
            if (!library.feed.active) win.languageOwner = library.searchAuthor
            if (!library.feed.active && win.languagePolicy > 0) library.checkCards(win.languageOwner)
        }
    }
    Connections {
        target: library.feed
        function onLoaded() {
            if (win.languagePolicy > 0) library.checkCards(win.languageOwner)
        }
    }
    Connections {
        target: win.pictures.feed
        function onLoaded() {
            if (win.imagePolicy > 0) win.pictures.checkCards(win.imageOwner)
        }
    }
    readonly property var imageInventory: imageMode ? pictures.inventory : []
    property bool painting: false
    property bool showServiceChat: false
    property string logToken: ""
    onLogTokenChanged: studio.focusLog(logToken)
    readonly property string defaultChat: activeInstance?.state === "ready" ? activeInstance.generation : ""
    function followModel() {
        if (showServiceChat || studio.services.generating || studio.chat.generating || studio.documents.busy) return
        if (studio.services.selection !== defaultChat)
            studio.services.select(defaultChat)
    }
    onDefaultChatChanged: Qt.callLater(followModel)
    onShowServiceChatChanged: Qt.callLater(followModel)
    Connections {
        target: studio.services
        function onResponseChanged() { if (!studio.services.generating) Qt.callLater(win.followModel) }
        function onServicesChanged() {
            if (win.logToken && !studio.services.instances.some(m => m.generation === win.logToken))
                win.logToken = ""
        }
    }
    Connections {
        target: studio.documents
        function onChanged() { if (!studio.documents.busy) Qt.callLater(win.followModel) }
    }
    property var imageDraft: ({})
    property string imageToolToInstall: ""
    readonly property bool imageSection: [0,3,4,7].includes(page)
    readonly property var imagePages: ["ImageOverview","","","ImageLibrary","ImageDiscover","","","ImageTools"]
    ModelFiles { id: modelFiles }
    Connections {
        target: studio.services
        function onNotice(text) { win.msg(text) }
        function onMemoryWarning(text, token) {
            win.ask(qsTr("启动可能导致内存紧张"), text, qsTr("仍要启动"), () => studio.services.confirmMemory(token))
        }
    }
    function askDownload(title, body, callback) {
        downloadBox.heading = title
        downloadBox.description = body
        downloadBox.accept = callback
        downloadBox.open()
    }
    Popup {
        id: downloadBox
        property string heading
        property string description
        property var accept
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: 545
        padding: 22
        background: Card {}
        onAboutToShow: route.reset()
        onClosed: accept = null
        contentItem: ColumnLayout {
            spacing: 15
            PanelTitle { text: downloadBox.heading }
            LabelText {
                Layout.fillWidth: true
                text: downloadBox.description
                textFormat: Text.PlainText
                wrapMode: Text.WrapAnywhere
                maximumLineCount: 9
                elide: Text.ElideRight
            }
            DownloadRoute { id: route }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Btn { text: qsTr("取消"); onClicked: downloadBox.close() }
                Btn {
                    text: qsTr("确认下载")
                    enabled: route.valid
                    kind: "major"
                    onClicked: { downloadBox.accept(route.route); downloadBox.close() }
                }
            }
        }
    }
    function imageSize(m) {
        return (m.resultWidth || m.width) + " × " + (m.resultHeight || m.height)
    }
    function imageDuration(seconds) {
        if (!(seconds >= 0)) return "—"
        const tenths = Math.round(seconds * 10)
        return (tenths >= 600 ? Math.floor(tenths / 600) + qsTr(" 分 ") : "") +
               (tenths % 600 / 10).toFixed(1) + qsTr(" 秒")
    }
    function showModelFiles(target) {
        if (imageMode) page = 4
        modelFiles.show(target)
    }
    function imagePage(index) {
        if (index === 9) { painting = true; imageMode = true }
        else if (index !== 10) imageMode = true
        page = index
    }
    Connections {
        target: win.pictures
        function onSearchCompleted() {
            if (win.imageOwner && !win.pictures.results.some(m => m.repo.split("/")[0] === win.imageOwner))
                win.imageOwner = ""
            if (win.imagePolicy > 0) win.pictures.checkCards(win.imageOwner)
        }
        function onMessage(text) { win.msg(text) }
    }
    onPageChanged: {
        if (page !== 3) showDrafts = false
        if (page !== 9) showServiceChat = false
        if (page !== 2) logToken = ""
        if (page === 9) Qt.callLater(followModel)
    }
    readonly property string engineId: studio.profile.engine || studio.settings.defaultEngine || ""
    readonly property var engine: toolsManager.engines.find(item => item.id === engineId) || ({})
    readonly property var options: engineOptions.item
    Loader {
        id: engineOptions
        source: win.editorTool.options || ""
    }
    readonly property int pageCount: pages.length
    readonly property bool localChat: !!studio.chat
    readonly property var pages: [qsTr("运行总览"), qsTr("启动参数"), qsTr("运行日志"), qsTr("本地模型"), qsTr("发现模型"), qsTr("下载管理"), qsTr("偏好设置"), qsTr("推理工具"), qsTr("能耗统计")].concat(localChat ? [qsTr("工作台"),qsTr("图片库")] : [])
    readonly property var glyphs: ["pulse", "tune", "log", "cube", "search", "download", "cog", "folder", "energy"].concat(localChat ? ["log","folder"] : [])
    readonly property var sources: ["Dashboard", "Parameters", "Logs", "LibraryPage", "Discover", "Downloads", "Preferences", "ToolsPage", "EnergyPage"].concat(localChat ? ["Workbench","Gallery"] : [])
    readonly property bool windows: studio.capabilities.platform === "windows"
    readonly property string memoryLabel: windows ? qsTr("系统内存") : qsTr("统一内存")
    readonly property string editorId: engineId
    readonly property var editorTool: engine
    readonly property var editorProfile: studio.profile
    property var drafts: ({})
    readonly property var draft: drafts[editorId] || editorProfile
    readonly property var launchDraft: draft
    readonly property bool dirty: !!drafts[editorId]
    readonly property bool anyDirty: Object.keys(drafts).length > 0
    property bool motion: !studio.settings.reduceMotion
    property bool ready: studio.state === "running"
    property bool off: studio.state === "off"
    readonly property var activeInstance: off && has ? studio.services.instances.find(m =>
        m.modelId === studio.current.id && m.engine === engineId && m.state !== "failed") : null
    readonly property int runningInstances: studio.services.instances.filter(m => m.state === "ready").length
    readonly property bool externalService: ready && !studio.canPower && !!studio.profile.apiBase
    property bool has: !!studio.current.id
    property bool compact: height < 760
    readonly property int downloadCount: transfer.tasks.length + pictures.downloads.length + toolsManager.jobs.filter(t => t.busy).length
    property bool canModify: !studio.changing && !toolsManager.busy
    readonly property bool currentToolBusy: !!engine.active
    function toolInUse(id) {
        return (id === engineId && (!off || studio.changing)) ||
            studio.services.instances.some(m => m.engine === id && m.state !== "failed");
    }
    function canInstallTool(item) {
        return !item.active && !item.custom && !toolInUse(item.id);
    }
    property int gap: compact ? 12 : 17
    property int pad: compact ? 15 : 21
    property string selectedKey: ""
    property string selectedTool: ""
    function edit(key, value) {
        const next = Object.assign({}, draft);
        next[key] = value;
        const pending = Object.assign({}, drafts);
        if (Object.keys(next).some(k => next[k] !== editorProfile[k]))
            pending[editorId] = next;
        else
            delete pending[editorId];
        drafts = pending;
    }
    function reset() {
        const pending = Object.assign({}, drafts);
        delete pending[editorId];
        drafts = pending;
    }
    function syncDrafts() {
        const key = studio.current.id || "";
        const tool = studio.profile.engine || studio.settings.defaultEngine || "";
        if (selectedKey !== key || selectedTool !== tool) {
            selectedKey = key;
            selectedTool = tool;
            drafts = ({});
        } else if (drafts[tool] && Object.keys(drafts[tool]).every(k => studio.profile[k] === drafts[tool][k])) {
            const pending = Object.assign({}, drafts);
            delete pending[tool];
            drafts = pending;
        }
    }
    function electricity(wh) {
        if (wh == null)
            return "—";
        if (wh >= 1000)
            return (wh / 1000).toFixed(3) + " kWh";
        if (wh > 0 && wh < 0.001)
            return "< 0.001 Wh";
        return Number(wh).toFixed(wh < 10 ? 3 : 2) + " Wh";
    }
    function shortCount(n) {
        if (n >= 1e9)
            return (n / 1e9).toFixed(2) + "B";
        if (n >= 1e6)
            return (n / 1e6).toFixed(2) + "M";
        if (n >= 1e4)
            return (n / 1e3).toFixed(1) + "K";
        return String(n);
    }
    function downloadSize(bytes) {
        const units = ["B", "KiB", "MiB", "GiB", "TiB"];
        let size = Math.max(0, Number(bytes) || 0);
        let i = 0;
        while (size >= 1024 && i < units.length - 1) {
            size /= 1024;
            ++i;
        }
        return size.toFixed(i === 0 ? 0 : 1) + " " + units[i];
    }
    function downloadSpeed(bytes) { return downloadSize(bytes) + "/s"; }
    function pretty(n) {
        return n === undefined || n === null ? "—" : (Number(n) / 1073741824).toFixed(2) + " GiB";
    }
    // Only pass application status text here, never user or model content.
    function ui(s) { return s ? qsTranslate("Status", String(s)) : "" }
    function msg(s) {
        toaster.text = ui(s);
        toaster.open();
        hideToast.restart();
    }
    function ask(title, body, label, fn) {
        confirm.heading = title;
        confirm.body = body;
        confirm.acceptLabel = label;
        confirm.callback = fn;
        confirm.open();
    }
    function selectTool(id) {
        if (id === engineId)
            return;
        const select = function() { studio.chooseTool(id); };
        if (anyDirty)
            ask(qsTr("切换推理工具"), qsTr("切换后会舍弃当前工具未保存的参数修改。"), qsTr("确认切换"), select);
        else
            select();
    }
    function needsTool(m) {
        const required = studio.requiredTool(m);
        return !!required.id && required.id !== engineId;
    }
    function switchTo(m) {
        const required = studio.requiredTool(m);
        if (required.id && required.id !== engineId) {
            if (!off || studio.changing) {
                msg(qsTr("请等服务停止后再切换模型和推理工具"));
                return;
            }
            if (!required.available) {
                ask(qsTr("此模型需要 ") + required.name,
                    qsTr("请先安装或配置 %1，再切换到 %2。").arg(required.name).arg(m.family),
                    qsTr("前往推理工具"), function() { win.page = win.pages.indexOf(qsTr("推理工具")); });
                return;
            }
            const target = m.id;
            ask(qsTr("同时切换推理工具？"),
                qsTr("切换到 %1 需要将推理工具从 %2 切换为 %3。").arg(m.family).arg(engine.name).arg(required.name) +
                (anyDirty ? qsTr("\n未保存的参数修改将被丢弃。") : ""),
                qsTr("同时切换"), function() {
                    if (!win.canModify) {
                        win.msg(qsTr("推理工具状态已变化，请稍后重试"));
                        return;
                    }
                    if (studio.chooseWithTool(target, required.id))
                        win.page = 0;
                });
            return;
        }
        if (m.id === studio.current.id)
            return;
        if (required.id && (!off || studio.changing)) {
            msg(qsTr("请等服务停止后再切换模型"));
            return;
        }
        function select() {
            studio.choose(m.id);
            win.page = 0;
        }
        const restart = !off && studio.canPower;
        if (restart || anyDirty)
            ask(qsTr("切换模型"), m.repo + " · " + m.quant + "\n" + (restart ? qsTr("当前服务将停止并重新启动。") : "") + (anyDirty ? qsTr("未保存的设置将被丢弃。") : ""), qsTr("确认切换"), select);
        else
            select();
    }
    function apply() {
        if (off || externalService) {
            if (studio.save(draft)) {
                reset();
                msg(qsTr("设置已保存"));
            }
        } else
            studio.launch(draft);
    }
    function dialogText(title, body) {
        ask(title, body, qsTr("完成"), function () {});
    }
    Component.onCompleted: {
        syncDrafts()
        if (studio.nextHome !== studio.base)
            Qt.callLater(() => msg(qsTr("原工作目录不可用，本次使用 ") + studio.base))
    }
    Connections {
        target: studio
        function onStateChanged() {
            if (win.exitConfirmed && !studio.changing)
                Qt.callLater(win.finishExit);
        }
        function onLaunchFailed(reason) {
            launchError.show(reason);
        }
        function onMessage(text) {
            win.msg(text);
        }
        function onChanged() {
            win.syncDrafts();
        }
    }
    Connections {
        target: toolsManager
        function onMessage(text) {
            if (!win.exitConfirmed)
                win.msg(text);
        }
        function onChanged() {
            if (win.exitConfirmed && !toolsManager.busy)
                Qt.callLater(win.finishExit);
        }
    }
    property bool discardDocuments: false
    property bool exitConfirmed: false
    function finishExit() {
        if (exitConfirmed && !toolsManager.busy && !studio.changing)
            win.close();
    }
    onClosing: function (e) {
        if (studio.movingHome) {
            e.accepted = false;
            return;
        }
        if (!discardDocuments && (studio.documents.dirty || studio.documents.busy)) {
            e.accepted = false
            ask(qsTr("离开工作台？"), qsTr("退出会清除识别任务和未导出的结果，已保存的对话不受影响。"), qsTr("放弃并退出"), function() {
                discardDocuments = true
                win.close()
                discardDocuments = false
            })
            return
        }
        if (library.submitting || studio.services.busy || pictures.submitting) {
            e.accepted = false
            msg(qsTr("正在提交后台操作，请稍候"))
            return
        }
        const localImages = !pictures.shared && pictures.jobs.length > 0
        const localTransfers = library.sharedDownloads ? [] : transfer.tasks
        if (!exitConfirmed && (toolsManager.busy || localTransfers.length || localImages || pictures.downloads.length || pictures.installation)) {
            e.accepted = false;
            const tasks = [];
            for (const t of toolsManager.engines)
                if (t.active) tasks.push(t.name + " · " + win.ui(t.task.status));
            if (localImages || pictures.installation) tasks.push(qsTr("图片生成 · ") + (pictures.installation || pictures.jobs.length + qsTr(" 项任务")))
            for (const t of localTransfers.concat(pictures.downloads))
                tasks.push(qsTr("模型") + win.ui(t.status.phase) + " · " + t.status.name);
            ask(qsTr("仍有任务，确定退出？"), tasks.join("\n") +
                qsTr("\n\n退出将中断未完成的任务。已下载的模型分片会保留，未安装的工具临时文件会清理。"), qsTr("中断并退出"), function () {
                win.exitConfirmed = true;
                win.pictures.interrupt();
                if (!library.sharedDownloads) transfer.interruptAll();
                toolsManager.interruptForExit();
                Qt.callLater(win.finishExit);
            });
        } else if (studio.changing || toolsManager.busy) {
            e.accepted = false;
            msg(qsTr("正在完成操作，请稍候"));
        } else if (win.localChat)
            studio.chat.cancel();
    }

    // Behind the toolbar controls so that buttons keep their normal mouse grabs.
    // The content item starts below the title bar on macOS.
    MouseArea {
        id: titleDrag
        anchors.left: parent.left
        anchors.right: parent.right
        y: -parent.y
        height: bar.height - y
        acceptedButtons: Qt.LeftButton
        enabled: win.visibility !== Window.FullScreen
        property bool manualMove: false
        property point pressOffset

        onPressed: function (mouse) {
            const global = mapToGlobal(mouse.x, mouse.y);
            pressOffset = Qt.point(global.x - win.x, global.y - win.y);
            // Let the window manager take over while the press is still active.
            manualMove = !win.startSystemMove() && win.visibility === Window.Windowed;
        }
        onPositionChanged: function (mouse) {
            if (!pressed || !manualMove)
                return;
            const global = mapToGlobal(mouse.x, mouse.y);
            win.x = Math.round(global.x - pressOffset.x);
            win.y = Math.round(global.y - pressOffset.y);
        }
        onReleased: manualMove = false
        onCanceled: manualMove = false
    }

    Rectangle {
        id: side
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: win.width < 1160 ? 177 : 199
        gradient: Gradient {
            GradientStop {
                position: 0
                color: win.colors.sidebar
            }
            GradientStop {
                position: 1
                color: win.colors.sidebarEnd
            }
        }
        Rectangle {
            width: 1
            anchors.right: parent.right
            height: parent.height
            color: win.colors.border
        }
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 12
            anchors.topMargin: 54
            spacing: 4
            RowLayout {
                Layout.leftMargin: 8
                Layout.bottomMargin: 13
                spacing: 10
                Glyph {
                    glyph: "logo"
                    side: 41
                }
                Column {
                    Layout.fillWidth: win.windows
                    spacing: 1
                    LabelText {
                        text: "ModelIsle"
                        font.pixelSize: 19
                        font.weight: Font.DemiBold
                    }
                    LabelText {
                        text: (win.engine.name || qsTr("推理工具")) +
                              (win.windows && win.engine.name?.endsWith(win.engine.current || "—") ? "" : "   " + (win.engine.current || "—"))
                        width: win.windows ? parent.width : implicitWidth
                        color: win.colors.muted
                        font.pixelSize: 12
                    }
                }
            }
            Repeater {
                model: [-1, 0, 8, 1, 2].concat(win.localChat ? [9,10] : [], [-2, 3, 4, 5, -3, 7, -4, 6])
                delegate: Item {
                    id: navRow
                    required property int modelData
                    Layout.fillWidth: true
                    Layout.fillHeight: modelData === -4
                    implicitHeight: modelData === -4 ? 2 : modelData < 0 ? 28 : (win.height < 770 ? 32 : 36)
                    LabelText {
                        visible: navRow.modelData < 0
                        anchors.left: parent.left
                        anchors.leftMargin: 12
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 5
                        font.pixelSize: 12
                        font.weight: Font.Medium
                        color: win.colors.muted
                        text: ({
                                "-1": qsTr("服务"),
                                "-2": qsTr("模型"),
                                "-3": qsTr("系统")
                            })[navRow.modelData] || ""
                    }
                    Rectangle {
                        anchors.fill: parent
                        visible: navRow.modelData >= 0
                        radius: 9
                        property bool active: win.page === navRow.modelData
                        color: active ? win.colors.primary : hovered.hovered ? win.colors.hover : "transparent"
                        Behavior on color {
                            ColorAnimation {
                                duration: win.motion ? 160 : 0
                            }
                        }
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 12
                            anchors.rightMargin: 12
                            spacing: 10
                            Glyph {
                                glyph: win.glyphs[navRow.modelData] || ""
                                tint: win.page === navRow.modelData ? "white" : "blue"
                                side: 19
                            }
                            LabelText {
                                Layout.fillWidth: true
                                text: win.pages[navRow.modelData] || ""
                                color: win.page === navRow.modelData ? "white" : win.colors.text
                                font.weight: win.page === navRow.modelData ? Font.DemiBold : Font.Normal
                            }
                            LabelText {
                                font.pixelSize: 12
                                color: win.page === navRow.modelData ? "white" : win.colors.muted
                                text: navRow.modelData === 3 ? (win.imageMode ? win.imageInventory.filter(m => !m.part).length : library.models.length) : navRow.modelData === 5 && win.downloadCount ? String(win.downloadCount) : ""
                            }
                        }
                        HoverHandler {
                            id: hovered
                            cursorShape: Qt.PointingHandCursor
                        }
                        TapHandler {
                            onTapped: win.page = navRow.modelData
                        }
                    }
                }
            }
            Rule {
                Layout.topMargin: 8
            }
            RowLayout {
                Layout.leftMargin: 9
                Layout.topMargin: 12
                Layout.bottomMargin: 6
                spacing: 10
                Glyph {
                    glyph: win.windows ? "cube" : "mac"
                    side: 23
                }
                Column {
                    LabelText {
                        text: studio.chip
                        font.weight: Font.DemiBold
                        font.pixelSize: 13
                    }
                    LabelText {
                        text: studio.resources.ramFree !== undefined ? qsTr("可用内存  ") + win.pretty(studio.resources.ramFree) : studio.memory + " " + win.memoryLabel
                        color: win.colors.muted
                        font.pixelSize: 12
                    }
                    LabelText {
                        objectName: "freeVideoMemory"
                        visible: studio.resources.ramFree !== undefined
                        text: qsTr("剩余显存  ") + win.pretty(studio.resources.gpuFree)
                        color: win.colors.muted
                        font.pixelSize: 12
                    }
                }
            }
        }
    }
    Item {
        anchors.left: side.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        Item {
            id: bar
            width: parent.width
            height: win.compact ? 57 : 66
            Rectangle {
                anchors.bottom: parent.bottom
                height: 1
                width: parent.width
                color: win.colors.border
            }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: win.pad + 3
                anchors.rightMargin: win.pad
                spacing: 12
                PanelTitle {
                    text: win.pages[win.page]
                    font.pixelSize: 20
                }
                Segment {
                    visible: win.imageSection
                    Layout.preferredWidth: 210
                    labels: [qsTr("语言模型"),qsTr("图片生成")]
                    selected: win.imageMode ? 1 : 0
                    onPick: pos => win.imageMode = pos === 1
                }
                Item {
                    Layout.fillWidth: true
                }
                Btn {
                    visible: win.page === 9 && !win.painting && win.showServiceChat && studio.services.selection !== win.defaultChat
                    text: qsTr("返回当前模型")
                    kind: "soft"
                    enabled: !studio.services.generating && !studio.chat.generating
                    onClicked: win.showServiceChat = false
                }
                RowLayout {
                    visible: win.page < 3 && !(win.page === 0 && win.imageMode)
                    spacing: 10
                    property color stateTint: win.ready || (win.off && win.runningInstances) ? win.colors.positive : win.off ? win.colors.muted : studio.state === "waiting" ? win.colors.warning : win.colors.accent
                    Equalizer {
                        ink: parent.stateTint
                    }
                    LabelText {
                        text: ({
                                running: qsTr("运行中"),
                                starting: qsTr("加载中"),
                                off: win.activeInstance ? ({starting:qsTr("加载中"), ready:qsTr("运行中"), stopping:qsTr("停止中"), unauthorized:qsTr("认证失败")})[win.activeInstance.state] :
                                     win.runningInstances ? qsTr("当前已停止 · 其他运行中 ") + win.runningInstances : qsTr("已停止"),
                                waiting: qsTr("等待内存"),
                                stopping: qsTr("停止中"),
                                unavailable: qsTr("暂不可用"),
                                error: qsTr("异常")
                            })[studio.state] || studio.state
                        color: parent.stateTint
                        font.pixelSize: 13
                    }
                    LabelText {
                        visible: !win.off || !!win.activeInstance?.startedMs
                        text: win.activeInstance?.startedMs ? Qt.formatTime(new Date(0,0,1,0,0,
                            Math.max(0,Math.floor((Date.now()-win.activeInstance.startedMs)/1000))), "hh:mm:ss") : studio.uptime
                        color: win.colors.muted
                        font.pixelSize: 13
                    }
                    Btn {
                        visible: studio.canRestart
                        kind: "icon"
                        glyph: "restart"
                        tip: qsTr("重启服务")
                        enabled: !studio.changing && !win.currentToolBusy
                        onClicked: studio.launch(win.launchDraft)
                    }
                    Btn {
                        objectName: "stopInstance"
                        text: qsTr("停止实例")
                        visible: !!win.activeInstance
                        enabled: !studio.services.busy && win.activeInstance?.state !== "stopping"
                        kind: "danger"
                        glyph: "stop"
                        onClicked: {
                            const instance = win.activeInstance
                            win.ask(qsTr("停止实例？"), instance.model + qsTr(" · 端口 ") + instance.port + qsTr(" 的请求将中断。"), qsTr("停止"),
                                    () => studio.services.stopInstance(instance.generation))
                        }
                    }
                    Btn {
                        objectName: "power"
                        visible: !win.activeInstance
                        text: win.off ? qsTr("启动服务") : studio.state === "starting" || studio.state === "waiting" ? qsTr("取消启动") : qsTr("停止")
                        kind: win.off ? "major" : "danger"
                        glyph: win.off ? "play" : "stop"
                        enabled: !studio.services.busy && studio.canPower && ((win.off && win.windows) ||
                                  (!win.currentToolBusy && !!win.options && (win.has || !win.off)))
                        onClicked: {
                            if (!win.off)
                                studio.stop();
                            else if (win.currentToolBusy)
                                launchError.show(qsTr("正在处理 ") + win.engine.name + qsTr(" 的工具任务，请等待任务完成后再启动。"));
                            else
                                studio.launch(win.launchDraft);
                        }
                    }
                }
                RowLayout {
                    visible: win.page === 0 && win.imageMode
                    spacing: 10
                    readonly property color stateTint: win.pictures.listening ? win.colors.positive : win.colors.muted
                    Equalizer {
                        ink: parent.stateTint
                        active: win.pictures.listening
                        waiting: false
                    }
                    LabelText {
                        text: win.pictures.listening ? qsTr("API 运行中") : qsTr("API 已停止")
                        color: parent.stateTint
                        font.pixelSize: 13
                    }
                    Btn {
                        objectName: "imagePower"
                        text: win.pictures.listening ? qsTr("停止服务") : qsTr("启动服务")
                        kind: win.pictures.listening ? "danger" : "major"
                        glyph: win.pictures.listening ? "stop" : "play"
                        tip: qsTr("图片生成 API · 工作台生图无需开启")
                        enabled: !!content.item?.toggleApi
                        onClicked: content.item.toggleApi()
                    }
                }
                Btn {
                    objectName: "addModelButton"
                    visible: win.page === 3
                    glyph: "plus"
                    kind: "major"
                    text: qsTr("添加模型")
                    onClicked: win.page = 4
                }
                Btn {
                    visible: win.page === 4
                    text: qsTr("更新与组件")
                    objectName: "manageModelFiles"
                    onClicked: win.showModelFiles(win.imageMode ? win.pictures.settings.selected : studio.current.id)
                }
                Btn {
                    objectName: "aiMatch"
                    visible: win.page === 4 || win.page === 7
                    enabled: !!content.item?.matchAI && content.item.canMatch
                    text: content.item?.matching ? qsTr("取消匹配") : qsTr("AI匹配")
                    tip: win.page === 4 ? qsTr("AI推荐 · 根据本机配置对比已缓存的版本") : qsTr("AI推荐 · 匹配本机平台和推理参数")
                    kind: "soft"
                    onClicked: content.item.matchAI()
                }
                Btn {
                    visible: win.page === 4
                    glyph: "download"
                    text: qsTr("下载管理")
                    onClicked: win.page = 5
                }
                Btn {
                    visible: win.page === 5
                    glyph: "search"
                    text: qsTr("发现模型")
                    onClicked: win.page = 4
                }
                Btn {
                    visible: win.page === 6 || win.page === 7
                    glyph: "folder"
                    text: qsTr("打开工具目录")
                    onClicked: studio.reveal(win.imageMode && win.page === 7 ? "imageEngines" : "engine")
                }
                Btn {
                    objectName: "installToolButton"
                    visible: win.page === 7 && !!content.item?.openInstaller
                    enabled: win.imageMode ? !win.pictures.installation : toolsManager.engines.some(t => win.canInstallTool(t))
                    text: qsTr("安装推理工具")
                    kind: "major"
                    glyph: "plus"
                    onClicked: content.item.openInstaller()
                }
            }
        }
        Loader {
            id: content
            anchors {
                left: parent.left
                right: parent.right
                top: bar.bottom
                bottom: parent.bottom
                margins: win.pad
            }
            source: "pages/" + (win.imageSection && win.imageMode ? win.imagePages[win.page] : win.sources[win.page]) + ".qml"
            onLoaded: if (win.motion)
                fade.restart()
            NumberAnimation {
                id: fade
                target: content
                property: "opacity"
                from: 0.1
                to: 1
                duration: 195
                easing.type: Easing.OutCubic
            }
        }
    }
    Confirm {
        id: confirm
    }
    Confirm {
        id: launchError
        objectName: "launchError"
        heading: qsTr("无法启动服务")
        acceptLabel: qsTr("完成")
        callback: function () {}
        function show(reason) {
            body = win.ui(reason);
            open();
        }
    }
    Popup {
        id: toaster
        parent: Overlay.overlay
        property string text
        x: (parent.width - width) / 2
        y: parent.height - height - 30
        width: Math.min(650, notice.implicitWidth + 44)
        padding: 15
        background: Rectangle {
            color: "#ee202b3f"
            radius: 12
        }
        contentItem: LabelText {
            id: notice
            color: "white"
            text: toaster.text
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }
        enter: Transition {
            NumberAnimation {
                property: "opacity"
                from: 0
                to: 1
                duration: 160
            }
        }
        Timer {
            id: hideToast
            interval: 4400
            onTriggered: toaster.close()
        }
    }
}
