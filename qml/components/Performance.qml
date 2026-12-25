import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import "../dialogs"

Card {
    id: plot
    objectName: "performance"
    readonly property bool live: win.ready || win.activeInstance?.state === "ready"
    readonly property bool prefill: !!studio.viewSettings.chartPrefill
    readonly property int scaleIndex: Math.max(0, [1, 5, 60].indexOf(studio.viewSettings.chartMinutes))
    readonly property int minutes: [1, 5, 60][scaleIndex]
    readonly property var currentRate: studio.metrics[prefill ? "prefill" : "speed"]
    readonly property bool idle: plot.live && currentRate === 0 && !studio.metrics[prefill ? "prefilling" : "decoding"]
    property var values: []
    property real ceiling: prefill ? 6000 : 160
    property real displayed: 0
    readonly property var mean: studio.metrics[prefill ? "averagePrefill" : "average"]
    UsageDialog {
        id: usageDetails
    }
    Behavior on displayed {
        NumberAnimation {
            duration: win.motion ? 360 : 0
            easing.type: Easing.OutCubic
        }
    }
    function update() {
        displayed = Number(studio.metrics[prefill ? "prefill" : "speed"] || 0);
        values = studio.history(prefill, minutes);
        ceiling = Math.max(prefill ? 6000 : 160, Math.ceil(Math.max(...values) / (prefill ? 1000 : 20)) * (prefill ? 1000 : 20));
        curve.requestPaint();
    }
    Component.onCompleted: update()
    Connections {
        target: studio
        function onSample() {
            plot.update();
        }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: win.compact ? 14 : 18
        spacing: 7
        RowLayout {
            PanelTitle {
                text: plot.prefill ? qsTr("实时预填充速度") : qsTr("实时生成速度")
            }
            Btn {
                objectName: "metricSelector"
                glyph: "swap"
                tip: qsTr("切换速度指标")
                kind: "icon"
                onClicked: {
                    studio.setViewOption("chartPrefill", !plot.prefill);
                    plot.update();
                }
            }
            Item {
                Layout.fillWidth: true
            }
            Segment {
                objectName: "speedScale"
                labels: [qsTr("1 分钟"), qsTr("5 分钟"), qsTr("1 小时")]
                Layout.preferredWidth: 162
                selected: plot.scaleIndex
                onPick: function (i) {
                    studio.setViewOption("chartMinutes", [1, 5, 60][i]);
                    plot.update();
                }
            }
        }
        RowLayout {
            LabelText {
                objectName: "liveRate"
                text: !plot.live || plot.currentRate == null ? "—" : plot.idle ? qsTr("空闲") : plot.displayed.toFixed(plot.prefill ? 0 : 1)
                font.pixelSize: plot.idle ? 24 : 35
                color: plot.idle ? win.colors.muted : win.colors.text
                font.weight: Font.DemiBold
                Layout.alignment: Qt.AlignBaseline
            }
            LabelText {
                text: "tok/s"
                visible: !plot.idle
                color: win.colors.muted
                Layout.alignment: Qt.AlignBaseline
            }
            LabelText {
                objectName: "sessionAverage"
                Layout.leftMargin: 6
                Layout.fillWidth: true
                text: (win.options?.hostResources && win.engineId !== "llama" && plot.prefill ? qsTr("近期平均  ") : qsTr("本次平均  ")) +
                      (plot.mean != null ? Number(plot.mean).toFixed(plot.prefill ? 0 : 1) + " tok/s" : "—")
                font.pixelSize: 13
                font.weight: Font.Medium
                color: win.colors.accent
                Layout.alignment: Qt.AlignBaseline
                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    ToolTip.visible: containsMouse
                    ToolTip.text: plot.prefill ? (win.options?.hostResources && win.engineId !== "llama" ? qsTr("近期请求实际读入 Token ÷ 预填充时间") : qsTr("本次服务累计预填充 Token ÷ 预填充时间")) : qsTr("本次服务累计生成 Token ÷ 解码时间，不计空闲时间")
                }
            }
            LabelText {
                text: (win.options?.hostResources ? qsTr("最近首 Token 延迟　") : qsTr("首字延迟 P50　")) +
                      (studio.metrics.ttft != null ? (studio.metrics.ttft / 1000).toFixed(2) + " s" : "—")
                color: win.colors.muted
                font.pixelSize: 12
            }
        }
        Item {
            id: grid
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 36
            Layout.rightMargin: 8
            Layout.topMargin: 6
            Layout.bottomMargin: 23
            Repeater {
                model: 3
                delegate: Item {
                    required property int index
                    y: index * grid.height / 2
                    width: grid.width
                    Rectangle {
                        width: parent.width
                        height: 1
                        color: win.colors.line
                    }
                    LabelText {
                        anchors.right: parent.left
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        font.pixelSize: 11
                        color: win.colors.muted
                        text: Math.round(plot.ceiling * (1 - index / 2))
                    }
                }
            }
            Canvas {
                id: curve
                anchors.fill: parent
                antialiasing: true
                readonly property bool darkMode: win.darkMode
                onDarkModeChanged: requestPaint()
                onPaint: {
                    const c = getContext("2d"), v = plot.values;
                    c.reset();
                    if (v.length < 2)
                        return;
                    const step = width / (v.length - 1);
                    function pos(i) {
                        return height * (1 - v[i] / plot.ceiling) - 1;
                    }
                    c.beginPath();
                    c.moveTo(0, pos(0));
                    for (let j = 1; j < v.length; j++) {
                        let x = j * step;
                        c.bezierCurveTo(x - step * .48, pos(j - 1), x - step * .48, pos(j), x, pos(j));
                    }
                    c.strokeStyle = win.colors.blueSeries;
                    c.lineWidth = 2.4;
                    c.stroke();
                    c.lineTo(width, height);
                    c.lineTo(0, height);
                    c.closePath();
                    const fade = c.createLinearGradient(0, 0, 0, height);
                    fade.addColorStop(0, "#50209aff");
                    fade.addColorStop(1, "#04209aff");
                    c.fillStyle = fade;
                    c.fill();
                }
            }
            Rectangle {
                width: 16
                height: 16
                radius: 8
                color: "#322c94ff"
                x: grid.width - 8
                y: grid.height * (1 - (plot.values[40] || 0) / plot.ceiling) - 9
                Rectangle {
                    width: 8
                    height: 8
                    radius: 4
                    color: win.colors.accent
                    anchors.centerIn: parent
                }
            }
            Repeater {
                model: 5
                LabelText {
                    required property int index
                    color: win.colors.muted
                    font.pixelSize: 11
                    y: grid.height + 9
                    x: Math.max(0, Math.min(grid.width - width, index * grid.width / 4 - width / 2))
                    text: index === 4 ? qsTr("现在") : plot.minutes === 1 ? (4 - index) * 15 + qsTr(" 秒") : (4 - index) * plot.minutes / 4 + qsTr(" 分")
                }
            }
            LabelText {
                anchors.centerIn: parent
                color: win.colors.muted
                visible: !plot.live
                text: win.activeInstance ? (win.activeInstance.state === "starting" ? qsTr("实例加载中") : qsTr("实例正在停止")) :
                          win.off ? qsTr("服务启动后显示实时曲线") : win.ui(studio.detail)
            }
            MouseArea {
                id: chartMouse
                anchors.fill: parent
                hoverEnabled: true
                ToolTip.visible: containsMouse && plot.live
                ToolTip.text: Number(plot.values[Math.round(mouseX / width * 40)] || 0).toFixed(1) + " tok/s"
            }
        }
        Rule {
            Layout.topMargin: 3
        }
        RowLayout {
            Layout.fillWidth: true
            visible: true
            Layout.preferredHeight: win.compact ? 42 : 48
            Layout.maximumHeight: Layout.preferredHeight
            spacing: 6
            Repeater {
                model: 3
                AbstractButton {
                    id: periodButton
                    required property int index
                    objectName: "usage" + index
                    readonly property var stats: studio.usage[index]
                    Layout.preferredWidth: 1
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    hoverEnabled: true
                    Accessible.name: [qsTr("今日"), qsTr("本周"), qsTr("今年")][index] + qsTr(" Token 用量")
                    onClicked: usageDetails.showReport(index)
                    background: Rectangle {
                        radius: 8
                        color: periodButton.hovered || periodButton.visualFocus ? win.colors.selected : "transparent"
                        Behavior on color {
                            ColorAnimation {
                                duration: win.motion ? 120 : 0
                            }
                        }
                    }
                    contentItem: RowLayout {
                        spacing: 4
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.leftMargin: 5
                            spacing: 1
                            LabelText {
                                font.pixelSize: 12
                                text: [qsTr("今日 Token"), qsTr("本周 Token"), qsTr("今年 Token")][periodButton.index]
                                color: win.colors.muted
                            }
                            LabelText {
                                Layout.fillWidth: true
                                text: Number(periodButton.stats.total).toLocaleString(Qt.locale("zh_CN"), "f", 0)
                                font.pixelSize: win.compact ? 16 : 18
                                minimumPixelSize: 11
                                fontSizeMode: Text.HorizontalFit
                                font.weight: Font.DemiBold
                            }
                        }
                        Glyph {
                            glyph: "right"
                            side: 14
                            Layout.rightMargin: 5
                        }
                    }
                    ToolTip.visible: hovered
                    ToolTip.delay: 400
                    ToolTip.text: win.ui(studio.usageError) || qsTr("输入 ") + usageDetails.count(stats.input) + qsTr("　输出 ") + usageDetails.count(stats.output) + qsTr("\n点击查看历史用量")
                }
            }
        }
        LabelText {
            Layout.fillWidth: true
            visible: false
            color: win.colors.muted
            font.pixelSize: 12
            text: qsTr("本次服务 · 输入 ") + (studio.metrics.promptTokens ?? "—") +
                  qsTr(" · 输出 ") + (studio.metrics.outputTokens ?? "—") + qsTr(" · 请求 ") + (studio.metrics.requests ?? "—")
        }
    }
}
