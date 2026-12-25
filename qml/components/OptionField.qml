import QtQuick
import QtQuick.Layouts

Option {
    id: option
    property string key
    property var itemDef: win.options && win.options.table[key] || [""]
    readonly property bool unavailable: key === "sparseKvMemory" && !win.options?.sparse
    label: itemDef[0]
    toggle: itemDef.length === 1
    values: unavailable ? ["unavailable"] : itemDef[1] || []
    titles: unavailable ? [win.has ? qsTr("模型不支持") : qsTr("请先选择模型")] : itemDef[2] || values
    value: unavailable ? "unavailable" : win.draft[key]
    enabled: !unavailable && win.has && studio.canEditProfile && (!win.externalService || key === "replyLimit" || key === "temperature")
    onEdited: function (selection) {
        win.edit(key, selection);
    }
    Layout.fillWidth: true
}
