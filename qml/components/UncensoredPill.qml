import QtQuick
import QtQuick.Controls.Basic

Pill {
    id: badge
    objectName: "uncensoredPill"
    required property string marker
    visible: marker.length > 0
    text: "标注无审查"
    color: win.colors.warningBg
    ink: win.colors.warning
    HoverHandler { id: markerHover }
    ToolTip.visible: markerHover.hovered
    ToolTip.text: badge.marker + " · 未实测"
}
