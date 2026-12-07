import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Button {
    id: control
    property bool primary: false
    property bool ghost: false
    property bool danger: false
    property bool small: false
    property string iconName: ""

    implicitHeight: small ? 28 : 34
    implicitWidth: Math.max(small ? 28 : 34, contentRow.implicitWidth + (small ? 22 : 30))
    padding: 0
    leftPadding: small ? 11 : 15
    rightPadding: small ? 11 : 15
    topPadding: 0
    bottomPadding: 0
    hoverEnabled: true
    focusPolicy: Qt.NoFocus
    opacity: enabled ? 1.0 : 0.45
    Material.roundedScale: Math.min(8, theme.radius)

    contentItem: RowLayout {
        id: contentRow
        spacing: 6
        AppIcon {
            visible: control.iconName !== ""
            name: control.iconName
            size: control.small ? 13 : 15
            color: control.primary ? theme.accentForeground
                  : control.danger ? theme.colors.red
                  : theme.foreground
            Layout.alignment: Qt.AlignVCenter
        }
        Label {
            visible: control.text !== ""
            text: control.text
            color: control.primary ? theme.accentForeground
                   : control.danger ? theme.colors.red
                   : control.enabled ? theme.foreground : theme.colors.muted
            font.pixelSize: control.small ? 11 : 12
            font.weight: control.primary ? Font.DemiBold : Font.Medium
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
        }
    }

    background: Rectangle {
        anchors.fill: parent
        radius: Math.min(8, theme.radius)
        color: {
            if (control.primary)
                return control.down ? Qt.darker(theme.accent, 1.15)
                     : control.hovered ? Qt.lighter(theme.accent, 1.08) : theme.accent
            if (control.danger)
                return Qt.rgba(theme.colors.red.r, theme.colors.red.g, theme.colors.red.b,
                               control.hovered || control.down ? 0.18 : 0.08)
            if (control.ghost)
                return control.hovered || control.down
                       ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                       : "transparent"
            return control.hovered || control.down
                   ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.10)
                   : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05)
        }
        border.width: control.primary ? 0 : 1
        border.color: control.primary ? "transparent"
                      : control.danger ? Qt.rgba(theme.colors.red.r, theme.colors.red.g, theme.colors.red.b, 0.35)
                      : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.10)

        Behavior on color { ColorAnimation { duration: 110 } }
    }
}
