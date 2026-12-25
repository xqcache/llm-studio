import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "../components"

Popup {
    id: sheet
    objectName: "cacheDialog"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 684
    padding: 23
    modal: true
    background: Card {
        radius: 18
    }
    Overlay.modal: Rectangle {
        color: win.colors.overlay
    }
    readonly property var info: win.off ? studio.cacheFiles : win.ready ? studio.metrics : ({})
    readonly property real total: info.disk || 0
    readonly property real limit: info.limit || 0
    readonly property real scaleBytes: Math.max(1, total, limit)
    readonly property string folder: studio.settings.cache || ""
    readonly property bool hasRequests: info.promptTokens > 0
    onAboutToShow: {
        wasOff = win.off;
        if (win.off)
            studio.inspectCache();
    }
    Connections {
        target: studio
        function onStateChanged() {
            if (sheet.visible && win.off && !studio.changing && !studio.cacheFiles.busy && !sheet.wasOff)
                studio.inspectCache();
            sheet.wasOff = win.off;
        }
    }
    property bool wasOff: true
    function confirmClear() {
        const token = info.token;
        win.ask(qsTr("清理持久化缓存"), qsTr("将删除此目录下 ") + info.groups + qsTr(" 组推理缓存，可能涉及多个模型，预计释放 ") + win.pretty(info.allocated) + "。\n" + folder + qsTr("\n\n模型文件、配置和用量记录会保留。下次使用时需要重新计算上下文。"), qsTr("确认删除"), function () {
            studio.clearCache(token);
        });
    }
    component Caption: LabelText {
        color: win.colors.muted
        font.pixelSize: 13
    }
    component Fact: RowLayout {
        property string name
        property string result
        property color dot: "transparent"
        Layout.fillWidth: true
        spacing: 7
        Rectangle {
            width: 9
            height: 9
            radius: 3
            color: parent.dot
            visible: color.a > 0
        }
        Caption {
            text: parent.name
            Layout.fillWidth: true
        }
        LabelText {
            text: parent.result
            font.weight: Font.Medium
            font.pixelSize: 13
        }
    }
    component Stat: Rectangle {
        property string title
        property string result
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        implicitHeight: 72
        radius: 11
        color: win.colors.subtle
        Column {
            x: 14
            anchors.verticalCenter: parent.verticalCenter
            spacing: 5
            Caption {
                text: parent.parent.title
            }
            PanelTitle {
                text: parent.parent.result
                font.pixelSize: 20
                color: win.colors.accent
            }
        }
    }
    contentItem: ColumnLayout {
        spacing: 14
        RowLayout {
            PanelTitle {
                text: qsTr("SSD 缓存管理")
                font.pixelSize: 19
            }
            Pill {
                text: win.ready ? qsTr("当前服务") : win.off ? qsTr("本地持久化文件") : qsTr("等待服务就绪")
            }
            Item {
                Layout.fillWidth: true
            }
            Btn {
                text: qsTr("缓存设置")
                objectName: "cacheSettings"
                kind: "link"
                glyph: "tune"
                onClicked: {
                    sheet.close();
                    win.page = 1;
                }
            }
            Btn {
                glyph: "close"
                kind: "icon"
                tip: qsTr("关闭")
                onClicked: sheet.close()
            }
        }
        RowLayout {
            spacing: 30
            Item {
                Layout.preferredWidth: 168
                Layout.preferredHeight: 158
                Canvas {
                    id: chart
                    anchors.centerIn: parent
                    width: 156
                    height: 156
                    property real kv: (sheet.info.diskKv || 0) / sheet.scaleBytes
                    property real snapshots: (sheet.info.diskState || 0) / sheet.scaleBytes
                    onKvChanged: requestPaint()
                    onSnapshotsChanged: requestPaint()
                    readonly property bool darkMode: win.darkMode
                    onDarkModeChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d");
                        ctx.clearRect(0, 0, width, height);
                        ctx.lineWidth = 13;
                        let angle = -Math.PI / 2;
                        function arc(part, ink) {
                            if (part <= 0)
                                return;
                            const end = angle + part * 2 * Math.PI;
                            ctx.beginPath();
                            ctx.strokeStyle = ink;
                            ctx.arc(width / 2, height / 2, 68, angle, end);
                            ctx.stroke();
                            angle = end;
                        }
                        arc(1, win.colors.track);
                        arc(kv, win.colors.blueSeries);
                        arc(snapshots, win.colors.greenSeries);
                    }
                }
                Column {
                    anchors.centerIn: parent
                    spacing: 4
                    PanelTitle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        font.pixelSize: sheet.limit ? 25 : 17
                        text: sheet.limit ? Math.round(sheet.total * 100 / sheet.limit) + "%" : win.pretty(sheet.info.disk)
                    }
                    Caption {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: sheet.limit ? qsTr("已使用") : qsTr("文件总量")
                    }
                }
            }
            ColumnLayout {
                spacing: 10
                Layout.fillWidth: true
                Fact {
                    name: qsTr("缓存占用")
                    result: win.pretty(sheet.info.disk) + (sheet.limit ? "  /  " + win.pretty(sheet.limit) : "")
                }
                Fact {
                    name: qsTr("KV 缓存")
                    dot: win.colors.blueSeries
                    result: win.pretty(sheet.info.diskKv)
                }
                Fact {
                    name: qsTr("状态快照")
                    dot: win.colors.greenSeries
                    result: win.pretty(sheet.info.diskState)
                }
                Fact {
                    name: qsTr("剩余配额")
                    dot: win.colors.strongBorder
                    result: sheet.limit ? win.pretty(Math.max(0, sheet.limit - sheet.total)) : "—"
                }
                Fact {
                    name: qsTr("磁盘可用空间")
                    result: win.pretty(sheet.info.available)
                }
            }
        }
        Rule {}
        RowLayout {
            PanelTitle {
                text: qsTr("缓存收益")
            }
            Item {
                Layout.fillWidth: true
            }
            Caption {
                text: qsTr("本次服务累计，SSD 复用已计入总复用量")
            }
        }
        RowLayout {
            spacing: 10
            Stat {
                title: qsTr("Token 命中率")
                result: sheet.hasRequests && sheet.info.hitRate != null ? (sheet.info.hitRate * 100).toFixed(2) + "%" : "—"
            }
            Stat {
                title: qsTr("复用 Token")
                result: sheet.hasRequests && sheet.info.reused != null ? win.shortCount(sheet.info.reused) : "—"
            }
            Stat {
                title: qsTr("从 SSD 恢复的 Token")
                result: sheet.hasRequests && sheet.info.diskReused != null ? win.shortCount(sheet.info.diskReused) : "—"
            }
        }
        RowLayout {
            spacing: 22
            Fact {
                name: qsTr("近一小时写入")
                result: win.pretty(sheet.info.hourWrites)
            }
            Fact {
                name: qsTr("近一天写入")
                result: win.pretty(sheet.info.writes)
            }
            Fact {
                name: qsTr("每日上限")
                result: sheet.info.writeBudget === 0 ? qsTr("不限") : win.pretty(sheet.info.writeBudget)
            }
        }
        Rule {}
        RowLayout {
            Caption {
                text: qsTr("持久化目录")
            }
            LabelText {
                text: sheet.folder
                elide: Text.ElideMiddle
                Layout.fillWidth: true
                font.pixelSize: 13
            }
            Btn {
                kind: "link"
                text: qsTr("在 Finder 中打开")
                glyph: "folder"
                enabled: !!sheet.folder
                onClicked: studio.reveal("cache")
            }
        }
        RowLayout {
            Caption {
                color: sheet.info.error ? win.colors.danger : win.colors.muted
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                maximumLineCount: 2
                text: !win.off ? (sheet.info.gated && sheet.info.gated !== "no" ? qsTr("写入已受限。") : "") + qsTr("停止服务后可清理持久化缓存。") : sheet.info.error || (sheet.info.busy ? qsTr("正在核实缓存文件…") : sheet.info.groups ? qsTr("预计释放 ") + win.pretty(sheet.info.allocated) + qsTr("，包括此目录中所有模型的缓存。") : qsTr("没有可清理的持久化缓存"))
            }
            Btn {
                text: qsTr("刷新")
                visible: win.off
                enabled: !sheet.info.busy
                kind: "link"
                onClicked: studio.inspectCache()
            }
            Btn {
                text: qsTr("清理缓存")
                objectName: "clearDiskCache"
                kind: "danger"
                enabled: win.off && win.canModify && !!sheet.info.groups && !!sheet.info.token && sheet.info.path === sheet.folder
                onClicked: sheet.confirmClear()
            }
        }
    }
    enter: Transition {
        NumberAnimation {
            property: "scale"
            from: 0.97
            to: 1
            duration: win.motion ? 155 : 0
            easing.type: Easing.OutCubic
        }
    }
}
