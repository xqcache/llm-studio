import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import "../components"

ColumnLayout {
    id: chat
    objectName: "localChat"
    readonly property var inference: studio.services.selection ? studio.services : studio.chat
    onInferenceChanged: {
        attachment = ""
        preview = ""
        if (response && inference) response.refresh()
    }
    property bool markdown: true
    property url attachment: ""
    property url preview: ""
    spacing: win.gap
    function removeImage() {
        inference.discardPaste()
        attachment = ""
        preview = ""
    }
    Connections {
        target: chat.inference
        function onImagePasted(url, thumbnail) {
            chat.attachment = url
            chat.preview = thumbnail
        }
        function onResetComposer() { chat.removeImage() }
    }
    Component.onDestruction: if (inference) inference.discardPaste()

    function submit() {
        if (inference.send(prompt.text, attachment)) {
            prompt.clear();
            removeImage();
        }
    }

    FileDialog {
        id: imagePicker
        title: qsTr("选择图片")
        nameFilters: ["PNG / JPEG (*.png *.jpg *.jpeg)"]
        onAccepted: {
            chat.removeImage()
            chat.attachment = selectedFile
            chat.preview = selectedFile
        }
    }
    Hint {
        Layout.fillWidth: true
        text: win.ui(inference.detail) + "\n" + win.ui(inference.capability) + (studio.services.selection ? "" : " · " + win.ui(studio.visionStatus))
    }

    Card {
        Layout.fillWidth: true
        Layout.fillHeight: true

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 14
            spacing: 8
            RowLayout {
                LabelText {
                    Layout.fillWidth: true
                    text: win.ui(inference.result) || qsTr("完成的问答仅保存在本机")
                    elide: Text.ElideRight
                }
                Btn {
                    objectName: "toggleMarkdown"
                    text: chat.markdown ? qsTr("查看原文") : qsTr("渲染 Markdown")
                    kind: "link"
                    enabled: !!(inference.answer || inference.transcript)
                    onClicked: { response.clear(); chat.markdown = !chat.markdown }
                }
                ChoiceBox {
                    objectName: "chatHistory"
                    Layout.preferredHeight: 34
                    Layout.preferredWidth: 225
                    enabled: count > 0 && !inference.generating
                    model: inference.archives.map(item => item.title)
                    currentIndex: inference.archives.findIndex(item => item.id === inference.activeChat)
                    displayText: qsTr("本机对话历史 (") + count + ")"
                    onActivated: index => inference.openChat(index)
                }
                Btn {
                    text: qsTr("删除")
                    enabled: !!inference.activeChat && !inference.generating
                    objectName: "deleteChat"
                    kind: "danger"
                    onClicked: {
                        const id = inference.activeChat;
                        win.ask(qsTr("删除当前对话？"), qsTr("这段对话的所有消息都将从本机删除，删除后无法恢复。"), qsTr("删除对话"), function () {
                            if (id && id === inference.activeChat && !inference.generating)
                                inference.clear();
                        });
                    }
                }
                Btn {
                    text: qsTr("新对话")
                    enabled: !inference.generating
                    onClicked: inference.newChat()
                }
            }
            ScrollView {
                id: output
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                TextArea {
                    id: response
                    objectName: "chatOutput"
                    Accessible.name: qsTr("模型输出")
                    readOnly: true
                    selectByMouse: true
                    textFormat: chat.markdown ? TextEdit.RichText : TextEdit.PlainText
                    wrapMode: TextEdit.Wrap
                    color: win.colors.text
                    padding: 10
                    function refresh() {
                        text = chat.markdown ? inference.renderedChat() : inference.transcript +
                            (inference.question ? qsTr("你\n") + inference.question + "\n\n" : "") +
                            (inference.reasoning ? qsTr("推理\n") + inference.reasoning + "\n\n" : "") +
                            (inference.answer ? qsTr("回答\n") + inference.answer : "")
                    }
                    Component.onCompleted: refresh()
                    onTextFormatChanged: refresh()
                    Timer {
                        id: renderTimer
                        interval: 100
                        onTriggered: response.refresh()
                    }
                    Connections {
                        target: chat.inference
                        function onResponseChanged() {
                            if (inference.generating) {
                                if (!renderTimer.running) renderTimer.start()
                            } else {
                                renderTimer.stop()
                                response.refresh()
                            }
                        }
                    }
                    onContentHeightChanged: {
                        if (inference.generating)
                            output.contentItem.contentY = Math.max(0, contentHeight + topPadding + bottomPadding - output.availableHeight);
                    }
                }
            }
        }
    }

    Card {
        Layout.fillWidth: true
        implicitHeight: composer.implicitHeight + 26
        ColumnLayout {
            id: composer
            anchors.fill: parent
            anchors.margins: 13
            spacing: 8
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: 74
                clip: true
                TextArea {
                    id: prompt
                    color: win.colors.text
                    placeholderTextColor: win.colors.muted
                    objectName: "chatPrompt"
                    Accessible.name: qsTr("消息")
                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                            if (prompt.inputMethodComposing || (event.modifiers & Qt.ShiftModifier))
                                return
                            event.accepted = true
                            if (!event.isAutoRepeat && sendButton.enabled)
                                chat.submit()
                            return
                        }
                        if (event.matches(StandardKey.Paste))
                            event.accepted = inference.images && inference.pasteImage()
                    }
                    placeholderText: !win.showServiceChat && studio.current.family === "Xiaomi-OCR-0" ? qsTr("粘贴或添加图片后直接发送可识别为 Markdown，也可输入提取要求") : inference.images ? qsTr("输入消息或粘贴图片") : qsTr("输入消息")
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.Wrap
                }
            }
            RowLayout {
                Btn {
                    text: qsTr("添加图片")
                    glyph: "plus"
                    enabled: inference.images && !inference.generating
                    onClicked: imagePicker.open()
                }
                Image {
                    objectName: "chatThumbnail"
                    visible: chat.preview.toString() !== ""
                    source: chat.preview
                    cache: false
                    sourceSize: Qt.size(144, 96)
                    Layout.preferredWidth: 66
                    Layout.preferredHeight: 44
                    fillMode: Image.PreserveAspectFit
                    autoTransform: true
                }
                LabelText {
                    Layout.fillWidth: true
                    elide: Text.ElideMiddle
                    text: chat.attachment.toString().startsWith("clipboard:") ? qsTr("粘贴的图片") :
                          chat.attachment.toString() ? decodeURIComponent(chat.attachment.toString().split("/").pop()) : ""
                }
                Btn {
                    text: qsTr("移除图片")
                    visible: chat.attachment.toString() !== ""
                    onClicked: chat.removeImage()
                }
                Btn {
                    text: qsTr("取消生成")
                    kind: "danger"
                    visible: inference.generating
                    onClicked: inference.cancel()
                }
                Btn {
                    id: sendButton
                    text: qsTr("发送")
                    tip: qsTr("回车发送，Shift + 回车换行")
                    kind: "major"
                    enabled: inference.ready && !inference.generating &&
                             (prompt.text.trim().length > 0 || chat.attachment.toString() !== "")
                    onClicked: chat.submit()
                }
            }
        }
    }
}
