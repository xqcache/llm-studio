import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

RowLayout {
    id: setting
    required property string key
    readonly property bool writes: key === "maxCacheDiskWrites"
    readonly property var choices: writes ? ["0", "20G", "50G", "100G", "200G"] : ["auto", "8G", "16G", "32G", "64G", "128G"]
    readonly property string saved: win.draft[key] || choices[0]
    readonly property bool custom: !choices.includes(saved)
    Layout.fillWidth: true
    enabled: win.has
    opacity: enabled ? 1 : 0.48
    LabelText {
        id: title
        Layout.fillWidth: true
        text: setting.writes ? qsTr("每日写入上限") : qsTr("SSD 缓存容量")
    }
    ChoiceBox {
        id: selector
        objectName: setting.key
        Accessible.name: title.text
        Layout.preferredWidth: 135
        Layout.preferredHeight: 31
        model: setting.choices.map((v, i) => i ? parseInt(v) + " GiB" : (setting.writes ? qsTr("不限") : qsTr("自动"))).concat([qsTr("自定义…")])
        currentIndex: setting.custom ? setting.choices.length : setting.choices.indexOf(setting.saved)
        displayText: setting.custom ? parseInt(setting.saved) + " GiB" : currentText
        onActivated: function (index) {
            if (index === setting.choices.length) {
                editor.open();
            } else {
                win.edit(setting.key, setting.choices[index]);
            }
        }
    }
    Popup {
        id: editor
        modal: true
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 355
        padding: 22
        background: Card {}
        onOpened: {
            input.text = setting.saved.endsWith("G") ? String(parseInt(setting.saved)) : "";
            input.forceActiveFocus();
            input.selectAll();
        }
        onClosed: selector.currentIndex = Qt.binding(() => setting.custom ? setting.choices.length : setting.choices.indexOf(setting.saved))
        contentItem: ColumnLayout {
            spacing: 15
            PanelTitle {
                text: qsTr("自定义") + title.text + "（GiB）"
            }
            Field {
                id: input
                objectName: setting.key + "Input"
                Layout.fillWidth: true
                placeholderText: qsTr("输入正整数")
                maximumLength: 6
                validator: RegularExpressionValidator {
                    regularExpression: /[1-9][0-9]{0,5}/
                }
                onAccepted: save.clicked()
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Btn {
                    text: qsTr("取消")
                    onClicked: editor.close()
                }
                Btn {
                    id: save
                    text: qsTr("确定")
                    kind: "major"
                    enabled: input.acceptableInput
                    onClicked: {
                        win.edit(setting.key, input.text + "G");
                        editor.close();
                    }
                }
            }
        }
    }
}
