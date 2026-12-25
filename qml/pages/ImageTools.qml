import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import "../components"

ColumnLayout {
    id: tools
    objectName: "imageTools"
    readonly property var service: win.pictures
    readonly property var selected: service.profiles.find(m => m.id === service.settings.selected)
    readonly property var openInstaller: function () {
        const i = service.engines.findIndex(e => !e.installed);
        installer.show(Math.max(0, i));
    }
    Component.onCompleted: {
        if (!win.imageToolToInstall) return;
        const row = service.engines.findIndex(e => e.id === win.imageToolToInstall && !e.installed);
        win.imageToolToInstall = "";
        if (row >= 0) installer.show(row);
    }
    readonly property bool canMatch: service.engines.length > 0
    function matchAI() {
        const r = studio.matchTool(true, service.engines)
        if (!r.ok) return win.dialogText(qsTr("AI推荐"), win.ui(r.reason))
        const title = qsTr("AI推荐 · ") + r.name
        const detail = platform(service.engines[r.row]) + " · " + r.side + " × " + r.side + "\n" + win.ui(r.reason)
        if (service.installation || service.active)
            return win.dialogText(title, detail + qsTr("\n请在当前任务结束后应用。"))
        const ready = r.profile && selected?.engine === r.id
        const action = !r.installed ? qsTr("选择安装包") : ready ? qsTr("填入工作台") : qsTr("配置模型")
        win.ask(title, detail + (!r.installed ? qsTr("\n确认安装后才会下载。") : ready ?
                qsTr("\n将填入模型和建议尺寸，不会开始生成。") : qsTr("\n请在本地模型中配置此工具。")), action, function() {
            if (service.installation || service.active || (selected?.id || "") !== r.profile)
                return win.msg(qsTr("状态已改变，请重新匹配"))
            if (!r.installed) installer.show(r.row)
            else if (!ready) win.imagePage(3)
            else {
                win.imageDraft = Object.assign({}, win.imageDraft, { profile: r.profile, width: r.side, height: r.side })
                win.imagePage(9)
            }
        })
    }
    function platform(t) {
        return t.directory ? "MLX · Apple Silicon" : win.windows ? "Vulkan · x64" : "Metal · Apple Silicon";
    }
    spacing: win.gap
    Repeater {
        model: tools.service.engines
        delegate: Card {
            id: tool
            required property var modelData
            required property int index
            readonly property var release: tools.service.releases[modelData.id] || ({})
            readonly property bool current: tools.selected?.engine === modelData.id
            Layout.fillWidth: true
            Layout.preferredHeight: win.compact ? 168 : 188
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 16
                spacing: 7
                RowLayout {
                    spacing: 12
                    Glyph {
                        glyph: "logo"
                        side: 46
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        RowLayout {
                            PanelTitle {
                                text: tool.modelData.name
                                font.pixelSize: 20
                            }
                            Pill {
                                text: !tool.modelData.installed ? qsTr("未安装") : tool.current ? qsTr("当前工具") : qsTr("已安装")
                            }
                        }
                        LabelText {
                            Layout.fillWidth: true
                            text: studio.base + "/engines/images/" + tool.modelData.id
                            elide: Text.ElideMiddle
                            color: win.colors.muted
                            font.pixelSize: 12
                        }
                    }
                    Pill {
                        text: tools.platform(tool.modelData)
                        color: win.colors.track
                        ink: win.colors.secondary
                    }
                    Btn {
                        text: qsTr("发布说明")
                        kind: "link"
                        glyph: "external"
                        onClicked: Qt.openUrlExternally(tool.modelData.notes)
                    }
                    Btn {
                        text: tool.release.checking ? qsTr("检查中…") : qsTr("检查更新")
                        glyph: "restart"
                        enabled: !tool.release.checking && !tools.service.installation
                        onClicked: tools.service.checkTool(tool.modelData.id)
                    }
                }
                Rule {}
                RowLayout {
                    Repeater {
                        model: [[qsTr("当前版本"), tool.modelData.installed ? tool.modelData.version : "—"], [qsTr("匹配版本"), tool.release.version || (tool.release.checking ? qsTr("查询中…") : win.ui(tool.release.error) ? qsTr("检查失败") : qsTr("未检查"))], [qsTr("本机备份"), tool.modelData.backup || qsTr("无")]]
                        delegate: RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            LabelText {
                                text: modelData[0]
                                color: win.colors.muted
                                font.pixelSize: 13
                            }
                            PanelTitle {
                                text: modelData[1]
                                font.pixelSize: 14
                                Layout.fillWidth: true
                            }
                        }
                    }
                }
                RowLayout {
                    LabelText {
                        Layout.fillWidth: true
                        font.pixelSize: 13
                        color: win.ui(tool.release.error) ? win.colors.warning : win.colors.muted
                        text: win.ui(tool.release.error) || (tool.modelData.directory ? qsTr("PyPI · 独立 Python 环境，由 uv 管理") : qsTr("GitHub · 官方发行包，安装前校验 SHA-256"))
                    }
                    Btn {
                        text: qsTr("卸载")
                        visible: tool.modelData.installed
                        kind: "danger"
                        onClicked: win.ask(qsTr("卸载当前版本？"), qsTr("移入废纸篓，保留模型、历史和独立运行环境。"), qsTr("卸载"), () => tools.service.manage(tool.modelData.id, true))
                    }
                    Btn {
                        text: qsTr("回退版本")
                        enabled: !!tool.modelData.rollback && !tools.service.installation
                        onClicked: win.ask(qsTr("回退推理工具？"), qsTr("保留当前版本以便恢复。"), qsTr("回退"), () => tools.service.manage(tool.modelData.id, false))
                    }
                    Btn {
                        text: !tool.modelData.installed ? qsTr("安装") : tool.release.version === tool.modelData.version ? qsTr("重新安装") : qsTr("更新")
                        kind: tool.modelData.installed ? "soft" : "major"
                        enabled: !tools.service.installation
                        onClicked: installer.show(tool.index)
                    }
                }
            }
        }
    }
    RowLayout {
        LabelText {
            Layout.fillWidth: true
            text: tools.service.installation || ""
            color: win.colors.accent
        }
        Btn {
            text: qsTr("下载管理")
            visible: !!tools.service.installation
            onClicked: win.page = 5
        }
        Btn {
            text: qsTr("释放已加载模型")
            visible: tools.service.loaded
            enabled: !tools.service.active
            onClicked: tools.service.release()
        }
        Btn {
            text: qsTr("管理生图模型")
            glyph: "cube"
            onClicked: win.imagePage(3)
        }
    }
    Item {
        Layout.fillHeight: true
    }
    Popup {
        id: installer
        onAboutToShow: downloadRoute.reset()
        objectName: "imageInstaller"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 535
        padding: 22
        modal: true
        focus: true
        background: Card {}
        property int row: 0
        readonly property var tool: tools.service.engines[row] || ({})
        readonly property var release: tools.service.releases[tool.id] || ({})
        function show(i) {
            row = i;
            open();
            if (!release.version)
                tools.service.checkTool(tool.id);
        }
        contentItem: ColumnLayout {
            spacing: 15
            RowLayout {
                PanelTitle {
                    Layout.fillWidth: true
                    text: installer.tool.installed ? qsTr("更新推理工具") : qsTr("安装推理工具")
                    font.pixelSize: 18
                }
                Btn {
                    text: qsTr("AI匹配")
                    kind: "soft"
                    enabled: !tools.service.installation
                    onClicked: {
                        const r = studio.matchTool(true, tools.service.engines)
                        if (r.ok) installer.show(r.row)
                        else win.msg(win.ui(r.reason))
                    }
                }
            }
            RowLayout {
                ChoiceBox {
                    Layout.fillWidth: true
                    model: tools.service.engines.map(t => t.name)
                    currentIndex: installer.row
                    onActivated: i => installer.show(i)
                }
                Pill {
                    text: tools.platform(installer.tool)
                }
            }
            SearchStatus {
                running: !!installer.release.checking
                label: qsTr("正在核对版本和校验信息…")
            }
            LabelText {
                Layout.fillWidth: true
                visible: !installer.release.checking
                wrapMode: Text.Wrap
                text: win.ui(installer.release.error) || (installer.release.size ? (installer.tool.directory ? "MFLUX " + installer.release.version + " · uv " + installer.release.bootstrap + " · " : qsTr("版本 ") + installer.release.version + " · ") + win.downloadSize(installer.release.size) : "")
                color: win.ui(installer.release.error) ? win.colors.danger : win.colors.secondary
            }
            DownloadRoute { id: downloadRoute; tool: true }
            Hint {
                text: studio.base + "/engines/images/" + (installer.tool.id || "") + "\n" + (installer.tool.directory ? qsTr("以上为 uv 安装包大小。Python 和推理依赖将单独下载到工作目录。") : qsTr("将校验 SHA-256 并保留上一版本。"))
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Btn {
                    text: qsTr("取消")
                    onClicked: installer.close()
                }
                Btn {
                    text: qsTr("重新检查")
                    enabled: downloadRoute.valid && !installer.release.checking
                    onClicked: tools.service.checkTool(installer.tool.id,downloadRoute.route)
                }
                Btn {
                    text: qsTr("确认安装")
                    kind: "major"
                    enabled: downloadRoute.valid && !!installer.release.size && !tools.service.installation
                    onClicked: {
                        const key = installer.tool.id;
                        installer.close();
                        tools.service.install(key,downloadRoute.route);
                    }
                }
            }
        }
    }
}
