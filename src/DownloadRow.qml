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
    required property string packageName
    required property int priority
    required property string checksumStatus
    required property bool archived
    required property bool extracted

    signal removeRequested(string id)
    signal deleteFileRequested(string id, string name)

    readonly property bool selected: backend.selectedId === downloadId
    readonly property bool active: status === "downloading" || status === "probing"
    readonly property color accentColor: Format.categoryColor(category, theme.colors)
    readonly property bool completed: status === "completed"
    readonly property bool failed: status === "failed"
    readonly property bool isArchive: /\.(zip|7z|rar|tar|gz|tgz|xz|txz|bz2|tbz2|zst)$/i.test(fileName)

    width: ListView.view ? ListView.view.width : 800
    height: 62

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        radius: theme.radiusSm
        color: root.selected ? theme.surface
               : hover.hovered ? theme.surfaceHover
                               : Qt.rgba(theme.surfaceHover.r, theme.surfaceHover.g, theme.surfaceHover.b, 0)
        border.width: 1
        border.color: root.selected
                      ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.48)
                      : (hover.hovered ? theme.border : "transparent")
        Behavior on color { ColorAnimation { duration: 60 } }
    }

    Rectangle {
        visible: root.selected
        width: 3
        height: parent.height - 22
        radius: 1.5
        color: theme.accent
        anchors.left: parent.left
        anchors.leftMargin: 10
        anchors.verticalCenter: parent.verticalCenter
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 20
        anchors.rightMargin: 16
        spacing: 12

        Rectangle {
            Layout.preferredWidth: 36
            Layout.preferredHeight: 36
            Layout.alignment: Qt.AlignVCenter
            radius: theme.radiusSm
            color: Qt.rgba(root.accentColor.r, root.accentColor.g, root.accentColor.b, 0.14)
            border.width: 1
            border.color: Qt.rgba(root.accentColor.r, root.accentColor.g, root.accentColor.b, 0.28)
            AppIcon {
                name: Format.categoryIcon(root.category)
                size: 17
                color: root.accentColor
                anchors.centerIn: parent
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: 0
            Layout.minimumWidth: 96
            Layout.alignment: Qt.AlignVCenter
            spacing: 3
            Label {
                Layout.fillWidth: true
                text: root.fileName !== "" ? root.fileName : root.url
                color: theme.foreground
                font.pixelSize: theme.textSize
                font.weight: Font.Medium
                elide: Text.ElideMiddle
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 5
                Label {
                    text: root.host
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    elide: Text.ElideRight
                    Layout.maximumWidth: 135
                }
                Label {
                    text: "·"
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    visible: root.host !== ""
                }
                Label {
                    text: root.failed ? root.error : Format.statusLabel(root.status)
                    color: root.failed ? theme.danger
                         : root.active ? Format.statusColor(root.status, theme.colors)
                         : root.completed ? theme.success
                         : theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    font.weight: (root.active || root.failed) ? Font.Medium : Font.Normal
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Label {
                    visible: root.packageName !== ""
                    text: "· " + root.packageName
                    color: theme.muted
                    font.pixelSize: Math.max(9, theme.textSize - 2)
                    elide: Text.ElideRight
                    Layout.maximumWidth: 110
                }
                Label {
                    visible: root.checksumStatus === "ok" || root.checksumStatus === "mismatch"
                    text: root.checksumStatus === "ok" ? "✓" : "!"
                    color: root.checksumStatus === "ok" ? theme.success : theme.danger
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    font.weight: Font.DemiBold
                }
            }
        }

        Label {
            Layout.preferredWidth: 68
            Layout.alignment: Qt.AlignVCenter
            horizontalAlignment: Text.AlignRight
            text: root.size > 0 ? Format.bytes(root.size) : "—"
            color: theme.muted
            font.pixelSize: Math.max(10, theme.textSize - 1)
        }

        ColumnLayout {
            Layout.fillWidth: false
            Layout.preferredWidth: 148
            Layout.alignment: Qt.AlignVCenter
            spacing: 5
            AppProgressBar {
                Layout.fillWidth: true
                value: root.progress
                indeterminate: root.active && root.progress < 0
                barColor: root.failed ? theme.danger
                         : root.completed ? theme.success
                         : root.paused ? theme.warning
                         : theme.accent
            }
            RowLayout {
                Layout.fillWidth: true
                Label {
                    text: root.active || root.completed || root.paused ? Format.percent(root.progress)
                          : root.status === "queued" ? qsTr("Waiting") : ""
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 2)
                }
                Item { Layout.fillWidth: true }
                Label {
                    visible: root.active && root.activeConnections > 0
                    text: root.activeConnections + "×"
                    color: theme.accent
                    font.pixelSize: Math.max(10, theme.textSize - 2)
                    font.weight: Font.DemiBold
                }
            }
        }

        // Speed / ETA / Completed checkmark — perfectly vertically centered
        Item {
            Layout.preferredWidth: 76
            Layout.preferredHeight: 32
            Layout.alignment: Qt.AlignVCenter

            AppIcon {
                visible: root.completed
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                name: "check"
                size: 16
                color: theme.success
            }

            ColumnLayout {
                visible: root.active
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignRight
                    text: root.speed > 0 ? Format.speed(root.speed) : ""
                    visible: text !== ""
                    color: theme.foreground
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    font.weight: Font.DemiBold
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignRight
                    text: root.eta >= 0 ? Format.eta(root.eta) : ""
                    visible: text !== ""
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 2)
                }
            }
        }

        RowLayout {
            Layout.fillWidth: false
            Layout.preferredWidth: 68
            Layout.alignment: Qt.AlignVCenter
            spacing: 4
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
                        backend.resumeDownload(root.downloadId)
                    else
                        backend.toggleDownload(root.downloadId)
                }
            }
            AppIconButton {
                iconName: "close"
                tip: qsTr("Remove")
                iconSize: 13
                opacity: hover.hovered || root.selected ? 1 : 0
                enabled: hover.hovered || root.selected
                onClicked: root.removeRequested(root.downloadId)
            }
        }
    }

    HoverHandler { id: hover }

    AppContextMenu {
        id: rowMenu
        items: [
            { text: qsTr("Open"), icon: "external", enabled: root.completed, action: function() { backend.openFile(root.downloadId) } },
            { text: qsTr("Show in folder"), icon: "folder", action: function() { backend.revealFile(root.downloadId) } },
            {
                text: root.failed ? qsTr("Retry") : (root.status === "paused" || root.status === "queued") ? qsTr("Resume") : qsTr("Pause"),
                icon: root.failed ? "refresh" : (root.status === "paused" || root.status === "queued") ? "play" : "pause",
                enabled: root.failed || !root.completed,
                action: function() {
                    if (root.failed)
                        backend.resumeDownload(root.downloadId)
                    else
                        backend.toggleDownload(root.downloadId)
                }
            },
            {
                text: qsTr("Move up"), icon: "chevron-up",
                enabled: !root.completed && !root.failed,
                action: function() { backend.moveDownload(root.downloadId, -1) }
            },
            {
                text: qsTr("Move down"), icon: "chevron-down",
                enabled: !root.completed && !root.failed,
                action: function() { backend.moveDownload(root.downloadId, 1) }
            },
            { text: qsTr("Restart from scratch"), icon: "refresh", action: function() { backend.restartDownload(root.downloadId) } },
            {
                text: qsTr("Verify checksum"), icon: "check",
                enabled: root.completed && root.checksumStatus !== "none",
                action: function() { backend.verifyDownload(root.downloadId) }
            },
            {
                text: qsTr("Extract archive"), icon: "archive",
                enabled: root.completed && root.isArchive && !root.extracted,
                action: function() { backend.extractDownload(root.downloadId) }
            },
            { text: qsTr("Download again"), icon: "download", enabled: root.completed, action: function() { backend.redownloadDownload(root.downloadId) } },
            { separator: true },
            { text: qsTr("Copy link"), icon: "link", action: function() { backend.copyText(root.url) } },
            { text: qsTr("Remove from list"), icon: "close", action: function() { backend.removeDownload(root.downloadId, false) } },
            { text: qsTr("Delete file…"), icon: "trash", danger: true, enabled: !root.archived, action: function() { root.deleteFileRequested(root.downloadId, root.fileName) } }
        ]
    }

    MouseArea {
        anchors.fill: parent
        z: -1
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: Qt.PointingHandCursor
        propagateComposedEvents: true
        onClicked: function(mouse) {
            if (mouse.button === Qt.RightButton) {
                rowMenu.openAt(mouse.x, mouse.y)
                return
            }
            backend.selectDownload(root.downloadId)
        }
        onDoubleClicked: function(mouse) {
            if (mouse.button === Qt.LeftButton && root.completed)
                backend.openFile(root.downloadId)
        }
    }
}
