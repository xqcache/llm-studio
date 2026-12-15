import QtQuick
import QtQuick.Layouts
import "../components"

ColumnLayout {
    id: prefsPage
    spacing: win.gap
    property bool reduced: !!studio.settings.reduceMotion
    property string proxyStatus: ""
    function detect() {
        proxyStatus = studio.proxyInfo();
    }
    Component.onCompleted: detect()
    Card {
        Layout.fillWidth: true
        Layout.preferredHeight: 235
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 21
            spacing: 10
            PanelTitle {
                text: "网络与代理"
            }
            Rule {}
            RowLayout {
                ColumnLayout {
                    spacing: 16
                    SourceSwitch {}
                    SourceSwitch {
                        toolDownloads: true
                        visible: !win.options?.hostResources
                    }
                }
                Item {
                    Layout.fillWidth: true
                }
                Rectangle {
                    Layout.preferredWidth: 1
                    Layout.fillHeight: true
                    color: "#e4e9f1"
                }
                ColumnLayout {
                    Layout.leftMargin: 20
                    Layout.preferredWidth: 410
                    RowLayout {
                        LabelText {
                            text: win.options?.hostResources ? "Windows 系统代理" : "macOS 系统代理"
                            Layout.fillWidth: true
                            font.weight: Font.Medium
                        }
                        Btn {
                            text: "重新检测"
                            kind: "link"
                            glyph: "restart"
                            onClicked: prefsPage.detect()
                        }
                    }
                    LabelText {
                        Layout.fillWidth: true
                        text: prefsPage.proxyStatus
                        font.pixelSize: 13
                        color: "#53657e"
                        lineHeight: 1.4
                        wrapMode: Text.Wrap
                    }
                }
            }
            LabelText {
                Layout.fillWidth: true
                color: "#74869d"
                font.pixelSize: 12
                text: "代理开关即时保存，下一次请求生效。未检测到代理时会提示，127.0.0.1 始终直连。"
            }
        }
    }
    Card {
        Layout.fillWidth: true
        Layout.fillHeight: true
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 21
            spacing: 10
            PanelTitle {
                text: "本地目录与外观"
            }
            Rule {}
            RowLayout {
                LabelText {
                    text: "当前工具目录"
                    Layout.preferredWidth: 144
                }
                LabelText {
                    text: win.engine.directory || "未选择推理工具"
                    color: "#637891"
                    Layout.fillWidth: true
                }
                Btn {
                    text: "打开目录"
                    glyph: "folder"
                    onClicked: studio.reveal("engine")
                }
            }
            RowLayout {
                LabelText {
                    text: "模型仓库"
                    Layout.preferredWidth: 144
                }
                Field {
                    id: modelsPath
                    text: studio.settings.models || ""
                    Layout.fillWidth: true
                }
            }
            RowLayout {
                LabelText {
                    text: "持久化缓存"
                    Layout.preferredWidth: 144
                }
                Field {
                    id: cachePath
                    text: studio.settings.cache || ""
                    Layout.fillWidth: true
                }
            }
            Option {
                label: "减少动态效果"
                toggle: true
                value: prefsPage.reduced
                Layout.fillWidth: true
                onEdited: function (v) {
                    prefsPage.reduced = v;
                }
            }
            RowLayout {
                LabelText {
                    Layout.fillWidth: true
                    text: "更改目录不会自动移动文件。"
                    font.pixelSize: 12
                    color: "#74869d"
                }
                Btn {
                    text: "保存偏好"
                    kind: "major"
                    onClicked: studio.preferences(modelsPath.text.trim(), cachePath.text.trim(), prefsPage.reduced)
                }
            }
        }
    }
}
