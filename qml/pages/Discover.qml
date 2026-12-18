import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import "../components"

ColumnLayout {
    id: browse
    spacing: win.gap
    function search() {
        let s = term.text.trim();
        if (/^([a-zA-Z0-9_.-]+)\/[a-zA-Z0-9_.-]+$/.test(s))
            library.inspect(s);
        else
            library.search(s || "GGUF");
    }
    RowLayout {
        Field {
            id: term
            objectName: "search"
            placeholderText: "输入模型名称或完整的 作者/仓库"
            Layout.fillWidth: true
            onAccepted: browse.search()
        }
        Btn {
            text: "搜索"
            kind: "major"
            glyph: "search"
            enabled: !library.busy
            onClicked: browse.search()
        }
    }
    RowLayout {
        SourceSwitch {}
        Item {
            Layout.fillWidth: true
        }
        LabelText {
            Layout.maximumWidth: 420
            color: "#647892"
            text: library.notice || "HF Mirror  ·  GGUF"
            font.pixelSize: 13
        }
    }
    GridView {
        id: results
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        cellWidth: width / 2
        cellHeight: 174
        model: library.results
        ScrollBar.vertical: ScrollBar {}
        delegate: Item {
            id: repo
            required property var modelData
            required property int index
            width: results.cellWidth
            height: results.cellHeight
            Card {
                anchors.fill: parent
                anchors.rightMargin: repo.index % 2 === 0 ? 8 : 1
                anchors.leftMargin: repo.index % 2 === 0 ? 0 : 8
                anchors.bottomMargin: 15
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 18
                    spacing: 9
                    RowLayout {
                        Avatar {
                            side: 43
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            PanelTitle {
                                Layout.fillWidth: true
                                text: repo.modelData.family || repo.modelData.repo.split("/").pop()
                            }
                            LabelText {
                                Layout.fillWidth: true
                                text: repo.modelData.repo
                                color: "#657790"
                                font.pixelSize: 12
                                elide: Text.ElideMiddle
                            }
                        }
                    }
                    RowLayout {
                        Pill {
                            text: "GGUF"
                            color: "#edf2fa"
                            ink: "#62718a"
                        }
                        Pill {
                            text: library.models.some(m => m.repo === repo.modelData.repo) ? "已安装" : "可选版本"
                        }
                        LabelText {
                            Layout.fillWidth: true
                            text: "下载  " + Number(repo.modelData.downloads).toLocaleString(Qt.locale("zh_CN"), "f", 0)
                            color: "#79899e"
                            horizontalAlignment: Text.AlignRight
                            font.pixelSize: 12
                        }
                    }
                    Rule {}
                    RowLayout {
                        LabelText {
                            Layout.fillWidth: true
                            color: "#70809a"
                            text: "选择权重与可选组件"
                            font.pixelSize: 12
                        }
                        Btn {
                            text: "选择版本"
                            kind: "soft"
                            glyph: "plus"
                            enabled: !library.busy
                            onClicked: library.inspect(repo.modelData.repo)
                        }
                    }
                }
            }
        }
        Column {
            anchors.centerIn: parent
            visible: !results.count
            spacing: 16
            Glyph {
                glyph: "search"
                side: 38
                tint: "blue"
                anchors.horizontalCenter: parent.horizontalCenter
            }
            PanelTitle {
                text: library.busy ? "正在查询 HF Mirror…" : "搜索要安装的 GGUF 模型"
                anchors.horizontalCenter: parent.horizontalCenter
            }
            Btn {
                anchors.horizontalCenter: parent.horizontalCenter
                text: "浏览热门模型"
                kind: "link"
                enabled: !library.busy
                onClicked: library.search("GGUF")
            }
        }
    }
    Connections {
        target: library
        function onShowVariants() {
            variants.selectVersion(0);
            quants.positionViewAtBeginning();
            variants.open();
        }
    }
    Popup {
        id: variants
        objectName: "modelVariants"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: 520
        padding: 22
        property int selected: 0
        property var entry: library.variants[selected] || ({})
        property bool vision: true
        property int projector: 0
        property bool draft: false
        readonly property var projections: entry.projectors || []
        readonly property bool offerDraft: !win.windows && !!entry.draft
        function selectVersion(i) {
            selected = i;
            projector = 0;
            vision = !!entry.image;
            draft = false;
        }
        background: Card {}
        contentItem: ColumnLayout {
            spacing: 13
            RowLayout {
                PanelTitle {
                    Layout.fillWidth: true
                    text: "选择量化版本"
                }
                Btn {
                    kind: "icon"
                    glyph: "close"
                    onClicked: variants.close()
                }
            }
            LabelText {
                text: variants.entry.repo || ""
                Layout.fillWidth: true
                font.pixelSize: 13
                color: "#6d7d91"
                elide: Text.ElideMiddle
            }
            ListView {
                id: quants
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(variants.offerDraft ? 186 : 230, count * 48)
                clip: true
                model: library.variants
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    id: variant
                    required property var modelData
                    required property int index
                    width: quants.width
                    height: 47
                    highlighted: index === variants.selected
                    background: Rectangle {
                        color: variant.highlighted ? "#edf5ff" : variant.hovered ? "#f4f8fe" : "white"
                        radius: 9
                    }
                    contentItem: RowLayout {
                        Glyph {
                            glyph: variant.highlighted ? "check" : "cube"
                            tint: variant.highlighted ? "blue" : "grey"
                        }
                        LabelText {
                            Layout.fillWidth: true
                            text: variant.modelData.quant
                            font.weight: Font.Medium
                        }
                        Pill {
                            visible: !!variant.modelData.installed
                            text: "已安装"
                        }
                        LabelText {
                            font.pixelSize: 13
                            text: variant.modelData.parts + " 个分片　" + win.pretty(variant.modelData.bytes)
                        }
                    }
                    onClicked: {
                        variants.selectVersion(index);
                    }
                }
            }
            Option {
                Layout.fillWidth: true
                objectName: "downloadVision"
                enabled: !!variants.entry.image
                label: "附带视觉投影"
                toggle: true
                value: variants.vision
                onEdited: function (v) {
                    variants.vision = v;
                }
            }
            ChoiceBox {
                Layout.fillWidth: true
                Layout.preferredHeight: 31
                visible: variants.vision && variants.projections.length > 0
                model: variants.projections.map(f => f.path.split("/").slice(2).join("/"))
                currentIndex: variants.projector
                onActivated: i => variants.projector = i
            }
            Option {
                Layout.fillWidth: true
                visible: variants.offerDraft
                label: "附带 Splash 草稿模型（DFlash2）"
                toggle: true
                value: variants.draft
                onEdited: v => variants.draft = v
            }
            LabelText {
                Layout.fillWidth: true
                text: "保存到  " + studio.settings.models + "/" + (variants.entry.repo || "")
                font.pixelSize: 12
                elide: Text.ElideMiddle
            }
            Hint {
                text: transfer.status.id ? "请先完成下载管理中的任务。" : variants.draft ? "草稿模型优先复用，额外下载量另计。" : "下载后校验 SHA-256。运行前请确认推理工具支持所选模型。"
            }
            RowLayout {
                LabelText {
                    Layout.fillWidth: true
                    text: "所选文件　" + win.pretty((variants.entry.files || []).filter(f => f.role === "weight").reduce((n, x) => n + Number(x.size), 0) + (variants.vision ? Number(variants.projections[variants.projector]?.size || 0) : 0))
                    font.pixelSize: 13
                }
                Btn {
                    text: variants.entry.installed ? "已安装" : "开始下载"
                    glyph: "download"
                    kind: "major"
                    objectName: "startDownload"
                    enabled: !!variants.entry.id && !variants.entry.installed && !transfer.status.id && !library.busy
                    onClicked: {
                        library.install(variants.selected, variants.vision, variants.projector, variants.draft);
                        variants.close();
                        win.page = 5;
                    }
                }
            }
        }
    }
}
