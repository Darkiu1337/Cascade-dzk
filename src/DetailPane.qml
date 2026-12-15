import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "Format.js" as Format

Item {
    id: root
    // The backend emits the whole detail map on every progress tick, even for
    // fields that did not change. Refresh the hidden pane's bindings not at
    // all, and mirror the map into guarded primitives so bindings that only
    // depend on static fields (dates, status, name, category) are not
    // re-evaluated on every tick.
    readonly property var emptyItem: ({})
    readonly property var emptyList: []
    readonly property var emptySegment: ({})
    property var item: visible ? backend.detail : emptyItem
    signal closeRequested()
    signal deleteFileRequested(string id, string name)

    property string itId: ""
    property string itStatus: ""
    property string itChecksumStatus: "none"
    property int itConnections: 0
    property string itUrl: ""
    property real itSize: 0
    property string itSavePath: ""
    property string itFileName: ""
    property string itError: ""
    property string itCategory: ""
    property int itActiveConnections: 0
    property real itSpeed: 0
    property int itPriority: 1
    property string itPackageName: ""
    property real itFinished: 0
    property bool itExtracted: false
    property real itEta: -1
    property string itChecksumActual: ""
    property real itSpeedLimit: 0
    property bool itResumable: false
    property real itReceived: 0
    property string itKind: ""
    property string itHost: ""
    property bool itExtractAfter: false
    property string itChecksumExpected: ""
    property string itChecksumAlgo: ""
    property bool itArchived: false
    property real itAdded: 0
    property var itHistory: []
    property var itSegments: []

    function sameNumbers(a, b) {
        if (a.length !== b.length)
            return false
        for (let i = 0; i < a.length; ++i)
            if (a[i] !== b[i])
                return false
        return true
    }

    function sameSegments(a, b) {
        if (a.length !== b.length)
            return false
        for (let i = 0; i < a.length; ++i) {
            const x = a[i]
            const y = b[i]
            if (!x || !y)
                return false
            if (x.start !== y.start || x.pos !== y.pos || x.end !== y.end
                    || x.progress !== y.progress
                    || Boolean(x.done) !== Boolean(y.done))
                return false
        }
        return true
    }

    function syncItem() {
        const it = item || emptyItem
        const vId = it.id || ""
        if (itId !== vId) itId = vId
        const vStatus = it.status || ""
        if (itStatus !== vStatus) itStatus = vStatus
        const vChecksumStatus = it.checksumStatus || "none"
        if (itChecksumStatus !== vChecksumStatus) itChecksumStatus = vChecksumStatus
        const vConnections = it.connections !== undefined ? it.connections : 0
        if (itConnections !== vConnections) itConnections = vConnections
        const vUrl = it.url || ""
        if (itUrl !== vUrl) itUrl = vUrl
        const vSize = it.size !== undefined ? it.size : 0
        if (itSize !== vSize) itSize = vSize
        const vSavePath = it.savePath || ""
        if (itSavePath !== vSavePath) itSavePath = vSavePath
        const vFileName = it.fileName || ""
        if (itFileName !== vFileName) itFileName = vFileName
        const vError = it.error || ""
        if (itError !== vError) itError = vError
        const vCategory = it.category || ""
        if (itCategory !== vCategory) itCategory = vCategory
        const vActiveConnections = it.activeConnections !== undefined ? it.activeConnections : 0
        if (itActiveConnections !== vActiveConnections) itActiveConnections = vActiveConnections
        const vSpeed = it.speed !== undefined ? it.speed : 0
        if (itSpeed !== vSpeed) itSpeed = vSpeed
        const vPriority = it.priority !== undefined ? it.priority : 1
        if (itPriority !== vPriority) itPriority = vPriority
        const vPackageName = it.packageName || ""
        if (itPackageName !== vPackageName) itPackageName = vPackageName
        const vFinished = it.finished || 0
        if (itFinished !== vFinished) itFinished = vFinished
        const vExtracted = Boolean(it.extracted)
        if (itExtracted !== vExtracted) itExtracted = vExtracted
        const vEta = it.eta !== undefined ? it.eta : -1
        if (itEta !== vEta) itEta = vEta
        const vChecksumActual = it.checksumActual || ""
        if (itChecksumActual !== vChecksumActual) itChecksumActual = vChecksumActual
        const vSpeedLimit = it.speedLimit !== undefined ? it.speedLimit : 0
        if (itSpeedLimit !== vSpeedLimit) itSpeedLimit = vSpeedLimit
        const vResumable = Boolean(it.resumable)
        if (itResumable !== vResumable) itResumable = vResumable
        const vReceived = it.received !== undefined ? it.received : 0
        if (itReceived !== vReceived) itReceived = vReceived
        const vKind = it.kind || ""
        if (itKind !== vKind) itKind = vKind
        const vHost = it.host || ""
        if (itHost !== vHost) itHost = vHost
        const vExtractAfter = Boolean(it.extractAfter)
        if (itExtractAfter !== vExtractAfter) itExtractAfter = vExtractAfter
        const vChecksumExpected = it.checksumExpected || ""
        if (itChecksumExpected !== vChecksumExpected) itChecksumExpected = vChecksumExpected
        const vChecksumAlgo = it.checksumAlgo || ""
        if (itChecksumAlgo !== vChecksumAlgo) itChecksumAlgo = vChecksumAlgo
        const vArchived = Boolean(it.archived)
        if (itArchived !== vArchived) itArchived = vArchived
        const vAdded = it.added || 0
        if (itAdded !== vAdded) itAdded = vAdded
        const vHistory = it.speedHistory || emptyList
        if (!sameNumbers(itHistory, vHistory)) itHistory = vHistory
        const vSegments = it.segments || emptyList
        if (!sameSegments(itSegments, vSegments)) itSegments = vSegments
    }
    onItemChanged: syncItem()
    Component.onCompleted: syncItem()

    readonly property var segments: itSegments
    readonly property var history: itHistory
    readonly property bool active: itStatus === "downloading" || itStatus === "probing"
    readonly property color accentColor: Format.categoryColor(itCategory, theme.colors)
    readonly property color statusColor: Format.statusColor(itStatus, theme.colors)
    readonly property bool completed: itStatus === "completed"
    readonly property bool failed: itStatus === "failed"
    readonly property bool hasSegments: segments.length > 0 && !completed
    readonly property bool hasGraph: history.length >= 2 && active
    readonly property bool isArchive: /\.(zip|7z|rar|tar|gz|tgz|xz|txz|bz2|tbz2|zst)$/i.test(itFileName)
    property string newUrl: ""
    property string currentItemId: ""
    property string renewCookies: ""

    Connections {
        target: backend
        function onDetailChanged() {
            const detail = backend.detail
            const id = (detail && detail.id) ? detail.id : ""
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
                        name: Format.categoryIcon(root.itCategory)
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
                        text: root.itFileName || ""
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
                            text: root.itHost || ""
                            color: theme.muted
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        Rectangle {
                            visible: Boolean(root.itStatus)
                            Layout.preferredHeight: 20
                            Layout.preferredWidth: chip.implicitWidth + 14
                            radius: 10
                            color: Qt.rgba(root.statusColor.r, root.statusColor.g, root.statusColor.b, 0.14)
                            border.width: 1
                            border.color: Qt.rgba(root.statusColor.r, root.statusColor.g, root.statusColor.b, 0.35)
                            Label {
                                id: chip
                                anchors.centerIn: parent
                                text: root.itStatus ? Format.statusLabel(root.itStatus) : ""
                                color: root.statusColor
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
                    visible: root.itError !== ""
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
                        text: root.itError || ""
                        color: theme.danger
                        font.pixelSize: Math.max(10, theme.textSize - 1)
                        wrapMode: Text.Wrap
                    }
                }

                // Renew expired link without discarding the partial file
                Rectangle {
                    visible: (root.failed || root.itStatus === "paused") && root.itId !== ""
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
                                    backend.refreshDownloadUrl(root.itId, root.newUrl.trim())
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
                                text: root.itActiveConnections > 0
                                      ? qsTr("%n active", "", root.itActiveConnections)
                                      : qsTr("%n connection(s)", "", root.itConnections || 1)
                                color: root.itActiveConnections > 0 ? theme.accent : theme.muted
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

                            // Use the segment count as the model so the Repeater
                            // keeps its items across progress ticks and only
                            // rebinds the values, instead of recreating every
                            // segment rectangle at each backend update.
                            Repeater {
                                model: root.segments.length
                                Item {
                                    required property int index
                                    readonly property var seg: root.segments[index] || root.emptySegment
                                    readonly property real total: root.itSize > 0 ? root.itSize : 1
                                    readonly property real segStart: Math.max(0, seg.start || 0)
                                    readonly property real segEnd: Math.max(segStart, seg.end || segStart)
                                    readonly property real segPos: Math.max(segStart, Math.min(segEnd, seg.pos || segStart))
                                    readonly property real frac: (segEnd > segStart) ? ((segPos - segStart) / (segEnd - segStart)) : (seg.done ? 1 : 0)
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
                                        color: seg.done ? theme.success : theme.accent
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
                                const scaleMax = Math.max(1, root.peakSpeed) * 1.12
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
                            value: root.itSize > 0 ? Format.bytes(root.itSize) : "—"
                        }
                        Metric {
                            label: root.completed ? qsTr("Category") : qsTr("Downloaded")
                            value: root.completed ? (root.itCategory || "—") : Format.bytes(root.itReceived)
                        }
                        Metric {
                            visible: root.active
                            label: qsTr("Speed")
                            value: root.itSpeed > 0 ? Format.speed(root.itSpeed) : "—"
                        }
                        Metric {
                            visible: root.active
                            label: qsTr("Time left")
                            value: root.itEta >= 0 ? Format.eta(root.itEta) : "—"
                        }
                        Metric {
                            label: qsTr("Added")
                            value: Format.shortDate(root.itAdded)
                        }
                        Metric {
                            label: root.completed ? qsTr("Finished") : qsTr("Resumable")
                            value: root.completed
                                   ? (root.itFinished ? Format.shortDate(root.itFinished) : "—")
                                   : (root.itResumable ? qsTr("Yes") : qsTr("No"))
                        }
                        Metric {
                            visible: root.itPackageName !== ""
                            label: qsTr("Package")
                            value: root.itPackageName || "—"
                        }
                    }
                }

                // Checksum & archive actions
                Rectangle {
                    visible: root.itChecksumStatus !== "none"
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
                            visible: root.itChecksumStatus !== "none"
                            Layout.fillWidth: true
                            spacing: 8
                            AppIcon {
                                name: root.itChecksumStatus === "ok" ? "check"
                                      : root.itChecksumStatus === "mismatch" ? "alert" : "file"
                                size: 15
                                color: root.itChecksumStatus === "ok" ? theme.success
                                       : root.itChecksumStatus === "mismatch" ? theme.danger
                                       : root.itChecksumStatus === "pending" ? theme.warning : theme.muted
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label {
                                    text: qsTr("Checksum") + " · " + (root.itChecksumAlgo || "").toUpperCase()
                                    color: theme.foreground
                                    font.pixelSize: Math.max(10, theme.textSize - 1)
                                    font.weight: Font.DemiBold
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: root.itChecksumStatus === "ok" ? qsTr("Verified")
                                          : root.itChecksumStatus === "mismatch" ? qsTr("Mismatch")
                                          : root.itChecksumStatus === "pending" ? qsTr("Verifying…")
                                          : root.itChecksumStatus === "error" ? qsTr("Verification failed")
                                          : qsTr("Not verified")
                                    color: root.itChecksumStatus === "ok" ? theme.success
                                           : root.itChecksumStatus === "mismatch" ? theme.danger
                                           : theme.muted
                                    font.pixelSize: Math.max(10, theme.textSize - 2)
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: (root.itChecksumActual || "") !== ""
                                    text: (root.itChecksumActual || "").slice(0, 24) + "…"
                                    color: theme.muted
                                    font.pixelSize: Math.max(9, theme.textSize - 2)
                                    font.family: theme.monoFont
                                    elide: Text.ElideMiddle
                                }
                            }
                            AppButton {
                                visible: root.completed && (root.itChecksumExpected || "") !== ""
                                text: qsTr("Verify again")
                                small: true
                                ghost: true
                                onClicked: backend.verifyDownload(root.itId)
                            }
                        }

                        RowLayout {
                            visible: root.completed && root.isArchive
                            Layout.fillWidth: true
                            spacing: 8
                            AppIcon { name: "archive"; size: 15; color: theme.accent }
                            Label {
                                Layout.fillWidth: true
                                text: root.itExtracted ? qsTr("Archive extracted") : qsTr("Archive file")
                                color: theme.foreground
                                font.pixelSize: Math.max(10, theme.textSize - 1)
                            }
                            AppButton {
                                visible: !Boolean(root.itExtracted)
                                text: qsTr("Extract")
                                small: true
                                primary: true
                                onClicked: backend.extractDownload(root.itId)
                            }
                        }
                    }
                }

                // Live per-download transfer controls (connections + speed cap)
                Rectangle {
                    visible: !root.completed && root.itKind === "http" && root.itId !== ""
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
                                enabled: (root.itConnections || 1) > 1
                                onClicked: backend.setDownloadConnections(root.itId, (root.itConnections || 1) - 1)
                            }
                            Label {
                                Layout.preferredWidth: 26
                                horizontalAlignment: Text.AlignHCenter
                                text: root.itConnections || 1
                                color: theme.foreground
                                font.pixelSize: theme.textSize
                                font.weight: Font.DemiBold
                            }
                            AppIconButton {
                                iconName: "plus"
                                iconSize: 13
                                enabled: (root.itConnections || 1) < 16
                                onClicked: backend.setDownloadConnections(root.itId, (root.itConnections || 1) + 1)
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
                                    const cur = root.itSpeedLimit || 0
                                    const idx = limits.indexOf(cur)
                                    return idx >= 0 ? idx : 0
                                }
                                onActivated: function(idx) {
                                    backend.setDownloadSpeedLimit(root.itId, limits[idx])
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
                                iconName: "chevron-up"
                                iconSize: 13
                                tip: qsTr("Move up")
                                onClicked: backend.moveDownload(root.itId, -1)
                            }
                            AppComboBox {
                                Layout.preferredWidth: 100
                                implicitHeight: 28
                                fontSize: Math.max(10, theme.textSize - 1)
                                model: [qsTr("Low"), qsTr("Normal"), qsTr("High")]
                                currentIndex: root.itPriority
                                onActivated: function(idx) {
                                    backend.setDownloadPriority(root.itId, idx)
                                }
                            }
                            AppIconButton {
                                iconName: "chevron-down"
                                iconSize: 13
                                tip: qsTr("Move down")
                                onClicked: backend.moveDownload(root.itId, 1)
                            }
                        }

                        AppSwitch {
                            Layout.fillWidth: true
                            text: qsTr("Extract when finished")
                            checked: root.itExtractAfter
                            onToggled: backend.setDownloadExtractAfter(root.itId, checked)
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
                                    text: root.itSavePath || ""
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
                                onTapped: if (root.itSavePath) backend.copyText(root.itSavePath)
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
                                    text: root.itUrl || ""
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
                                onTapped: if (root.itUrl) backend.copyText(root.itUrl)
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
                          : root.itStatus === "paused" || root.itStatus === "queued" ? "play"
                          : "pause"
                text: root.completed ? qsTr("Open")
                      : root.failed ? qsTr("Retry")
                      : root.itStatus === "paused" || root.itStatus === "queued" ? qsTr("Resume")
                      : qsTr("Pause")
                onClicked: {
                    if (root.completed)
                        backend.openFile(root.itId)
                    else if (root.failed)
                        backend.resumeDownload(root.itId)
                    else
                        backend.toggleDownload(root.itId)
                }
            }
            Item { Layout.fillWidth: true }
            AppIconButton {
                visible: root.failed || root.itStatus === "paused"
                iconName: "refresh"
                tip: qsTr("Restart from scratch")
                onClicked: backend.restartDownload(root.itId)
            }
            AppIconButton {
                visible: root.completed
                iconName: "download"
                tip: qsTr("Download again")
                onClicked: backend.redownloadDownload(root.itId)
            }
            AppIconButton {
                iconName: "folder"
                tip: qsTr("Show in folder")
                onClicked: backend.revealFile(root.itId)
            }
            AppIconButton {
                iconName: "link"
                tip: qsTr("Copy link")
                onClicked: backend.copyText(root.itUrl)
            }
            AppIconButton {
                iconName: "trash"
                tip: qsTr("Delete file…")
                danger: true
                enabled: !Boolean(root.itArchived)
                onClicked: root.deleteFileRequested(root.itId, root.itFileName || "")
            }
        }
    }
}
