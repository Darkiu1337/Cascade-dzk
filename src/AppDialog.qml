import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Elevated modal dialog with Migaki's scrim,
// Escape handling, RTL mirroring, and right-aligned action footer.
Popup {
    id: root
    default property alias body: bodyColumn.data

    property string title: ""
    property string subtitle: ""
    property int dialogWidth: 520
    property string acceptText: qsTr("Save")
    property string cancelText: qsTr("Cancel")
    property bool showAccept: true
    property bool showCancel: true
    property bool acceptEnabled: true
    property bool danger: false
    property bool closeOnAccept: true
    signal accepted()

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft

    modal: true
    focus: true
    padding: 1
    parent: Overlay.overlay
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    x: Overlay.overlay ? Math.round((Overlay.overlay.width - width) / 2) : 0
    y: Overlay.overlay ? Math.round((Overlay.overlay.height - height) / 2) : 0
    width: Math.min((Overlay.overlay ? Overlay.overlay.width : 900) - 48, dialogWidth + 48)
    Overlay.modal: Rectangle { color: theme.scrim }

    enter: Transition {
        enabled: !theme.reducedMotion
        NumberAnimation { property: "opacity"; from: 0.0; to: 1.0; duration: 85; easing.type: Easing.OutCubic }
    }
    exit: Transition {
        enabled: !theme.reducedMotion
        NumberAnimation { property: "opacity"; from: 1.0; to: 0.0; duration: 55 }
    }

    background: Rectangle {
        color: theme.surface
        radius: theme.panelRadius
        border.width: 1
        border.color: theme.borderStrong
        clip: true
    }

    contentItem: ColumnLayout {
        id: frame
        spacing: 0
        implicitWidth: root.dialogWidth
        LayoutMirroring.enabled: root.rightToLeft
        LayoutMirroring.childrenInherit: true

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: root.subtitle !== "" ? 68 : 56

            ColumnLayout {
                anchors.left: parent.left
                anchors.leftMargin: 24
                anchors.right: closeButton.left
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                spacing: 3

                Label {
                    Layout.fillWidth: true
                    text: root.title
                    color: theme.foreground
                    font.pixelSize: theme.textSize + 5
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    text: root.subtitle
                    visible: root.subtitle !== ""
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    elide: Text.ElideRight
                }
            }

            AppIconButton {
                id: closeButton
                iconName: "close"
                tip: qsTr("Close")
                anchors.right: parent.right
                anchors.rightMargin: 14
                anchors.verticalCenter: parent.verticalCenter
                onClicked: root.close()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: theme.border
        }

        Flickable {
            id: bodyView
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(Math.ceil(bodyColumn.implicitHeight) + 40,
                                             Math.max(140, (Overlay.overlay ? Math.floor(Overlay.overlay.height) : 860) - 198))
            contentWidth: width
            contentHeight: Math.ceil(bodyColumn.implicitHeight) + 40
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: AppScrollBar {}

            ColumnLayout {
                id: bodyColumn
                x: 24
                y: 20
                width: bodyView.width - 48
                spacing: 14
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: theme.border
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 60
            color: Qt.rgba(theme.background.r, theme.background.g, theme.background.b, theme.light ? 0.35 : 0.45)
            topLeftRadius: 0
            topRightRadius: 0
            bottomLeftRadius: Math.max(0, theme.panelRadius - 1)
            bottomRightRadius: Math.max(0, theme.panelRadius - 1)

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 20
                anchors.rightMargin: 20
                spacing: 8
                Item { Layout.fillWidth: true }
                AppButton {
                    visible: root.showCancel
                    text: root.cancelText
                    ghost: true
                    onClicked: root.close()
                }
                AppButton {
                    visible: root.showAccept
                    text: root.acceptText
                    primary: !root.danger
                    danger: root.danger
                    enabled: root.acceptEnabled
                    onClicked: {
                        root.accepted()
                        if (root.closeOnAccept)
                            root.close()
                    }
                }
            }
        }
    }
}
