import QtQuick
import QtQuick.Layouts

Option {
    id: option
    property string key
    property var itemDef: win.options && win.options.table[key] || [""]
    label: itemDef[0]
    toggle: itemDef.length === 1
    values: itemDef[1] || []
    titles: itemDef[2] || values
    value: win.draft[key]
    enabled: win.has && studio.canEditProfile && (!win.externalService || key === "replyLimit" || key === "temperature")
    onEdited: function (selection) {
        win.edit(key, selection);
    }
    Layout.fillWidth: true
}
