import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "../components"
import "../dialogs"

Flickable {
    id: viewport
    contentWidth: width
    contentHeight: dash.height
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}
    ColumnLayout {
        id: dash
        width: viewport.width
        height: Math.max(viewport.height, (win.compact ? 543 : 612) + (services.visible ? services.implicitHeight + spacing : 0))
        readonly property string endpoint: win.activeInstance ? "http://127.0.0.1:" + win.activeInstance.port + "/v1" : studio.apiAddress
        CacheDialog {
            id: cacheDialog
        }
        spacing: win.gap
        property var m: studio.current
        property var metrics: studio.metrics
        function details() {
            const data = metrics;
            win.dialogText(qsTr("资源快照"), [qsTr("统一内存　") + studio.memory, qsTr("推理内存　") + win.pretty(data.memory), qsTr("活动 KV　") + win.pretty(data.kv), qsTr("纯内存上下文容量　") + (data.resident ? Math.floor(data.resident / 1024) + "K" : "—"), qsTr("SSD 缓存占用　") + win.pretty(data.disk), qsTr("近一天缓存写入　") + win.pretty(data.writes), qsTr("草稿接受率　") + (data.accepted != null ? (data.accepted * 100).toFixed(1) + "%" : "—"), qsTr("已完成请求　") + (data.requests ?? "—")].join("\n"));
        }
        Card {
            Layout.fillWidth: true
            Layout.preferredHeight: win.compact ? 105 : 121
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop {
                    position: .4
                    color: win.colors.panel
                }
                GradientStop {
                    position: 1
                    color: win.colors.selected
                }
            }
            Canvas {
                id: art
                height: parent.height + 24
                width: parent.width * .5
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                opacity: win.off ? 0.58 : 0.96
                onPaint: {
                    const c = getContext("2d");
                    c.reset();
                    c.scale(width / 500, height / 124);
                    const brush = c.createLinearGradient(0, 0, 500, 0);
                    brush.addColorStop(0, "#002586ff");
                    brush.addColorStop(.5, "#1f349fff");
                    brush.addColorStop(1, "#406e7eff");
                    c.strokeStyle = brush;
                    c.lineWidth = .85;
                    for (let i = 0; i < 20; i++) {
                        c.beginPath();
                        c.moveTo(0, 70 + i * 2);
                        c.bezierCurveTo(132, -57 + i * 6, 212, 188 - i * 4, 338, 66 + i * 1.6);
                        c.bezierCurveTo(414, -16 + i * 5, 471, -26 + i * 5, 530, 42 + i * 4);
                        c.stroke();
                    }
                }
                transform: Translate {
                    SequentialAnimation on y {
                        running: win.motion && !win.off
                        loops: Animation.Infinite
                        NumberAnimation {
                            to: 9
                            duration: win.ready ? 4400 : 1100
                            easing.type: Easing.InOutSine
                        }
                        NumberAnimation {
                            to: -6
                            duration: win.ready ? 4400 : 1100
                            easing.type: Easing.InOutSine
                        }
                    }
                }
            }
            RowLayout {
                anchors.fill: parent
                anchors.margins: 20
                spacing: 19
                Avatar {
                    side: win.compact ? 62 : 75
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 5
                    RowLayout {
                        LabelText {
                            font.pixelSize: win.width < 1150 ? 20 : 23
                            font.weight: Font.DemiBold
                            text: dash.m.family || qsTr("尚未添加模型")
                            Layout.maximumWidth: 310
                        }
                        Pill {
                            text: dash.m.quant || ""
                            visible: win.has
                        }
                        Pill {
                            visible: win.has && text !== ""
                            text: /abliterated/i.test(dash.m.repo) ? "Abliterated" : /uncensored/i.test(dash.m.repo) ? "Uncensored" : ""
                            color: win.colors.purpleBg
                            ink: win.colors.purple
                        }
                    }
                    LabelText {
                        Layout.fillWidth: true
                        font.pixelSize: 13
                        color: win.colors.muted
                        text: win.has ? (dash.m.repo || "").split("/")[0] + "　·　" + (win.engine.name || qsTr("未接入的工具")) + "　·　" + win.ui(studio.visionStatus) : qsTr("请先选择或添加模型")
                    }
                    RowLayout {
                        visible: win.has
                        spacing: 4
                        LabelText {
                            font.pixelSize: 13
                            color: win.colors.accent
                            text: win.activeInstance ? dash.endpoint : win.options?.hostResources ? win.ui(studio.detail) : win.off || win.ready ? dash.endpoint : win.ui(studio.detail)
                        }
                        Btn {
                            kind: "link"
                            glyph: win.off || win.ready ? "copy" : "right"
                            tip: win.off || win.ready ? qsTr("复制接口地址") : qsTr("查看日志")
                            implicitHeight: 18
                            onClicked: if (win.off || win.ready)
                                studio.copy(dash.endpoint)
                            else
                                win.page = 2
                        }
                    }
                }
                Btn {
                    text: win.has ? qsTr("切换模型") : qsTr("添加模型")
                    glyph: win.has ? "swap" : "plus"
                    kind: "soft"
                    enabled: win.canModify
                    onClicked: if (win.has)
                        picker.open()
                    else
                        win.page = 4
                }
            }
        }
        ServicePanel {
            id: services
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            Layout.maximumHeight: implicitHeight
            visible: studio.services.available || studio.services.instances.length > 0 || studio.services.gatewayPort > 0
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: win.gap
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: win.gap
                PowerStrip { Layout.fillWidth: true }
                Performance {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredHeight: 324
                }
                Card {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredHeight: 204
                    Loader {
                        anchors.fill: parent
                        anchors.margins: 20
                        active: !!win.options?.hostResources
                        sourceComponent: HostResources {}
                    }
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 20
                        spacing: 10
                        visible: !win.options?.hostResources
                        RowLayout {
                            PanelTitle {
                                text: qsTr("资源使用")
                                Layout.fillWidth: true
                            }
                            Btn {
                                text: qsTr("查看详情")
                                kind: "link"
                                glyph: "right"
                                onClicked: dash.details()
                            }
                        }
                        Meter {
                            label: qsTr("推理内存")
                            value: win.pretty(dash.metrics.memory) + "  /  " + (studio.profile.maxMemory || "—")
                            fraction: (dash.metrics.memory || 0) / 1073741824 / (parseInt(studio.profile.maxMemory) || 27)
                        }
                        Meter {
                            label: qsTr("活动 KV 页 · 约合上下文")
                            ink: win.colors.purple
                            value: (dash.metrics.pages != null ? (dash.metrics.pages / 32).toFixed(1) + "K" : "—") + "  /  " + (studio.profile.maxContext || "—")
                            fraction: (dash.metrics.pages || 0) / 32 / (parseInt(studio.profile.maxContext) || 512)
                        }
                        Meter {
                            label: qsTr("SSD 缓存")
                            action: win.options?.diskCache ? qsTr("缓存管理") : ""
                            onActivated: cacheDialog.open()
                            ink: win.colors.teal
                            value: win.pretty(dash.metrics.disk) + "  /  " + (dash.metrics.limit ? win.pretty(dash.metrics.limit) : qsTr("自动"))
                            fraction: (dash.metrics.disk || 0) / (dash.metrics.limit || 1)
                        }
                    }
                }
            }
            Card {
                Layout.preferredWidth: Math.max(310, dash.width * .35)
                Layout.fillHeight: true
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: win.compact ? 16 : 20
                    spacing: win.compact ? 7 : 11
                    RowLayout {
                        PanelTitle {
                            text: qsTr("常用参数")
                            Layout.fillWidth: true
                        }
                        Btn {
                            text: qsTr("全部设置")
                            kind: "link"
                            glyph: "right"
                            onClicked: win.page = 1
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 7
                        LabelText {
                            text: qsTr("上下文上限")
                        }
                        Segment {
                            enabled: !win.externalService
                            Layout.fillWidth: true
                            property var vals: ["128K", "256K", "512K"]
                            labels: ["128K", "256K", "512K", selected === 3 ? String(win.draft.maxContext || qsTr("自定义")) : qsTr("自定义")]
                            selected: vals.indexOf(win.draft.maxContext) < 0 ? 3 : vals.indexOf(win.draft.maxContext)
                            onPick: function (i) {
                                if (i === 3)
                                    custom.open();
                                else
                                    win.edit("maxContext", vals[i]);
                            }
                        }
                    }
                    ColumnLayout {
                        visible: win.options?.memoryBudget !== false
                        Layout.fillWidth: true
                        spacing: 3
                        RowLayout {
                            LabelText {
                                text: qsTr("内存预算")
                                Layout.fillWidth: true
                            }
                            LabelText {
                                text: parseInt(win.draft.maxMemory || "27G") + " GiB"
                                color: win.colors.accent
                                font.weight: Font.DemiBold
                            }
                        }
                        Slider {
                            id: mem
                            Layout.fillWidth: true
                            implicitHeight: 24
                            from: 8
                            to: 28
                            stepSize: 1
                            value: parseInt(win.draft.maxMemory || "27G")
                            onMoved: win.edit("maxMemory", Math.round(value) + "G")
                            background: Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                x: 8
                                width: parent.width - 16
                                height: 5
                                radius: 3
                                color: win.colors.track
                                Rectangle {
                                    width: parent.width * mem.position
                                    height: 5
                                    radius: 3
                                    color: win.colors.blueSeries
                                }
                            }
                            handle: Rectangle {
                                width: 18
                                height: 18
                                radius: 9
                                x: mem.visualPosition * (parent.width - 18)
                                anchors.verticalCenter: parent.verticalCenter
                                color: win.colors.panel
                                border.color: win.colors.strongBorder
                            }
                        }
                    }
                    Rule {}
                    Repeater {
                        model: win.options ? win.options.quickFields : []
                        OptionField {
                            required property string modelData
                            objectName: "quick_" + modelData
                            key: modelData
                        }
                    }
                    Rule {}
                    OptionField {
                        key: "persistentCache"
                        visible: !!win.options?.table.persistentCache
                    }
                    ApplyBar {}
                }
            }
        }
        Popup {
            id: picker
            parent: Overlay.overlay
            anchors.centerIn: parent
            modal: true
            padding: 22
            width: 490
            background: Card {}
            contentItem: ColumnLayout {
                spacing: 12
                RowLayout {
                    PanelTitle {
                        text: qsTr("切换模型")
                        Layout.fillWidth: true
                    }
                    Btn {
                        glyph: "close"
                        kind: "icon"
                        onClicked: picker.close()
                    }
                }
                ListView {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(385, library.models.length * 65)
                    clip: true
                    model: library.models
                    delegate: ItemDelegate {
                        required property var modelData
                        width: ListView.view.width
                        height: 64
                        contentItem: RowLayout {
                            Avatar {
                                side: 40
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                LabelText {
                                    text: modelData.family + " · " + modelData.quant
                                    font.weight: Font.Medium
                                }
                                LabelText {
                                    font.pixelSize: 12
                                    color: win.colors.muted
                                    Layout.fillWidth: true
                                    text: modelData.repo
                                }
                            }
                            Glyph {
                                visible: modelData.id === dash.m.id
                                glyph: "check"
                                tint: "blue"
                            }
                        }
                        onClicked: {
                            picker.close();
                            win.switchTo(modelData);
                        }
                    }
                }
                Rule {}
                Btn {
                    text: qsTr("添加模型")
                    glyph: "plus"
                    kind: "link"
                    onClicked: {
                        picker.close();
                        win.page = 4;
                    }
                }
            }
        }
        Popup {
            id: custom
            parent: Overlay.overlay
            anchors.centerIn: parent
            modal: true
            width: 350
            padding: 22
            background: Card {}
            onOpened: {
                customValue.text = parseInt(win.draft.maxContext);
                customValue.selectAll();
                customValue.forceActiveFocus();
            }
            contentItem: ColumnLayout {
                spacing: 14
                PanelTitle {
                    text: qsTr("自定义上下文 (K)")
                }
                Field {
                    id: customValue
                    Layout.fillWidth: true
                    placeholderText: validator.bottom + " – " + validator.top
                    validator: IntValidator {
                        bottom: win.options?.minContextK || 1
                        top: win.options?.maxContextK || 1024
                    }
                }
                Btn {
                    Layout.alignment: Qt.AlignRight
                    text: qsTr("确定")
                    kind: "major"
                    enabled: customValue.acceptableInput
                    onClicked: {
                        win.edit("maxContext", parseInt(customValue.text) + "K");
                        custom.close();
                    }
                }
            }
        }
    }
}
