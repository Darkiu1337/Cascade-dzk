import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Crisp square icon button with centered glyph and hover elevation.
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
        radius: theme.radiusSm + 2
        color: "transparent"
        border.width: 2
        border.color: theme.accent
        visible: control.activeFocus
        z: 5
    }

    Rectangle {
        anchors.fill: parent
        radius: theme.radiusSm
        color: {
            if (control.danger && hover.hovered)
                return Qt.rgba(theme.danger.r, theme.danger.g, theme.danger.b, tap.pressed ? 0.24 : 0.14)
            if (control.active)
                return Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16)
            return tap.pressed ? theme.surfaceHover
                               : (hover.hovered ? theme.surfaceRaised
                                                : Qt.rgba(theme.surfaceRaised.r, theme.surfaceRaised.g, theme.surfaceRaised.b, 0))
        }
        border.width: control.active ? 1 : (hover.hovered && !control.danger ? 1 : 0)
        border.color: control.active
                      ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.4)
                      : theme.border
        Behavior on color { ColorAnimation { duration: 60 } }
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
        gesturePolicy: TapHandler.ReleaseWithinBounds
        id: tap
        enabled: control.enabled
        onTapped: control.clicked()
    }

    ToolTip.visible: hover.hovered && control.tip !== ""
    ToolTip.text: control.tip
    ToolTip.delay: 400
}
