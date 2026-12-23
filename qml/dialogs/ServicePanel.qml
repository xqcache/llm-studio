import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "../components"

Popup {
    id: panel
    readonly property var services: studio.services
    readonly property bool idle: !services.busy && !studio.movingHome
    readonly property bool canSwitch: idle && !services.generating && !studio.chat.generating
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(760, win.width - 50)
    padding: 22
    background: Card {}
    onAboutToShow: services.refresh()
    function copyApi(port) {
        studio.copy("http://127.0.0.1:" + port + "/v1")
        win.msg("已复制本机 API 地址")
    }
    function talk(token) {
        if (!services.select(token)) {
            services.refresh()
            return
        }
        win.painting = false
        win.imageMode = false
        win.showServiceChat = true
        win.page = 9
        panel.close()
    }
    function confirmStop(token, alias) {
        win.ask("停止后台实例？", alias + " 的请求将中断，桌面服务不受影响。", "停止",
                () => services.stopInstance(token))
    }
    contentItem: ColumnLayout {
        spacing: 14
        RowLayout {
            PanelTitle { text: "后台实例"; Layout.fillWidth: true }
            Btn {
                text: "返回桌面对话"
                visible: !!panel.services.selection
                enabled: panel.canSwitch
                kind: "soft"
                onClicked: panel.talk("")
            }
            Btn { text: "关闭"; kind: "link"; onClicked: panel.close() }
        }
        LabelText {
            Layout.fillWidth: true
            text: panel.services.warning || "与命令行共享本机实例。关闭窗口后常驻实例继续运行。"
            color: panel.services.warning ? win.colors.warning : win.colors.secondary
        }
        ListView {
            id: list
            clip: true
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(65, Math.min(260, count * 65))
            model: panel.services.instances
            ScrollBar.vertical: ScrollBar {}
            LabelText {
                anchors.centerIn: parent
                visible: !list.count
                color: win.colors.muted
                text: "暂无后台实例"
            }
            delegate: RowLayout {
                required property var modelData
                readonly property bool ready: modelData.state === "ready"
                width: list.width - 12
                height: 65
                ColumnLayout {
                    Layout.fillWidth: true
                    LabelText {
                        Layout.fillWidth: true
                        font.bold: true
                        text: modelData.model + (modelData.generation === panel.services.selection ? " · 当前对话" : "")
                    }
                    LabelText {
                        Layout.fillWidth: true
                        color: win.colors.secondary
                        font.pixelSize: 12
                        text: (({ready:"就绪", starting:"启动中", stopping:"停止中", failed:"失败"})[modelData.state] || modelData.state)
                              + " · " + modelData.engine + " · 端口 " + modelData.port + " · 上下文 " + modelData.context
                              + (modelData.temporary ? " · 临时" : " · 常驻")
                    }
                }
                Btn { text: "复制 API"; kind: "link"; enabled: parent.ready; onClicked: panel.copyApi(modelData.port) }
                Btn { text: "对话"; kind: "soft"; enabled: parent.ready && panel.canSwitch; onClicked: panel.talk(modelData.generation) }
                Btn {
                    text: modelData.state === "failed" ? "清除" : "停止"
                    kind: "danger"
                    enabled: panel.idle && modelData.state !== "stopping"
                    onClicked: modelData.state === "failed" ? panel.services.stopInstance(modelData.generation)
                                                           : panel.confirmStop(modelData.generation, modelData.model)
                }
            }
        }
        Rule { Layout.fillWidth: true }
        RowLayout {
            LabelText {
                Layout.fillWidth: true
                text: !win.has ? "请先选择本地模型" : !win.engine.background ? "当前工具暂不支持后台实例" :
                      !win.off ? "请先停止桌面服务" : (studio.current.family || studio.current.id) + " · " + win.engine.name
            }
            LabelText { text: "上下文"; color: win.colors.secondary }
            ChoiceBox {
                id: contextSize
                Layout.preferredWidth: 94
                model: ["4K","8K","16K","32K","64K","128K"]
                currentIndex: 0
            }
            Btn {
                text: "启动常驻实例"
                kind: "major"
                enabled: panel.idle && win.has && win.off && !win.currentToolBusy && !studio.changing &&
                         !!win.engine.background && panel.services.available
                onClicked: panel.services.serve(studio.current.id,win.engineId,4096 << contextSize.currentIndex)
            }
        }
        Rule { Layout.fillWidth: true }
        RowLayout {
            LabelText {
                Layout.fillWidth: true
                text: "本机网关 · " + (panel.services.gatewayPort ? "127.0.0.1:" + panel.services.gatewayPort : "已关闭")
            }
            Btn {
                text: "复制 API"
                kind: "link"
                visible: panel.services.gatewayPort > 0
                onClicked: panel.copyApi(panel.services.gatewayPort)
            }
            Btn {
                text: panel.services.gatewayPort ? "停止网关" : "启动网关"
                kind: "soft"
                enabled: panel.idle && (panel.services.available || panel.services.gatewayPort > 0)
                onClicked: {
                    if (panel.services.gatewayPort)
                        win.ask("停止本机网关？", "使用网关的应用将无法继续访问后台实例。", "停止", () => panel.services.gateway(false))
                    else panel.services.gateway(true)
                }
            }
        }
    }
}
