import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import "../components"

RowLayout {
    id: paint
    objectName: "imageWorkbench"
    spacing: 14
    readonly property var service: win.pictures
    readonly property var chosen: service.profiles[profiles.currentIndex] || ({})
    readonly property var tool: service.engines.find(e => e.id === chosen.engine)
    readonly property var kind: tool?.kinds.find(k => k.id === chosen.kind) || ({})
    readonly property bool needsTool: !!tool && !tool.installed
    property string activeProfile: ""
    property var viewed: service.gallery[0] || ({})
    property string original: ""
    property var pending: null
    property int pendingCount: 1
    property bool waiting: false
    function fields() {
        return {
            profile: chosen.id || "",
            prompt: prompt.text,
            negative: kind.negative ? negative.text : "",
            init: init.text,
            lora: lora.text,
            scale: Number(multiplier.text),
            strength: Number(strength.text),
            width: Number(w.text),
            height: Number(h.text),
            steps: Number(steps.text),
            cfg: kind.negative ? Number(cfg.text) : 1,
            seed: Number(seed.text)
        };
    }
    function defaults() {
        steps.text = String(chosen.steps || 25);
        cfg.text = String(chosen.cfg || 4);
    }
    function restore(m) {
        if (!m)
            m = {};
        let index = service.profiles.findIndex(p => p.id === (m.profile || service.settings.selected));
        profiles.currentIndex = Math.max(0, index);
        activeProfile = chosen.id || "";
        if (index < 0 && m.profile)
            win.msg(qsTr("原模型配置不可用，请重新选择"));
        defaults();
        for (const [key, field] of Object.entries({
            prompt,
            negative,
            init,
            lora,
            scale: multiplier,
            strength,
            width: w,
            height: h,
            steps,
            cfg,
            seed
        })) {
            if (m[key] !== undefined)
                field.text = String(m[key]);
        }
    }
    function generate() {
        pending = fields();
        pendingCount = count.value;
        if (service.warning(pending))
            risk.open();
        else
            submit();
    }
    function submit() {
        if (service.submit(pending, pendingCount))
            viewed = Qt.binding(() => service.gallery[0] || ({}));
        waiting = false;
    }
    Component.onCompleted: restore(win.imageDraft)
    Component.onDestruction: if (win)
        win.imageDraft = fields()
    Connections {
        target: paint.service
        function onReferenceImported(file) {
            init.text = file
        }
        function onOptimized(text) {
            paint.original = prompt.text;
            prompt.text = text;
        }
        function onRestored(job) {
            paint.restore(job);
        }
    }
    Connections {
        target: studio
        function onStateChanged() {
            if (!paint.waiting)
                return;
            if (win.off)
                paint.submit();
            else if (!studio.changing && !win.ready)
                paint.waiting = false;
        }
    }
    FileDialog {
        id: input
        nameFilters: [qsTr("图片 (*.png *.jpg *.jpeg *.webp)")]
        onAccepted: init.text = paint.service.local(selectedFile)
    }
    FileDialog {
        id: adapter
        nameFilters: ["LoRA (*.safetensors *.gguf)"]
        onAccepted: lora.text = paint.service.local(selectedFile)
    }
    FileDialog {
        id: parameters
        nameFilters: ["PNG (*.png)"]
        onAccepted: paint.service.restore(selectedFile)
    }
    FileDialog {
        id: presetFile
        nameFilters: ["JSON (*.json)"]
        defaultSuffix: "json"
        onAccepted: paint.service.presetsFile(selectedFile, fileMode === FileDialog.SaveFile)
    }
    FolderDialog {
        id: folder
        onAccepted: paint.service.exportImages([paint.viewed.id], selectedFolder, clean.checked)
    }
    Popup {
        id: risk
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 470
        padding: 22
        modal: true
        background: Card {}
        contentItem: ColumnLayout {
            spacing: 14
            PanelTitle {
                text: qsTr("可用内存可能不足")
            }
            LabelText {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("实际占用与模型量化、分辨率及其他任务有关。继续可能导致系统卡顿。")
            }
            Btn {
                visible: win.ready
                text: qsTr("停止语言服务后生成")
                enabled: studio.canPower && !studio.chat.generating
                onClicked: {
                    risk.close();
                    paint.waiting = true;
                    studio.stop();
                }
            }
            Btn {
                text: qsTr("降低至 512 × 512 并返回调整")
                onClicked: {
                    risk.close();
                    w.text = h.text = "512";
                }
            }
            RowLayout {
                Btn {
                    text: qsTr("取消")
                    onClicked: risk.close()
                }
                Btn {
                    text: qsTr("继续尝试")
                    kind: "danger"
                    onClicked: {
                        risk.close();
                        paint.submit();
                    }
                }
            }
        }
    }
    Popup {
        id: presets
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 480
        padding: 20
        modal: true
        background: Card {}
        contentItem: ColumnLayout {
            PanelTitle {
                text: qsTr("提示词预设")
            }
            RowLayout {
                Field {
                    id: title
                    placeholderText: qsTr("预设名称")
                    Layout.fillWidth: true
                }
                Btn {
                    text: qsTr("保存当前")
                    enabled: !!title.text
                    onClicked: paint.service.preset(title.text, paint.fields())
                }
            }
            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: 220
                clip: true
                model: paint.service.presets
                delegate: RowLayout {
                    required property var modelData
                    width: ListView.view.width
                    LabelText {
                        Layout.fillWidth: true
                        text: modelData.name
                    }
                    Btn {
                        text: qsTr("使用")
                        onClicked: {
                            prompt.text = modelData.prompt;
                            negative.text = modelData.negative;
                            presets.close();
                        }
                    }
                    Btn {
                        text: qsTr("删除")
                        kind: "danger"
                        onClicked: paint.service.preset(modelData.name, {})
                    }
                }
            }
            RowLayout {
                Btn {
                    text: qsTr("导入")
                    onClicked: {
                        presetFile.fileMode = FileDialog.OpenFile;
                        presetFile.open();
                    }
                }
                Btn {
                    text: qsTr("导出")
                    onClicked: {
                        presetFile.fileMode = FileDialog.SaveFile;
                        presetFile.open();
                    }
                }
            }
        }
    }
    component Editor: TextArea {
        Layout.fillWidth: true
        Layout.preferredHeight: 95
        wrapMode: TextEdit.Wrap
        selectByMouse: true
        clip: true
        color: win.colors.text
        placeholderTextColor: win.colors.muted
        background: Rectangle {
            radius: 9
            color: win.colors.subtle
            border.color: win.colors.border
        }
    }
    Card {
        Layout.preferredWidth: 332
        Layout.fillHeight: true
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 14
            spacing: 10
            RowLayout {
                ChoiceBox {
                    id: profiles
                    Layout.fillWidth: true
                    model: paint.service.profiles.map(p => p.name)
                    displayText: currentText || qsTr("请先添加模型")
                    onModelChanged: {
                        const index = paint.service.profiles.findIndex(p => p.id === paint.activeProfile)
                        if (index >= 0) currentIndex = index
                    }
                    onActivated: {
                        paint.activeProfile = paint.chosen.id
                        paint.defaults();
                        paint.service.configure(Object.assign({}, paint.service.settings, {
                            selected: paint.chosen.id
                        }));
                    }
                }
                Btn {
                    text: qsTr("配置")
                    onClicked: win.imagePage(3)
                }
            }
            Flickable {
                id: scroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentHeight: params.implicitHeight
                ScrollBar.vertical: ScrollBar {}
                ColumnLayout {
                    id: params
                    width: scroll.width - 10
                    spacing: 9
                    RowLayout {
                        LabelText {
                            text: qsTr("提示词")
                            Layout.fillWidth: true
                        }
                        Btn {
                            text: qsTr("预设")
                            kind: "link"
                            onClicked: presets.open()
                        }
                        Btn {
                            text: qsTr("还原")
                            visible: !!paint.original
                            kind: "link"
                            onClicked: {
                                prompt.text = paint.original;
                                paint.original = "";
                            }
                        }
                        Btn {
                            text: qsTr("优化")
                            objectName: "optimizePrompt"
                            tip: (win.ready || win.defaultChat) ? qsTr("使用当前语言模型润色提示词") : qsTr("润色需要先启动本机对话模型")
                            kind: "link"
                            onClicked: {
                                if (!win.ready && !win.defaultChat) {
                                    win.ask(qsTr("优化提示词需要对话模型"),
                                            qsTr("请在「运行总览 → 语言模型」选择并启动对话模型，再回到工作台点击「优化」。原始提示词会保留。生图使用的文本编码器只负责理解提示词。"),
                                            qsTr("前往语言模型"), () => { win.imageMode = false; win.page = 0 })
                                } else if (!prompt.text.trim()) {
                                    prompt.forceActiveFocus()
                                    win.msg(qsTr("请先输入要润色的提示词"))
                                } else {
                                    if (win.defaultChat) paint.service.optimizeManaged(prompt.text,win.defaultChat)
                                    else paint.service.optimize(prompt.text)
                                }
                            }
                        }
                    }
                    Editor {
                        id: prompt
                        objectName: "imagePrompt"
                        placeholderText: qsTr("描述画面、光线与风格…")
                        Keys.onPressed: event => {
                            if (event.matches(StandardKey.Paste))
                                event.accepted = paint.service.pasteReference()
                        }
                        Layout.preferredHeight: Math.max(100, contentHeight + 20)
                    }
                    Editor {
                        id: negative
                        visible: !!paint.kind.negative
                        placeholderText: qsTr("反向提示词（可选）")
                    }
                    RowLayout {
                        Field {
                            id: init
                            objectName: "imageReference"
                            Accessible.name: qsTr("参考图")
                            Layout.fillWidth: true
                            Layout.minimumWidth: 60
                            placeholderText: qsTr("粘贴图片或文件路径")
                            Keys.onPressed: event => {
                                if (event.matches(StandardKey.Paste))
                                    event.accepted = paint.service.pasteReference()
                            }
                            // Show the source rather than a temporary UUID when unfocused.
                            color: !activeFocus && reference.status === Image.Ready ? "transparent" : win.colors.text
                            LabelText {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 10
                                font.pixelSize: 13
                                visible: !init.activeFocus && reference.status === Image.Ready
                                text: paint.service.referenceLabel(init.text)
                                elide: Text.ElideMiddle
                            }
                        }
                        Btn {
                            id: choose
                            objectName: "chooseReference"
                            text: qsTr("选择参考图")
                            onClicked: paint.service.supportsPhotos() ? sources.open() : input.open()
                            Popup {
                                id: sources
                                objectName: "referenceSources"
                                x: choose.width - width
                                y: choose.height + 4
                                width: 158
                                padding: 6
                                background: Card {}
                                contentItem: ColumnLayout {
                                    spacing: 2
                                    Btn {
                                        text: qsTr("从文件选择")
                                        Layout.fillWidth: true
                                        kind: "link"
                                        onClicked: { sources.close(); input.open() }
                                    }
                                    Btn {
                                        text: qsTr("从照片选择")
                                        Layout.fillWidth: true
                                        kind: "link"
                                        onClicked: { sources.close(); paint.service.choosePhoto() }
                                    }
                                }
                            }
                        }
                        Btn {
                            objectName: "clearReference"
                            tip: qsTr("清除参考图")
                            visible: !!init.text
                            glyph: "close"
                            kind: "icon"
                            onClicked: init.clear()
                        }
                    }
                    Rectangle {
                        visible: !!init.text && reference.status !== Image.Null
                        Layout.fillWidth: true
                        Layout.preferredHeight: 166
                        color: win.colors.window
                        border.color: enlarge.hovered || enlarge.visualFocus ? win.colors.focus : win.colors.border
                        radius: 10
                        Image {
                            id: reference
                            objectName: "referencePreview"
                            anchors.fill: parent
                            anchors.margins: 7
                            asynchronous: true
                            autoTransform: true
                            fillMode: Image.PreserveAspectFit
                            sourceSize: Qt.size(720, 420)
                            source: init.text ? paint.service.referencePreview(init.text) : ""
                        }
                        LabelText {
                            anchors.centerIn: parent
                            visible: reference.status !== Image.Ready
                            text: reference.status === Image.Error ? qsTr("无法预览这张图片") : qsTr("读取参考图…")
                            color: win.colors.muted
                        }
                        AbstractButton {
                            id: enlarge
                            objectName: "enlargeReference"
                            anchors.fill: parent
                            enabled: reference.status === Image.Ready
                            hoverEnabled: true
                            Accessible.name: qsTr("放大参考图")
                            onClicked: zoom.show(reference.source)
                            background: Item {}
                            contentItem: Item {}
                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                        }
                        Rectangle {
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            anchors.margins: 7
                            width: caption.implicitWidth + 14
                            height: 23
                            radius: 6
                            color: win.colors.panel
                            visible: enlarge.enabled
                            LabelText {
                                id: caption
                                anchors.centerIn: parent
                                text: qsTr("参考图 · 点击放大")
                                color: win.colors.secondary
                                font.pixelSize: 12
                            }
                        }
                    }
                    RowLayout {
                        visible: !!init.text
                        LabelText {
                            text: qsTr("重绘强度")
                        }
                        Field {
                            id: strength
                            text: "0.65"
                            Layout.fillWidth: true
                        }
                    }
                    RowLayout {
                        LabelText {
                            text: qsTr("尺寸")
                        }
                        Field {
                            id: w
                            text: "1024"
                            Layout.fillWidth: true
                            validator: IntValidator {
                                bottom: 256
                                top: 2048
                            }
                        }
                        LabelText {
                            text: "×"
                        }
                        Field {
                            id: h
                            text: "1024"
                            Layout.fillWidth: true
                            validator: IntValidator {
                                bottom: 256
                                top: 2048
                            }
                        }
                        Btn {
                            glyph: "swap"
                            kind: "icon"
                            onClicked: {
                                let t = w.text;
                                w.text = h.text;
                                h.text = t;
                            }
                        }
                    }
                    RowLayout {
                        LabelText {
                            text: qsTr("生成数量")
                            Layout.fillWidth: true
                        }
                        QuantityBox {
                            id: count
                            objectName: "imageCount"
                            from: 1
                            to: 8
                            value: 1
                        }
                    }
                    Btn {
                        id: advanced
                        checkable: true
                        kind: "link"
                        text: checked ? qsTr("收起高级参数") : qsTr("高级参数与 LoRA")
                        glyph: "down"
                    }
                    ColumnLayout {
                        visible: advanced.checked
                        RowLayout {
                            LabelText {
                                text: qsTr("步数")
                            }
                            Field {
                                id: steps
                                text: "25"
                                Layout.fillWidth: true
                            }
                            LabelText {
                                text: "CFG"
                                visible: !!paint.kind.negative
                            }
                            Field {
                                id: cfg
                                text: "4"
                                visible: !!paint.kind.negative
                                Layout.fillWidth: true
                            }
                        }
                        RowLayout {
                            LabelText {
                                text: qsTr("种子 · -1 随机")
                            }
                            Field {
                                id: seed
                                text: "-1"
                                Layout.fillWidth: true
                            }
                        }
                        RowLayout {
                            Field {
                                id: lora
                                Layout.fillWidth: true
                                placeholderText: qsTr("LoRA 文件（可选）")
                            }
                            Btn {
                                glyph: "folder"
                                onClicked: adapter.open()
                            }
                            ChoiceBox {
                                Layout.preferredWidth: 92
                                displayText: qsTr("已下载")
                                model: paint.service.files.filter(f => /lora|lightning/i.test(f) && !f.endsWith("/"))
                                onActivated: i => {
                                    lora.text = model[i];
                                    const m = lora.text.match(/(\d+)steps/i);
                                    if (m) {
                                        steps.text = m[1];
                                        cfg.text = "1";
                                    }
                                }
                            }
                        }
                        RowLayout {
                            visible: !!lora.text
                            LabelText {
                                text: qsTr("LoRA 权重")
                            }
                            Field {
                                id: multiplier
                                text: "1"
                                Layout.fillWidth: true
                            }
                        }
                        Btn {
                            text: qsTr("从 PNG 恢复参数")
                            kind: "link"
                            onClicked: parameters.open()
                        }
                    }
                }
            }
            Btn {
                objectName: "generateOrInstall"
                text: paint.needsTool ? qsTr("安装 ") + paint.tool.name :
                      paint.waiting ? qsTr("正在停止语言服务") : paint.service.active ? qsTr("添加到队列") : qsTr("开始生成")
                enabled: paint.needsTool ? !paint.service.installation :
                         !paint.waiting && !!paint.chosen.id && !!prompt.text.trim()
                kind: "major"
                Layout.fillWidth: true
                onClicked: {
                    if (paint.needsTool) {
                        win.imageToolToInstall = paint.tool.id;
                        win.imagePage(7);
                    } else paint.generate();
                }
            }
        }
    }
    ColumnLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        Card {
            Layout.fillHeight: true
            Layout.fillWidth: true
            Image {
                id: canvas
                anchors.fill: parent
                anchors.margins: 12
                source: paint.viewed.url || ""
                fillMode: Image.PreserveAspectFit
                asynchronous: true
            }
            ColumnLayout {
                anchors.centerIn: parent
                visible: !canvas.source.toString()
                PanelTitle {
                    text: paint.service.active ? qsTr("正在生成…") : paint.needsTool ? qsTr("模型已就绪，请先安装推理工具") : paint.service.profiles.length ? qsTr("在左侧输入提示词") : qsTr("开始生成第一张图片")
                    Layout.alignment: Qt.AlignHCenter
                }
                RowLayout {
                    visible: !paint.service.profiles.length
                    Btn {
                        text: qsTr("安装引擎")
                        onClicked: win.imagePage(7)
                    }
                    Btn {
                        text: qsTr("发现模型")
                        onClicked: win.imagePage(4)
                    }
                    Btn {
                        text: qsTr("添加本地模型")
                        kind: "major"
                        onClicked: win.imagePage(3)
                    }
                }
            }
            DropArea {
                anchors.fill: parent
                onDropped: drop => {
                    if (drop.hasUrls)
                        paint.service.restore(drop.urls[0]);
                }
            }
        }
        RowLayout {
            visible: !!paint.viewed.id
            Btn {
                text: qsTr("放大")
                onClicked: zoom.show(canvas.source)
            }
            Btn {
                text: qsTr("复制")
                onClicked: paint.service.copy(paint.viewed.id)
            }
            Btn {
                text: qsTr("复用参数")
                onClicked: paint.restore(paint.viewed)
            }
            LabelText {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                color: win.colors.secondary
                text: paint.viewed.id ? win.imageSize(paint.viewed) + " · " + win.imageDuration(paint.viewed.seconds) : ""
            }
            StudioCheck {
                id: clean
                text: qsTr("移除元数据")
                checked: true
            }
            Btn {
                text: qsTr("导出")
                onClicked: folder.open()
            }
        }
        RowLayout {
            LabelText {
                Layout.fillWidth: true
                text: paint.service.jobs.length ? qsTr("队列 · ") + paint.service.jobs.length + "   " + win.imageSize(paint.service.jobs[0]) + " · " + win.ui(paint.service.progress) : qsTr("最近生成")
                color: win.colors.secondary
            }
            Btn {
                visible: paint.service.active
                kind: "danger"
                text: qsTr("取消当前")
                onClicked: paint.service.cancel(0)
            }
            Btn {
                kind: "link"
                text: qsTr("任务管理")
                onClicked: win.imagePage(0)
            }
            Btn {
                kind: "link"
                text: qsTr("图片库")
                onClicked: win.imagePage(10)
            }
        }
        ListView {
            Layout.fillWidth: true
            Layout.preferredHeight: 80
            orientation: ListView.Horizontal
            spacing: 8
            clip: true
            model: paint.service.gallery.slice(0, 60)
            delegate: Card {
                required property var modelData
                width: 80
                height: 80
                radius: 8
                Image {
                    anchors.fill: parent
                    anchors.margins: 3
                    source: modelData.url
                    sourceSize.width: 160
                    asynchronous: true
                    fillMode: Image.PreserveAspectCrop
                    clip: true
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: paint.viewed = modelData
                }
            }
        }
    }
    Popup {
        id: zoom
        objectName: "imageZoom"
        property url preview
        function show(url) {
            preview = url
            open()
        }
        onClosed: preview = ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: win.width - 60
        height: win.height - 60
        modal: true
        background: Card {}
        contentItem: Image {
            source: zoom.preview
            asynchronous: true
            autoTransform: true
            sourceSize: Qt.size(win.width * Screen.devicePixelRatio, win.height * Screen.devicePixelRatio)
            fillMode: Image.PreserveAspectFit
            MouseArea {
                anchors.fill: parent
                onClicked: zoom.close()
            }
        }
    }
}
