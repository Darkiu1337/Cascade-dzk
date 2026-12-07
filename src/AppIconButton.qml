import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Button {
    id: control
    property string iconName: "settings"
    property string tip: ""
    property bool active: false
    property int iconSize: 16
    property bool danger: false

    implicitWidth: 32
    implicitHeight: 32
    // A layout may be tight, but an icon button stays square and its glyph
    // stays dead centre; shrinking it is what made the X sit outside its
    // hover square in narrow tiled windows.
    Layout.minimumWidth: 32
    Layout.minimumHeight: 32
    hoverEnabled: true
    focusPolicy: Qt.NoFocus
    Material.roundedScale: Math.min(8, theme.radius)

    AppIcon {
        id: glyph
        anchors.centerIn: parent
        name: control.iconName
        size: control.iconSize
        color: control.danger ? theme.colors.red
               : control.active ? theme.accent
               : control.hovered ? theme.foreground : theme.colors.muted
    }

    background: Rectangle {
        anchors.fill: parent
        radius: Math.min(8, theme.radius)
        color: control.active
               ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.14)
               : control.hovered
                 ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                 : "transparent"
        border.width: control.active ? 1 : 0
        border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.35)
        Behavior on color { ColorAnimation { duration: 110 } }
    }

    ToolTip.visible: control.hovered && control.tip !== ""
    ToolTip.text: control.tip
    ToolTip.delay: 500
}
