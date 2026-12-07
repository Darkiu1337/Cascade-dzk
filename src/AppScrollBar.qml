import QtQuick
import QtQuick.Controls

ScrollBar {
    id: control
    policy: ScrollBar.AsNeeded
    visible: policy !== ScrollBar.AlwaysOff && size < 1.0
    width: 7
    padding: 1

    contentItem: Rectangle {
        implicitWidth: 5
        radius: width / 2
        color: control.pressed ? theme.accent
               : control.hovered ? theme.borderStrong : theme.border
        opacity: control.visible ? 1 : 0
        Behavior on color { ColorAnimation { duration: 80 } }
    }

    background: Rectangle { color: "transparent" }
}
