import QtQuick
import QtQuick.Layouts

ColumnLayout {
    readonly property var m: Object.assign({}, studio.metrics, studio.resources)
    spacing: 10
    PanelTitle { text: qsTr("资源使用") }
    Meter {
        label: qsTr("系统内存")
        value: win.pretty(m.ramUsed) + "  /  " + win.pretty(m.ramTotal)
        fraction: (m.ramUsed || 0) / (m.ramTotal || 1)
    }
    Meter {
        label: qsTr("GPU 显存")
        value: win.pretty(m.gpuUsed) + "  /  " + win.pretty(m.gpuTotal)
        fraction: (m.gpuUsed || 0) / (m.gpuTotal || 1)
        ink: win.colors.purple
    }
    Meter {
        label: qsTr("已预填充 / API 上下文上限")
        value: (m.promptRead ?? "—") + "  /  " + (m.context ?? "—")
        fraction: (m.promptRead || 0) / (m.context || 1)
        ink: win.colors.teal
    }
}
