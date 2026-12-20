import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

Option {
    id: proxy
    objectName: "modelDownloadProxy"
    property bool compact: false
    label: compact ? "使用系统代理" : "模型下载使用系统代理"
    toggle: true
    value: studio.settings.modelDownloadProxy !== false
    Layout.preferredWidth: compact ? 142 : 205
    Layout.minimumWidth: Layout.preferredWidth
    onEdited: enabled => studio.setModelDownloadProxy(enabled)

    HoverHandler { id: hover }
    ToolTip.visible: hover.hovered
    ToolTip.delay: 400
    ToolTip.text: "仅影响模型和组件下载。关闭后直连，正在下载的文件会重新连接并尝试续传。"
}
