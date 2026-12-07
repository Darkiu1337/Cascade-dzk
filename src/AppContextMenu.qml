import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Compact desktop context menu with crisp hover highlight, leading icons,
// and Migaki's subtle top accent hairline.
Popup {
    id: menu

    // Array of { text, icon, enabled, danger, separator, action }
    property var items: []

    padding: 5
    width: 198
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0.0; to: 1.0; duration: 75; easing.type: Easing.OutCubic }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; from: 1.0; to: 0.0; duration: 50 }
    }

    function openAt(px, py) {
        x = px
        y = py
        open()
    }

    background: Rectangle {
        radius: Math.max(theme.radiusSm, Math.min(10, theme.radius))
        color: theme.surface
        border.width: 1
        border.color: theme.borderStrong
        clip: true

        Rectangle {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            height: 1
            opacity: 0.65
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0.0; color: "transparent" }
                GradientStop { position: 0.25; color: theme.accent }
                GradientStop { position: 0.75; color: theme.accentSecondary }
                GradientStop { position: 1.0; color: "transparent" }
            }
        }
    }

    contentItem: ColumnLayout {
        spacing: 2

        Repeater {
            model: menu.items

            Item {
                id: row
                required property var modelData
                readonly property bool isSep: Boolean(modelData.separator)
                readonly property bool isEnabled: modelData.enabled === undefined ? true : Boolean(modelData.enabled)
                readonly property bool isDanger: Boolean(modelData.danger)

                Layout.fillWidth: true
                implicitHeight: isSep ? 9 : 30

                // Separator line
                Rectangle {
                    visible: row.isSep
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: 6
                    anchors.rightMargin: 6
                    anchors.verticalCenter: parent.verticalCenter
                    height: 1
                    color: theme.border
                }

                // Action item
                Rectangle {
                    visible: !row.isSep
                    anchors.fill: parent
                    radius: theme.radiusSm
                    color: {
                        if (!row.isEnabled)
                            return "transparent"
                        if (row.isDanger && itemHover.hovered)
                            return Qt.rgba(theme.danger.r, theme.danger.g, theme.danger.b, 0.16)
                        return itemHover.hovered
                               ? theme.surfaceHover
                               : Qt.rgba(theme.surfaceHover.r, theme.surfaceHover.g, theme.surfaceHover.b, 0)
                    }

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 9
                        anchors.rightMargin: 9
                        spacing: 9
                        opacity: row.isEnabled ? 1.0 : 0.38

                        AppIcon {
                            visible: Boolean(row.modelData.icon)
                            name: row.modelData.icon || "download"
                            size: 14
                            color: row.isDanger
                                   ? theme.danger
                                   : (itemHover.hovered ? theme.accent : theme.muted)
                        }

                        Label {
                            Layout.fillWidth: true
                            text: row.modelData.text || ""
                            color: row.isDanger ? theme.danger : theme.foreground
                            font.pixelSize: Math.max(11, theme.textSize - 1)
                            font.weight: itemHover.hovered && row.isEnabled ? Font.Medium : Font.Normal
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                        }
                    }

                    HoverHandler {
                        id: itemHover
                        enabled: !row.isSep && row.isEnabled
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                    }

                    TapHandler {
                        enabled: !row.isSep && row.isEnabled
                        onTapped: {
                            const fn = row.modelData.action
                            menu.close()
                            if (fn)
                                fn()
                        }
                    }
                }
            }
        }
    }
}
