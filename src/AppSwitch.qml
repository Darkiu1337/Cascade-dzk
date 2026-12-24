import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Tactile Rune-style pill toggle switch (36x20 pill, opaque unchecked track, hover border, centered 14x14 thumb).
Item {
    id: control
    property string text: ""
    property string description: ""
    property bool checked: false
    property color accentColor: theme.accent

    signal toggled(bool checked)

    function toggle() {
        if (control.enabled)
            control.toggled(!control.checked)
    }

    implicitHeight: Math.max(24, row.implicitHeight)
    implicitWidth: row.implicitWidth
    opacity: enabled ? 1.0 : 0.45
    activeFocusOnTab: enabled
    Accessible.role: Accessible.CheckBox
    Accessible.name: control.text !== "" ? control.text : control.description
    Accessible.checkable: true
    Accessible.checked: control.checked
    Keys.onPressed: function(event) {
        if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            control.toggle()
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

    RowLayout {
        id: row
        anchors.fill: parent
        spacing: 12

        ColumnLayout {
            visible: control.text !== "" || control.description !== ""
            Layout.fillWidth: true
            spacing: 2
            Label {
                visible: control.text !== ""
                Layout.fillWidth: true
                text: control.text
                color: theme.foreground
                font.pixelSize: theme.textSize
                wrapMode: Text.Wrap
            }
            Label {
                visible: control.description !== ""
                Layout.fillWidth: true
                text: control.description
                color: theme.muted
                font.pixelSize: Math.max(10, theme.textSize - 1)
                wrapMode: Text.Wrap
            }
        }

        Item {
            Layout.preferredWidth: 36
            Layout.preferredHeight: 20
            Layout.alignment: Qt.AlignVCenter

            Rectangle {
                anchors.fill: parent
                radius: 10
                color: control.checked
                       ? control.accentColor
                       : (swHover.hovered ? theme.surfaceElevatedHover : theme.surfaceElevated)
                border.width: 1
                border.color: control.checked
                              ? control.accentColor
                              : (swHover.hovered ? theme.foreground : theme.borderStrong)
                Behavior on color {
                    enabled: !theme.reducedMotion
                    ColorAnimation { duration: 110 }
                }
                Behavior on border.color {
                    enabled: !theme.reducedMotion
                    ColorAnimation { duration: 95 }
                }

                Rectangle {
                    width: 14
                    height: 14
                    radius: 7
                    anchors.verticalCenter: parent.verticalCenter
                    x: control.checked ? parent.width - width - 3 : 3
                    color: control.checked ? theme.accentForeground : theme.foreground
                    border.width: control.checked ? 0 : 1
                    border.color: Qt.rgba(0, 0, 0, 0.18)
                    Behavior on x {
                        enabled: !theme.reducedMotion
                        NumberAnimation { duration: 110; easing.type: Easing.OutCubic }
                    }
                    Behavior on color {
                        enabled: !theme.reducedMotion
                        ColorAnimation { duration: 110 }
                    }
                }
            }
        }
    }

    HoverHandler {
        id: swHover
        enabled: control.enabled
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    TapHandler {
        gesturePolicy: TapHandler.ReleaseWithinBounds
        enabled: control.enabled
        onTapped: control.toggle()
    }
}
