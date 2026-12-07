import QtQuick
import QtQuick.Controls

Rectangle {
    id: root
    property string message: ""
    property string kind: "info"

    width: Math.min((parent ? parent.width : 800) - 64, label.implicitWidth + 40)
    height: 40
    radius: Math.min(10, theme.radius)
    color: theme.colors.darker_background || theme.background
    border.width: 1
    border.color: kind === "error" ? Qt.rgba(theme.colors.red.r, theme.colors.red.g, theme.colors.red.b, 0.55)
                : kind === "success" ? Qt.rgba(theme.colors.green.r, theme.colors.green.g, theme.colors.green.b, 0.55)
                : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.18)
    opacity: 0
    visible: opacity > 0
    anchors.horizontalCenter: parent ? parent.horizontalCenter : undefined
    y: (parent ? parent.height : 600) - height - 24

    Behavior on opacity { NumberAnimation { duration: 180 } }

    Row {
        anchors.centerIn: parent
        spacing: 9
        Rectangle {
            width: 7
            height: 7
            radius: 3.5
            color: root.kind === "error" ? theme.colors.red
                 : root.kind === "success" ? theme.colors.green
                 : theme.accent
            anchors.verticalCenter: parent.verticalCenter
        }
        Label {
            id: label
            text: root.message
            color: theme.foreground
            font.pixelSize: 12
            elide: Text.ElideRight
            width: Math.min(implicitWidth, (parent && parent.parent ? parent.parent.width : 600) - 130)
            anchors.verticalCenter: parent.verticalCenter
        }
    }

    Timer {
        id: hideTimer
        interval: 3600
        onTriggered: root.opacity = 0
    }

    function show(text, type) {
        message = text
        kind = type || "info"
        opacity = 1
        hideTimer.restart()
    }

    function hide() {
        opacity = 0
        hideTimer.stop()
    }
}
