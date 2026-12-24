import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Crisp square icon button with centered glyph, flicker-free hover tint, and lazy tooltip.
Item {
    id: control
    property string iconName: "sliders"
    property string tip: ""
    property bool active: false
    property int iconSize: 16
    property bool danger: false

    signal clicked()

    implicitWidth: 32
    implicitHeight: 32
    Layout.minimumWidth: 32
    Layout.minimumHeight: 32
    opacity: enabled ? 1.0 : 0.42
    activeFocusOnTab: enabled
    Accessible.role: Accessible.Button
    Accessible.name: control.tip !== "" ? control.tip : control.iconName
    Keys.onPressed: function(event) {
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
            if (control.enabled)
                control.clicked()
            event.accepted = true
        }
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: -2
        radius: theme.controlRadius + 2
        color: "transparent"
        border.width: 2
        border.color: theme.accent
        visible: control.activeFocus
        z: 5
    }

    Rectangle {
        anchors.fill: parent
        radius: theme.controlRadius
        color: {
            if (control.danger)
                return hover.hovered
                       ? Qt.rgba(theme.danger.r, theme.danger.g, theme.danger.b, tap.pressed ? 0.24 : 0.14)
                       : Qt.rgba(theme.danger.r, theme.danger.g, theme.danger.b, 0)
            if (control.active)
                return Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, hover.hovered ? 0.22 : 0.16)
            return tap.pressed ? theme.ghostPressed
                               : (hover.hovered ? theme.surfaceHover
                                                : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0))
        }
        border.width: 1
        border.color: control.active
                      ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.45)
                      : (hover.hovered && !control.danger
                         ? theme.borderSubtle
                         : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0))
        Behavior on color {
            enabled: !theme.reducedMotion
            ColorAnimation { duration: 75 }
        }
        Behavior on border.color {
            enabled: !theme.reducedMotion
            ColorAnimation { duration: 75 }
        }
    }

    AppIcon {
        anchors.centerIn: parent
        name: control.iconName
        size: control.iconSize
        color: control.danger ? (hover.hovered ? theme.danger : theme.muted)
               : control.active ? theme.accent
               : hover.hovered ? theme.foreground : theme.muted
    }

    HoverHandler {
        id: hover
        enabled: control.enabled
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    TapHandler {
        id: tap
        gesturePolicy: TapHandler.ReleaseWithinBounds
        enabled: control.enabled
        onTapped: control.clicked()
    }

    Loader {
        active: control.tip !== "" && hover.hovered && !tap.pressed
        sourceComponent: ToolTip {
            id: tipPopup
            visible: true
            delay: 450
            y: control.height + 6
            padding: 0
            text: control.tip
            contentItem: Text {
                text: tipPopup.text
                font.pixelSize: Math.max(10, theme.textSize - 1)
                font.family: theme.uiFont
                color: theme.foreground
                leftPadding: 9
                rightPadding: 9
                topPadding: 5
                bottomPadding: 5
            }
            background: Rectangle {
                color: theme.surfaceElevated
                border.width: 1
                border.color: theme.borderStrong
                radius: theme.controlRadius
            }
        }
    }
}
