import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "../components"
import "../dialogs"

ColumnLayout {
    id: energyPage
    objectName: "energyPage"
    readonly property var rates: studio.viewSettings.timeTariff || ({})
    readonly property bool timed: !!rates.enabled
    readonly property bool priced: timed || price != null
    TariffDialog { id: editor }
    spacing: win.gap
    property string chosen: ""
    readonly property var meter: studio.energy || ({})
    readonly property var machineLive: meter.live || ({})
    readonly property bool gpuOnly: machineLive.systemW == null && machineLive.systemGpuW != null
    readonly property var ids: meter.ids || []
    readonly property string key: ids.indexOf(chosen) >= 0 ? chosen : (ids[0] || "")
    property int scope: 0
    readonly property var systemStats: meter.machine || ({})
    readonly property var toolStats: (meter.reports || {})[key] || ({})
    readonly property var stats: scope === 1 ? systemStats : toolStats
    readonly property string systemLabel: "整机"
    readonly property var session: (scope === 1 ? systemStats.today : toolStats.session) || ({})
    readonly property bool current: meter.running === key && !!meter.sessionId
    readonly property var live: current ? meter.live || ({}) : ({})
    readonly property var price: studio.viewSettings.pricePerKWh
    readonly property color gpuColor: win.colors.greenSeries
    readonly property color cpuColor: win.colors.blueSeries
    readonly property bool incremental: live.systemBaselineW != null
    readonly property bool incomplete: !incremental && (live.cpuW == null || live.gpuW == null)
    property int currentBand: localBand()
    readonly property bool valleyNow: timed && isValley(currentBand)
    function localBand() {
        const d = new Date();
        return d.getHours() * 4 + Math.floor(d.getMinutes() / 15);
    }
    function isValley(i) {
        return rates.start < rates.end ? i >= rates.start && i < rates.end : i >= rates.start || i < rates.end;
    }
    Timer {
        running: energyPage.visible && energyPage.timed
        triggeredOnStart: true
        interval: 1000
        repeat: true
        onTriggered: energyPage.currentBand = energyPage.localBand()
    }
    readonly property bool showCost: !!studio.viewSettings.energyCostChart
    readonly property var channels: scope === 0 ? [0, 1] : [scope - 1]
    function trendValue(row) {
        return showCost ? bill(row).value : row?.wh;
    }
    readonly property real trendMax: {
        let peak = 0;
        for (const channel of channels)
            for (const row of (channel ? toolStats : systemStats).bars || [])
                peak = Math.max(peak, trendValue(row) || 0);
        return peak;
    }
    function bill(row) {
        if (!row || !row.seconds || !priced)
            return { value: null, label: "—" };
        let partial = false;
        let rmb = row.wh * price / 1000;
        if (timed) {
            let total = 0, low = 0;
            const bands = row.bands || {};
            for (const key of Object.keys(bands)) {
                const i = Number(key);
                total += bands[key];
                if (isValley(i))
                    low += bands[key];
            }
            partial = Math.abs(total - row.wh) > Math.max(1e-9, row.wh * 1e-9);
            if (partial && !total)
                return { value: null, label: "缺少分时数据" };
            rmb = ((total - low) * rates.peak + low * rates.valley) / 1000;
        }
        const label = rmb > 0 && rmb < 0.0001 ? "< ¥0.0001" : "¥" + rmb.toFixed(rmb < 0.1 ? 4 : 2);
        return { value: rmb, label: label + (partial ? "*" : "") };
    }
    function cost(row) { return bill(row).label; }
    function trendLabel(row) { return showCost ? cost(row) : amount(row); }
    function units(wh) {
        if (wh > 0 && wh < 0.01)
            return "< 0.00001 度";
        return (wh / 1000).toFixed(wh < 10 ? 5 : wh < 100 ? 4 : 3) + " 度";
    }
    function duration(seconds) {
        const sec = Math.floor(seconds || 0);
        if (sec < 60)
            return sec + " 秒";
        return (sec >= 3600 ? Math.floor(sec / 3600) + " 小时 " : "") + Math.floor(sec % 3600 / 60) + " 分钟";
    }
    function watts(value) {
        if (value > 0 && value < 0.01) return "< 0.01 W";
        return value == null ? "—" : Number(value).toFixed(value < 1 ? 2 : 1) + " W";
    }
    function amount(row) {
        return row && row.seconds ? win.electricity(row.wh) : "—";
    }
    component Caption: LabelText {
        color: win.colors.muted
        font.pixelSize: 13
    }
    component Metric: LabelText {
        font.pixelSize: win.compact ? 28 : 32
        font.weight: Font.DemiBold
    }
    component Series: RowLayout {
        property string name
        property bool marker: true
        property color ink
        spacing: 6
        Rectangle {
            visible: parent.marker
            width: 9
            height: 9
            radius: 3
            color: parent.ink
        }
        Caption {
            text: parent.name
        }
    }
    Hint {
        visible: !!energyPage.meter.notice
        text: energyPage.meter.notice || ""
        Layout.fillWidth: true
    }
    RowLayout {
        spacing: energyPage.width < 900 ? 6 : 10
        Option {
            objectName: "energyModel"
            Layout.preferredWidth: boxWidth + 72
            Layout.fillWidth: false
            label: "统计模型"
            values: energyPage.ids
            titles: energyPage.meter.labels || []
            value: energyPage.key
            boxWidth: Math.max(100, Math.min(310, energyPage.width * 0.28, energyPage.width - (energyPage.timed ? 625 : 535) - ratesRow.implicitWidth))
            onEdited: function (selection) {
                energyPage.chosen = selection;
            }
        }
        Item {
            Layout.fillWidth: true
        }
        Segment {
            Layout.preferredWidth: energyPage.width < 900 ? 180 : 215
            labels: ["全部", energyPage.systemLabel, "推理工具"]
            selected: energyPage.scope
            onPick: index => energyPage.scope = index
        }
        Pill {
            objectName: "rateMode"
            text: energyPage.timed ? "峰谷电价" : "统一电价"
            color: energyPage.timed ? win.colors.selected : win.colors.track
            ink: energyPage.timed ? win.colors.accent : win.colors.secondary
            implicitHeight: 28
        }
        RowLayout {
            id: ratesRow
            spacing: 5
            Caption { visible: energyPage.timed; text: "峰" }
            LabelText {
                objectName: "rateValue"
                font.weight: Font.DemiBold
                text: energyPage.timed ? energyPage.rates.peak : (energyPage.price ?? "未设置")
            }
            Caption { visible: energyPage.timed; text: "  谷" }
            LabelText {
                visible: energyPage.timed
                font.weight: Font.DemiBold
                text: energyPage.rates.valley ?? ""
            }
            Caption { visible: energyPage.priced; text: "元/度" }
        }
        RowLayout {
            visible: energyPage.timed
            spacing: 5
            Rectangle { width: 7; height: 7; radius: 4; color: bandLabel.color }
            Caption {
                id: bandLabel
                objectName: "ratePeriod"
                text: energyPage.valleyNow ? "当前谷时" : "当前峰时"
                color: energyPage.valleyNow ? win.colors.positive : win.colors.warning
                font.weight: Font.Medium
            }
        }
        Btn {
            objectName: "editTariff"
            kind: "outline"
            glyph: "cog"
            text: "电价设置"
            background: Rectangle {
                radius: 8
                color: parent.hovered ? win.colors.selected : win.colors.panel
                border.color: parent.visualFocus ? win.colors.accent : win.colors.strongBorder
            }
            onClicked: editor.edit(energyPage.rates, energyPage.price)
        }
    }
    RowLayout {
        Layout.fillWidth: true
        Layout.fillHeight: false
        Layout.preferredHeight: win.compact ? 158 : 186
        spacing: win.gap
        Card {
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.fillHeight: true
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: win.pad
                spacing: 5
                RowLayout {
                    PanelTitle {
                        text: "实时功率"
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    Pill {
                        text: energyPage.scope !== 2 && energyPage.machineLive.systemSource ? energyPage.machineLive.systemSource :
                              !energyPage.current || energyPage.scope === 1 ? (energyPage.meter.live?.systemW != null ? "整机采集中" : "整机读数不可用") : energyPage.live.watts == null ? "推理读数暂缺" : energyPage.incomplete ? "部分数据" : energyPage.live.active ? "推理中" : "空闲"
                        ink: energyPage.live.active ? win.colors.teal : win.colors.muted
                        color: energyPage.live.active ? win.colors.positiveBg : win.colors.track
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 18
                    Series { visible: energyPage.scope !== 2; ink: energyPage.cpuColor; name: energyPage.gpuOnly ? "仅 GPU" : "整机" }
                    Metric {
                        visible: energyPage.scope !== 2
                        color: energyPage.cpuColor
                        font.pixelSize: win.compact ? 20 : 24
                        text: energyPage.watts(energyPage.machineLive.systemW ?? energyPage.machineLive.systemGpuW)
                    }
                    Series { visible: energyPage.scope !== 1; ink: energyPage.gpuColor; marker: liveCurve.inference; name: "推理估算" }
                    Metric {
                        visible: energyPage.scope !== 1
                        objectName: "modelWatts"
                        font.pixelSize: win.compact ? 20 : 24
                        text: energyPage.watts(energyPage.live.watts)
                        color: win.colors.teal
                    }
                }
                PowerCurve {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    points: energyPage.meter.series || []
                    machine: energyPage.scope !== 2
                    field: energyPage.gpuOnly ? "systemGpuW" : "systemW"
                    id: liveCurve
                    objectName: "livePowerCurve"
                    inference: energyPage.current && (energyPage.scope === 2 ||
                        (energyPage.scope === 0 && (!energyPage.incremental || energyPage.live.systemW == null)))
                    HoverHandler { id: curveHover }
                    ToolTip.visible: curveHover.hovered
                    ToolTip.text: "CPU  " + energyPage.watts(energyPage.live.cpuW) + "    整机 GPU  " + energyPage.watts(energyPage.machineLive.systemGpuW)
                        + "\n推理优先按整机功率减去启动前 60 秒的空闲中位数估算，其他应用也会影响结果。"
                }
                Caption {
                    readonly property bool missing: energyPage.scope !== 2 && !!energyPage.machineLive.systemSource && energyPage.machineLive.systemW == null
                    visible: missing || (energyPage.current && energyPage.scope !== 1)
                    font.pixelSize: 12
                    text: missing ? (energyPage.gpuOnly ? "显卡功率不计入整机电费" : "需要整机传感器或电池放电读数") :
                        energyPage.incremental ? (energyPage.scope === 0 && energyPage.live.systemW != null ? "整机曲线  ·  " : "") +
                          "推理估算按整机减去空闲基线 " + energyPage.watts(energyPage.live.systemBaselineW)
                        : energyPage.live.watts != null ? "CPU + GPU 估算" : "等待采样"
                }
            }
        }
        Card {
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.fillHeight: true
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: win.pad
                spacing: 5
                RowLayout {
                    PanelTitle {
                        text: energyPage.scope === 1 ? "整机 · 今日用电" : "推理工具" + (energyPage.current || !energyPage.session.seconds ? " · 本次用电" : " · 上次用电")
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    Caption {
                        text: energyPage.session.seconds ? "已采样 " + energyPage.duration(energyPage.session.seconds) : energyPage.scope === 1 ? "暂无整机记录" : energyPage.current ? "等待推理采样" : "暂无推理记录"
                    }
                }
                RowLayout {
                    Layout.fillHeight: true
                    spacing: 14
                    Metric {
                        objectName: "sessionEnergy"
                        text: energyPage.amount(energyPage.session)
                        color: win.colors.accent
                    }
                    Caption {
                        visible: !!energyPage.session.seconds
                        text: !energyPage.priced ? energyPage.units(energyPage.session.wh || 0) : energyPage.cost(energyPage.session)
                    }
                }
                Caption {
                    text: energyPage.scope === 1 ? "包含本机所有应用的用电" : "每百万 Token   " + win.electricity(energyPage.session.perMillion)
                }
                Caption {
                    Layout.fillWidth: true
                    text: "平均 " + energyPage.watts(energyPage.session.averageW) + "    ·    峰值 " + energyPage.watts(energyPage.session.peakW)
                }
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        Layout.fillHeight: false
        Layout.preferredHeight: win.compact ? 138 : 158
        spacing: win.gap
        Repeater {
            model: ["today", "week", "month", "year"]
            delegate: Card {
                id: period
                required property string modelData
                required property int index
                readonly property var totals: energyPage.stats[modelData] || ({})
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredWidth: 1
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: win.compact ? 12 : 16
                    spacing: 2
                    RowLayout {
                        Caption {
                            text: ["今日", "本周", "本月", "今年"][period.index]
                        }
                        Item {
                            Layout.fillWidth: true
                        }
                        Caption {
                            visible: period.totals.pending || period.totals.partial > 0
                            font.pixelSize: 12
                            color: win.colors.warning
                            text: period.totals.pending ? "待校准" : "采样不全"
                        }
                    }
                    Repeater {
                        model: energyPage.scope === 0 ? [0, 1, 2, 3] : energyPage.scope === 1 ? [0, 1] : [2, 3]
                        RowLayout {
                            id: metricRow
                            required property int modelData
                            readonly property bool system: modelData < 2
                            readonly property bool power: modelData % 2 === 1
                            readonly property var row: (system ? energyPage.systemStats : energyPage.toolStats)[period.modelData]
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            spacing: 6
                            Caption {
                                text: ["整机电费", "整机功耗", "推理电费", "推理功耗"][metricRow.modelData]
                                font.pixelSize: win.compact ? 12 : 13
                                color: metricRow.system ? win.colors.accent : win.colors.teal
                            }
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 12
                                implicitHeight: 6
                                radius: 3
                                color: win.colors.track
                                readonly property real ratio: {
                                    const metric = r => metricRow.power ? r?.wh : energyPage.bill(r).value;
                                    const key = period.modelData;
                                    const max = Math.max(metric(energyPage.systemStats[key]) || 0, metric(energyPage.toolStats[key]) || 0);
                                    return max ? (metric(metricRow.row) || 0) / max : 0;
                                }
                                Rectangle {
                                    width: parent.width * parent.ratio
                                    height: parent.height
                                    radius: 3
                                    color: metricRow.system ? energyPage.cpuColor : energyPage.gpuColor
                                }
                            }
                            LabelText {
                                Layout.preferredWidth: win.compact ? 76 : 85
                                horizontalAlignment: Text.AlignRight
                                font.pixelSize: win.compact ? 12 : 13
                                minimumPixelSize: 10
                                fontSizeMode: Text.HorizontalFit
                                font.weight: metricRow.power ? Font.Normal : Font.DemiBold
                                text: metricRow.power ? (metricRow.row?.seconds
                                    ? energyPage.amount(metricRow.row) : "—")
                                    : !energyPage.priced ? "未设电价" : energyPage.cost(metricRow.row)
                                HoverHandler { id: metricHover }
                                ToolTip.visible: metricHover.hovered
                                ToolTip.text: metricRow.power ? "平均功率  " + energyPage.watts(metricRow.row?.averageW)
                                    : "整机已含推理电费，两项不可相加。* 仅计有分时记录的电量。"
                            }
                        }
                    }
                }
            }
        }
    }
    Card {
        objectName: "energyTrend"
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 132
        Layout.preferredHeight: 195
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: win.pad
            spacing: win.compact ? 6 : 10
            RowLayout {
                spacing: 17
                PanelTitle {
                    text: "近 7 天"
                }
                Segment {
                    objectName: "trendMode"
                    Layout.preferredWidth: 132
                    Layout.preferredHeight: 28
                    labels: ["功耗", "电费"]
                    selected: energyPage.showCost ? 1 : 0
                    onPick: index => studio.setViewOption("energyCostChart", index === 1)
                }
                Item {
                    Layout.fillWidth: true
                }
                Caption {
                    visible: energyPage.showCost && !energyPage.priced
                    text: "请先设置电价"
                }
                Series { visible: energyPage.scope !== 2; ink: energyPage.cpuColor; name: "整机" }
                Series { visible: energyPage.scope !== 1; ink: energyPage.gpuColor; name: "推理" }
            }
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Repeater {
                    model: 3
                    Rectangle {
                        required property int index
                        width: parent.width
                        height: 1
                        y: 23 + (parent.height - 48) * index / 2
                        color: win.colors.track
                    }
                }
                Row {
                    anchors.fill: parent
                    Repeater {
                        model: 7
                        delegate: Item {
                            id: day
                            required property int index
                            width: parent.width / 7
                            height: parent.height
                            Row {
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.top: parent.top
                                anchors.bottom: parent.bottom
                                anchors.bottomMargin: 25
                                spacing: 2
                                Repeater {
                                    model: energyPage.channels
                                    delegate: Item {
                                        id: column
                                        required property int modelData
                                        readonly property var row: (modelData ? energyPage.toolStats : energyPage.systemStats).bars?.[day.index]
                                        readonly property real value: energyPage.trendValue(row) || 0
                                        width: (day.width - 4) / energyPage.channels.length
                                        height: parent.height
                                        Rectangle {
                                            id: bar
                                            anchors.horizontalCenter: parent.horizontalCenter
                                            anchors.bottom: parent.bottom
                                            width: Math.min(column.width * 0.74, 49)
                                            height: column.value && energyPage.trendMax ? Math.max(2, (column.height - 23) * column.value / energyPage.trendMax) : 0
                                            color: column.modelData ? energyPage.gpuColor : energyPage.cpuColor
                                            radius: 4
                                            opacity: pointer.hovered ? 0.78 : 1
                                            Behavior on height { NumberAnimation { duration: win.motion ? 230 : 0; easing.type: Easing.OutCubic } }
                                        }
                                        Caption {
                                            objectName: (column.modelData ? "trendLabel" : "machineLabel") + day.index
                                            anchors.bottom: bar.top
                                            anchors.bottomMargin: 3
                                            width: parent.width
                                            horizontalAlignment: Text.AlignHCenter
                                            fontSizeMode: Text.HorizontalFit
                                            minimumPixelSize: 9
                                            font.pixelSize: 12
                                            text: energyPage.trendLabel(column.row)
                                            color: column.row?.seconds ? win.colors.text : win.colors.muted
                                        }
                                        HoverHandler { id: pointer }
                                        ToolTip.visible: pointer.hovered && !!column.row?.seconds
                                        ToolTip.text: (column.modelData ? "推理 " : "整机 ") + energyPage.amount(column.row)
                                            + "  ·  平均 " + energyPage.watts(column.row?.averageW)
                                            + (energyPage.priced ? "\n预计电费   " + energyPage.cost(column.row) : "")
                                    }
                                }
                            }
                            Caption {
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.bottom: parent.bottom
                                text: energyPage.stats.bars?.[day.index]?.date || ""
                                color: day.index === 6 ? win.colors.accent : win.colors.muted
                            }
                        }
                    }
                }
            }
        }
    }
}
