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
                color: index ? "#058c7d" : "#1673d8"
                text: index ? "推理估算  " + strip.value(strip.live.watts) :
                      (strip.partial ? "仅 GPU  " : "整机  ") + strip.value(strip.live.systemW ?? strip.live.systemGpuW)
            }
            LabelText {
                font.pixelSize: 11
                color: "#63758e"
                text: "今日 · " + strip.today((index ? strip.dataSet.reports : strip.partial ?
                      strip.dataSet.devices : strip.dataSet.systems)?.[strip.key]?.today)
            }
        }
    }
    Canvas {
        id: chart
        Layout.fillWidth: true
        Layout.preferredHeight: 32
        property var points: strip.dataSet.series || []
        onPointsChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const field = strip.partial ? "systemGpuW" : "systemW"
            let max = 1
            for (const p of points) max = Math.max(max, p[field] || 0, p.watts || 0)
            for (const key of [field, "watts"]) {
                ctx.beginPath()
                ctx.strokeStyle = key === field ? "#3289ed" : "#0bac98"
                ctx.lineWidth = 1.8
                let move = true
                for (let i=0; i<points.length; ++i) {
                    const v = points[i][key]
                    if (v == null) { move=true; continue }
                    const x = i*width/Math.max(1,points.length-1)
                    const y = height-2-v*(height-4)/max
                    if (move) ctx.moveTo(x,y)
                    else ctx.lineTo(x,y)
                    move=false
                }
                ctx.stroke()
            }
        }
    }
    Btn {
        objectName: "powerSummary"
        text: "能耗统计"
        kind: "link"
        glyph: "energy"
        onClicked: win.page = win.sources.indexOf("EnergyPage")
    }
}
