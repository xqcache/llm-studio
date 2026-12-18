import QtQuick
import QtQuick.Controls.Basic

ComboBox {
    id: choice
    font.pixelSize: 13
    leftPadding: 10
    rightPadding: 32
    hoverEnabled: true
    background: Rectangle {
        radius: 8
        color: choice.down ? win.colors.panel : choice.hovered ? win.colors.hover : win.colors.window
        border.color: choice.down || choice.activeFocus ? win.colors.focus : choice.hovered ? win.colors.strongBorder : win.colors.border
    }
    contentItem: LabelText {
        text: choice.displayText
        font: choice.font
        elide: Text.ElideMiddle
    }
    indicator: Glyph {
        glyph: "down"
        tint: choice.down ? "blue" : "grey"
        side: 15
        x: choice.width - 24
        anchors.verticalCenter: parent.verticalCenter
        rotation: choice.down ? 180 : 0
        Behavior on rotation {
            NumberAnimation {
                duration: win.motion ? 140 : 0
                easing.type: Easing.OutCubic
            }
        }
    }

    delegate: ItemDelegate {
        id: entry
        required property var modelData
        required property int index
        readonly property bool selected: index === choice.currentIndex
        objectName: choice.objectName + "Entry" + index
        width: ListView.view.width
        height: 32
        leftPadding: 9
        rightPadding: 9
        text: String(modelData)
        highlighted: choice.highlightedIndex === index
        hoverEnabled: true
        background: Rectangle {
            radius: 7
            color: entry.down ? win.colors.pressed : entry.selected ? win.colors.selected : entry.highlighted ? win.colors.hover : "transparent"
            border.color: entry.highlighted && choice.visualFocus ? win.colors.focus : "transparent"
        }
        contentItem: LabelText {
            text: entry.text
            color: entry.selected ? win.colors.accent : win.colors.text
            font.pixelSize: 13
            font.weight: entry.selected ? Font.Medium : Font.Normal
            elide: Text.ElideMiddle
            rightPadding: 22
            Glyph {
                visible: entry.selected
                glyph: "check"
                tint: "blue"
                side: 16
                anchors.verticalCenter: parent.verticalCenter
                anchors.right: parent.right
            }
        }
    }

    popup: Popup {
        popupType: Popup.Item
        y: choice.height + 4
        width: choice.width
        height: Math.min(implicitHeight, 294, choice.Window.height - topMargin - bottomMargin)
        margins: 8
        padding: 4
        background: Item {
            Rectangle {
                anchors.fill: parent
                anchors.leftMargin: -2
                anchors.rightMargin: -2
                anchors.topMargin: 1
                anchors.bottomMargin: -5
                radius: 13
                color: "#09172e55"
            }
            Rectangle {
                x: 0
                y: 3
                width: parent.width
                height: parent.height
                radius: 11
                color: "#10172e55"
            }
            Rectangle {
                objectName: choice.objectName + "Surface"
                anchors.fill: parent
                radius: 11
                color: win.colors.panel
                border.color: win.colors.border
            }
        }
        contentItem: ListView {
            implicitHeight: contentHeight
            clip: true
            spacing: 2
            model: choice.delegateModel
            currentIndex: choice.highlightedIndex
            highlightMoveDuration: 0
            boundsBehavior: Flickable.StopAtBounds
            ScrollIndicator.vertical: ScrollIndicator {
                visible: size < 1
                contentItem: Rectangle {
                    implicitWidth: 3
                    radius: 2
                    color: win.colors.strongBorder
                }
            }
        }
        enter: Transition {
            NumberAnimation {
                property: "opacity"
                from: 0
                to: 1
                duration: win.motion ? 110 : 0
                easing.type: Easing.OutCubic
            }
        }
    }
}
