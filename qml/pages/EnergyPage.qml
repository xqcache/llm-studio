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
    readonly property var ids: meter.ids || []
    readonly property string key: ids.indexOf(chosen) >= 0 ? chosen : (ids[0] || "")
    property int scope: 0
    readonly property bool deviceOnly: meter.live?.systemW == null && (meter.live?.systemGpuW != null ||
        (!meter.systems?.[key]?.all?.seconds && !!meter.devices?.[key]?.all?.seconds))
    readonly property var systemStats: (deviceOnly ? meter.devices : meter.systems)?.[key] || ({})
    readonly property var stats: scope === 1 ? systemStats : (meter.reports || {})[key] || ({})
    readonly property string systemLabel: deviceOnly ? "仅 GPU" : "整机"
    readonly property var session: stats.session || ({})
    readonly property bool current: meter.running === key && !!meter.sessionId
    readonly property var live: current ? meter.live || ({}) : ({})
    readonly property var price: studio.viewSettings.pricePerKWh
    readonly property color gpuColor: "#0bac98"
    readonly property color cpuColor: "#3289ed"
    readonly property bool incomplete: live.cpuW == null || live.gpuW == null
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
    function cost(row) {
        if (!row || !row.seconds || !priced)
            return "—";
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
            if (Math.abs(total - row.wh) > Math.max(1e-9, row.wh * 1e-9))
                return "缺少分时数据";
            rmb = ((total - low) * rates.peak + low * rates.valley) / 1000;
        }
        if (rmb > 0 && rmb < 0.0001)
            return "< ¥0.0001";
        return "¥" + rmb.toFixed(rmb < 0.1 ? 4 : 2);
    }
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
        return value == null ? "—" : Number(value).toFixed(value < 1 ? 2 : 1) + " W";
    }
    function amount(row) {
        return row && row.seconds ? win.electricity(row.wh) : "—";
    }
    component Caption: LabelText {
        color: "#63758e"
        font.pixelSize: 13
    }
    component Metric: LabelText {
        font.pixelSize: win.compact ? 28 : 32
        font.weight: Font.DemiBold
    }
    component Series: RowLayout {
        property string name
        property color ink
        spacing: 6
        Rectangle {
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
            labels: ["全部", energyPage.systemLabel, "推理进程"]
            selected: energyPage.scope
            onPick: index => energyPage.scope = index
        }
        Pill {
            objectName: "rateMode"
            text: energyPage.timed ? "峰谷电价" : "统一电价"
            color: energyPage.timed ? "#e5f1ff" : "#e9edf4"
            ink: energyPage.timed ? "#0879ee" : "#53637b"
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
                color: energyPage.valleyNow ? "#098454" : "#b05a09"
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
                color: parent.hovered ? "#eaf3ff" : "white"
                border.color: parent.visualFocus ? "#0879ee" : "#bed2ed"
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
                        text: !energyPage.current ? "未运行" : energyPage.live.watts == null ? "等待采样" : energyPage.incomplete ? "部分数据" : energyPage.live.active ? "推理中" : "空闲"
                        ink: energyPage.live.active ? "#007a6d" : "#53718d"
                        color: energyPage.live.active ? "#e3f8f2" : "#eff3f8"
                    }
                }
                RowLayout {
                    Layout.fillHeight: true
                    ColumnLayout {
                        visible: energyPage.scope !== 2
                        Caption { text: energyPage.systemLabel }
                        Metric {
                            color: energyPage.cpuColor
                            font.pixelSize: win.compact ? 21 : 25
                            text: energyPage.watts(energyPage.meter.live?.systemW ?? energyPage.meter.live?.systemGpuW)
                        }
                    }
                    ColumnLayout {
                        visible: energyPage.scope !== 1
                        Caption { text: "推理进程 · 估算" }
                        Metric {
                            objectName: "modelWatts"
                            font.pixelSize: win.compact ? 21 : 25
                            text: energyPage.watts(energyPage.live.watts)
                            color: "#058c7d"
                        }
                    }
                }
                RowLayout {
                    visible: energyPage.scope !== 1
                    spacing: 18
                    Series {
                        ink: energyPage.cpuColor
                        name: "CPU   " + energyPage.watts(energyPage.live.cpuW)
                    }
                    Series {
                        ink: energyPage.gpuColor
                        name: "GPU   " + energyPage.watts(energyPage.live.gpuW)
                    }
                }
                Caption {
                    Layout.fillWidth: true
                    text: !energyPage.current ? "模型服务运行时自动采样" : energyPage.live.systemGpuW == null ? "等待 GPU 功率数据" : "整机 GPU  " + energyPage.watts(energyPage.live.systemGpuW) + "    ·    " + (energyPage.live.baselineW == null ? "空闲基线校准中" : "空闲基线  " + energyPage.watts(energyPage.live.baselineW))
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
                        text: (energyPage.scope === 1 ? energyPage.systemLabel : "推理") + (energyPage.current || !energyPage.session.seconds ? " · 本次用电" : " · 上次用电")
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    Caption {
                        text: energyPage.session.seconds ? "已采样 " + energyPage.duration(energyPage.session.seconds) : "等待记录"
                    }
                }
                RowLayout {
                    Layout.fillHeight: true
                    spacing: 14
                    Metric {
                        objectName: "sessionEnergy"
                        text: energyPage.amount(energyPage.session)
                        color: "#0879ee"
                    }
                    Caption {
                        visible: !!energyPage.session.seconds
                        text: !energyPage.priced ? energyPage.units(energyPage.session.wh || 0) : energyPage.cost(energyPage.session)
                    }
                }
                Caption {
                    text: "每百万 Token   " + win.electricity(energyPage.session.perMillion)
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
        Layout.preferredHeight: win.compact ? 94 : 110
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
                            text: ["今日", "本周", "本月", "今年"][period.index] + " · " + (energyPage.scope === 1 ? energyPage.systemLabel : "推理")
                        }
                        Item {
                            Layout.fillWidth: true
                        }
                        Caption {
                            visible: period.totals.pending || period.totals.partial > 0
                            font.pixelSize: 12
                            color: "#ae6d1d"
                            text: period.totals.pending ? "含待校准数据" : "部分时段采样不全"
                        }
                    }
                    Metric {
                        Layout.fillHeight: true
                        font.pixelSize: win.compact ? 21 : 24
                        text: energyPage.amount(period.totals)
                    }
                    Caption {
                        text: energyPage.scope === 0 ? energyPage.systemLabel + " " + energyPage.amount(energyPage.systemStats[period.modelData]) + (!energyPage.priced ? "" : " · " + energyPage.cost(energyPage.systemStats[period.modelData])) : !period.totals.seconds ? "暂无采样" : energyPage.units(period.totals.wh) + (!energyPage.priced ? "" : "    ·    " + energyPage.cost(period.totals))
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
                    text: (energyPage.scope === 1 ? energyPage.systemLabel : "推理") + " · 近 7 天用电"
                }
                Series {
                    ink: energyPage.cpuColor
                    name: energyPage.scope === 1 ? energyPage.systemLabel : "CPU"
                }
                Series {
                    ink: energyPage.gpuColor
                    visible: energyPage.scope !== 1
                    name: "GPU"
                }
                Item {
                    Layout.fillWidth: true
                }
                Caption {
                    text: energyPage.stats.since ? "自 " + energyPage.stats.since + " 起累计   " + energyPage.amount(energyPage.stats.all) : "暂无记录"
                }
            }
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredHeight: 138
                Repeater {
                    model: 3
                    Rectangle {
                        required property int index
                        width: parent.width
                        height: 1
                        y: Math.round(24 + (parent.height - 50) * index / 2)
                        color: "#edf2f7"
                    }
                }
                Row {
                    anchors.fill: parent
                    Repeater {
                        model: (energyPage.stats.bars || []).length
                        delegate: Item {
                            id: day
                            required property int index
                            readonly property var modelData: (energyPage.stats.bars || [])[index] || ({})
                            width: parent.width / 7
                            height: parent.height
                            readonly property real scaleWh: Math.max(0, height - 50) / Math.max(0.000001, energyPage.stats.peak || 0)
                            Rectangle {
                                id: bar
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.bottom: parent.bottom
                                anchors.bottomMargin: 25
                                width: Math.min(day.width * 0.40, 55)
                                height: day.modelData.wh > 0 ? Math.max(2, day.modelData.wh * day.scaleWh) : 0
                                color: energyPage.gpuColor
                                radius: 5
                                opacity: pointer.hovered ? 0.8 : 1
                                Behavior on height {
                                    NumberAnimation {
                                        duration: win.motion ? 280 : 0
                                        easing.type: Easing.OutCubic
                                    }
                                }
                                Rectangle {
                                    anchors.bottom: parent.bottom
                                    width: parent.width
                                    height: day.modelData.wh ? parent.height * day.modelData.cpuWh / day.modelData.wh : 0
                                    color: energyPage.cpuColor
                                    radius: Math.min(4, height / 2)
                                }
                            }
                            Caption {
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.bottom: bar.top
                                anchors.bottomMargin: 4
                                text: energyPage.amount(day.modelData)
                                font.pixelSize: 12
                                color: day.modelData.seconds ? "#253c56" : "#a3b2c6"
                            }
                            Caption {
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.bottom: parent.bottom
                                text: day.modelData.date
                                color: day.index === 6 ? "#0879ee" : "#63758e"
                            }
                            HoverHandler {
                                id: pointer
                            }
                            ToolTip.visible: pointer.hovered && day.modelData.seconds > 0
                            ToolTip.delay: 200
                            ToolTip.text: energyPage.scope === 1 ? energyPage.systemLabel + " " + energyPage.amount(day.modelData) + (energyPage.priced ? "\n预计电费   " + energyPage.cost(day.modelData) : "") : "CPU   " + win.electricity(day.modelData.cpuWh) + "\nGPU   " + win.electricity(day.modelData.gpuWh) + (energyPage.priced ? "\n预计电费   " + energyPage.cost(day.modelData) : "")
                        }
                    }
                }
            }
        }
    }
    Caption {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: (energyPage.session.pending ? "校准前暂计推理时的整机 GPU 用电。" : "") + "估算包含服务进程的 CPU 用电和推理时超出空闲基线的 GPU 用电。其他应用同时使用 GPU 可能使结果偏高。\n只统计已采样时段，每百万 Token 用电按预填充和解码计数增量折算。1 kWh = 1 度电。"
    }
}
