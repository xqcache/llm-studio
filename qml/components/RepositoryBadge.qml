import QtQuick

Rectangle {
    id: badge
    required property string repo
    readonly property string author: repo.split("/")[0]
    readonly property int tone: (author.charCodeAt(0) + author.length) % 4
    implicitWidth: 43
    implicitHeight: 43
    radius: 11
    color: [win.colors.selected, win.colors.purpleBg, win.colors.positiveBg, win.colors.warningBg][tone]
    LabelText {
        anchors.centerIn: parent
        text: badge.author.slice(0, 2).toUpperCase()
        font.pixelSize: 16
        font.weight: Font.DemiBold
        color: [win.colors.accent, win.colors.purple, win.colors.positive, win.colors.warning][badge.tone]
    }
}
