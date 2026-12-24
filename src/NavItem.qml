import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    property string label: ""
    property string iconName: ""
    property int count: 0
    property bool selected: false
    property color iconTint: "transparent"
    signal clicked()

    implicitHeight: 34
    implicitWidth: parent ? parent.width : 200
    activeFocusOnTab: enabled
    Accessible.role: Accessible.Button
    Accessible.name: root.label
    Keys.onPressed: function(event) {
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
            if (root.enabled)
                root.clicked()
            event.accepted = true
        }
    }

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        anchors.topMargin: -1
        anchors.bottomMargin: -1
        radius: theme.controlRadius + 1
        color: "transparent"
        border.width: 2
        border.color: theme.accent
        visible: root.activeFocus
        z: 5
    }

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        radius: theme.controlRadius
        color: root.selected
               ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, hover.hovered ? 0.20 : 0.16)
               : hover.hovered ? theme.surfaceHover
                               : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0)
        border.width: root.selected ? 1 : 0
        border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.38)
        Behavior on color {
            enabled: !theme.reducedMotion
            ColorAnimation { duration: 75 }
        }
    }

    Rectangle {
        visible: root.selected
        width: 3
        height: 16
        radius: 1.5
        color: theme.accent
        anchors.left: parent.left
        anchors.leftMargin: 8
        anchors.verticalCenter: parent.verticalCenter
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 18
        anchors.rightMargin: 14
        spacing: 9

        AppIcon {
            visible: root.iconName !== ""
            name: root.iconName
            size: 14
            color: root.iconTint.a > 0
                   ? root.iconTint
                   : (root.selected ? theme.accent : (hover.hovered ? theme.foreground : theme.muted))
            opacity: root.iconTint.a > 0 ? (root.selected || hover.hovered ? 1.0 : 0.85) : 1.0
            Layout.alignment: Qt.AlignVCenter
        }
        Label {
            text: root.label
            color: root.selected ? theme.foreground : theme.muted
            font.pixelSize: theme.textSize
            font.weight: root.selected ? Font.DemiBold : Font.Normal
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
        Rectangle {
            visible: root.count > 0
            implicitWidth: Math.max(20, countLabel.implicitWidth + 10)
            implicitHeight: 18
            radius: 9
            color: root.selected
                   ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.22)
                   : theme.surfaceElevated
            Label {
                id: countLabel
                anchors.centerIn: parent
                text: root.count
                color: root.selected ? theme.accent : theme.muted
                font.pixelSize: Math.max(10, theme.textSize - 2)
                font.family: theme.monoFont
                font.weight: Font.DemiBold
            }
        }
    }

    HoverHandler {
        id: hover
        cursorShape: Qt.PointingHandCursor
    }
    TapHandler {
        gesturePolicy: TapHandler.ReleaseWithinBounds
        onTapped: root.clicked()
    }
}
