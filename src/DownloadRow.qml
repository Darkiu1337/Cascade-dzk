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
    required property real torrentUploadRate
    required property real torrentRatio
    required property int torrentPeers
    required property int torrentSeeds
    required property real torrentUploaded
    required property real torrentDownloaded
    required property real torrentSeedSeconds
    required property string torrentInfoHash
    required property string torrentTracker
    required property bool torrentMetadataAvailable
    required property bool torrentPayloadComplete
    required property bool removing

    signal removeRequested(string id)
    signal deleteFileRequested(string id, string name)
    signal contextMenuRequested(var rowData, real px, real py)

    readonly property bool selected: backend.selectedId === downloadId
    readonly property bool active: status === "downloading" || status === "probing"
    readonly property bool seeding: status === "seeding"
    readonly property color accentColor: Format.categoryColor(category, theme.colors)
    readonly property bool completed: status === "completed"
    readonly property bool failed: status === "failed"
    readonly property bool isArchive: /\.(zip|7z|rar|tar|gz|tgz|xz|txz|bz2|tbz2|zst)$/i.test(fileName)
    readonly property bool compactRow: width < 650

    width: ListView.view ? ListView.view.width : 800
    height: 62
    clip: true

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: root.compactRow ? 6 : 10
        anchors.rightMargin: root.compactRow ? 6 : 10
        radius: theme.controlRadius
        color: root.selected ? theme.surfaceElevated
               : hover.hovered ? theme.surface
                               : theme.background
        border.width: 1
        border.color: root.selected
                      ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.48)
                      : (hover.hovered
                         ? theme.borderSubtle
                         : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0))
        Behavior on color {
            enabled: !theme.reducedMotion
            ColorAnimation { duration: 75 }
        }
        Behavior on border.color {
            enabled: !theme.reducedMotion
            ColorAnimation { duration: 75 }
        }
    }

    Rectangle {
        visible: root.selected
        width: 3
        height: parent.height - 22
        radius: 1.5
        color: theme.accent
        anchors.left: parent.left
        anchors.leftMargin: root.compactRow ? 6 : 10
        anchors.verticalCenter: parent.verticalCenter
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: root.compactRow ? 14 : 20
        anchors.rightMargin: root.compactRow ? 12 : 16
        spacing: root.compactRow ? 8 : 10

        Rectangle {
            Layout.preferredWidth: 36
            Layout.preferredHeight: 36
            Layout.alignment: Qt.AlignVCenter
            radius: theme.controlRadius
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
            Layout.minimumWidth: 72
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
                    visible: root.host !== ""
                    text: root.host
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    elide: Text.ElideRight
                    Layout.maximumWidth: root.compactRow ? 96 : 135
                }
                Label {
                    text: "·"
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    visible: root.host !== ""
                }
                Label {
                    text: root.removing ? qsTr("Removing…") : (root.failed ? root.error : Format.statusLabel(root.status, root.kind))
                    color: root.failed ? theme.danger
                         : root.active ? Format.statusColor(root.status, theme.colors)
                         : root.seeding ? theme.success
                         : root.completed ? theme.success
                         : theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    font.weight: (root.active || root.seeding || root.failed) ? Font.Medium : Font.Normal
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Label {
                    visible: root.compactRow && root.size > 0
                    text: "· " + Format.bytes(root.size)
                    color: theme.muted
                    font.pixelSize: Math.max(9, theme.textSize - 2)
                    font.family: theme.monoFont
                }
                Label {
                    visible: !root.compactRow && root.packageName !== ""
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
            visible: !root.compactRow
            Layout.preferredWidth: 62
            Layout.alignment: Qt.AlignVCenter
            horizontalAlignment: Text.AlignRight
            text: root.size > 0 ? Format.bytes(root.size) : "—"
            color: theme.muted
            font.pixelSize: Math.max(10, theme.textSize - 1)
            font.family: theme.monoFont
        }

        ColumnLayout {
            Layout.fillWidth: false
            Layout.preferredWidth: root.compactRow ? 92 : 128
            Layout.alignment: Qt.AlignVCenter
            spacing: 5
            AppProgressBar {
                Layout.fillWidth: true
                value: root.seeding ? 1.0 : root.progress
                indeterminate: root.active && root.progress < 0
                barColor: root.failed ? theme.danger
                         : root.seeding ? theme.success
                         : root.completed ? theme.success
                         : root.paused ? theme.warning
                         : theme.accent
            }
            RowLayout {
                Layout.fillWidth: true
                Label {
                    text: root.seeding ? Format.percent(1) : (root.active || root.completed || root.paused ? Format.percent(root.progress)
                          : root.status === "queued" ? qsTr("Waiting") : "")
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 2)
                    font.family: theme.monoFont
                }
                Item { Layout.fillWidth: true }
                Label {
                    visible: root.active && root.activeConnections > 0
                    text: root.activeConnections + "×"
                    color: theme.accent
                    font.pixelSize: Math.max(10, theme.textSize - 2)
                    font.family: theme.monoFont
                    font.weight: Font.DemiBold
                }
            }
        }

        // Speed / ETA / Completed checkmark — fixed-height stack so live ticks never jitter
        Item {
            Layout.preferredWidth: root.compactRow ? 76 : 86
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
                    Layout.preferredHeight: Math.max(14, theme.textSize + 2)
                    horizontalAlignment: Text.AlignRight
                    verticalAlignment: Text.AlignVCenter
                    text: root.speed > 0 ? Format.speed(root.speed) : ""
                    color: theme.foreground
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    font.family: theme.monoFont
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.max(12, theme.textSize)
                    horizontalAlignment: Text.AlignRight
                    verticalAlignment: Text.AlignVCenter
                    text: root.eta >= 0 ? Format.eta(root.eta) : ""
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 2)
                    font.family: theme.monoFont
                    elide: Text.ElideRight
                }
            }

            ColumnLayout {
                visible: root.seeding
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2
                Label {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.max(14, theme.textSize + 1)
                    horizontalAlignment: Text.AlignRight
                    verticalAlignment: Text.AlignVCenter
                    text: "↑ " + (root.torrentUploadRate > 0 ? Format.speed(root.torrentUploadRate) : "—")
                    color: theme.foreground
                    font.pixelSize: Math.max(10, theme.textSize - 2)
                    font.family: theme.monoFont
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.max(12, theme.textSize)
                    horizontalAlignment: Text.AlignRight
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Ratio") + " " + Number(root.torrentRatio || 0).toFixed(2)
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 2)
                    font.family: theme.monoFont
                    elide: Text.ElideRight
                }
            }
        }

        RowLayout {
            Layout.fillWidth: false
            Layout.preferredWidth: 62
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
                enabled: !root.removing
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
                enabled: (hover.hovered || root.selected) && !root.removing
                onClicked: root.removeRequested(root.downloadId)
            }
        }
    }

    HoverHandler { id: hover }

    MouseArea {
        anchors.fill: parent
        z: -1
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: Qt.PointingHandCursor
        propagateComposedEvents: true
        onClicked: function(mouse) {
            if (mouse.button === Qt.RightButton) {
                const pos = root.mapToItem(null, mouse.x, mouse.y)
                root.contextMenuRequested({
                    downloadId: root.downloadId,
                    fileName: root.fileName,
                    url: root.url,
                    status: root.status,
                    kind: root.kind,
                    completed: root.completed,
                    failed: root.failed,
                    seeding: root.seeding,
                    removing: root.removing,
                    archived: root.archived,
                    extracted: root.extracted,
                    isArchive: root.isArchive,
                    checksumStatus: root.checksumStatus
                }, pos.x, pos.y)
                return
            }
            backend.selectDownload(root.downloadId)
        }
        onDoubleClicked: function(mouse) {
            if (mouse.button === Qt.LeftButton && root.completed && !root.removing)
                backend.openFile(root.downloadId)
        }
    }
}
