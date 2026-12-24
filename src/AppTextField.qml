import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Clean desktop text input with static centered placeholder, crisp border focus,
// optional leading icon, and optional clear button (Migaki style).
TextField {
    id: field
    property string iconName: ""
    property bool compact: false
    property bool showClear: false
    property string hintText: ""

    // Support both standard placeholderText and custom hintText without Material float quirks.
    readonly property string effectivePlaceholder: hintText !== "" ? hintText : placeholderText

    implicitHeight: compact ? 32 : 36
    Layout.minimumHeight: implicitHeight
    Layout.preferredHeight: implicitHeight
    topInset: 0
    bottomInset: 0
    leftInset: 0
    rightInset: 0
    topPadding: 5
    bottomPadding: 5
    leftPadding: iconName !== "" ? 32 : 12
    rightPadding: (showClear && text.length > 0) ? 28 : 12
    color: theme.foreground
    // Suppress Material's floating placeholder; render our own static label below.
    placeholderTextColor: "transparent"
    selectionColor: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.32)
    selectedTextColor: theme.foreground
    font.pixelSize: compact ? Math.max(11, theme.textSize - 1) : theme.textSize
    selectByMouse: true
    verticalAlignment: TextInput.AlignVCenter
    // TextField clips its text to its own content rect; clipping the item too
    // would cut the background border on fractional-pixel layouts.
    clip: false
    opacity: enabled ? 1.0 : 0.55
    focusPolicy: Qt.StrongFocus
    activeFocusOnTab: true

    HoverHandler { id: fieldHover }

    Label {
        visible: field.length === 0 && !field.preeditText && field.effectivePlaceholder.length > 0
        x: field.leftPadding + 4
        y: field.topPadding
        width: Math.max(0, field.width - field.leftPadding - field.rightPadding - 4)
        height: Math.max(0, field.height - field.topPadding - field.bottomPadding)
        text: field.effectivePlaceholder
        font: field.font
        color: theme.muted
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        opacity: field.activeFocus ? 0.58 : 0.88
    }

    AppIcon {
        visible: field.iconName !== ""
        name: field.iconName
        size: 14
        color: field.activeFocus ? theme.accent : theme.muted
        anchors.left: parent.left
        anchors.leftMargin: 10
        anchors.verticalCenter: parent.verticalCenter
    }

    Item {
        visible: field.showClear && field.text.length > 0
        width: 22
        height: 22
        anchors.right: parent.right
        anchors.rightMargin: 5
        anchors.verticalCenter: parent.verticalCenter

        Rectangle {
            anchors.fill: parent
            radius: 11
            color: clearHover.hovered
                   ? theme.surfaceHover
                   : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0)
        }

        AppIcon {
            anchors.centerIn: parent
            name: "close"
            size: 11
            color: clearHover.hovered ? theme.foreground : theme.muted
        }

        HoverHandler {
            id: clearHover
            cursorShape: Qt.PointingHandCursor
        }
        TapHandler {
            onTapped: {
                field.text = ""
                field.textEdited()
            }
        }
    }

    background: Rectangle {
        anchors.fill: parent
        radius: theme.controlRadius
        color: field.activeFocus ? theme.background : theme.surfaceElevated
        border.width: 1
        border.color: field.activeFocus
                      ? theme.accent
                      : (fieldHover.hovered ? theme.borderStrong : theme.borderSubtle)
        Behavior on border.color {
            enabled: !theme.reducedMotion
            ColorAnimation { duration: 95 }
        }
    }
}
