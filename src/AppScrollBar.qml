import QtQuick
import QtQuick.Controls

ScrollBar {
    id: control
    policy: ScrollBar.AsNeeded
    width: 7
    padding: 1

    contentItem: Rectangle {
        implicitWidth: 5
        radius: width / 2
        color: control.pressed
               ? theme.accent
               : control.hovered
                 ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.32)
                 : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.18)
        opacity: control.policy === ScrollBar.AlwaysOff ? 0 : 1
        Behavior on color { ColorAnimation { duration: 120 } }
    }

    background: Rectangle { color: "transparent" }
}
