import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ColumnLayout {
    id: table
    required property var entries
    required property int chosen
    required property int recommended
    required property bool compact
    signal pick(int index)
    spacing: 4
    Layout.fillWidth: true

    // Shared by the fixed header and every delegate, including unmarked weights.
    readonly property var features: [
        { key: "regular", label: qsTr("Regular（常规版）"), width: 112 },
        { key: "mtp", label: qsTr("MTP（多 Token 预测）"), width: 144 },
        { key: "plusiq", label: qsTr("plusIQ（增强推理）"), width: 126 },
        { key: "tools", label: qsTr("Tools（工具调用增强）"), width: 148 }
    ]
    readonly property int featureWidth: features.reduce((n, f) => n + f.width, 0)
    readonly property int sizeWidth: 103
    readonly property int titleWidth: Math.max(0, width - featureWidth - sizeWidth - 14)
    function filename(entry) {
        const path = entry?.files?.find(f => f.role === "weight")?.path || ""
        return path.startsWith(entry?.repo + "/") ? path.slice(entry.repo.length + 1) : path
    }
    function reveal(index) {
        if (index === 0) list.positionViewAtBeginning()
        else list.positionViewAtIndex(index, ListView.Contain)
    }
    component Heading: LabelText {
        height: 30
        font.pixelSize: 12
        color: win.colors.secondary
        horizontalAlignment: Text.AlignHCenter
    }
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: 30
        color: win.colors.window
        radius: 7
        Row {
            Heading {
                width: table.titleWidth
                leftPadding: 12
                horizontalAlignment: Text.AlignLeft
                text: qsTr("Quantization（量化版本）")
            }
            Repeater {
                model: table.features
                delegate: Heading {
                    required property var modelData
                    width: modelData.width
                    text: modelData.label
                }
            }
            Heading { text: qsTr("Size（大小）"); width: table.sizeWidth; horizontalAlignment: Text.AlignRight }
        }
    }
    ListView {
        id: list
        objectName: "quantizationRows"
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(table.compact ? 194 : 240, count * 48)
        clip: true
        model: table.entries
        ScrollBar.vertical: ScrollBar {}
        delegate: ItemDelegate {
            id: variant
            required property var modelData
            required property int index
            readonly property var flags: Array.from(modelData.editionFlags || [])
            readonly property string file: table.filename(modelData)
            objectName: "quantizationRow" + index
            Accessible.name: [modelData.quant, modelData.editionLabel || "", modelData.installed ? qsTr("已下载") : modelData.localStatus || ""].concat(
                                  table.features.filter(f => flags.includes(f.key)).map(f => f.label)).join(" ")
            width: list.width
            height: 48
            padding: 0
            hoverEnabled: true
            highlighted: index === table.chosen
            ToolTip.visible: hovered && !!file
            ToolTip.delay: 500
            ToolTip.text: file
            background: Rectangle {
                color: variant.highlighted ? win.colors.selected : variant.hovered ? win.colors.hover : win.colors.panel
                border.color: variant.visualFocus ? win.colors.focus : "transparent"
                radius: 8
            }
            contentItem: Row {
                Item {
                    width: table.titleWidth
                    height: variant.height
                    Rectangle {
                        x: 10
                        anchors.verticalCenter: parent.verticalCenter
                        width: 15
                        height: width
                        radius: width / 2
                        color: win.colors.panel
                        border.color: variant.highlighted ? win.colors.primary : win.colors.strongBorder
                        border.width: variant.highlighted ? 4 : 1
                    }
                    Column {
                        anchors.left: parent.left
                        anchors.leftMargin: 34
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 1
                        RowLayout {
                            width: parent.width
                            spacing: 5
                            LabelText {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: variant.modelData.quant
                                font.weight: Font.Medium
                            }
                            Pill { visible: variant.index === table.recommended; text: qsTr("AI推荐") }
                            Pill {
                                objectName: "downloadBadge" + variant.index
                                visible: !!variant.modelData.installed || !!variant.modelData.localStatus
                                text: variant.modelData.installed ? qsTr("已下载") : win.ui(variant.modelData.localStatus)
                                ink: variant.modelData.installed ? win.colors.positive : win.colors.warning
                                color: variant.modelData.installed ? win.colors.positiveBg : win.colors.warningBg
                            }
                        }
                        LabelText {
                            width: parent.width
                            visible: !!text
                            text: win.ui(variant.modelData.editionLabel) || ""
                            font.pixelSize: 12
                            color: win.colors.secondary
                            elide: Text.ElideMiddle
                        }
                    }
                }
                Repeater {
                    model: table.features
                    delegate: LabelText {
                        required property var modelData
                        readonly property bool marked: variant.flags.includes(modelData.key)
                        objectName: "edition_" + modelData.key + "_" + variant.index
                        width: modelData.width
                        height: variant.height
                        horizontalAlignment: Text.AlignHCenter
                        text: marked ? "✓" : "—"
                        font.pixelSize: marked ? 19 : 13
                        font.weight: marked ? Font.Bold : Font.Normal
                        color: marked ? win.colors.positive : win.colors.strongBorder
                    }
                }
                Column {
                    width: table.sizeWidth
                    anchors.verticalCenter: parent.verticalCenter
                    LabelText {
                        width: parent.width
                        horizontalAlignment: Text.AlignRight
                        font.pixelSize: 13
                        text: win.pretty(variant.modelData.bytes)
                    }
                    LabelText {
                        width: parent.width
                        horizontalAlignment: Text.AlignRight
                        font.pixelSize: 12
                        color: win.colors.muted
                        text: variant.modelData.parts + qsTr(" 个分片")
                    }
                }
            }
            onClicked: table.pick(index)
        }
    }
    LabelText {
        Layout.fillWidth: true
        id: fileLabel
        objectName: "selectedWeightFile"
        text: table.filename(table.entries[table.chosen])
        visible: !!text
        color: win.colors.secondary
        font.pixelSize: 12
        elide: Text.ElideMiddle
        HoverHandler { id: filenameHover }
        ToolTip.visible: filenameHover.hovered && truncated
        ToolTip.text: fileLabel.text
    }
    LabelText {
        Layout.fillWidth: true
        font.pixelSize: 12
        color: win.colors.muted
        text: qsTr("按权重文件名标记，— 表示未确认。MTP 加速需推理工具支持并启用。")
    }
}
