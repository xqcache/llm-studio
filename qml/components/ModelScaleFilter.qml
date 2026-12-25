import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ChoiceBox {
    id: picker
    required property var feed
    required property string selected
    signal picked(string value)
    objectName: "modelScaleFilter"
    Accessible.name: qsTr("模型参数规模")
    Layout.preferredWidth: 116
    Layout.preferredHeight: 35
    readonly property var options: [""].concat(Array.from(feed.scales), ["unknown"])
    model: options.map(s => !s ? qsTr("全部规模") : s === "unknown" ? qsTr("未标明") : s)
    currentIndex: Math.max(0, options.indexOf(selected))
    onActivated: i => picked(options[i])
    ToolTip.visible: hovered
    ToolTip.delay: 500
    ToolTip.text: qsTr("按已加载仓库名称中的总参数量筛选，1B 为十亿参数。未标明的模型可单独查看。")
}
