import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "../components"

Popup {
    id: sheet
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(win.width - 60, 740)
    padding: 24
    modal: true
    focus: true
    objectName: "usageDialog"
    property int period: 0
    property int offset: 0
    readonly property var report: offset === 0 ? studio.usage[period] : studio.usageReport(period, offset)
    readonly property string unit: ["天", "周", "年"][period]
    function showReport(i) {
        offset = 0;
        period = i;
        open();
    }
    function count(n) {
        return Number(n || 0).toLocaleString(Qt.locale("zh_CN"), "f", 0);
    }
    background: Card {
        radius: 19
    }
    Overlay.modal: Rectangle {
        color: win.colors.overlay
    }
    enter: Transition {
        NumberAnimation {
            property: "scale"
            from: 0.96
            to: 1
            duration: win.motion ? 165 : 0
            easing.type: Easing.OutCubic
        }
    }
    contentItem: ColumnLayout {
        spacing: 18
        RowLayout {
            spacing: 15
            PanelTitle {
                text: "Token 用量"
                font.pixelSize: 20
                Layout.fillWidth: true
            }
            Segment {
                labels: ["每日", "每周", "每年"]
                Layout.preferredWidth: 203
                selected: sheet.period
                onPick: function (i) {
                    sheet.offset = 0;
                    sheet.period = i;
                }
            }
            Btn {
                glyph: "close"
                kind: "icon"
                tip: "关闭"
                onClicked: sheet.close()
            }
        }
        RowLayout {
            spacing: 10
            Btn {
                text: "上一" + sheet.unit
                enabled: !!sheet.report.older
                onClicked: --sheet.offset
            }
            LabelText {
                text: sheet.report.caption
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                font.weight: Font.Medium
            }
            Btn {
                text: "下一" + sheet.unit
                enabled: sheet.offset < 0
                onClicked: ++sheet.offset
            }
            Btn {
                text: ["今天", "本周", "今年"][sheet.period]
                kind: "link"
                enabled: sheet.offset < 0
                onClicked: sheet.offset = 0
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 93
            radius: 12
            color: win.colors.subtle
            RowLayout {
                anchors.fill: parent
                anchors.margins: 16
                spacing: 12
                Repeater {
                    model: ["total", "input", "output", "cached"]
                    ColumnLayout {
                        required property int index
                        required property string modelData
                        Layout.preferredWidth: 1
                        Layout.fillWidth: true
                        spacing: 6
                        RowLayout {
                            spacing: 6
                            Rectangle {
                                visible: index === 1 || index === 2
                                width: 8
                                height: 8
                                radius: 4
                                color: index === 1 ? win.colors.blueSeries : win.colors.purple
                            }
                            LabelText {
                                text: ["总计", "输入", "输出", "输入中命中缓存"][index]
                                font.pixelSize: 12
                                color: win.colors.muted
                            }
                        }
                        LabelText {
                            Layout.fillWidth: true
                            text: sheet.count(sheet.report[modelData])
                            font.pixelSize: 20
                            minimumPixelSize: 12
                            fontSizeMode: Text.HorizontalFit
                            font.weight: Font.DemiBold
                        }
                    }
                }
            }
        }
        RowLayout {
            PanelTitle {
                text: ["按小时", "按天", "按月"][sheet.period]
                Layout.fillWidth: true
            }
            LabelText {
                text: sheet.count(sheet.report.requests) + " 次请求"
                font.pixelSize: 13
                color: win.colors.muted
            }
        }
        Item {
            id: chart
            Layout.fillWidth: true
            Layout.preferredHeight: 174
            Layout.bottomMargin: 22
            Repeater {
                model: 3
                Rectangle {
                    required property int index
                    anchors.right: parent.right
                    width: parent.width - 60
                    y: index * chart.height / 2
                    height: 1
                    color: win.colors.line
                    LabelText {
                        anchors.right: parent.left
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: sheet.report.total ? win.shortCount(Math.round(sheet.report.peak * (1 - index / 2))) : "—"
                        font.pixelSize: 11
                        color: win.colors.muted
                    }
                }
            }
            Row {
                anchors.left: parent.left
                anchors.leftMargin: 60
                anchors.right: parent.right
                height: parent.height
                Repeater {
                    model: sheet.report.bars
                    Item {
                        id: bar
                        required property int index
                        required property var modelData
                        width: parent.width / sheet.report.bars.length
                        height: parent.height
                        Column {
                            anchors.bottom: parent.bottom
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: Math.min(38, parent.width * .64)
                            opacity: hover.containsMouse ? 1 : .88
                            Rectangle {
                                id: outputBar
                                width: parent.width
                                height: bar.modelData.output ? Math.max(2, bar.modelData.output * bar.height / sheet.report.peak) : 0
                                color: win.colors.purple
                                topLeftRadius: Math.min(4, height / 2)
                                topRightRadius: topLeftRadius
                                Behavior on height {
                                    NumberAnimation {
                                        duration: win.motion ? 280 : 0
                                        easing.type: Easing.OutCubic
                                    }
                                }
                            }
                            Rectangle {
                                width: parent.width
                                height: Math.max(bar.modelData.input ? 1 : 0, bar.modelData.total * bar.height / sheet.report.peak - outputBar.height)
                                color: win.colors.blueSeries
                            }
                        }
                        LabelText {
                            anchors.horizontalCenter: parent.horizontalCenter
                            y: parent.height + 8
                            font.pixelSize: 11
                            color: win.colors.muted
                            visible: sheet.period !== 0 || bar.index % 3 === 0
                            text: bar.modelData.label
                        }
                        MouseArea {
                            id: hover
                            anchors.fill: parent
                            hoverEnabled: true
                            ToolTip.visible: containsMouse && sheet.visible
                            ToolTip.text: bar.modelData.label + "　" + sheet.count(bar.modelData.total) + " Token\n输入 " + sheet.count(bar.modelData.input) + "　输出 " + sheet.count(bar.modelData.output) + "\n缓存命中 " + sheet.count(bar.modelData.cached)
                        }
                    }
                }
            }
            LabelText {
                anchors.centerIn: parent
                text: "暂无用量记录"
                visible: !sheet.report.total
                color: win.colors.muted
            }
        }
        Rule {}
        LabelText {
            Layout.fillWidth: true
            text: studio.usageError || "按请求结束的本地时间统计，周一为每周起点。总计为输入加输出，缓存命中已包含在输入中。"
            color: studio.usageError ? win.colors.warning : win.colors.muted
            wrapMode: Text.Wrap
            font.pixelSize: 12
        }
    }
}
