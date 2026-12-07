import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A dialog that draws its own surface (Material's leaves the content area
// see-through with a custom window color), takes Escape from the keyboard,
// and keeps actions in one right-aligned footer.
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

    modal: true
    focus: true
    padding: 0
    closePolicy: Popup.CloseOnEscape
    anchors.centerIn: Overlay.overlay
    width: Math.min((Overlay.overlay ? Overlay.overlay.width : 900) - 56, dialogWidth + 48)
    Material.roundedScale: Math.min(12, theme.radius)

    background: Rectangle {
        color: theme.background
        radius: Math.min(12, theme.radius)
        border.width: 1
        border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.14)
    }

    contentItem: ColumnLayout {
        id: frame
        spacing: 0
        implicitWidth: root.dialogWidth

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: root.subtitle !== "" ? 66 : 54

            Label {
                text: root.title
                color: theme.foreground
                font.pixelSize: 17
                font.weight: Font.DemiBold
                anchors.left: parent.left
                anchors.leftMargin: 24
                anchors.right: closeButton.left
                anchors.rightMargin: 12
                anchors.top: parent.top
                anchors.topMargin: root.subtitle !== "" ? 13 : 18
                elide: Text.ElideRight
            }
            Label {
                text: root.subtitle
                visible: root.subtitle !== ""
                color: theme.colors.muted
                font.pixelSize: 11
                anchors.left: parent.left
                anchors.leftMargin: 24
                anchors.right: parent.right
                anchors.rightMargin: 24
                anchors.top: parent.top
                anchors.topMargin: 36
                elide: Text.ElideRight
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
            color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.09)
        }

        Flickable {
            id: bodyView
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(bodyColumn.implicitHeight + 40,
                                             Math.max(120, (Overlay.overlay ? Overlay.overlay.height : 860) - 190))
            contentWidth: width
            contentHeight: bodyColumn.implicitHeight + 40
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
            color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.09)
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 16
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
