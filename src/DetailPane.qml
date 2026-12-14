import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "Format.js" as Format

Item {
    id: root
    property var item: backend.detail
    signal closeRequested()
    signal deleteFileRequested(string id, string name)

    readonly property var segments: item.segments ? item.segments : []
    readonly property var history: item.speedHistory ? item.speedHistory : []
    readonly property bool active: item.status === "downloading" || item.status === "probing"
    readonly property color accentColor: Format.categoryColor(item.category, theme.colors)
    readonly property bool completed: item.status === "completed"
    readonly property bool failed: item.status === "failed"
    readonly property bool hasSegments: segments.length > 0 && !completed
    readonly property bool hasGraph: history.length >= 2 && active
    readonly property bool isArchive: /\.(zip|7z|rar|tar|gz|tgz|xz|txz|bz2|tbz2|zst)$/i.test(item.fileName || "")
    property string newUrl: ""
    property string currentItemId: ""
    property string renewCookies: ""

    Connections {
        target: backend
        function onDetailChanged() {
            const id = (root.item && root.item.id) ? root.item.id : ""
            if (id !== root.currentItemId) {
                root.currentItemId = id
                root.newUrl = ""
                renewField.text = ""
            }
        }
    }
    readonly property real peakSpeed: {
        let m = 0
        for (let i = 0; i < history.length; ++i)
            if (history[i] > m) m = history[i]
        return m
    }

    Rectangle {
        anchors.fill: parent
        color: theme.sidebar
    }

    Flickable {
        anchors.fill: parent
        anchors.bottomMargin: 58
        clip: true
        contentWidth: width
        contentHeight: content.implicitHeight + 24
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: AppScrollBar {}

        ColumnLayout {
            id: content
            width: parent.width
            spacing: 0

            // Header
            RowLayout {
                Layout.fillWidth: true
                Layout.margins: 16
                spacing: 10
                Rectangle {
                    Layout.preferredWidth: 40
                    Layout.preferredHeight: 40
                    radius: theme.radiusSm
                    color: Qt.rgba(root.accentColor.r, root.accentColor.g, root.accentColor.b, 0.14)
                    border.width: 1
                    border.color: Qt.rgba(root.accentColor.r, root.accentColor.g, root.accentColor.b, 0.3)
                    AppIcon {
                        name: Format.categoryIcon(root.item.category)
                        size: 20
                        color: root.accentColor
                        anchors.centerIn: parent
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    Label {
                        Layout.fillWidth: true
                        text: root.item.fileName || ""
                        color: theme.foreground
                        font.pixelSize: theme.textSize + 1
                        font.weight: Font.DemiBold
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Label {
                            text: root.item.host || ""
                            color: theme.muted
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        Rectangle {
                            visible: Boolean(root.item.status)
                            Layout.preferredHeight: 20
                            Layout.preferredWidth: chip.implicitWidth + 14
                            radius: 10
                            color: Qt.rgba(Format.statusColor(root.item.status, theme.colors).r,
                                           Format.statusColor(root.item.status, theme.colors).g,
                                           Format.statusColor(root.item.status, theme.colors).b, 0.14)
                            border.width: 1
                            border.color: Qt.rgba(Format.statusColor(root.item.status, theme.colors).r,
                                                  Format.statusColor(root.item.status, theme.colors).g,
                                                  Format.statusColor(root.item.status, theme.colors).b, 0.35)
                            Label {
                                id: chip
                                anchors.centerIn: parent
                                text: root.item.status ? Format.statusLabel(root.item.status) : ""
                                color: Format.statusColor(root.item.status, theme.colors)
                                font.pixelSize: Math.max(9, theme.textSize - 2)
                                font.weight: Font.DemiBold
                            }
                        }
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
                color: theme.border
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.margins: 14
                spacing: 12

                // Error banner (shown right at the top when failed)
                Rectangle {
                    visible: root.item.error !== undefined && root.item.error !== ""
                    Layout.fillWidth: true
                    implicitHeight: errLabel.implicitHeight + 20
                    radius: theme.radiusSm
                    color: Qt.rgba(theme.danger.r, theme.danger.g, theme.danger.b, 0.10)
                    border.width: 1
                    border.color: Qt.rgba(theme.danger.r, theme.danger.g, theme.danger.b, 0.35)

                    Label {
                        id: errLabel
                        anchors.fill: parent
                        anchors.margins: 10
                        text: root.item.error || ""
                        color: theme.danger
                        font.pixelSize: Math.max(10, theme.textSize - 1)
                        wrapMode: Text.Wrap
                    }
                }

                // Renew expired link without discarding the partial file
                Rectangle {
                    visible: (root.failed || root.item.status === "paused") && root.item.id !== undefined
                    Layout.fillWidth: true
                    implicitHeight: renewCol.implicitHeight + 22
                    radius: theme.radiusSm
                    color: theme.surface
                    border.width: 1
                    border.color: theme.border

                    ColumnLayout {
                        id: renewCol
                        anchors.fill: parent
                        anchors.margins: 11
                        spacing: 8
                        Label {
                            text: qsTr("Renew link")
                            color: theme.foreground
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            font.weight: Font.DemiBold
                        }
                        AppTextField {
                            id: renewField
                            Layout.fillWidth: true
                            compact: true
                            placeholderText: qsTr("Paste the new link to keep the partial download")
                            text: root.newUrl
                            onTextChanged: root.newUrl = text
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            AppButton {
                                text: qsTr("Update link")
                                small: true
                                primary: true
                                enabled: root.newUrl.trim() !== ""
                                onClicked: {
                                    backend.refreshDownloadUrl(root.item.id, root.newUrl.trim())
                                    root.newUrl = ""
                                    renewField.text = ""
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Keeps the existing .cascadepart when the server confirms it is the same file.")
                                color: theme.muted
                                font.pixelSize: Math.max(9, theme.textSize - 2)
                                wrapMode: Text.Wrap
                            }
                        }
                    }
                }

                // Live Segment Map Card (only shown when segmented transfer is active/resumable)
                Rectangle {
                    visible: root.hasSegments
                    Layout.fillWidth: true
                    implicitHeight: segCol.implicitHeight + 24
                    radius: theme.radiusSm
                    color: theme.surface
                    border.width: 1
                    border.color: theme.border

                    ColumnLayout {
                        id: segCol
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 8

                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                text: qsTr("Connections")
                                color: theme.muted
                                font.pixelSize: Math.max(10, theme.textSize - 1)
                                font.weight: Font.Medium
                            }
                            Item { Layout.fillWidth: true }
                            Label {
                                text: root.item.activeConnections > 0
                                      ? qsTr("%n active", "", root.item.activeConnections)
                                      : qsTr("%n connection(s)", "", root.item.connections || 1)
                                color: root.item.activeConnections > 0 ? theme.accent : theme.muted
                                font.pixelSize: Math.max(10, theme.textSize - 2)
                                font.weight: Font.Medium
                            }
                        }

                        Item {
                            id: mapTrack
                            Layout.fillWidth: true
                            Layout.preferredHeight: 12
                            clip: true

                            Rectangle {
                                anchors.fill: parent
                                radius: 3
                                color: theme.surfaceRaised
                                border.width: 1
                                border.color: theme.border
                            }

                            Repeater {
                                model: root.segments
                                Item {
                                    required property var modelData
                                    readonly property real total: root.item.size > 0 ? root.item.size : 1
                                    readonly property real segStart: Math.max(0, modelData.start || 0)
                                    readonly property real segEnd: Math.max(segStart, modelData.end || segStart)
                                    readonly property real segPos: Math.max(segStart, Math.min(segEnd, modelData.pos || segStart))
                                    readonly property real frac: (segEnd > segStart) ? ((segPos - segStart) / (segEnd - segStart)) : (modelData.done ? 1 : 0)
                                    x: (segStart / total) * mapTrack.width + 1
                                    width: Math.max(2, ((segEnd - segStart) / total) * mapTrack.width - 2)
                                    height: mapTrack.height

                                    Rectangle {
                                        anchors.fill: parent
                                        radius: 2
                                        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.06)
                                    }
                                    Rectangle {
                                        width: parent.width * parent.frac
                                        height: parent.height
                                        radius: 2
                                        color: modelData.done ? theme.success : theme.accent
                                    }
                                }
                            }
                        }
                    }
                }

                // Live Speed Graph Card (only when actively downloading with speed samples)
                Rectangle {
                    visible: root.hasGraph
                    Layout.fillWidth: true
                    implicitHeight: graphCol.implicitHeight + 24
                    radius: theme.radiusSm
                    color: theme.surface
                    border.width: 1
                    border.color: theme.border

                    ColumnLayout {
                        id: graphCol
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 6

                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                text: qsTr("Speed")
                                color: theme.muted
                                font.pixelSize: Math.max(10, theme.textSize - 1)
                                font.weight: Font.Medium
                            }
                            Item { Layout.fillWidth: true }
                            Label {
                                visible: root.peakSpeed > 0
                                text: Format.speed(root.peakSpeed)
                                color: theme.accent
                                font.pixelSize: Math.max(10, theme.textSize - 2)
                                font.weight: Font.Medium
                            }
                        }

                        Canvas {
                            id: graph
                            Layout.fillWidth: true
                            Layout.preferredHeight: 62
                            property var values: root.history
                            onValuesChanged: requestPaint()
                            onWidthChanged: requestPaint()
                            onPaint: {
                                const ctx = getContext("2d")
                                ctx.reset()
                                const w = width
                                const h = height
                                const values = graph.values || []

                                ctx.strokeStyle = Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                                ctx.lineWidth = 1
                                for (let g = 1; g <= 2; ++g) {
                                    const gy = Math.round((h / 3) * g) + 0.5
                                    ctx.beginPath()
                                    ctx.moveTo(0, gy)
                                    ctx.lineTo(w, gy)
                                    ctx.stroke()
                                }
                                ctx.beginPath()
                                ctx.moveTo(0, h - 0.5)
                                ctx.lineTo(w, h - 0.5)
                                ctx.stroke()

                                if (values.length < 2)
                                    return
                                let max = 1
                                for (let i = 0; i < values.length; ++i)
                                    max = Math.max(max, values[i])
                                const scaleMax = max * 1.12
                                const step = w / (values.length - 1)
                                const pts = []
                                for (let i = 0; i < values.length; ++i)
                                    pts.push({ x: i * step, y: h - (values[i] / scaleMax) * (h - 6) - 1 })

                                const traceCurve = function() {
                                    ctx.moveTo(pts[0].x, pts[0].y)
                                    for (let j = 1; j < pts.length - 1; ++j) {
                                        const mx = (pts[j].x + pts[j + 1].x) * 0.5
                                        const my = (pts[j].y + pts[j + 1].y) * 0.5
                                        ctx.quadraticCurveTo(pts[j].x, pts[j].y, mx, my)
                                    }
                                    const last = pts[pts.length - 1]
                                    ctx.lineTo(last.x, last.y)
                                }

                                const gradient = ctx.createLinearGradient(0, 0, 0, h)
                                gradient.addColorStop(0, Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.30))
                                gradient.addColorStop(1, Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.0))
                                ctx.beginPath()
                                ctx.moveTo(0, h)
                                ctx.lineTo(pts[0].x, pts[0].y)
                                for (let j = 1; j < pts.length - 1; ++j) {
                                    const mx = (pts[j].x + pts[j + 1].x) * 0.5
                                    const my = (pts[j].y + pts[j + 1].y) * 0.5
                                    ctx.quadraticCurveTo(pts[j].x, pts[j].y, mx, my)
                                }
                                ctx.lineTo(pts[pts.length - 1].x, pts[pts.length - 1].y)
                                ctx.lineTo(w, h)
                                ctx.closePath()
                                ctx.fillStyle = gradient
                                ctx.fill()

                                ctx.beginPath()
                                traceCurve()
                                ctx.strokeStyle = theme.accent
                                ctx.lineWidth = 1.8
                                ctx.lineJoin = "round"
                                ctx.lineCap = "round"
                                ctx.stroke()
                            }
                        }
                    }
                }

                // File Details Grid Card
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: metricsGrid.implicitHeight + 24
                    radius: theme.radiusSm
                    color: theme.surface
                    border.width: 1
                    border.color: theme.border

                    GridLayout {
                        id: metricsGrid
                        anchors.fill: parent
                        anchors.margins: 12
                        columns: 2
                        columnSpacing: 16
                        rowSpacing: 10

                        component Metric: ColumnLayout {
                            property string label
                            property string value
                            Layout.fillWidth: true
                            spacing: 2
                            Label { text: label; color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 2) }
                            Label { text: value; color: theme.foreground; font.pixelSize: theme.textSize; font.weight: Font.DemiBold; elide: Text.ElideRight; Layout.fillWidth: true }
                        }

                        Metric {
                            label: qsTr("Size")
                            value: root.item.size > 0 ? Format.bytes(root.item.size) : "—"
                        }
                        Metric {
                            label: root.completed ? qsTr("Category") : qsTr("Downloaded")
                            value: root.completed ? (root.item.category || "—") : Format.bytes(root.item.received)
                        }
                        Metric {
                            visible: root.active
                            label: qsTr("Speed")
                            value: root.item.speed > 0 ? Format.speed(root.item.speed) : "—"
                        }
                        Metric {
                            visible: root.active
                            label: qsTr("Time left")
                            value: root.item.eta >= 0 ? Format.eta(root.item.eta) : "—"
                        }
                        Metric {
                            label: qsTr("Added")
                            value: Format.shortDate(root.item.added)
                        }
                        Metric {
                            label: root.completed ? qsTr("Finished") : qsTr("Resumable")
                            value: root.completed
                                   ? (root.item.finished ? Format.shortDate(root.item.finished) : "—")
                                   : (root.item.resumable ? qsTr("Yes") : qsTr("No"))
                        }
                        Metric {
                            visible: (root.item.packageName || "") !== ""
                            label: qsTr("Package")
                            value: root.item.packageName || "—"
                        }
                    }
                }

                // Checksum & archive actions
                Rectangle {
                    visible: (root.item.checksumStatus !== undefined && root.item.checksumStatus !== "none")
                             || (root.completed && root.isArchive)
                    Layout.fillWidth: true
                    implicitHeight: verifyCol.implicitHeight + 22
                    radius: theme.radiusSm
                    color: theme.surface
                    border.width: 1
                    border.color: theme.border

                    ColumnLayout {
                        id: verifyCol
                        anchors.fill: parent
                        anchors.margins: 11
                        spacing: 8

                        RowLayout {
                            visible: root.item.checksumStatus !== undefined && root.item.checksumStatus !== "none"
                            Layout.fillWidth: true
                            spacing: 8
                            AppIcon {
                                name: root.item.checksumStatus === "ok" ? "check"
                                      : root.item.checksumStatus === "mismatch" ? "alert" : "file"
                                size: 15
                                color: root.item.checksumStatus === "ok" ? theme.success
                                       : root.item.checksumStatus === "mismatch" ? theme.danger
                                       : root.item.checksumStatus === "pending" ? theme.warning : theme.muted
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label {
                                    text: qsTr("Checksum") + " · " + (root.item.checksumAlgo || "").toUpperCase()
                                    color: theme.foreground
                                    font.pixelSize: Math.max(10, theme.textSize - 1)
                                    font.weight: Font.DemiBold
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: root.item.checksumStatus === "ok" ? qsTr("Verified")
                                          : root.item.checksumStatus === "mismatch" ? qsTr("Mismatch")
                                          : root.item.checksumStatus === "pending" ? qsTr("Verifying…")
                                          : root.item.checksumStatus === "error" ? qsTr("Verification failed")
                                          : qsTr("Not verified")
                                    color: root.item.checksumStatus === "ok" ? theme.success
                                           : root.item.checksumStatus === "mismatch" ? theme.danger
                                           : theme.muted
                                    font.pixelSize: Math.max(10, theme.textSize - 2)
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: (root.item.checksumActual || "") !== ""
                                    text: (root.item.checksumActual || "").slice(0, 24) + "…"
                                    color: theme.muted
                                    font.pixelSize: Math.max(9, theme.textSize - 2)
                                    font.family: theme.monoFont
                                    elide: Text.ElideMiddle
                                }
                            }
                            AppButton {
                                visible: root.completed && (root.item.checksumExpected || "") !== ""
                                text: qsTr("Verify again")
                                small: true
                                ghost: true
                                onClicked: backend.verifyDownload(root.item.id)
                            }
                        }

                        RowLayout {
                            visible: root.completed && root.isArchive
                            Layout.fillWidth: true
                            spacing: 8
                            AppIcon { name: "archive"; size: 15; color: theme.accent }
                            Label {
                                Layout.fillWidth: true
                                text: root.item.extracted ? qsTr("Archive extracted") : qsTr("Archive file")
                                color: theme.foreground
                                font.pixelSize: Math.max(10, theme.textSize - 1)
                            }
                            AppButton {
                                visible: !Boolean(root.item.extracted)
                                text: qsTr("Extract")
                                small: true
                                primary: true
                                onClicked: backend.extractDownload(root.item.id)
                            }
                        }
                    }
                }

                // Live per-download transfer controls (connections + speed cap)
                Rectangle {
                    visible: !root.completed && root.item.kind === "http" && root.item.id !== undefined
                    Layout.fillWidth: true
                    implicitHeight: ctrlCol.implicitHeight + 20
                    radius: theme.radiusSm
                    color: theme.surface
                    border.width: 1
                    border.color: theme.border

                    ColumnLayout {
                        id: ctrlCol
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 8

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Connections")
                                color: theme.muted
                                font.pixelSize: Math.max(10, theme.textSize - 1)
                            }
                            AppIconButton {
                                iconName: "minus"
                                iconSize: 13
                                enabled: (root.item.connections || 1) > 1
                                onClicked: backend.setDownloadConnections(root.item.id, (root.item.connections || 1) - 1)
                            }
                            Label {
                                Layout.preferredWidth: 26
                                horizontalAlignment: Text.AlignHCenter
                                text: root.item.connections || 1
                                color: theme.foreground
                                font.pixelSize: theme.textSize
                                font.weight: Font.DemiBold
                            }
                            AppIconButton {
                                iconName: "plus"
                                iconSize: 13
                                enabled: (root.item.connections || 1) < 16
                                onClicked: backend.setDownloadConnections(root.item.id, (root.item.connections || 1) + 1)
                            }
                        }

                        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.border }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Speed limit")
                                color: theme.muted
                                font.pixelSize: Math.max(10, theme.textSize - 1)
                            }
                            AppComboBox {
                                Layout.preferredWidth: 126
                                implicitHeight: 28
                                fontSize: Math.max(10, theme.textSize - 1)
                                property var limits: [0, 512 * 1024, 1024 * 1024, 5 * 1024 * 1024, 10 * 1024 * 1024, 25 * 1024 * 1024]
                                model: [qsTr("Unlimited"), "512 KiB/s", "1 MiB/s", "5 MiB/s", "10 MiB/s", "25 MiB/s"]
                                currentIndex: {
                                    const cur = root.item.speedLimit || 0
                                    const idx = limits.indexOf(cur)
                                    return idx >= 0 ? idx : 0
                                }
                                onActivated: function(idx) {
                                    backend.setDownloadSpeedLimit(root.item.id, limits[idx])
                                }
                            }
                        }

                        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.border }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Priority")
                                color: theme.muted
                                font.pixelSize: Math.max(10, theme.textSize - 1)
                            }
                            AppIconButton {
                                iconName: "chevron"
                                iconSize: 13
                                tip: qsTr("Move up")
                                onClicked: backend.moveDownload(root.item.id, -1)
                            }
                            AppComboBox {
                                Layout.preferredWidth: 100
                                implicitHeight: 28
                                fontSize: Math.max(10, theme.textSize - 1)
                                model: [qsTr("Low"), qsTr("Normal"), qsTr("High")]
                                currentIndex: root.item.priority !== undefined ? root.item.priority : 1
                                onActivated: function(idx) {
                                    backend.setDownloadPriority(root.item.id, idx)
                                }
                            }
                            AppIconButton {
                                iconName: "chevron"
                                iconSize: 13
                                rotation: 180
                                tip: qsTr("Move down")
                                onClicked: backend.moveDownload(root.item.id, 1)
                            }
                        }

                        AppSwitch {
                            Layout.fillWidth: true
                            text: qsTr("Extract when finished")
                            checked: root.item.extractAfter || false
                            onToggled: backend.setDownloadExtractAfter(root.item.id, checked)
                        }
                    }
                }

                // Location & Link card (click to copy)
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: pathCol.implicitHeight + 22
                    radius: theme.radiusSm
                    color: theme.surface
                    border.width: 1
                    border.color: theme.border

                    ColumnLayout {
                        id: pathCol
                        anchors.fill: parent
                        anchors.margins: 11
                        spacing: 8

                        Item {
                            Layout.fillWidth: true
                            implicitHeight: savePathCol.implicitHeight
                            ColumnLayout {
                                id: savePathCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                spacing: 2
                                Label {
                                    text: qsTr("Saved file")
                                    color: theme.muted
                                    font.pixelSize: Math.max(9, theme.textSize - 2)
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: root.item.savePath || ""
                                    color: savePathHover.hovered ? theme.accent : theme.foreground
                                    font.pixelSize: Math.max(10, theme.textSize - 2)
                                    font.family: theme.monoFont
                                    elide: Text.ElideMiddle
                                }
                            }
                            HoverHandler {
                                id: savePathHover
                                cursorShape: Qt.PointingHandCursor
                            }
                            TapHandler {
                                onTapped: if (root.item.savePath) backend.copyText(root.item.savePath)
                            }
                        }

                        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.border }

                        Item {
                            Layout.fillWidth: true
                            implicitHeight: sourceUrlCol.implicitHeight
                            ColumnLayout {
                                id: sourceUrlCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                spacing: 2
                                Label {
                                    text: qsTr("Source URL")
                                    color: theme.muted
                                    font.pixelSize: Math.max(9, theme.textSize - 2)
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: root.item.url || ""
                                    color: sourceUrlHover.hovered ? theme.accent : theme.muted
                                    font.pixelSize: Math.max(9, theme.textSize - 2)
                                    font.family: theme.monoFont
                                    elide: Text.ElideMiddle
                                }
                            }
                            HoverHandler {
                                id: sourceUrlHover
                                cursorShape: Qt.PointingHandCursor
                            }
                            TapHandler {
                                onTapped: if (root.item.url) backend.copyText(root.item.url)
                            }
                        }
                    }
                }
            }
        }
    }

    // Pinned footer action bar
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 58
        color: theme.surface
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: 1
            color: theme.border
        }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 14
            anchors.rightMargin: 14
            spacing: 6
            AppButton {
                primary: true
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
                        backend.resumeDownload(root.item.id)
                    else
                        backend.toggleDownload(root.item.id)
                }
            }
            Item { Layout.fillWidth: true }
            AppIconButton {
                visible: root.failed || root.item.status === "paused"
                iconName: "refresh"
                tip: qsTr("Restart from scratch")
                onClicked: backend.restartDownload(root.item.id)
            }
            AppIconButton {
                visible: root.completed
                iconName: "download"
                tip: qsTr("Download again")
                onClicked: backend.redownloadDownload(root.item.id)
            }
            AppIconButton {
                iconName: "folder"
                tip: qsTr("Show in folder")
                onClicked: backend.revealFile(root.item.id)
            }
            AppIconButton {
                iconName: "link"
                tip: qsTr("Copy link")
                onClicked: backend.copyText(root.item.url)
            }
            AppIconButton {
                iconName: "trash"
                tip: qsTr("Delete file…")
                danger: true
                enabled: !Boolean(root.item.archived)
                onClicked: root.deleteFileRequested(root.item.id, root.item.fileName || "")
            }
        }
    }
}
