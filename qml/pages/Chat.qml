import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import "../components"

ColumnLayout {
    id: chat
    objectName: "localChat"
    readonly property var inference: studio.chat
    property url attachment: ""
    spacing: win.gap

    function submit() {
        if (inference.send(prompt.text, attachment)) {
            prompt.clear();
            attachment = "";
        }
    }

    FileDialog {
        id: imagePicker
        title: "选择图片"
        nameFilters: ["PNG / JPEG (*.png *.jpg *.jpeg)"]
        onAccepted: chat.attachment = selectedFile
    }
    Hint {
        Layout.fillWidth: true
        text: inference.detail + "\n" + inference.capability + " · " + studio.visionStatus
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
                    text: inference.result || "完成的问答仅保存在本机"
                    elide: Text.ElideRight
                }
                ChoiceBox {
                    objectName: "chatHistory"
                    Layout.preferredHeight: 34
                    Layout.preferredWidth: 225
                    enabled: count > 0 && !inference.generating
                    model: inference.archives.map(item => item.title)
                    currentIndex: inference.archives.findIndex(item => item.id === inference.activeChat)
                    displayText: "本机对话历史 (" + count + ")"
                    onActivated: index => inference.openChat(index)
                }
                Btn {
                    text: "删除"
                    enabled: !!inference.activeChat && !inference.generating
                    objectName: "deleteChat"
                    kind: "danger"
                    onClicked: {
                        const id = inference.activeChat;
                        win.ask("删除当前对话？", "这段对话的所有消息都将从本机删除，删除后无法恢复。", "删除对话", function () {
                            if (id && id === inference.activeChat && !inference.generating)
                                inference.clear();
                        });
                    }
                }
                Btn {
                    text: "新对话"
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
                    Accessible.name: "模型输出"
                    readOnly: true
                    selectByMouse: true
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.Wrap
                    color: "#192333"
                    padding: 10
                    text: inference.transcript +
                          (inference.question ? "你\n" + inference.question + "\n\n" : "") +
                          (inference.reasoning ? "推理\n" + inference.reasoning + "\n\n" : "") +
                          (inference.answer ? "回答\n" + inference.answer : "")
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
                    objectName: "chatPrompt"
                    Accessible.name: "消息"
                    placeholderText: studio.current.family === "Xiaomi-OCR-0" ? "添加图片后直接发送可识别为 Markdown，也可输入提取要求" : "输入消息"
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.Wrap
                }
            }
            RowLayout {
                Btn {
                    text: "添加图片"
                    glyph: "plus"
                    enabled: inference.images && !inference.generating
                    onClicked: imagePicker.open()
                }
                LabelText {
                    Layout.fillWidth: true
                    text: chat.attachment.toString() ? decodeURIComponent(chat.attachment.toString().split("/").pop()) : ""
                }
                Btn {
                    text: "移除图片"
                    visible: chat.attachment.toString() !== ""
                    onClicked: chat.attachment = ""
                }
                Btn {
                    text: "取消生成"
                    kind: "danger"
                    visible: inference.generating
                    onClicked: inference.cancel()
                }
                Btn {
                    text: "发送"
                    kind: "major"
                    enabled: inference.ready && !inference.generating &&
                             (prompt.length > 0 || chat.attachment.toString() !== "")
                    onClicked: chat.submit()
                }
            }
        }
    }
}
