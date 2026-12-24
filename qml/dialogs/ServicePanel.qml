import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "../components"

Card {
    id: panel
    objectName: "serviceInstances"
    implicitHeight: body.implicitHeight + 20
    readonly property var services: studio.services
    readonly property bool idle: !services.busy && !studio.movingHome
    readonly property bool canSwitch: idle && !services.generating && !studio.chat.generating
    Component.onCompleted: services.refresh()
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
    }
    function confirmStop(token, alias) {
        win.ask("停止后台实例？", alias + " 的请求将中断，桌面服务不受影响。", "停止",
                () => services.stopInstance(token))
    }
    ColumnLayout {
        id: body
        anchors.fill: parent
        anchors.margins: 10
        spacing: 6
        RowLayout {
            Layout.leftMargin: 8
            Layout.fillWidth: true
            PanelTitle { text: "共享实例 · " + list.count; Layout.rightMargin: 8 }
            LabelText {
                Layout.fillWidth: true
                color: panel.services.warning ? win.colors.warning : win.colors.secondary
                text: panel.services.warning || (win.width > 1190 ? "关闭窗口后，常驻实例继续运行" : "")
            }
            Btn {
                visible: panel.services.gatewayPort > 0
                text: "网关 :" + panel.services.gatewayPort
                kind: "link"
                tip: "复制网关 API 地址"
                onClicked: panel.copyApi(panel.services.gatewayPort)
            }
            Btn {
                text: panel.services.gatewayPort ? "停止网关" : "启动网关"
                kind: "link"
                enabled: panel.idle
                onClicked: {
                    if (panel.services.gatewayPort)
                        win.ask("停止本机网关？", "使用网关的应用将无法继续访问后台实例。", "停止", () => panel.services.gateway(false))
                    else panel.services.gateway(true)
                }
            }
            LabelText { visible: start.visible; text: "上下文"; color: win.colors.secondary }
            ChoiceBox {
                id: contextSize
                visible: start.visible
                Layout.preferredWidth: 90
                model: ["4K","8K","16K","32K","64K","128K"]
                currentIndex: 0
            }
            Btn {
                id: start
                visible: win.has && !!win.engine.background
                readonly property bool running: panel.services.instances.some(m =>
                    m.modelId === studio.current.id && m.engine === win.engineId && !m.temporary &&
                    m.context === (4096 << contextSize.currentIndex) && m.state !== "failed")
                text: running ? "已启动" : "启动常驻实例"
                tip: "在后台运行当前模型，使用独立端口"
                kind: "soft"
                enabled: !running && panel.idle && win.off && !win.currentToolBusy && !studio.changing && panel.services.available
                onClicked: panel.services.serve(studio.current.id,win.engineId,4096 << contextSize.currentIndex)
            }
        }
        Rule { visible: list.count > 0; Layout.fillWidth: true }
        ListView {
            id: list
            clip: true
            Layout.fillWidth: true
            visible: count > 0
            Layout.leftMargin: 8
            Layout.preferredHeight: Math.min(3, count) * 58
            model: panel.services.instances
            ScrollBar.vertical: ScrollBar {}
            delegate: RowLayout {
                required property var modelData
                readonly property bool ready: modelData.state === "ready"
                width: list.width - 12
                height: 58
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
                              + " · " + modelData.engine + " · 端口 " + modelData.port + " · 上下文 " + (modelData.context % 1024 ? modelData.context : modelData.context / 1024 + "K")
                              + (modelData.residentBytes ? " · 常驻内存 " + win.downloadSize(modelData.residentBytes) :
                                 modelData.weightBytes ? " · 权重 " + win.downloadSize(modelData.weightBytes) : "")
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
    }
}
