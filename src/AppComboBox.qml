import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Custom desktop dropdown modeled after Migaki's AppComboBox: supports string
// arrays as well as object arrays via textRole/valueRole, and opens a crisp
// floating list with a subtle top accent hairline.
Item {
    id: root

    property var model: []
    property int currentIndex: 0
    property string textRole: ""
    property string valueRole: ""
    property int fontSize: theme.textSize

    readonly property int count: model ? model.length : 0
    readonly property string displayText: textForIndex(currentIndex)
    readonly property var currentValue: valueForIndex(currentIndex)

    signal activated(int index)

    implicitHeight: 36
    implicitWidth: 180
    opacity: enabled ? 1.0 : 0.45
    activeFocusOnTab: enabled
    Accessible.role: Accessible.ComboBox
    Accessible.name: root.displayText
    Keys.onPressed: function(event) {
        if (!root.enabled)
            return
        if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
            if (root.count > 0) {
                const delta = event.key === Qt.Key_Up ? -1 : 1
                const nextIndex = (root.currentIndex + delta + root.count) % root.count
                root.activated(nextIndex)
            }
            event.accepted = true
        } else if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            root.togglePopup()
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
        visible: root.activeFocus
        z: 5
    }

    function textForIndex(idx) {
        if (!model || idx < 0 || idx >= model.length)
            return ""
        const entry = model[idx]
        if (entry === undefined || entry === null)
            return ""
        if (typeof entry === "object" && textRole !== "" && entry[textRole] !== undefined)
            return String(entry[textRole])
        return String(entry)
    }

    function valueForIndex(idx) {
        if (!model || idx < 0 || idx >= model.length)
            return ""
        const entry = model[idx]
        if (entry === undefined || entry === null)
            return ""
        if (typeof entry === "object" && valueRole !== "" && entry[valueRole] !== undefined)
            return entry[valueRole]
        if (typeof entry === "object" && textRole !== "" && entry[textRole] !== undefined)
            return entry[textRole]
        return entry
    }

    function positionPopup() {
        const desiredH = menuPopup.desiredHeight
        const w = menuPopup.width
        const win = root.Window.window
        if (!win) {
            menuPopup.x = 0
            menuPopup.y = root.height + 5
            menuPopup.height = desiredH
            return
        }
        const pos = root.mapToItem(null, 0, 0)
        const margin = 10
        const spaceBelow = win.height - (pos.y + root.height + 5) - margin
        const spaceAbove = pos.y - 5 - margin
        if (spaceBelow < desiredH && spaceAbove > spaceBelow) {
            const h = Math.max(44, Math.min(desiredH, spaceAbove))
            menuPopup.height = h
            menuPopup.y = -h - 5
        } else {
            const h = Math.max(44, Math.min(desiredH, Math.max(44, spaceBelow)))
            menuPopup.height = h
            menuPopup.y = root.height + 5
        }
        const overflowRight = (pos.x + w) - (win.width - margin)
        menuPopup.x = overflowRight > 0 ? Math.max(-pos.x + margin, -overflowRight) : 0
    }

    function togglePopup() {
        if (menuPopup.visible) {
            menuPopup.close()
        } else if (root.count > 0) {
            positionPopup()
            menuPopup.open()
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: theme.radiusSm
        color: menuPopup.visible ? theme.surfaceHover
               : (triggerHover.hovered ? theme.surfaceHover : theme.surfaceRaised)
        border.width: 1
        border.color: menuPopup.visible ? theme.accent
                      : (triggerHover.hovered ? theme.borderStrong : theme.border)
        Behavior on border.color { ColorAnimation { duration: 95 } }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 10
            spacing: 8

            Label {
                Layout.fillWidth: true
                text: root.displayText
                color: theme.foreground
                font.pixelSize: root.fontSize
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }

            AppIcon {
                name: "chevron"
                size: 14
                color: menuPopup.visible ? theme.accent : theme.muted
                rotation: menuPopup.visible ? 180 : 0
                Behavior on rotation { NumberAnimation { duration: 110; easing.type: Easing.OutCubic } }
            }
        }
    }

    HoverHandler {
        id: triggerHover
        enabled: root.enabled
        cursorShape: root.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    TapHandler {
        enabled: root.enabled
        onTapped: {
            root.forceActiveFocus()
            root.togglePopup()
        }
    }

    Popup {
        id: menuPopup
        width: Math.max(root.width, 160)
        readonly property int rowH: 32
        readonly property int maxVisibleRows: 8
        readonly property int visibleRows: Math.min(root.count, maxVisibleRows)
        readonly property int desiredHeight: Math.max(44, visibleRows * rowH + Math.max(0, visibleRows - 1) * 2 + 12)
        height: desiredHeight
        x: 0
        y: root.height + 5
        padding: 5
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

        enter: Transition {
            NumberAnimation { property: "opacity"; from: 0.0; to: 1.0; duration: 85; easing.type: Easing.OutCubic }
        }
        exit: Transition {
            NumberAnimation { property: "opacity"; from: 1.0; to: 0.0; duration: 60 }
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
                color: theme.accent
            }
        }

        contentItem: ListView {
            id: listView
            clip: true
            model: root.model
            currentIndex: root.currentIndex
            spacing: 2
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: AppScrollBar {
                id: comboScroll
                policy: ScrollBar.AsNeeded
            }

            delegate: Item {
                id: optRow
                required property int index
                readonly property bool isCurrent: index === root.currentIndex
                readonly property string itemLabel: root.textForIndex(index)

                width: listView.width - (comboScroll.visible ? comboScroll.width + 4 : 0)
                height: menuPopup.rowH

                Rectangle {
                    anchors.fill: parent
                    radius: theme.radiusSm
                    color: optRow.isCurrent
                           ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16)
                           : (optHover.hovered ? theme.surfaceHover : Qt.rgba(theme.surfaceHover.r, theme.surfaceHover.g, theme.surfaceHover.b, 0))
                    border.width: optRow.isCurrent ? 1 : 0
                    border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.35)

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 8

                        Label {
                            Layout.fillWidth: true
                            text: optRow.itemLabel
                            elide: Text.ElideRight
                            font.pixelSize: root.fontSize
                            font.weight: optRow.isCurrent ? Font.DemiBold : Font.Normal
                            color: optRow.isCurrent ? theme.accent : theme.foreground
                        }

                        Rectangle {
                            visible: optRow.isCurrent
                            Layout.preferredWidth: 6
                            Layout.preferredHeight: 6
                            radius: 3
                            color: theme.accent
                        }
                    }
                }

                HoverHandler {
                    id: optHover
                    cursorShape: Qt.PointingHandCursor
                }

                TapHandler {
                    onTapped: {
                        root.activated(optRow.index)
                        menuPopup.close()
                    }
                }
            }
        }

        onOpened: {
            if (root.currentIndex >= 0 && root.currentIndex < root.count)
                listView.positionViewAtIndex(root.currentIndex, ListView.Contain)
        }
    }
}
