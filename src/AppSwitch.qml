import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Switch {
    id: control
    font.pixelSize: 12
    spacing: 10
    Material.roundedScale: Math.min(8, theme.radius)

    indicator: Rectangle {
        implicitWidth: 36
        implicitHeight: 20
        x: control.leftPadding
        y: control.topPadding + (control.availableHeight - height) / 2
        radius: height / 2
        color: control.checked
               ? theme.accent
               : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.16)
        border.width: 1
        border.color: control.checked
                      ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.6)
                      : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.16)
        Behavior on color { ColorAnimation { duration: 120 } }

        Rectangle {
            x: control.checked ? parent.width - width - 3 : 3
            y: (parent.height - height) / 2
            width: 14
            height: 14
            radius: 7
            color: control.checked ? theme.accentForeground : theme.colors.muted
            Behavior on x { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
        }
    }

    contentItem: Label {
        text: control.text
        color: theme.foreground
        font.pixelSize: 12
        leftPadding: control.indicator ? control.indicator.width + control.spacing : 0
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
}
