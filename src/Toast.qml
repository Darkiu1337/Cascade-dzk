import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root
    property string message: ""
    property string kind: "info"

    readonly property real maxWidth: Math.max(220, (parent ? parent.width : 800) - 64)

    width: Math.min(maxWidth, contentRow.implicitWidth + 30)
    height: 36
    radius: theme.panelRadius
    color: theme.surfaceElevated
    border.width: 1
    border.color: kind === "error" ? Qt.rgba(theme.danger.r, theme.danger.g, theme.danger.b, 0.65)
                : kind === "success" ? Qt.rgba(theme.success.r, theme.success.g, theme.success.b, 0.65)
                : theme.borderStrong
    opacity: 0
    visible: opacity > 0
    anchors.horizontalCenter: parent ? parent.horizontalCenter : undefined
    y: (parent ? parent.height : 600) - height - 22

    Behavior on opacity {
        enabled: !theme.reducedMotion
        NumberAnimation { duration: 140 }
    }

    RowLayout {
        id: contentRow
        anchors.fill: parent
        anchors.leftMargin: 14
        anchors.rightMargin: 16
        spacing: 9

        Rectangle {
            Layout.preferredWidth: 7
            Layout.preferredHeight: 7
            Layout.alignment: Qt.AlignVCenter
            radius: 3.5
            color: root.kind === "error" ? theme.danger
                 : root.kind === "success" ? theme.success
                 : theme.accent
        }

        Label {
            id: label
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            text: root.message
            color: theme.foreground
            font.pixelSize: theme.textSize
            font.weight: Font.Medium
            elide: Text.ElideRight
        }
    }

    Timer {
        id: hideTimer
        interval: 3200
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
