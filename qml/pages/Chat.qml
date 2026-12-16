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

    Dialog {
        id: confirmDelete
        anchors.centerIn: parent
        modal: true
        title: "删除当前对话及其本机记录？"
        standardButtons: Dialog.Yes | Dialog.No
        onAccepted: inference.clear()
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
                ComboBox {
                    Layout.preferredWidth: 225
                    enabled: count > 0 && !inference.generating
                    model: inference.archives
                    textRole: "title"
                    displayText: "本机对话历史 (" + count + ")"
                    onActivated: index => inference.openChat(index)
                }
                Btn {
                    text: "删除"
                    enabled: !!inference.activeChat && !inference.generating
                    onClicked: confirmDelete.open()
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
                    placeholderText: "输入消息"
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
