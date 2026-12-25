import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import "../components"

ColumnLayout {
    id: gallery
    objectName: "imageGallery"
    readonly property var service: win.pictures
    property var selected: []
    readonly property var items: service.gallery.filter(m => (!star.checked || m.star) && [m.date, m.model.name, m.prompt].join(" ").toLowerCase().includes(search.text.trim().toLowerCase()))
    onItemsChanged: selected = selected.filter(k => items.some(m => m.id === k))
    FolderDialog {
        id: folder
        onAccepted: gallery.service.exportImages(gallery.selected, selectedFolder, clean.checked)
    }
    RowLayout {
        Field {
            id: search
            placeholderText: qsTr("按日期、模型、提示词搜索")
            Layout.fillWidth: true
        }
        StudioCheck {
            id: star
            text: qsTr("仅收藏")
        }
        Btn {
            text: qsTr("全选")
            onClicked: gallery.selected = gallery.items.map(m => m.id)
        }
        Btn {
            text: qsTr("图片生成")
            kind: "major"
            onClicked: win.imagePage(9)
        }
    }
    GridView {
        id: grid
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        cellWidth: width / Math.max(1, Math.floor(width / 265))
        cellHeight: 306
        ScrollBar.vertical: ScrollBar {}
        model: gallery.items
        PanelTitle {
            anchors.centerIn: parent
            visible: !grid.count
            text: qsTr("暂无匹配的图片")
        }
        delegate: Card {
            id: tile
            required property var modelData
            width: grid.cellWidth - 10
            height: grid.cellHeight - 10
            border.color: gallery.selected.includes(modelData.id) ? win.colors.accent : win.colors.border
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 12
                Image {
                    Layout.fillHeight: true
                    Layout.fillWidth: true
                    source: tile.modelData.url
                    sourceSize.width: 520
                    asynchronous: true
                    fillMode: Image.PreserveAspectFit
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            details.itemData = tile.modelData;
                            details.open();
                        }
                    }
                }
                LabelText {
                    text: tile.modelData.prompt
                    Layout.fillWidth: true
                }
                LabelText {
                    text: tile.modelData.date + " · " + tile.modelData.model.name
                    Layout.fillWidth: true
                    color: win.colors.muted
                    font.pixelSize: 12
                }
                RowLayout {
                    StudioCheck {
                        Accessible.name: qsTr("选择图片 ") + tile.modelData.date
                        checked: gallery.selected.includes(tile.modelData.id)
                        onClicked: gallery.selected = checked ? gallery.selected.concat([tile.modelData.id]) : gallery.selected.filter(k => k !== tile.modelData.id)
                    }
                    Btn {
                        text: tile.modelData.star ? "★" : "☆"
                        kind: "link"
                        onClicked: gallery.service.favorite(tile.modelData.id)
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    Btn {
                        text: qsTr("复用参数")
                        onClicked: {
                            win.imageDraft = tile.modelData;
                            win.imagePage(9);
                        }
                    }
                }
            }
        }
    }
    RowLayout {
        LabelText {
            Layout.fillWidth: true
            text: gallery.items.length + qsTr(" 张 · 已选 ") + gallery.selected.length
        }
        Btn {
            text: qsTr("取消选择")
            kind: "link"
            onClicked: gallery.selected = []
        }
        StudioCheck {
            id: clean
            text: qsTr("移除元数据")
            checked: true
        }
        Btn {
            text: qsTr("导出")
            enabled: !!gallery.selected.length
            onClicked: folder.open()
        }
        Btn {
            text: qsTr("删除")
            kind: "danger"
            enabled: !!gallery.selected.length
            onClicked: {
                const keys = gallery.selected;
                win.ask(qsTr("永久删除 ") + keys.length + qsTr(" 张图片？"), qsTr("图片文件和图库记录都将删除。"), qsTr("删除"), () => gallery.service.erase(keys));
            }
        }
    }
    Popup {
        id: details
        property var itemData: ({})
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: win.width - 80
        height: win.height - 80
        background: Card {}
        contentItem: ColumnLayout {
            Image {
                Layout.fillWidth: true
                Layout.fillHeight: true
                source: details.itemData.url || ""
                fillMode: Image.PreserveAspectFit
                asynchronous: true
            }
            LabelText {
                text: details.itemData.prompt || ""
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                maximumLineCount: 4
            }
            LabelText {
                property var m: details.itemData
                text: [m.model?.name, win.imageSize(m), win.imageDuration(m.seconds), m.steps + qsTr(" 步"), "CFG " + m.cfg, qsTr("种子 ") + m.seed].join("   ·   ")
                Layout.fillWidth: true
                color: win.colors.secondary
            }
            Btn {
                text: qsTr("关闭")
                onClicked: details.close()
            }
        }
    }
}
