import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "Format.js" as Format

ApplicationWindow {
    id: win
    width: 1220
    height: 780
    minimumWidth: 760
    minimumHeight: 520
    visible: !startHidden
    title: "Cascade"
    color: theme.background
    font.family: theme.uiFont

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool narrowInspector: backend.selectedId !== "" && win.width < 1160
    readonly property bool compactHeader: win.width < 1040
    readonly property bool compactColumns: downloadList.width < 650
    readonly property bool anyDialogOpen: addDialog.visible || helpDialog.visible
                                          || quitDialog.visible || deleteFileDialog.visible
                                          || (batchLoader.item ? batchLoader.item.visible : false)
                                          || (videoLoader.item ? videoLoader.item.visible : false)
                                          || (grabberLoader.item ? grabberLoader.item.visible : false)
                                          || (settingsLoader.item ? settingsLoader.item.visible : false)
    readonly property bool textInputFocused: {
        const item = win.activeFocusItem
        return Boolean(item && (item instanceof TextInput || item instanceof TextEdit))
    }
    readonly property bool controlFocused: {
        const item = win.activeFocusItem
        return Boolean(item && item !== win.contentItem && item.activeFocusOnTab === true)
    }
    readonly property bool typing: anyDialogOpen || textInputFocused || controlFocused
    property bool quitConfirmed: false
    property string pendingDeleteId: ""
    property string pendingDeleteName: ""
    property bool pendingDeleteIsTorrent: false

    readonly property string pageTitle: {
        if (backend.category !== "all")
            return sidebar.categoryLabel(backend.category)
        switch (backend.filter) {
        case "active": return qsTr("Downloading")
        case "queued": return qsTr("Queued")
        case "completed": return qsTr("Completed")
        case "failed": return qsTr("Failed")
        case "history": return qsTr("History")
        default: return qsTr("All downloads")
        }
    }

    function sortBy(key) {
        if (backend.sortKey === key)
            backend.setSort(key, !backend.sortDescending)
        else
            backend.setSort(key, key !== "name")
    }

    function selectRelative(delta) {
        if (downloadList.count === 0)
            return
        const next = Math.max(0, Math.min(downloadList.count - 1, downloadList.currentIndex + delta))
        downloadList.currentIndex = next
        downloadList.positionViewAtIndex(next, ListView.Contain)
        backend.selectDownload(backend.idAtRow(next))
    }

    function openSelected() {
        const id = backend.selectedId
        if (id === "")
            return
        backend.openFile(id)
    }

    function closeActiveDialog() {
        if (deleteFileDialog.visible) { deleteFileDialog.close(); return }
        if (quitDialog.visible) { quitDialog.close(); return }
        if (addDialog.visible) { addDialog.close(); return }
        if (batchLoader.item && batchLoader.item.visible) { batchLoader.item.close(); return }
        if (videoLoader.item && videoLoader.item.visible) { videoLoader.item.close(); return }
        if (grabberLoader.item && grabberLoader.item.visible) { grabberLoader.item.close(); return }
        if (settingsLoader.item && settingsLoader.item.visible) { settingsLoader.item.close(); return }
        if (helpDialog.visible) { helpDialog.close(); return }
    }

    function requestDeleteFile(id, name) {
        pendingDeleteId = id
        pendingDeleteName = name
        pendingDeleteIsTorrent = backend.kindForDownload(id) === "torrent"
        deleteFileDialog.open()
    }

    function openRowContextMenu(row, px, py) {
        if (!row || !row.downloadId)
            return
        const id = row.downloadId
        rowContextMenu.items = [
            { text: qsTr("Open"), icon: "external", enabled: row.completed && !row.removing, action: function() { backend.openFile(id) } },
            { text: qsTr("Show in folder"), icon: "folder", enabled: !row.removing, action: function() { backend.revealFile(id) } },
            {
                text: row.failed ? qsTr("Retry") : (row.status === "paused" || row.status === "queued") ? qsTr("Resume") : qsTr("Pause"),
                icon: row.failed ? "refresh" : (row.status === "paused" || row.status === "queued") ? "play" : "pause",
                enabled: !row.removing && (row.failed || !row.completed),
                action: function() {
                    if (row.failed)
                        backend.resumeDownload(id)
                    else
                        backend.toggleDownload(id)
                }
            },
            {
                text: qsTr("Stop seeding"), icon: "stop",
                enabled: row.seeding && !row.removing,
                action: function() { backend.stopSeeding(id) }
            },
            {
                text: qsTr("Move up"), icon: "chevron-up",
                enabled: !row.removing && !row.completed && !row.failed,
                action: function() { backend.moveDownload(id, -1) }
            },
            {
                text: qsTr("Move down"), icon: "chevron-down",
                enabled: !row.removing && !row.completed && !row.failed,
                action: function() { backend.moveDownload(id, 1) }
            },
            { text: qsTr("Restart from scratch"), icon: "refresh", enabled: !row.removing, action: function() { backend.restartDownload(id) } },
            {
                text: qsTr("Verify checksum"), icon: "check",
                enabled: !row.removing && row.completed && row.checksumStatus !== "none",
                action: function() { backend.verifyDownload(id) }
            },
            {
                text: qsTr("Extract archive"), icon: "archive",
                enabled: !row.removing && row.completed && row.isArchive && !row.extracted,
                action: function() { backend.extractDownload(id) }
            },
            { text: qsTr("Download again"), icon: "download", enabled: !row.removing && row.completed && row.kind !== "torrent", action: function() { backend.redownloadDownload(id) } },
            { separator: true },
            { text: qsTr("Copy link"), icon: "link", enabled: !row.removing, action: function() { backend.copyText(row.url) } },
            { text: qsTr("Remove from list"), icon: "close", enabled: !row.removing, action: function() { backend.removeDownload(id, false) } },
            { text: qsTr("Delete file…"), icon: "trash", danger: true, enabled: !row.archived && !row.removing, action: function() { win.requestDeleteFile(id, row.fileName) } }
        ]
        const approxH = 13 * 32 + 12 + 12
        const cx = Math.max(8, Math.min(px, win.width - rowContextMenu.width - 8))
        const cy = Math.max(8, Math.min(py, win.height - approxH - 8))
        rowContextMenu.openAt(cx, cy)
    }

    function openAddDialog() {
        addDialog.openManual()
    }

    // Heavy dialogs are created on first use instead of at startup.
    function openSettings(page) {
        settingsLoader.active = true
        settingsLoader.item.openPage(page)
    }

    function openBatchManual() {
        batchLoader.active = true
        batchLoader.item.openManual()
    }

    function openBatchBrowser(payload) {
        batchLoader.active = true
        batchLoader.item.openBrowser(payload)
    }

    function openVideoUrl(url) {
        videoLoader.active = true
        videoLoader.item.openUrl(url)
    }

    function openVideoBrowser(payload) {
        videoLoader.active = true
        videoLoader.item.openBrowser(payload)
    }

    function openGrabberManual() {
        grabberLoader.active = true
        grabberLoader.item.openGrabber()
    }

    function openGrabberUrl(url) {
        grabberLoader.active = true
        grabberLoader.item.openUrl(url)
    }

    function requestQuit() {
        if (backend.activeCount > 0 && !win.quitConfirmed) {
            quitDialog.open()
            return
        }
        win.quitConfirmed = true
        Qt.quit()
    }

    Shortcut { sequence: "/"; enabled: !win.typing; onActivated: searchField.forceActiveFocus() }
    Shortcut { sequence: "N"; enabled: !win.typing; onActivated: addDialog.openManual() }
    Shortcut { sequence: "B"; enabled: !win.typing; onActivated: win.openBatchManual() }
    Shortcut { sequence: "G"; enabled: !win.typing; onActivated: win.openGrabberManual() }
    Shortcut { sequence: ","; enabled: !win.typing; onActivated: win.openSettings("settings") }
    Shortcut { sequence: "Ctrl+,"; enabled: !win.typing; onActivated: win.openSettings("settings") }
    Shortcut { sequence: "?"; enabled: !win.textInputFocused; onActivated: helpDialog.visible ? helpDialog.close() : helpDialog.open() }
    Shortcut { sequence: "Space"; enabled: !win.typing && backend.selectedId !== ""; onActivated: backend.toggleDownload(backend.selectedId) }
    Shortcut { sequence: "Up"; enabled: !win.typing; onActivated: win.selectRelative(-1) }
    Shortcut { sequence: "Down"; enabled: !win.typing; onActivated: win.selectRelative(1) }
    Shortcut { sequence: "Return"; enabled: !win.typing && backend.selectedId !== ""; onActivated: win.openSelected() }
    Shortcut { sequence: "Delete"; enabled: !win.typing && backend.selectedId !== ""; onActivated: backend.removeDownload(backend.selectedId, false) }
    Shortcut { sequence: "Escape"; enabled: win.controlFocused; onActivated: win.contentItem.forceActiveFocus() }
    Shortcut { sequence: "Escape"; enabled: !win.typing && backend.selectedId !== ""; onActivated: backend.selectDownload("") }
    Shortcut { sequence: "Home"; enabled: !win.typing; onActivated: win.selectRelative(-99999) }
    Shortcut { sequence: "End"; enabled: !win.typing; onActivated: win.selectRelative(99999) }
    Shortcut { sequence: "PageUp"; enabled: !win.typing; onActivated: win.selectRelative(-8) }
    Shortcut { sequence: "PageDown"; enabled: !win.typing; onActivated: win.selectRelative(8) }
    Shortcut { sequence: "Ctrl+Shift+P"; enabled: !win.typing; onActivated: backend.pauseQueue() }
    Shortcut { sequence: "Ctrl+Shift+R"; enabled: !win.typing; onActivated: backend.resumeQueue() }
    Shortcut { sequence: "Ctrl+O"; enabled: !win.typing; onActivated: backend.openDownloadFolder() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: win.requestQuit() }

    // Intercept WM close requests (e.g. Hyprland Mod+Q):
    // 1. If a modal dialog is open, close just the dialog.
    // 2. If tray is available and closeToTray is enabled, hide to the tray.
    // 3. Otherwise confirm when downloads are active, or quit cleanly.
    onClosing: function(close) {
        if (win.anyDialogOpen && !quitDialog.visible) {
            close.accepted = false
            win.closeActiveDialog()
            return
        }
        if (!win.quitConfirmed && trayAvailable && backend.settings.closeToTray !== false) {
            close.accepted = false
            win.hide()
            return
        }
        if (backend.activeCount > 0 && !win.quitConfirmed) {
            close.accepted = false
            quitDialog.open()
            return
        }
        win.quitConfirmed = true
        Qt.quit()
    }

    Connections {
        target: backend
        function onBatchRequested(payload) { Qt.callLater(function() { win.openBatchBrowser(payload) }) }
        function onVideoRequested(payload) { Qt.callLater(function() { win.openVideoBrowser(payload) }) }
        function onOpenPage(page) { Qt.callLater(function() { win.openSettings(page) }) }
        function onToast(message, kind) { toast.show(message, kind) }
        function onSelectionChanged() {
            const row = backend.rowForDownload(backend.selectedId)
            if (row >= 0 && row !== downloadList.currentIndex)
                downloadList.currentIndex = row
        }
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            anchors.fill: parent
            spacing: 0

                    Sidebar {
                        id: sidebar
                        Layout.preferredWidth: Math.round(Math.max(204, Math.min(236, win.width * 0.20)))
                        Layout.minimumWidth: 196
                        Layout.fillHeight: true
                    }

                    Rectangle {
                        Layout.preferredWidth: 1
                        Layout.fillHeight: true
                        color: theme.border
                    }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                    // Header bar
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 54
                        color: theme.sidebar
                        clip: true

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: win.width < 880 ? 12 : 16
                            anchors.rightMargin: 12
                            spacing: win.width < 880 ? 6 : 10

                            AppTextField {
                                id: searchField
                                Layout.preferredWidth: win.width >= 1120 ? 210 : 148
                                compact: true
                                iconName: "search"
                                showClear: true
                                placeholderText: qsTr("Search")
                                onTextChanged: backend.setSearch(text)
                                Keys.onEscapePressed: {
                                    text = ""
                                    focus = false
                                }
                            }

                            Item { Layout.fillWidth: true; Layout.minimumWidth: 4 }

                            AppButton {
                                text: qsTr("New")
                                iconName: "plus"
                                primary: true
                                tip: qsTr("New download") + " (N)"
                                onClicked: addDialog.openManual()
                            }

                            // Full buttons on wide screens, icon buttons on narrow tiles — never hidden!
                            AppButton {
                                visible: !win.compactHeader
                                text: qsTr("Batch")
                                iconName: "list"
                                ghost: true
                                tip: qsTr("Batch links") + " (B)"
                                onClicked: win.openBatchManual()
                            }
                            AppButton {
                                visible: !win.compactHeader
                                text: qsTr("Grab")
                                iconName: "globe"
                                ghost: true
                                tip: qsTr("Site grabber") + " (G)"
                                onClicked: win.openGrabberManual()
                            }

                            AppIconButton {
                                visible: win.compactHeader
                                iconName: "list"
                                tip: qsTr("Batch links") + " (B)"
                                onClicked: win.openBatchManual()
                            }
                            AppIconButton {
                                visible: win.compactHeader
                                iconName: "globe"
                                tip: qsTr("Site grabber") + " (G)"
                                onClicked: win.openGrabberManual()
                            }

                            Rectangle {
                                Layout.preferredWidth: 1
                                Layout.preferredHeight: 20
                                color: theme.border
                            }

                            AppIconButton {
                                iconName: "sliders"
                                tip: qsTr("Settings") + " (,)"
                                onClicked: win.openSettings("settings")
                            }
                            AppIconButton {
                                iconName: "help"
                                tip: qsTr("Shortcuts and help") + " (?)"
                                onClicked: helpDialog.open()
                            }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 1
                        color: theme.border
                    }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 0

                        // Downloads main pane
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            spacing: 0

                            // Toolbar
                            Item {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 58
                                clip: true
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 18
                                    anchors.rightMargin: 16
                                    spacing: 8
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        Label {
                                            Layout.fillWidth: true
                                            text: win.pageTitle
                                            color: theme.foreground
                                            font.pixelSize: theme.textSize + 4
                                            font.weight: Font.DemiBold
                                            elide: Text.ElideRight
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("%n download(s)", "", backend.visibleCount)
                                                  + (backend.activeCount > 0
                                                     ? " · " + qsTr("%n active", "", backend.activeCount) : "")
                                                  + (backend.queuePaused ? " · " + qsTr("Queue paused") : "")
                                            color: theme.muted
                                            font.pixelSize: Math.max(10, theme.textSize - 1)
                                            elide: Text.ElideRight
                                        }
                                    }
                                    AppButton {
                                        visible: backend.completedCount > 0 && backend.filter !== "history"
                                        text: qsTr("Clear completed")
                                        small: true
                                        ghost: true
                                        onClicked: backend.clearFinished()
                                    }
                                    AppButton {
                                        visible: backend.filter === "history" && backend.stats.archived > 0
                                        text: qsTr("Delete history")
                                        small: true
                                        ghost: true
                                        onClicked: backend.purgeHistory()
                                    }
                                    AppIconButton {
                                        visible: backend.queuePaused || backend.activeCount > 0 || backend.queuedCount > 0
                                        iconName: backend.queuePaused ? "play" : "pause"
                                        tip: backend.queuePaused ? qsTr("Resume queue") : qsTr("Pause queue")
                                        onClicked: backend.queuePaused ? backend.resumeQueue() : backend.pauseQueue()
                                    }
                                    AppIconButton {
                                        visible: backend.pausedCount > 0 || backend.failedCount > 0
                                        iconName: "play"
                                        tip: qsTr("Resume all")
                                        onClicked: backend.resumeAll()
                                    }
                                    AppIconButton {
                                        iconName: "folder"
                                        tip: qsTr("Open folder")
                                        onClicked: backend.openDownloadFolder()
                                    }
                                }
                            }

                            // Column headings
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 28
                                visible: downloadList.count > 0
                                color: Qt.rgba(theme.surface.r, theme.surface.g, theme.surface.b, 0.55)
                                clip: true

                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    height: 1
                                    color: theme.border
                                }
                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.bottom: parent.bottom
                                    height: 1
                                    color: theme.border
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: win.compactColumns ? 14 : 20
                                    anchors.rightMargin: (win.compactColumns ? 12 : 16) + (listScroll.visible ? listScroll.width + 2 : 0)
                                    spacing: win.compactColumns ? 8 : 10
                                    Item { Layout.preferredWidth: 36; Layout.preferredHeight: 1 }
                                    Label {
                                        Layout.fillWidth: true; Layout.preferredWidth: 0
                                        text: qsTr("NAME") + (backend.sortKey === "name" ? (backend.sortDescending ? " ↓" : " ↑") : "")
                                        color: backend.sortKey === "name" ? theme.accent : theme.muted
                                        font.pixelSize: Math.max(9, theme.textSize - 2); font.letterSpacing: 0.7; font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                        TapHandler { onTapped: win.sortBy("name") }
                                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                                    }
                                    Label {
                                        visible: !win.compactColumns
                                        Layout.preferredWidth: 62; horizontalAlignment: Text.AlignRight
                                        text: qsTr("SIZE") + (backend.sortKey === "size" ? (backend.sortDescending ? " ↓" : " ↑") : "")
                                        color: backend.sortKey === "size" ? theme.accent : theme.muted
                                        font.pixelSize: Math.max(9, theme.textSize - 2); font.letterSpacing: 0.7; font.weight: Font.DemiBold
                                        TapHandler { onTapped: win.sortBy("size") }
                                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                                    }
                                    Label {
                                        Layout.preferredWidth: win.compactColumns ? 92 : 128
                                        text: qsTr("PROGRESS") + (backend.sortKey === "progress" ? (backend.sortDescending ? " ↓" : " ↑") : "")
                                        color: backend.sortKey === "progress" ? theme.accent : theme.muted
                                        font.pixelSize: Math.max(9, theme.textSize - 2); font.letterSpacing: 0.7; font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                        TapHandler { onTapped: win.sortBy("progress") }
                                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                                    }
                                    Label {
                                        Layout.preferredWidth: win.compactColumns ? 76 : 86; horizontalAlignment: Text.AlignRight
                                        text: qsTr("SPEED") + (backend.sortKey === "speed" ? (backend.sortDescending ? " ↓" : " ↑") : "")
                                        color: backend.sortKey === "speed" ? theme.accent : theme.muted
                                        font.pixelSize: Math.max(9, theme.textSize - 2); font.letterSpacing: 0.7; font.weight: Font.DemiBold
                                        TapHandler { onTapped: win.sortBy("speed") }
                                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                                    }
                                    Item { Layout.preferredWidth: 62; Layout.preferredHeight: 1 }
                                }
                            }

                            Item {
                                Layout.fillWidth: true
                                Layout.fillHeight: true

                                ListView {
                                    id: downloadList
                                    anchors.fill: parent
                                    anchors.topMargin: 6
                                    anchors.bottomMargin: 6
                                    clip: true
                                    pixelAligned: true
                                    model: backend
                                    spacing: 4
                                    boundsBehavior: Flickable.StopAtBounds
                                    ScrollBar.vertical: AppScrollBar { id: listScroll }
                                    currentIndex: -1
                                    delegate: DownloadRow {
                                        width: downloadList.width - (listScroll.visible ? listScroll.width + 2 : 0)
                                        onRemoveRequested: function(id) { backend.removeDownload(id, false) }
                                        onDeleteFileRequested: function(id, name) { win.requestDeleteFile(id, name) }
                                        onContextMenuRequested: function(row, px, py) { win.openRowContextMenu(row, px, py) }
                                    }
                                    onCurrentIndexChanged: {
                                        if (currentIndex >= 0)
                                            backend.selectDownload(backend.idAtRow(currentIndex))
                                    }
                                }

                                // Empty state
                                Item {
                                    anchors.fill: parent
                                    visible: downloadList.count === 0
                                    ColumnLayout {
                                        anchors.centerIn: parent
                                        width: Math.min(parent.width - 64, 420)
                                        spacing: 12
                                        Rectangle {
                                            Layout.alignment: Qt.AlignHCenter
                                            Layout.preferredWidth: 68
                                            Layout.preferredHeight: 68
                                            radius: 34
                                            color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.12)
                                            border.width: 1
                                            border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.32)
                                            AppIcon {
                                                name: backend.filter === "failed" ? "check" : "download"
                                                size: 28
                                                color: theme.accent
                                                anchors.centerIn: parent
                                            }
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            horizontalAlignment: Text.AlignHCenter
                                            text: backend.filter === "failed" ? qsTr("No failures")
                                                  : backend.filter === "completed" ? qsTr("Nothing finished yet")
                                                  : backend.filter === "queued" ? qsTr("The queue is empty")
                                                  : backend.filter === "history" ? qsTr("History is empty")
                                                  : backend.filter === "active" ? qsTr("Nothing downloading")
                                                  : backend.category !== "all" ? qsTr("Nothing in %1 yet").arg(sidebar.categoryLabel(backend.category))
                                                  : qsTr("Nothing downloading")
                                            color: theme.foreground
                                            font.pixelSize: theme.textSize + 7
                                            font.weight: Font.DemiBold
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            horizontalAlignment: Text.AlignHCenter
                                            wrapMode: Text.Wrap
                                            text: backend.filter === "all" && backend.category === "all"
                                                  ? qsTr("Paste a link, drop one here, or let the browser extension hand it over.")
                                                  : qsTr("Pick another filter, or start something new.")
                                            color: theme.muted
                                            font.pixelSize: theme.textSize
                                        }
                                        RowLayout {
                                            Layout.alignment: Qt.AlignHCenter
                                            Layout.topMargin: 6
                                            spacing: 8
                                            AppButton {
                                                text: qsTr("New download")
                                                iconName: "plus"
                                                primary: true
                                                onClicked: addDialog.openManual()
                                            }
                                            AppButton {
                                                text: qsTr("Browser setup")
                                                iconName: "globe"
                                                ghost: true
                                                onClicked: win.openSettings("browserIntegration")
                                            }
                                        }
                                    }
                                }
                            }

                            // Footer bar
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 1
                                color: theme.border
                            }
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 32
                                color: theme.sidebar
                                clip: true

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 16
                                    anchors.rightMargin: 16
                                    spacing: 10

                                    Item {
                                        Layout.preferredWidth: Math.min(browserRow.implicitWidth + 8, Math.max(96, win.width * 0.36))
                                        Layout.minimumWidth: 60
                                        Layout.maximumWidth: Math.max(96, win.width * 0.36)
                                        implicitHeight: 22
                                        RowLayout {
                                            id: browserRow
                                            anchors.fill: parent
                                            anchors.leftMargin: 4
                                            anchors.rightMargin: 4
                                            spacing: 6
                                            Rectangle {
                                                Layout.preferredWidth: 7
                                                Layout.preferredHeight: 7
                                                radius: 3.5
                                                color: backend.browserConnected ? theme.success : theme.muted
                                            }
                                            Label {
                                                Layout.fillWidth: true
                                                text: backend.browserConnected
                                                      ? qsTr("Browser connected%1").arg(backend.browserName !== "" ? " · " + backend.browserName : "")
                                                      : qsTr("Browser not connected")
                                                color: browserFootHover.hovered ? theme.foreground : theme.muted
                                                font.pixelSize: Math.max(10, theme.textSize - 1)
                                                elide: Text.ElideRight
                                            }
                                        }
                                        HoverHandler {
                                            id: browserFootHover
                                            cursorShape: Qt.PointingHandCursor
                                        }
                                        TapHandler {
                                            onTapped: win.openSettings("browserIntegration")
                                        }
                                    }

                                    Item { Layout.fillWidth: true; Layout.minimumWidth: 4 }

                                    Label {
                                        visible: backend.scheduleBlocked
                                        text: backend.scheduleStatus
                                        color: theme.warning
                                        font.pixelSize: Math.max(10, theme.textSize - 1)
                                        font.weight: Font.Medium
                                        elide: Text.ElideRight
                                        Layout.maximumWidth: 200
                                    }
                                    Label {
                                        visible: backend.queuePaused
                                        text: qsTr("Queue paused")
                                        color: theme.warning
                                        font.pixelSize: Math.max(10, theme.textSize - 1)
                                        font.weight: Font.Medium
                                        elide: Text.ElideRight
                                        Layout.maximumWidth: 130
                                    }
                                    Label {
                                        visible: {
                                            const limit = backend.settings.caronaMode
                                                          ? backend.settings.caronaLimit
                                                          : backend.settings.globalSpeedLimit
                                            return limit > 0
                                        }
                                        text: qsTr("Limit") + " "
                                              + Format.speed(backend.settings.caronaMode
                                                             ? (backend.settings.caronaLimit || 0)
                                                             : (backend.settings.globalSpeedLimit || 0))
                                              + (backend.settings.caronaMode ? " · " + qsTr("Lane mode") : "")
                                        color: theme.warning
                                        font.pixelSize: Math.max(10, theme.textSize - 1)
                                        font.family: theme.monoFont
                                        font.weight: Font.Medium
                                        elide: Text.ElideRight
                                        Layout.maximumWidth: 190
                                    }
                                    Label {
                                        text: backend.activeCount > 0 ? Format.speed(backend.totalSpeed) : ""
                                        color: theme.accent
                                        font.pixelSize: Math.max(10, theme.textSize - 1)
                                        font.family: theme.monoFont
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                    }
                                }
                            }
                        }

                        // Inline Inspector (wide windows)
                        Rectangle {
                            Layout.preferredWidth: 1
                            Layout.fillHeight: true
                            color: theme.border
                            visible: backend.selectedId !== "" && win.width >= 1160
                        }
                        DetailPane {
                            Layout.preferredWidth: 348
                            Layout.fillHeight: true
                            visible: backend.selectedId !== "" && win.width >= 1160
                            onCloseRequested: backend.selectDownload("")
                            onDeleteFileRequested: function(id, name) { win.requestDeleteFile(id, name) }
                        }

                }
            }
        }

        // Slide-over Inspector drawer on narrow tiles
        Rectangle {
            id: inspectorScrim
            anchors.fill: parent
            visible: win.narrowInspector
            color: theme.scrim
            z: 59
            MouseArea {
                anchors.fill: parent
                onClicked: backend.selectDownload("")
            }
        }
        Rectangle {
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.topMargin: 55
            width: Math.min(390, parent.width - 24)
            visible: win.narrowInspector
            color: theme.sidebar
            border.width: 1
            border.color: theme.borderStrong
            z: 60

            // Swallow clicks so they never reach widgets underneath the drawer
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.AllButtons
                hoverEnabled: true
                onWheel: function(wheel) { wheel.accepted = true }
            }

            DetailPane {
                anchors.fill: parent
                anchors.margins: 1
                visible: win.narrowInspector
                onCloseRequested: backend.selectDownload("")
                onDeleteFileRequested: function(id, name) { win.requestDeleteFile(id, name) }
            }
        }

        DropArea {
            anchors.fill: parent
            onEntered: dropOverlay.visible = true
            onExited: dropOverlay.visible = false
            onDropped: function(drop) {
                dropOverlay.visible = false
                const urls = []
                for (let i = 0; i < drop.urls.length; ++i)
                    urls.push(drop.urls[i].toString())
                if (urls.length === 0 && drop.hasText) {
                    const text = String(drop.text || "").trim()
                    for (const token of text.split(/\s+/)) {
                        if (/^(https?:|ftp:|magnet:)/i.test(token))
                            urls.push(token)
                    }
                }
                if (urls.length > 0)
                    backend.addUrls(urls)
            }
        }

        Rectangle {
            id: dropOverlay
            anchors.fill: parent
            visible: false
            color: Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.90)
            border.width: 2
            border.color: theme.accent
            z: 90
            ColumnLayout {
                anchors.centerIn: parent
                spacing: 10
                AppIcon { Layout.alignment: Qt.AlignHCenter; name: "download"; size: 42; color: theme.accent }
                Label { text: qsTr("Drop links, magnets or .torrent files"); color: theme.foreground; font.pixelSize: theme.textSize + 8; font.weight: Font.DemiBold }
            }
        }

        Toast { id: toast; z: 100 }
    }

    AppContextMenu {
        id: rowContextMenu
        parent: Overlay.overlay
    }

    AddDownloadDialog {
        id: addDialog
        objectName: "addDialog"
        onOpenVideoRequested: function(url) { win.openVideoUrl(url) }
        onOpenGrabberRequested: function(url) { win.openGrabberUrl(url) }
    }
    Loader {
        id: batchLoader
        active: false
        sourceComponent: BatchDialog { }
    }
    Loader {
        id: videoLoader
        active: false
        sourceComponent: VideoDialog {
            onOpenGrabberRequested: function(url) { win.openGrabberUrl(url) }
        }
    }
    Loader {
        id: grabberLoader
        active: false
        sourceComponent: GrabberDialog { }
    }
    Loader {
        id: settingsLoader
        active: false
        sourceComponent: SettingsDialog { }
    }
    HelpDialog {
        id: helpDialog
        objectName: "help"
        onBrowserSettingsRequested: win.openSettings("browserIntegration")
    }
    ConfirmDialog {
        id: deleteFileDialog
        title: win.pendingDeleteIsTorrent ? qsTr("Delete torrent files?") : qsTr("Delete file from disk?")
        message: win.pendingDeleteIsTorrent
                 ? qsTr("Remove %1 from Cascade and permanently delete its downloaded files from disk.").arg(win.pendingDeleteName)
                 : qsTr("Remove %1 from Cascade and permanently delete the file from disk.").arg(win.pendingDeleteName)
        acceptText: win.pendingDeleteIsTorrent ? qsTr("Delete files") : qsTr("Delete file")
        cancelText: qsTr("Cancel")
        danger: true
        onAccepted: {
            if (win.pendingDeleteId !== "")
                backend.removeDownload(win.pendingDeleteId, true)
            win.pendingDeleteId = ""
            win.pendingDeleteName = ""
            win.pendingDeleteIsTorrent = false
        }
    }
    ConfirmDialog {
        id: quitDialog
        title: qsTr("Quit Cascade?")
        message: qsTr("%n download(s) are still running. Their progress is kept and resumes next time.", "", backend.activeCount)
        acceptText: qsTr("Quit")
        cancelText: qsTr("Keep downloading")
        danger: true
        onAccepted: {
            win.quitConfirmed = true
            Qt.quit()
        }
    }
}
