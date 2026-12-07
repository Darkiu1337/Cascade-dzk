import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "Format.js" as Format

Item {
    id: root
    property var item: backend.detail
    signal closeRequested()

    readonly property var segments: item.segments ? item.segments : []
    readonly property var history: item.speedHistory ? item.speedHistory : []
    readonly property bool active: item.status === "downloading" || item.status === "probing"
    readonly property color accentColor: Format.categoryColor(item.category, theme.colors)
    readonly property bool completed: item.status === "completed"
    readonly property bool failed: item.status === "failed"

    Rectangle {
        anchors.fill: parent
        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.022)
    }

    Flickable {
        anchors.fill: parent
        anchors.bottomMargin: 56
        clip: true
        contentWidth: width
        contentHeight: content.implicitHeight + 120
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: AppScrollBar {}

        ColumnLayout {
            id: content
            width: parent.width
            spacing: 0

            // Header
            RowLayout {
                Layout.fillWidth: true
                Layout.margins: 18
                spacing: 10
                Rectangle {
                    Layout.preferredWidth: 38
                    Layout.preferredHeight: 38
                    radius: Math.min(9, theme.radius)
                    color: Qt.rgba(root.accentColor.r, root.accentColor.g, root.accentColor.b, 0.14)
                    AppIcon {
                        name: Format.categoryIcon(root.item.category)
                        size: 19
                        color: root.accentColor
                        anchors.centerIn: parent
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        text: root.item.fileName || ""
                        color: theme.foreground
                        font.pixelSize: 13
                        font.weight: Font.DemiBold
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        text: root.item.host || ""
                        color: theme.colors.muted
                        font.pixelSize: 10
                        elide: Text.ElideRight
                    }
                }
                AppIconButton {
                    iconName: "close"
                    tip: qsTr("Close")
                    onClicked: root.closeRequested()
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.margins: 18
                spacing: 14

                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        text: root.active || root.completed ? Format.percent(root.item.progress)
                              : root.failed ? "!" : "—"
                        color: root.failed ? theme.colors.red : theme.foreground
                        font.pixelSize: 26
                        font.weight: Font.DemiBold
                    }
                    Label {
                        text: qsTr("of %1").arg(Format.bytes(root.item.size))
                        color: theme.colors.muted
                        font.pixelSize: 11
                        Layout.alignment: Qt.AlignBottom
                        Layout.bottomMargin: 5
                    }
                    Item { Layout.fillWidth: true }
                    Rectangle {
                        Layout.preferredHeight: 22
                        Layout.preferredWidth: chip.implicitWidth + 16
                        radius: 11
                        color: Qt.rgba(Format.statusColor(root.item.status, theme.colors).r,
                                       Format.statusColor(root.item.status, theme.colors).g,
                                       Format.statusColor(root.item.status, theme.colors).b, 0.13)
                        Label {
                            id: chip
                            anchors.centerIn: parent
                            text: root.item.status ? Format.statusLabel(root.item.status) : ""
                            color: Format.statusColor(root.item.status, theme.colors)
                            font.pixelSize: 10
                            font.weight: Font.Medium
                        }
                    }
                }

                AppProgressBar {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 6
                    value: root.item.progress !== undefined ? root.item.progress : 0
                    indeterminate: root.active && root.item.progress < 0
                    barColor: root.failed ? theme.colors.red
                             : root.completed ? theme.colors.green
                             : theme.accent
                }

                // File map: one cell per byte range, its fill is that range's progress.
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label {
                        text: qsTr("Connections")
                        color: theme.colors.muted
                        font.pixelSize: 10
                        font.letterSpacing: 0.6
                    }
                    Row {
                        id: mapRow
                        Layout.fillWidth: true
                        Layout.preferredHeight: 12
                        spacing: 2
                        Repeater {
                            model: root.segments
                            Rectangle {
                                required property var modelData
                                required property int index
                                readonly property real total: root.item.size > 0 ? root.item.size : 1
                                width: Math.max(2, (modelData.end - modelData.start) / total * mapRow.width - 2)
                                height: mapRow.height
                                radius: 2
                                color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                                Rectangle {
                                    width: parent.width * (modelData.progress !== undefined ? modelData.progress : 0)
                                    height: parent.height
                                    radius: 2
                                    color: modelData.done ? theme.colors.green : theme.accent
                                    opacity: modelData.done ? 1 : 0.85
                                }
                            }
                        }
                        Rectangle {
                            visible: root.segments.length === 0
                            width: mapRow.width
                            height: mapRow.height
                            radius: 2
                            color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                        }
                    }
                    Label {
                        text: root.item.activeConnections > 0
                              ? qsTr("%1 connection(s) open").arg(root.item.activeConnections)
                              : root.item.connections + " " + qsTr("connection(s) allowed")
                        color: theme.colors.muted
                        font.pixelSize: 10
                    }
                }

                // Speed graph
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 5
                    Label {
                        text: qsTr("Speed")
                        color: theme.colors.muted
                        font.pixelSize: 10
                        font.letterSpacing: 0.6
                    }
                    Canvas {
                        id: graph
                        Layout.fillWidth: true
                        Layout.preferredHeight: 54
                        property var values: root.history
                        onValuesChanged: requestPaint()
                        onWidthChanged: requestPaint()
                        onPaint: {
                            var ctx = getContext("2d")
                            ctx.reset()
                            var w = width, h = height
                            var values = graph.values || []
                            ctx.strokeStyle = Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.10)
                            ctx.lineWidth = 1
                            ctx.beginPath()
                            ctx.moveTo(0, h - 0.5)
                            ctx.lineTo(w, h - 0.5)
                            ctx.stroke()
                            if (values.length < 2)
                                return
                            var max = 1
                            for (var i = 0; i < values.length; i++)
                                max = Math.max(max, values[i])
                            var step = w / (values.length - 1)
                            var gradient = ctx.createLinearGradient(0, 0, 0, h)
                            gradient.addColorStop(0, Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.28))
                            gradient.addColorStop(1, Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.0))
                            ctx.beginPath()
                            ctx.moveTo(0, h)
                            for (var j = 0; j < values.length; j++)
                                ctx.lineTo(j * step, h - (values[j] / max) * (h - 3))
                            ctx.lineTo(w, h)
                            ctx.closePath()
                            ctx.fillStyle = gradient
                            ctx.fill()
                            ctx.beginPath()
                            for (var k = 0; k < values.length; k++) {
                                var x = k * step
                                var y = h - (values[k] / max) * (h - 3)
                                if (k === 0)
                                    ctx.moveTo(x, y)
                                else
                                    ctx.lineTo(x, y)
                            }
                            ctx.strokeStyle = theme.accent
                            ctx.lineWidth = 1.6
                            ctx.lineJoin = "round"
                            ctx.stroke()
                        }
                    }
                }

                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 18
                    rowSpacing: 9

                    component Metric: ColumnLayout {
                        property string label
                        property string value
                        Layout.fillWidth: true
                        spacing: 1
                        Label { text: label; color: theme.colors.muted; font.pixelSize: 10 }
                        Label { text: value; color: theme.foreground; font.pixelSize: 12; font.weight: Font.Medium }
                    }

                    Metric { label: qsTr("Downloaded"); value: Format.bytes(root.item.received) }
                    Metric {
                        label: qsTr("Speed")
                        value: root.item.speed > 0 ? Format.speed(root.item.speed) : "—"
                    }
                    Metric {
                        label: qsTr("Time left")
                        value: root.item.eta >= 0 && root.active ? Format.eta(root.item.eta) : "—"
                    }
                    Metric {
                        label: qsTr("Added")
                        value: Format.shortDate(root.item.added)
                    }
                }

                Label {
                    visible: root.item.error !== undefined && root.item.error !== ""
                    Layout.fillWidth: true
                    text: root.item.error || ""
                    color: theme.colors.red
                    font.pixelSize: 10
                    wrapMode: Text.Wrap
                }

                Label {
                    Layout.fillWidth: true
                    text: root.item.savePath || ""
                    color: theme.colors.muted
                    font.pixelSize: 10
                    elide: Text.ElideMiddle
                }
            }
        }
    }

    // Pinned actions: they stay put while the file details scroll.
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 56
        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.03)
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: 1
            color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
        }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 18
            anchors.rightMargin: 18
            spacing: 6
            AppButton {
                primary: true
                small: true
                iconName: root.completed ? "external"
                          : root.failed ? "refresh"
                          : root.item.status === "paused" || root.item.status === "queued" ? "play"
                          : "pause"
                text: root.completed ? qsTr("Open")
                      : root.failed ? qsTr("Retry")
                      : root.item.status === "paused" || root.item.status === "queued" ? qsTr("Resume")
                      : qsTr("Pause")
                onClicked: {
                    if (root.completed)
                        backend.openFile(root.item.id)
                    else if (root.failed)
                        backend.restartDownload(root.item.id)
                    else
                        backend.toggleDownload(root.item.id)
                }
            }
            Item { Layout.fillWidth: true }
            AppIconButton {
                iconName: "folder"
                tip: qsTr("Show in folder")
                onClicked: backend.openFolderFor(root.item.id)
            }
            AppIconButton {
                iconName: "link"
                tip: qsTr("Copy link")
                onClicked: backend.copyText(root.item.url)
            }
            AppIconButton {
                iconName: "trash"
                tip: qsTr("Remove")
                danger: true
                onClicked: backend.removeDownload(root.item.id, false)
            }
        }
    }
}
