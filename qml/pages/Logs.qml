import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import "../components"

Card {
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 20
        spacing: 15
        RowLayout {
            ChoiceBox {
                visible: studio.services.instances.length > 0
                Layout.preferredWidth: 185
                model: [qsTr("当前模型")].concat(studio.services.instances.map(m => m.engine + " · :" + m.port))
                currentIndex: 1 + studio.services.instances.findIndex(m => m.generation === win.logToken)
                onActivated: index => win.logToken = index ? studio.services.instances[index - 1].generation : ""
            }
            Field {
                id: query
                placeholderText: qsTr("搜索运行日志")
                Layout.fillWidth: true
            }
            Option {
                id: filter
                objectName: "logFilter"
                label: ""
                values: [qsTr("全部级别"), qsTr("警告与错误")]
                value: values[studio.viewSettings.logWarningsOnly ? 1 : 0]
                onEdited: function (v) {
                    studio.setViewOption("logWarningsOnly", v === values[1]);
                }
            }
            Option {
                id: follow
                objectName: "followLogs"
                label: qsTr("跟随滚动")
                toggle: true
                value: studio.viewSettings.followLogs !== false
                onEdited: function (v) {
                    studio.setViewOption("followLogs", v);
                }
            }
            Btn {
                text: qsTr("日志目录")
                glyph: "folder"
                onClicked: studio.reveal("logs")
            }
        }
        Rule {}
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 10
            model: {
                let stamp = studio.log;
                return studio.lines(query.text, filter.value);
            }
            onCountChanged: if (follow.value)
                Qt.callLater(positionViewAtEnd)
            ScrollBar.vertical: ScrollBar {}
            delegate: LabelText {
                required property string modelData
                width: list.width - 18
                text: modelData
                font.family: "Menlo"
                font.pixelSize: 12
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                color: /failed|error|warn|waiting/i.test(text) ? win.colors.warning : win.colors.secondary
            }
            LabelText {
                visible: list.count === 0
                anchors.centerIn: parent
                text: studio.log ? qsTr("没有匹配的日志") : qsTr("启动服务后会在这里显示日志")
                color: win.colors.muted
            }
        }
        Rule {}
        RowLayout {
            LabelText {
                Layout.fillWidth: true
                color: win.colors.muted
                text: list.count + qsTr(" 行 · 最近 1000 行")
            }
            Btn {
                text: qsTr("复制可见日志")
                glyph: "copy"
                enabled: list.count > 0
                onClicked: studio.copy(list.model.join("\n"))
            }
        }
    }
}
