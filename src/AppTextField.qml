import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

TextField {
    id: control
    property string iconName: ""
    property bool compact: false

    implicitHeight: compact ? 30 : 36
    leftPadding: iconName !== "" ? 32 : 12
    rightPadding: 10
    color: theme.foreground
    placeholderTextColor: theme.colors.muted
    selectionColor: theme.accent
    selectedTextColor: theme.accentForeground
    font.pixelSize: compact ? 11 : 12
    selectByMouse: true
    focusPolicy: Qt.StrongFocus
    activeFocusOnTab: false
    Material.roundedScale: Math.min(8, theme.radius)

    AppIcon {
        visible: control.iconName !== ""
        name: control.iconName
        size: 14
        color: control.activeFocus ? theme.accent : theme.colors.muted
        anchors.left: parent.left
        anchors.leftMargin: 11
        anchors.verticalCenter: parent.verticalCenter
    }

    background: Rectangle {
        anchors.fill: parent
        radius: Math.min(8, theme.radius)
        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b,
                       control.activeFocus ? 0.075 : 0.045)
        border.width: 1
        border.color: control.activeFocus
                      ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.75)
                      : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.10)
        Behavior on border.color { ColorAnimation { duration: 110 } }
    }
}
