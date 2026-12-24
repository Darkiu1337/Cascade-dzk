import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Compact desktop context menu with crisp hover highlight and leading icons.
Popup {
    id: menu

    // Array of { text, icon, enabled, danger, separator, action }
    property var items: []
    // Menus live inside every list row; only materialize the repeater rows
    // while the popup is actually open instead of building 13 item delegates
    // per row at startup.
    property bool materialized: false
    readonly property var emptyItems: []

    padding: 5
    width: 198
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    enter: Transition {
        enabled: !theme.reducedMotion
        NumberAnimation { property: "opacity"; from: 0.0; to: 1.0; duration: 75; easing.type: Easing.OutCubic }
    }
    exit: Transition {
        enabled: !theme.reducedMotion
        NumberAnimation { property: "opacity"; from: 1.0; to: 0.0; duration: 50 }
    }

    onAboutToShow: materialized = true
    onClosed: materialized = false

    function openAt(px, py) {
        materialized = true
        x = px
        y = py
        open()
    }

    background: Rectangle {
        radius: theme.panelRadius
        color: theme.surface
        border.width: 1
        border.color: theme.borderStrong
        clip: true
    }

    contentItem: ColumnLayout {
        spacing: 2

        Repeater {
            model: menu.materialized ? menu.items : menu.emptyItems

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
                    radius: theme.controlRadius
                    color: {
                        if (!row.isEnabled)
                            return Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0)
                        if (row.isDanger)
                            return itemHover.hovered
                                   ? Qt.rgba(theme.danger.r, theme.danger.g, theme.danger.b, 0.16)
                                   : Qt.rgba(theme.danger.r, theme.danger.g, theme.danger.b, 0)
                        return itemHover.hovered
                               ? theme.surfaceHover
                               : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0)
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
                            // Keep font weight constant: changing it on hover
                            // re-rasterizes text and makes menu hover stutter.
                            font.weight: Font.Normal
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
