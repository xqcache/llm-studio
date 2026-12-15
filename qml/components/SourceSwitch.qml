import QtQuick
import QtQuick.Layouts

Option {
    id: sourceRow
    property bool toolDownloads: false
    objectName: toolDownloads ? "inferenceToolProxy" : "modelRepositoryProxy"
    label: toolDownloads ? "推理工具代理" : "模型仓库代理"
    toggle: true
    value: toolDownloads ? studio.settings.inferenceToolProxy !== false : !!studio.settings.modelRepositoryProxy
    Layout.preferredWidth: 184
    Layout.maximumWidth: 184
    onEdited: function (enabled) {
        studio.setProxy(toolDownloads, enabled);
    }
}
