import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "Format.js" as Format

Item {
    id: root
    required property string downloadId
    required property string fileName
    required property string url
    required property string host
    required property string status
    required property real size
    required property real received
    required property real progress
    required property real speed
    required property real eta
    required property string category
    required property string kind
    required property string error
    required property string savePath
    required property int activeConnections
    required property bool paused

    signal contextRequested(string id, real x, real y)
    signal removeRequested(string id)

    readonly property bool selected: backend.selectedId === downloadId
    readonly property bool active: status === "downloading" || status === "probing"
    readonly property color accentColor: Format.categoryColor(category, theme.colors)
    readonly property bool completed: status === "completed"
    readonly property bool failed: status === "failed"

    width: ListView.view ? ListView.view.width : 800
    height: 58

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: 6
        anchors.rightMargin: 6
        radius: Math.min(8, theme.radius)
        color: root.selected
               ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.10)
               : hover.hovered
                 ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.045)
                 : "transparent"
        Behavior on color { ColorAnimation { duration: 90 } }
    }

    Rectangle {
        visible: root.selected
        width: 2
        height: parent.height - 18
        radius: 1
        color: theme.accent
        anchors.left: parent.left
        anchors.leftMargin: 6
        anchors.verticalCenter: parent.verticalCenter
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 18
        anchors.rightMargin: 14
        spacing: 12

        Rectangle {
            Layout.preferredWidth: 34
            Layout.preferredHeight: 34
            radius: Math.min(8, theme.radius)
            color: Qt.rgba(root.accentColor.r, root.accentColor.g, root.accentColor.b, 0.13)
            AppIcon {
                name: Format.categoryIcon(root.category)
                size: 17
                color: root.accentColor
                anchors.centerIn: parent
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 90
            spacing: 3
            Label {
                Layout.fillWidth: true
                text: root.fileName
                color: theme.foreground
                font.pixelSize: 12
                font.weight: Font.Medium
                elide: Text.ElideMiddle
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 5
                Label {
                    text: root.host
                    color: theme.colors.muted
                    font.pixelSize: 10
                    elide: Text.ElideRight
                    Layout.maximumWidth: 180
                }
                Label {
                    text: "·"
                    color: theme.colors.muted
                    font.pixelSize: 10
                    visible: root.host !== ""
                }
                Label {
                    text: root.failed ? root.error : Format.statusLabel(root.status)
                    color: root.failed ? theme.colors.red
                         : root.active ? Format.statusColor(root.status, theme.colors)
                         : theme.colors.muted
                    font.pixelSize: 10
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
            }
        }

        Label {
            Layout.preferredWidth: 66
            horizontalAlignment: Text.AlignRight
            text: root.size > 0 ? Format.bytes(root.size) : "—"
            color: theme.colors.muted
            font.pixelSize: 10
        }

        ColumnLayout {
            Layout.preferredWidth: 132
            spacing: 5
            AppProgressBar {
                Layout.fillWidth: true
                value: root.progress
                indeterminate: root.active && root.progress < 0
                barColor: root.failed ? theme.colors.red
                         : root.completed ? theme.colors.green
                         : root.paused ? theme.colors.yellow
                         : theme.accent
            }
            RowLayout {
                Layout.fillWidth: true
                Label {
                    text: root.active || root.completed ? Format.percent(root.progress)
                          : root.status === "queued" ? qsTr("Waiting") : ""
                    color: theme.colors.muted
                    font.pixelSize: 10
                }
                Item { Layout.fillWidth: true }
                Label {
                    visible: root.active && root.activeConnections > 0
                    text: root.activeConnections + "×"
                    color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.8)
                    font.pixelSize: 10
                }
            }
        }

        ColumnLayout {
            Layout.preferredWidth: 76
            spacing: 2
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignRight
                text: root.active && root.speed > 0 ? Format.speed(root.speed) : (root.completed ? "✓" : "")
                color: root.completed ? theme.colors.green : theme.foreground
                font.pixelSize: 10
                font.weight: Font.Medium
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignRight
                text: root.active && root.eta >= 0 ? Format.eta(root.eta) : ""
                color: theme.colors.muted
                font.pixelSize: 10
            }
        }

        RowLayout {
            Layout.preferredWidth: 66
            spacing: 2
            AppIconButton {
                iconName: root.completed ? "folder"
                          : root.failed ? "refresh"
                          : root.paused || root.status === "queued" ? "play"
                          : "pause"
                tip: root.completed ? qsTr("Show in folder")
                     : root.failed ? qsTr("Try again")
                     : root.paused || root.status === "queued" ? qsTr("Resume")
                     : qsTr("Pause")
                iconSize: 15
                onClicked: {
                    if (root.completed)
                        backend.revealFile(root.downloadId)
                    else if (root.failed)
                        backend.restartDownload(root.downloadId)
                    else
                        backend.toggleDownload(root.downloadId)
                }
            }
            AppIconButton {
                iconName: "close"
                tip: qsTr("Remove")
                iconSize: 13
                opacity: hover.hovered ? 1 : 0
                enabled: hover.hovered
                onClicked: root.removeRequested(root.downloadId)
            }
        }
    }

    HoverHandler { id: hover }

    Menu {
        id: rowMenu
        background: Rectangle {
            implicitWidth: 210
            color: theme.colors.darker_background || theme.background
            radius: Math.min(8, theme.radius)
            border.width: 1
            border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.12)
        }
        MenuItem {
            text: qsTr("Open")
            enabled: root.completed
            onTriggered: backend.openFile(root.downloadId)
        }
        MenuItem {
            text: qsTr("Show in folder")
            onTriggered: backend.openFolderFor(root.downloadId)
        }
        MenuItem {
            text: root.status === "paused" || root.status === "queued" ? qsTr("Resume") : qsTr("Pause")
            enabled: !root.completed && !root.failed
            onTriggered: backend.toggleDownload(root.downloadId)
        }
        MenuItem {
            text: qsTr("Retry from scratch")
            onTriggered: backend.restartDownload(root.downloadId)
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Copy link")
            onTriggered: backend.copyText(root.url)
        }
        MenuItem {
            text: qsTr("Remove from list")
            onTriggered: backend.removeDownload(root.downloadId, false)
        }
        MenuItem {
            text: qsTr("Delete file…")
            onTriggered: backend.removeDownload(root.downloadId, true)
        }
    }

    MouseArea {
        anchors.fill: parent
        z: -1
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: Qt.PointingHandCursor
        propagateComposedEvents: true
        onClicked: function(mouse) {
            backend.selectDownload(root.downloadId)
            if (mouse.button === Qt.RightButton) {
                rowMenu.x = mouse.x
                rowMenu.y = mouse.y
                rowMenu.open()
            }
        }
        onDoubleClicked: {
            if (root.completed)
                backend.openFile(root.downloadId)
        }
    }
}
