import QtQuick
import QtQuick.Layouts

Image {
    property string glyph: ""
    property string tint: "grey"
    property real side: 18
    source: glyph ? "qrc:/resources/icons/" + glyph + (glyph === "logo" ? "" : "-" + tint) + ".svg" : ""
    sourceSize: Qt.size(side * 2, side * 2)
    Layout.preferredWidth: side
    Layout.preferredHeight: side
    Layout.maximumWidth: side
    Layout.maximumHeight: side
    width: side
    height: side
    fillMode: Image.PreserveAspectFit
    smooth: true
}
