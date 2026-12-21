import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Slim desktop button with crisp hover/press states and Migaki visual hierarchy.
Item {
    id: control
    property string text: ""
    property bool primary: false
    property bool ghost: false
    property bool danger: false
    property bool small: false
    property string iconName: ""
    property string tip: ""

    signal clicked()

    implicitHeight: small ? 28 : 32
    implicitWidth: Math.max(small ? 28 : 34, contentRow.implicitWidth + (small ? 20 : 26))
    opacity: enabled ? 1.0 : 0.42
    activeFocusOnTab: enabled
    Accessible.role: Accessible.Button
    Accessible.name: control.text !== "" ? control.text : control.tip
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
            if (control.danger)
                return tap.pressed ? Qt.darker(theme.danger, 1.12)
                                   : (hover.hovered ? theme.dangerHover : theme.danger)
            if (control.primary)
                return tap.pressed ? Qt.darker(theme.accent, 1.12)
                                   : (hover.hovered ? theme.accentHover : theme.accent)
            if (control.ghost)
                return tap.pressed ? theme.surfaceHover
                                   : (hover.hovered ? theme.surfaceRaised
                                                    : Qt.rgba(theme.surfaceRaised.r, theme.surfaceRaised.g, theme.surfaceRaised.b, 0))
            return tap.pressed ? theme.surface
                               : (hover.hovered ? theme.surfaceHover : theme.surfaceRaised)
        }
        border.width: (control.primary || control.danger || control.ghost) ? 0 : 1
        border.color: hover.hovered ? theme.borderStrong : theme.border
        Behavior on color { ColorAnimation { duration: 60 } }
    }

    RowLayout {
        id: contentRow
        anchors.centerIn: parent
        spacing: 6
        AppIcon {
            visible: control.iconName !== ""
            name: control.iconName
            size: control.small ? 13 : 15
            color: {
                if (control.danger) {
                    const c = theme.danger
                    const lum = 0.2126 * (c.r <= 0.04045 ? c.r / 12.92 : Math.pow((c.r + 0.055) / 1.055, 2.4))
                              + 0.7152 * (c.g <= 0.04045 ? c.g / 12.92 : Math.pow((c.g + 0.055) / 1.055, 2.4))
                              + 0.0722 * (c.b <= 0.04045 ? c.b / 12.92 : Math.pow((c.b + 0.055) / 1.055, 2.4))
                    return lum > 0.179 ? "#050505" : "#ffffff"
                }
                if (control.primary) return theme.accentForeground
                if (control.ghost) return hover.hovered ? theme.foreground : theme.muted
                return theme.foreground
            }
            Layout.alignment: Qt.AlignVCenter
        }
        Label {
            visible: control.text !== ""
            text: control.text
            color: {
                if (control.danger) {
                    const c = theme.danger
                    const lum = 0.2126 * (c.r <= 0.04045 ? c.r / 12.92 : Math.pow((c.r + 0.055) / 1.055, 2.4))
                              + 0.7152 * (c.g <= 0.04045 ? c.g / 12.92 : Math.pow((c.g + 0.055) / 1.055, 2.4))
                              + 0.0722 * (c.b <= 0.04045 ? c.b / 12.92 : Math.pow((c.b + 0.055) / 1.055, 2.4))
                    return lum > 0.179 ? "#050505" : "#ffffff"
                }
                if (control.primary) return theme.accentForeground
                if (control.ghost) return hover.hovered ? theme.foreground : theme.muted
                return theme.foreground
            }
            font.pixelSize: Math.max(10, control.small ? theme.textSize - 1 : theme.textSize)
            font.weight: (control.primary || control.danger) ? Font.DemiBold : Font.Medium
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
        }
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

    ToolTip.visible: control.tip !== "" && hover.hovered
    ToolTip.delay: 400
    ToolTip.text: control.tip
}
