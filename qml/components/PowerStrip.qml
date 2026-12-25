import QtQuick
import QtQuick.Layouts

RowLayout {
    id: strip
    readonly property var dataSet: studio.energy || ({})
    readonly property var live: dataSet.live || ({})
    readonly property var key: dataSet.running || dataSet.model
    readonly property bool partial: live.systemW == null && live.systemGpuW != null
    function value(w) { return w == null ? "—" : Number(w).toFixed(1) + " W" }
    function today(row) { return row?.seconds ? win.electricity(row.wh) : "—" }
    spacing: 12
    Repeater {
        model: 2
        ColumnLayout {
            required property int index
            spacing: 0
            LabelText {
                font.weight: Font.DemiBold
                color: index ? win.colors.teal : win.colors.accent
                text: index ? qsTr("推理估算  ") + strip.value(strip.live.watts) :
                      (strip.partial ? qsTr("仅 GPU  ") : qsTr("整机  ")) + strip.value(strip.live.systemW ?? strip.live.systemGpuW)
            }
            LabelText {
                font.pixelSize: 11
                color: win.colors.muted
                text: qsTr("今日 · ") + strip.today(index ? strip.dataSet.reports?.[strip.key]?.today : strip.dataSet.machine?.today)
            }
        }
    }
    PowerCurve {
        Layout.fillWidth: true
        Layout.preferredHeight: 32
        points: strip.dataSet.series || []
        inference: strip.live.watts != null && (strip.live.systemBaselineW == null || strip.live.systemW == null)
        field: strip.partial ? "systemGpuW" : "systemW"
    }
    Btn {
        objectName: "powerSummary"
        text: qsTr("能耗统计")
        kind: "link"
        glyph: "energy"
        onClicked: win.page = win.sources.indexOf("EnergyPage")
    }
}
