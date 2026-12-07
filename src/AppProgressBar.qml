import QtQuick

Item {
    id: root
    property real value: 0
    property bool indeterminate: false
    property color barColor: theme.accent
    property bool thin: true

    implicitHeight: thin ? 4 : 8

    Rectangle {
        id: track
        anchors.fill: parent
        radius: height / 2
        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.09)
    }

    Rectangle {
        id: fill
        height: parent.height
        radius: height / 2
        visible: !root.indeterminate
        width: Math.max(0, Math.min(1, root.value)) * parent.width
        color: root.barColor
        Behavior on width { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
    }

    Rectangle {
        height: parent.height
        radius: height / 2
        visible: root.indeterminate
        width: parent.width * 0.3
        color: root.barColor
        SequentialAnimation on x {
            running: root.indeterminate
            loops: -1
            NumberAnimation { from: -root.width * 0.3; to: root.width; duration: 1200; easing.type: Easing.InOutSine }
        }
        opacity: 0.7
    }
}
