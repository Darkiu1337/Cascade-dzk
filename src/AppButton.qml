import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Tactile desktop button: canonical Rune spec (30px/26px height, 12px/9px pad, 6px radius),
// 1px borders + top specular highlight on secondary, 0.97 press scale, keyboard-only
// 1px focus ring (via AbstractButton.visualFocus), and lazy tooltip.
AbstractButton {
    id: control
    property bool primary: false
    property bool ghost: false
    property bool danger: false
    property bool small: false
    property string iconName: ""
    property string tip: ""

    readonly property bool iconOnly: control.text === "" && control.iconName !== ""
    readonly property int hPad: control.small ? 9 : 12
    readonly property color contentColor: {
        if (control.danger) return theme.dangerForeground
        if (control.primary) return theme.accentForeground
        if (control.ghost) return control.hovered ? theme.foreground : theme.muted
        return theme.foreground
    }

    implicitHeight: control.small ? 26 : 30
    implicitWidth: iconOnly
                   ? implicitHeight
                   : Math.max(implicitHeight, contentRow.implicitWidth + hPad * 2)
    padding: 0
    topPadding: 0
    bottomPadding: 0
    leftPadding: iconOnly ? 0 : hPad
    rightPadding: iconOnly ? 0 : hPad
    topInset: 0
    bottomInset: 0
    leftInset: 0
    rightInset: 0
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    activeFocusOnTab: enabled
    opacity: enabled ? 1.0 : 0.42
    Accessible.role: Accessible.Button
    Accessible.name: control.text !== "" ? control.text : control.tip

    Keys.onReturnPressed: function(event) {
        if (control.enabled)
            control.clicked()
        event.accepted = true
    }
    Keys.onEnterPressed: function(event) {
        if (control.enabled)
            control.clicked()
        event.accepted = true
    }

    scale: (!control.ghost && control.down && control.enabled) ? 0.97 : 1.0
    Behavior on scale {
        enabled: !theme.reducedMotion
        NumberAnimation { duration: 70; easing.type: Easing.OutCubic }
    }

    HoverHandler {
        enabled: control.enabled
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    background: Rectangle {
        radius: theme.controlRadius
        color: {
            if (control.danger)
                return control.down ? Qt.darker(theme.danger, 1.12)
                                    : (control.hovered ? theme.dangerHover : theme.danger)
            if (control.primary)
                return control.down ? Qt.darker(theme.accent, 1.12)
                                    : (control.hovered ? theme.accentHover : theme.accent)
            if (control.ghost)
                return control.down ? theme.ghostPressed
                                    : (control.hovered ? theme.surfaceHover
                                                       : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0))
            return control.down ? theme.surfaceElevatedPressed
                                : (control.hovered ? theme.surfaceElevatedHover : theme.surfaceElevated)
        }
        border.width: control.ghost ? 0 : 1
        border.color: {
            if (control.danger) return theme.danger
            if (control.primary) return theme.accent
            if (control.ghost) return "transparent"
            return control.hovered ? theme.borderStrong : theme.borderSubtle
        }
        Behavior on color {
            enabled: !theme.reducedMotion
            ColorAnimation { duration: 85 }
        }
        Behavior on border.color {
            enabled: !theme.reducedMotion
            ColorAnimation { duration: 85 }
        }

        // Keyboard-only subtle 1px focus ring (never triggered by click or forceActiveFocus)
        Rectangle {
            anchors.fill: parent
            anchors.margins: -2
            radius: theme.controlRadius + 2
            color: "transparent"
            border.width: 1
            border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.72)
            visible: control.visualFocus
            z: 5
        }
    }

    contentItem: Item {
        RowLayout {
            id: contentRow
            anchors.centerIn: parent
            width: Math.min(implicitWidth, Math.max(0, control.width - (control.iconOnly ? 0 : control.hPad * 2)))
            spacing: control.small ? 5 : 6

            AppIcon {
                visible: control.iconName !== ""
                name: control.iconName
                size: control.small ? 13 : 14
                color: control.contentColor
                Layout.alignment: Qt.AlignVCenter
            }

            Label {
                visible: control.text !== ""
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: control.text
                color: control.contentColor
                font.family: theme.uiFont
                font.pixelSize: control.small ? 11 : 12
                font.weight: (control.primary || control.danger) ? Font.DemiBold : Font.Medium
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
        }
    }

    Loader {
        active: control.tip !== "" && control.hovered && !control.down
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
