import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "../components"

Popup {
    id: box
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 466
    padding: 24
    modal: true
    focus: true
    objectName: "tariffDialog"
    property bool timed
    readonly property var times: Array.from({ length: 96 }, (_, i) =>
        String(Math.floor(i / 4)).padStart(2, "0") + ":" + String(i % 4 * 15).padStart(2, "0"))
    function edit(rates, price) {
        timed = !!rates.enabled;
        flat.text = price == null ? "" : String(price);
        peak.text = rates.peak == null ? "" : String(rates.peak);
        valley.text = rates.valley == null ? "" : String(rates.valley);
        start.currentIndex = rates.start ?? 88;
        end.currentIndex = rates.end ?? 32;
        open();
    }
    background: Card { radius: 17 }
    Overlay.modal: Rectangle { color: win.colors.overlay }
    enter: Transition {
        NumberAnimation { property: "scale"; from: 0.96; to: 1; duration: win.motion ? 165 : 0; easing.type: Easing.OutCubic }
    }
    component Rate: Field {
        Layout.fillWidth: true
        placeholderText: qsTr("元 / 度")
        validator: DoubleValidator {
            bottom: 0
            top: 10000
            decimals: 5
            locale: "C"
            notation: DoubleValidator.StandardNotation
        }
    }
    contentItem: ColumnLayout {
        spacing: 18
        RowLayout {
            PanelTitle { text: qsTr("电价设置"); font.pixelSize: 18; Layout.fillWidth: true }
            Segment {
                Layout.preferredWidth: 200
                labels: [qsTr("统一电价"), qsTr("峰谷电价")]
                selected: box.timed ? 1 : 0
                onPick: index => box.timed = index === 1
            }
        }
        RowLayout {
            visible: !box.timed
            LabelText { text: qsTr("统一电价") }
            Rate { id: flat; objectName: "energyPrice"; Accessible.name: qsTr("每度电价（元）") }
            LabelText { text: qsTr("元 / 度") }
        }
        GridLayout {
            visible: box.timed
            Layout.fillWidth: true
            columns: 2
            columnSpacing: 16
            rowSpacing: 9
            LabelText { text: qsTr("峰时电价（元 / 度）") }
            LabelText { text: qsTr("谷时电价（元 / 度）") }
            Rate { id: peak; objectName: "peakPrice"; Accessible.name: qsTr("峰时电价") }
            Rate { id: valley; objectName: "valleyPrice"; Accessible.name: qsTr("谷时电价") }
            LabelText { text: qsTr("谷时开始"); Layout.topMargin: 8 }
            LabelText { text: qsTr("谷时结束"); Layout.topMargin: 8 }
            ChoiceBox {
                id: start
                Accessible.name: qsTr("谷时开始")
                Layout.fillWidth: true
                Layout.preferredHeight: 34
                model: box.times
            }
            ChoiceBox {
                id: end
                Accessible.name: qsTr("谷时结束")
                Layout.fillWidth: true
                Layout.preferredHeight: 34
                model: box.times
            }
        }
        LabelText {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            lineHeight: 1.4
            color: box.timed && start.currentIndex === end.currentIndex ? win.colors.danger : win.colors.secondary
            font.pixelSize: 13
            text: !box.timed ? qsTr("全天按同一单价估算电费，保存后用于所有统计时段。")
                  : start.currentIndex === end.currentIndex ? qsTr("谷时开始和结束时间不能相同。")
                  : qsTr("每天 ") + start.currentText + qsTr(" 至 ") + (start.currentIndex > end.currentIndex ? qsTr("次日 ") : "")
                    + end.currentText + qsTr(" 按谷价，其余时段按峰价。按本机时间和当前设置估算，缺少分时记录时仅显示电量。")
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            Btn { objectName: "cancelTariff"; text: qsTr("取消"); onClicked: box.close() }
            Btn {
                objectName: "saveTariff"
                text: qsTr("保存")
                kind: "major"
                enabled: !box.timed ? flat.acceptableInput : (peak.acceptableInput && valley.acceptableInput && start.currentIndex !== end.currentIndex)
                onClicked: {
                    if (studio.setTariff(box.timed, Number(flat.text), Number(peak.text), Number(valley.text), start.currentIndex, end.currentIndex))
                        box.close();
                }
            }
        }
    }
}
