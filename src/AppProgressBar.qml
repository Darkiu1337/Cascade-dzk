import QtQuick

Item {
    id: root
    property real value: 0
    property bool indeterminate: false
    property color barColor: theme.accent
    property bool thin: true

    implicitHeight: thin ? 5 : 8
    clip: true

    Rectangle {
        id: track
        anchors.fill: parent
        radius: height / 2
        color: theme.surfaceRaised
        border.width: 1
        border.color: theme.border
    }

    Rectangle {
        id: fill
        height: parent.height
        radius: height / 2
        visible: !root.indeterminate
        width: Math.max(0, Math.min(1, root.value)) * parent.width
        color: root.barColor
        Behavior on width {
            enabled: !theme.reducedMotion
            NumberAnimation { duration: 140; easing.type: Easing.OutCubic }
        }
    }

    Rectangle {
        height: parent.height
        radius: height / 2
        visible: root.indeterminate
        width: parent.width * 0.32
        color: root.barColor
        SequentialAnimation on x {
            running: root.indeterminate && !theme.reducedMotion
            loops: -1
            NumberAnimation { from: -root.width * 0.32; to: root.width; duration: 1150; easing.type: Easing.InOutSine }
        }
        opacity: 0.85
    }
}
