import QtQuick
import QtQuick.Controls

ScrollBar {
    id: control
    readonly property bool needed: size > 0.0 && size < 0.995
    policy: ScrollBar.AsNeeded
    visible: policy !== ScrollBar.AlwaysOff && needed
    width: 7
    padding: 1

    contentItem: Rectangle {
        visible: control.needed
        implicitWidth: 5
        radius: width / 2
        color: control.pressed ? theme.accent
               : control.hovered ? theme.borderStrong : theme.border
        opacity: control.visible ? 1 : 0
        Behavior on color {
            enabled: !theme.reducedMotion
            ColorAnimation { duration: 80 }
        }
    }

    background: Rectangle { color: "transparent" }
}
