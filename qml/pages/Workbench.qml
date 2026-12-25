import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import "../components"

ColumnLayout {
    id: bench
    objectName: "workbench"
    readonly property var docs: studio.documents
    readonly property var prefs: docs.options
    readonly property string modeKey: "tab-" + (studio.current.id || "default")
    readonly property bool scanning: !win.showServiceChat &&
        (prefs[modeKey] === undefined ? /ocr/i.test(studio.current.family || "") : !!prefs[modeKey])
    readonly property var pageInfo: docs.pages[docs.index] || ({})
    readonly property bool hasPage: docs.index >= 0
    property int resultMode: 0
    property bool cropping: false
    property real zoom: 1
    property url exportPath
    property string ext: "md"
    property bool batch: false
    property bool splitFiles: false
    spacing: 12

    function exportTo(url, replace) {
        bench.exportPath = url
        docs.save(url, ext, batch, splitFiles, replace)
    }
    function removeFiles(all) {
        if (docs.dirty)
            win.ask(qsTr("清除临时任务？"), qsTr("未导出的识别结果将丢失，原始文件不受影响。"), qsTr("清除"), () => docs.remove(all))
        else docs.remove(all)
    }
    function run(scope) {
        if (docs.dirty && (scope !== "all" || docs.pages.some(p => p.status === "待重识别")))
            win.ask(qsTr("重新识别？"), qsTr("识别成功后会替换所选页面原有的结果和修改。"), qsTr("重新识别"), () => docs.start(scope, range.text))
        else docs.start(scope, range.text)
    }
    Connections {
        target: docs
        function onConflict(message) {
            win.ask(qsTr("覆盖已有文件？"), message, qsTr("覆盖"), () => bench.exportTo(bench.exportPath,true))
        }
        function onSelected() {
            bench.zoom = 1
            bench.cropping = false
            scroll.contentX = 0
            scroll.contentY = 0
            editor.text = docs.text
            editor.cursorPosition = 0
        }
        function onResultChanged() {
            if (editor.text !== docs.text) {
                editor.text = docs.text
                editor.cursorPosition = 0
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        Segment {
            Layout.preferredWidth: 304
            labels: [qsTr("对话"),qsTr("文档识别"),qsTr("图片生成")]
            selected: win.painting ? 2 : bench.scanning ? 1 : 0
            onPick: pos => {win.showServiceChat = false; win.painting = pos === 2; win.imageMode = win.painting; if (!win.painting) docs.prefer(bench.modeKey, pos === 1)}
        }
        LabelText {
            Layout.fillWidth: true
            color: win.colors.muted
            horizontalAlignment: Text.AlignRight
            font.pixelSize: 12
            text: win.painting ? win.ui(win.pictures.status) : !bench.scanning ? (docs.busy ? win.ui(docs.status) : "") : !(studio.services.selection ? studio.services.images : studio.chat.images) ?
                  qsTr("图片识别需要启动视觉模型") : qsTr("使用当前视觉模型 · 退出后清除临时任务")
        }
        Btn {
            visible: !win.painting && bench.scanning
            text: qsTr("识别设置")
            glyph: "cog"
            enabled: !docs.busy
            onClicked: settingsPanel.open()
        }
        Btn {
            visible: !win.painting && bench.scanning
            text: qsTr("导出结果")
            enabled: !docs.busy && docs.pages.some(p => p.result)
            onClicked: exportPanel.open()
        }
    }
    Loader {
        active: win.painting
        visible: active
        source: "ImageWorkbench.qml"
        Layout.fillWidth: true
        Layout.fillHeight: true
    }
    Chat {
        visible: !win.painting && !bench.scanning
        Layout.fillHeight: true
        Layout.fillWidth: true
    }
    RowLayout {
        visible: !win.painting && bench.scanning
        Layout.fillWidth: true
        Btn {
            text: qsTr("添加文件")
            glyph: "plus"
            enabled: !docs.busy
            onClicked: input.open()
        }
        Btn { text: qsTr("文件夹"); enabled: !docs.busy; onClicked: folder.open() }
        Btn { text: qsTr("粘贴"); enabled: !docs.busy; onClicked: if (!docs.paste()) win.msg(qsTr("请先复制图片或文件")) }
        Field {
            id: range
            Layout.preferredWidth: 140
            Layout.fillWidth: true
            placeholderText: qsTr("全部页 · 例 1-5,8")
            enabled: !docs.busy
            text: ""
        }
        Btn {
            text: docs.busy ? (docs.paused ? qsTr("继续") : qsTr("暂停")) : qsTr("开始识别")
            kind: "major"
            enabled: bench.hasPage
            onClicked: docs.busy ? docs.pause() : bench.run("all")
        }
        Btn { text: qsTr("取消"); visible: docs.busy; kind: "danger"; onClicked: docs.cancel() }
        Btn {
            text: qsTr("重试失败页")
            visible: !docs.busy && docs.pages.some(p => p.status === "失败")
            onClicked: bench.run("failed")
        }
    }
    SplitView {
        id: panes
        visible: !win.painting && bench.scanning
        Layout.fillHeight: true
        Layout.fillWidth: true
        handle: Rectangle {
            implicitWidth: 10
            color: "transparent"
            Rectangle { anchors.centerIn: parent; width: 3; height: 28; radius: 2; color: win.colors.strongBorder }
        }
        Card {
            visible: !prefs.hideFiles
            SplitView.preferredWidth: prefs.listWidth || 184
            SplitView.minimumWidth: 136
            SplitView.maximumWidth: 300
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                RowLayout {
                    LabelText { text: qsTr("文件 · ") + docs.pages.length + qsTr(" 页"); font.bold: true; Layout.fillWidth: true }
                    Btn { text: qsTr("隐藏"); kind: "link"; onClicked: docs.prefer("hideFiles",true) }
                }
                ListView {
                    id: list
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 4
                    currentIndex: docs.index
                    model: docs.pages
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Rectangle {
                        required property var modelData
                        required property int index
                        Component.onCompleted: docs.requestThumb(index)
                        width: list.width
                        height: 66
                        color: docs.index === index ? win.colors.selected : mouse.containsMouse ? win.colors.subtle : "transparent"
                        radius: 9
                        RowLayout {
                            anchors.fill: parent
                            anchors.margins: 7
                            Rectangle {
                                Layout.preferredWidth: 34
                                Layout.preferredHeight: 45
                                radius: 4
                                color: win.colors.subtle; border.color: win.colors.border
                                LabelText { anchors.centerIn: parent; text: modelData.thumb.toString() ? "" : modelData.page; color: win.colors.accent }
                                Image { anchors.fill: parent; anchors.margins: 2; source: modelData.thumb; fillMode: Image.PreserveAspectFit }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                LabelText { text: modelData.title; Layout.fillWidth: true; font.pixelSize: 12; elide: Text.ElideMiddle }
                                LabelText {
                                    Layout.fillWidth: true
                                    text: modelData.page + "/" + modelData.count + " · " + (win.ui(modelData.status) || qsTr("待识别")) + (modelData.dirty ? " *" : "")
                                    color: modelData.status === "失败" ? win.colors.danger : modelData.result ? win.colors.teal : win.colors.muted
                                    font.pixelSize: 11
                                }
                            }
                        }
                        MouseArea { id: mouse; anchors.fill: parent; hoverEnabled: true; onClicked: docs.select(index) }
                    }
                }
                RowLayout {
                    enabled: bench.hasPage && !docs.busy
                    Btn { text: qsTr("移除文件"); kind: "link"; onClicked: bench.removeFiles(false) }
                    Btn { text: qsTr("清空"); kind: "link"; onClicked: bench.removeFiles(true) }
                }
            }
        }
        Card {
            SplitView.preferredWidth: prefs.previewWidth || (panes.width - (prefs.hideFiles ? 10 : 204)) / 2
            SplitView.minimumWidth: 245
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 12
                RowLayout {
                    Btn { visible: !!prefs.hideFiles; text: qsTr("列表"); kind: "link"; onClicked: docs.prefer("hideFiles",false) }
                    LabelText { text: qsTr("原始文档"); font.bold: true; Layout.fillWidth: true }
                    Btn {
                        text: bench.cropping ? qsTr("取消裁剪") : qsTr("图像处理")
                        kind: "link"
                        enabled: bench.hasPage && !docs.busy
                        onClicked: if (bench.cropping) bench.cropping = false; else tools.open()
                        Menu {
                            id: tools
                            y: parent.height
                            MenuItem { text: qsTr("顺时针旋转 90°"); onTriggered: docs.transform("rotate") }
                            MenuItem { text: qsTr("框选裁剪"); onTriggered: bench.cropping = true }
                            MenuItem { text: qsTr("灰度化"); checkable: true; checked: !!bench.pageInfo.gray; onTriggered: docs.transform("gray") }
                            MenuItem { text: qsTr("增强对比度"); checkable: true; checked: !!bench.pageInfo.contrast; onTriggered: docs.transform("contrast") }
                            MenuItem { text: qsTr("自动纠偏"); checkable: true; checked: !!bench.pageInfo.straighten; onTriggered: docs.transform("straighten") }
                            MenuItem { text: qsTr("恢复原图"); onTriggered: docs.transform("reset") }
                        }
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    color: drop.containsDrag ? win.colors.selected : win.colors.subtle
                    radius: 9
                    LabelText {
                        anchors.centerIn: parent
                        visible: !bench.hasPage
                        text: qsTr("拖入文件或文件夹\n\nPDF、TIFF、PNG、JPEG\nWebP、BMP")
                        horizontalAlignment: Text.AlignHCenter
                        color: win.colors.muted
                        lineHeight: 1.35
                    }
                    Flickable {
                        id: scroll
                        anchors.fill: parent
                        clip: true
                        contentWidth: Math.max(width,paper.width)
                        contentHeight: Math.max(height,paper.height)
                        interactive: !bench.cropping
                        ScrollBar.vertical: ScrollBar {}
                        ScrollBar.horizontal: ScrollBar {}
                        Image {
                            id: paper
                            cache: false
                            source: docs.preview
                            readonly property real factor: sourceSize.width && sourceSize.height ?
                                Math.min(scroll.width/sourceSize.width,scroll.height/sourceSize.height)*bench.zoom : 0
                            width: sourceSize.width * factor
                            height: sourceSize.height * factor
                            x: (scroll.contentWidth-width)/2
                            y: (scroll.contentHeight-height)/2
                            MouseArea {
                                id: cropper
                                anchors.fill: parent
                                enabled: bench.cropping
                                cursorShape: Qt.CrossCursor
                                property point start
                                onPressed: mouse => start = Qt.point(mouse.x,mouse.y)
                                onReleased: mouse => docs.transform("crop",Qt.rect(start.x/width,start.y/height,(mouse.x-start.x)/width,(mouse.y-start.y)/height))
                                Rectangle {
                                    visible: cropper.pressed
                                    x: Math.min(cropper.start.x,cropper.mouseX)
                                    y: Math.min(cropper.start.y,cropper.mouseY)
                                    width: Math.abs(cropper.start.x-cropper.mouseX)
                                    height: Math.abs(cropper.start.y-cropper.mouseY)
                                    color: "#300178ed"; border.color: win.colors.focus
                                }
                            }
                        }
                    }
                }
                RowLayout {
                    enabled: bench.hasPage
                    Btn { text: "‹"; kind: "link"; enabled: docs.index>0; onClicked: docs.select(docs.index-1) }
                    LabelText { text: bench.hasPage ? bench.pageInfo.page + " / " + bench.pageInfo.count : "—" }
                    Btn { text: "›"; kind: "link"; enabled: docs.index+1<docs.pages.length; onClicked: docs.select(docs.index+1) }
                    Item { Layout.fillWidth: true }
                    Btn { text: "−"; kind: "link"; onClicked: bench.zoom = Math.max(.25,bench.zoom-.25) }
                    Btn { text: Math.round(bench.zoom*100)+"%"; kind: "link"; onClicked: bench.zoom=1 }
                    Btn { text: "+"; kind: "link"; onClicked: bench.zoom = Math.min(6,bench.zoom+.25) }
                }
            }
        }
        Card {
            SplitView.fillWidth: true
            SplitView.minimumWidth: 265
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 12
                RowLayout {
                    LabelText { text: qsTr("识别结果"); font.bold: true; Layout.fillWidth: true }
                    Segment {
                        Layout.preferredWidth: 168
                        selected: bench.resultMode
                        labels: [qsTr("预览"),qsTr("源码"),qsTr("编辑")]
                        onPick: pos => bench.resultMode = pos
                    }
                }
                ScrollView {
                    Layout.fillWidth: true; Layout.fillHeight: true
                    visible: bench.resultMode === 0
                    clip: true
                    contentWidth: availableWidth
                    TextArea {
                        readOnly: true
                        selectByMouse: true
                        textFormat: TextEdit.RichText
                        wrapMode: TextEdit.Wrap
                        text: docs.text ? docs.html : ""
                        placeholderText: qsTr("识别完成后，在这里校对内容")
                        color: win.colors.text
                        placeholderTextColor: win.colors.muted
                    }
                }
                ScrollView {
                    Layout.fillWidth: true; Layout.fillHeight: true
                    visible: bench.resultMode !== 0
                    clip: true
                    contentWidth: availableWidth
                    TextArea {
                        id: editor
                        objectName: "ocrSource"
                        color: win.colors.text
                        selectionColor: win.colors.primary
                        selectedTextColor: "white"
                        textFormat: TextEdit.PlainText
                        wrapMode: TextEdit.Wrap
                        readOnly: bench.resultMode !== 2 || docs.busy || !bench.hasPage
                        selectByMouse: true
                        Component.onCompleted: text = docs.text
                        onTextChanged: if (!readOnly && text !== docs.text) docs.edit(text)
                    }
                }
                RowLayout {
                    Btn { text: qsTr("复制"); kind: "link"; enabled: !!docs.text; onClicked: { docs.copy(); win.msg(qsTr("已复制当前页")) } }
                    Btn { text: qsTr("撤销"); kind: "link"; visible: bench.resultMode===2; enabled: editor.canUndo && !editor.readOnly; onClicked: editor.undo() }
                    Btn { text: qsTr("恢复"); kind: "link"; visible: bench.resultMode===2; enabled: !editor.readOnly; onClicked: docs.restore() }
                    Item { Layout.fillWidth: true }
                    Btn { text: qsTr("重识别本页"); kind: "link"; enabled: bench.hasPage && !docs.busy; onClicked: bench.run("one") }
                }
            }
        }
        onResizingChanged: if (!resizing && count === 3) {
            if (!prefs.hideFiles) docs.prefer("listWidth",itemAt(0).width)
            docs.prefer("previewWidth",itemAt(1).width)
        }
    }
    RowLayout {
        visible: !win.painting && bench.scanning
        Layout.fillWidth: true
        LabelText {
            Layout.fillWidth: true
            font.pixelSize: 13
            color: win.colors.muted
            text: win.ui(docs.status) || qsTr("添加文件开始识别 · 原件保持不变")
        }
        ProgressBar { visible: docs.busy; value: docs.progress; Layout.preferredWidth: 165 }
        LabelText { visible: docs.busy; text: Math.round(docs.progress*100)+"%" }
    }
    DropArea {
        id: drop
        parent: panes
        anchors.fill: parent
        enabled: bench.scanning && !docs.busy
        onDropped: event => { if (event.hasUrls) { docs.add(event.urls); event.acceptProposedAction() } }
    }
    Shortcut {
        sequences: [StandardKey.Paste]
        enabled: bench.scanning && !editor.activeFocus && !range.activeFocus && !settingsPanel.visible && !exportPanel.visible
        onActivated: docs.paste()
    }
    FileDialog {
        id: input
        fileMode: FileDialog.OpenFiles
        nameFilters: [qsTr("文档及图片 (*.pdf *.png *.jpg *.jpeg *.bmp *.webp *.tif *.tiff)"), qsTr("全部文件 (*)")]
        onAccepted: docs.add(selectedFiles)
    }
    FolderDialog { id: folder; onAccepted: docs.add([selectedFolder]) }
    FileDialog {
        id: saveFile
        fileMode: FileDialog.SaveFile
        defaultSuffix: bench.ext
        onAccepted: bench.exportTo(selectedFile,false)
    }
    FolderDialog { id: saveFolder; onAccepted: bench.exportTo(selectedFolder,false) }
    component Panel: Popup {
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        padding: 22
        width: 438
        background: Rectangle { radius: 16; color: win.colors.panel; border.color: win.colors.border }
        Overlay.modal: Rectangle { color: win.colors.overlay }
    }
    Panel {
        id: settingsPanel
        contentItem: ColumnLayout {
            spacing: 9
            LabelText { text: qsTr("识别设置"); font.pixelSize: 18; font.bold: true }
            Option {
                label: qsTr("识别模式")
                Layout.fillWidth: true
                values: [0,1,2,3,4,5]
                titles: [qsTr("自动识别"),qsTr("纯文字"),qsTr("表格识别"),qsTr("公式识别"),qsTr("版式还原"),qsTr("自定义")]
                value: prefs.mode
                onEdited: value => docs.prefer("mode",value)
            }
            Field {
                visible: prefs.mode===5
                Layout.fillWidth: true
                placeholderText: qsTr("自定义识别要求")
                text: prefs.custom || ""
                onTextEdited: docs.prefer("custom",text)
            }
            Option {
                label: qsTr("PDF 精度")
                Layout.fillWidth: true
                values: [0,1,2]
                titles: [qsTr("快速 · 150 DPI"),qsTr("均衡 · 200 DPI"),qsTr("高清 · 300 DPI")]
                value: prefs.quality
                boxWidth: 158
                onEdited: value => docs.prefer("quality",value)
            }
            Repeater {
                model: [["layer",qsTr("优先提取 PDF 现有文字层")],["headers",qsTr("保留页眉页脚")],["numbers",qsTr("保留页码")],
                        ["tables",qsTr("识别表格")],["math",qsTr("识别数学公式")],["paragraphs",qsTr("保留段落结构")],["language",qsTr("保留原文语言")],
                        ["merge",qsTr("导出时合并跨页段落")]]
                Option {
                    required property var modelData
                    Layout.fillWidth: true
                    label: modelData[1]
                    toggle: true
                    value: !!prefs[modelData[0]]
                    onEdited: value => docs.prefer(modelData[0],value)
                }
            }
            Btn { text: qsTr("完成"); kind: "major"; Layout.alignment: Qt.AlignRight; onClicked: settingsPanel.close() }
        }
    }
    Panel {
        id: exportPanel
        contentItem: ColumnLayout {
            spacing: 15
            LabelText { text: qsTr("导出识别结果"); font.bold: true; font.pixelSize: 18 }
            Option {
                Layout.fillWidth: true
                label: qsTr("文件格式")
                values: ["md","txt","html","docx","xlsx","pdf"]
                titles: ["Markdown",qsTr("纯文本"),"HTML","Word","Excel",qsTr("双层 PDF")]
                value: bench.ext
                onEdited: value => bench.ext=value
            }
            Option { Layout.fillWidth: true; label: qsTr("导出全部文件"); toggle: true; value: bench.batch; onEdited: value => bench.batch=value }
            Option { Layout.fillWidth: true; label: qsTr("每页单独保存"); toggle: true; value: bench.splitFiles; onEdited: value => bench.splitFiles=value }
            LabelText {
                Layout.fillWidth: true
                font.pixelSize: 12
                color: win.colors.muted
                wrapMode: Text.Wrap
                text: qsTr("按页序保存有结果的页面，跳过空白和未识别页。") + (bench.ext==="pdf" ? qsTr("双层 PDF 的文字位置为估算值，复杂版面可能偏移。") : "")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Btn { text: qsTr("取消"); onClicked: exportPanel.close() }
                Btn {
                    text: qsTr("选择保存位置")
                    kind: "major"
                    onClicked: {
                        exportPanel.close()
                        if (bench.batch || bench.splitFiles) {
                            saveFolder.currentFolder=docs.destination("")
                            saveFolder.open()
                        } else {
                            saveFile.selectedFile=docs.destination(bench.ext)
                            saveFile.open()
                        }
                    }
                }
            }
        }
    }
}
