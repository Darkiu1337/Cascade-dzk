import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    property string label: ""
    property string iconName: ""
    property int count: 0
    property bool selected: false
    property color dotColor: "transparent"
    signal clicked()

    implicitHeight: 32
    implicitWidth: parent ? parent.width : 180

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        radius: Math.min(7, theme.radius)
        color: root.selected
               ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.13)
               : hover.hovered
                 ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.06)
                 : "transparent"
    }

    Rectangle {
        visible: root.selected
        width: 2
        height: 16
        radius: 1
        color: theme.accent
        anchors.left: parent.left
        anchors.leftMargin: 8
        anchors.verticalCenter: parent.verticalCenter
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 18
        anchors.rightMargin: 12
        spacing: 9

        AppIcon {
            visible: root.iconName !== ""
            name: root.iconName
            size: 14
            color: root.selected ? theme.accent : theme.colors.muted
            Layout.alignment: Qt.AlignVCenter
        }
        Rectangle {
            visible: root.dotColor !== "transparent"
            Layout.preferredWidth: 7
            Layout.preferredHeight: 7
            radius: 3.5
            color: root.dotColor
            Layout.alignment: Qt.AlignVCenter
        }
        Label {
            text: root.label
            color: root.selected ? theme.foreground : theme.colors.dark_foreground || theme.colors.muted
            font.pixelSize: 12
            font.weight: root.selected ? Font.Medium : Font.Normal
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
        Label {
            visible: root.count > 0
            text: root.count
            color: root.selected ? theme.accent : theme.colors.muted
            font.pixelSize: 10
            font.weight: Font.Medium
        }
    }

    HoverHandler { id: hover }
    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        onClicked: root.clicked()
    }
}
