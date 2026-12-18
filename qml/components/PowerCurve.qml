import QtQuick

Canvas {
    id: chart
    property var points: []
    property string field: "systemW"
    property bool machine: true
    property bool inference: true
    onVisibleChanged: if (visible) requestPaint()
    onMachineChanged: requestPaint()
    onInferenceChanged: requestPaint()
    onFieldChanged: requestPaint()
    onPointsChanged: requestPaint()
    readonly property bool darkMode: win.darkMode
    onDarkModeChanged: requestPaint()
    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        const keys = (machine ? [field] : []).concat(inference ? ["watts"] : [])
        let max = 1
        for (const p of points) for (const key of keys) max = Math.max(max, p[key] || 0)
        for (const key of keys) {
            ctx.beginPath()
            ctx.strokeStyle = key === field ? win.colors.blueSeries : win.colors.greenSeries
            ctx.lineWidth = 2
            ctx.lineJoin = "round"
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
