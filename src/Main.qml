import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "Format.js" as Format

ApplicationWindow {
    id: win
    width: 1200
    height: 780
    minimumWidth: 900
    minimumHeight: 540
    visible: !startHidden
    title: "Cascade"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool narrowInspector: backend.selectedId !== "" && win.width < 1180
    readonly property bool typing: searchField.activeFocus || addDialog.visible || batchDialog.visible
                                   || videoDialog.visible || grabberDialog.visible || settingsDialog.visible
                                   || helpDialog.visible || quitDialog.visible
                                   || (activeFocusItem && (activeFocusItem instanceof TextInput || activeFocusItem instanceof TextEdit))
    property bool quitConfirmed: false

    readonly property string pageTitle: {
        if (backend.category !== "all")
            return sidebar.categoryLabel(backend.category)
        switch (backend.filter) {
        case "active": return qsTr("Downloading")
        case "queued": return qsTr("Queued")
        case "completed": return qsTr("Completed")
        case "failed": return qsTr("Failed")
        default: return qsTr("All downloads")
        }
    }

    function selectRelative(delta) {
        if (downloadList.count === 0)
            return
        var next = Math.max(0, Math.min(downloadList.count - 1, downloadList.currentIndex + delta))
        downloadList.currentIndex = next
        downloadList.positionViewAtIndex(next, ListView.Contain)
        backend.selectDownload(backend.idAtRow(next))
    }

    function openSelected() {
        var id = backend.selectedId
        if (id === "")
            return
        backend.openFile(id)
    }

    Shortcut { sequence: "/"; enabled: !win.typing; onActivated: searchField.forceActiveFocus() }
    Shortcut { sequence: "N"; enabled: !win.typing; onActivated: addDialog.openManual() }
    Shortcut { sequence: "V"; enabled: !win.typing; onActivated: videoDialog.openManual() }
    Shortcut { sequence: "B"; enabled: !win.typing; onActivated: batchDialog.openManual() }
    Shortcut { sequence: "G"; enabled: !win.typing; onActivated: grabberDialog.openGrabber() }
    Shortcut { sequence: ","; enabled: !win.typing; onActivated: settingsDialog.openPage("settings") }
    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: helpDialog.open() }
    Shortcut { sequence: "Space"; enabled: !win.typing && backend.selectedId !== ""; onActivated: backend.toggleDownload(backend.selectedId) }
    Shortcut { sequence: "Up"; enabled: !win.typing; onActivated: win.selectRelative(-1) }
    Shortcut { sequence: "Down"; enabled: !win.typing; onActivated: win.selectRelative(1) }
    Shortcut { sequence: "Return"; enabled: !win.typing && backend.selectedId !== ""; onActivated: win.openSelected() }
    Shortcut { sequence: "Delete"; enabled: !win.typing && backend.selectedId !== ""; onActivated: backend.removeDownload(backend.selectedId, false) }
    Shortcut { sequence: "Escape"; enabled: !win.typing && backend.selectedId !== ""; onActivated: backend.selectDownload("") }
    Shortcut { sequence: "Ctrl+Q"; onActivated: Qt.quit() }

    onClosing: function(close) {
        if (backend.activeCount > 0 && !win.quitConfirmed) {
            close.accepted = false
            quitDialog.open()
        }
    }

    Connections {
        target: backend
        function onDownloadRequested(payload) { addDialog.openBrowser(payload) }
        function onBatchRequested(payload) { batchDialog.openBrowser(payload) }
        function onVideoRequested(payload) { videoDialog.openBrowser(payload) }
        function onOpenPage(page) { settingsDialog.openPage(page) }
        function onToast(message, kind) { toast.show(message, kind) }
        function onSelectionChanged() {
            var row = backend.rowForDownload(backend.selectedId)
            if (row >= 0 && row !== downloadList.currentIndex)
                downloadList.currentIndex = row
        }
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Signature gradient strip, in the desktop's own accent pair.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 2
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.0; color: theme.accent }
                    GradientStop { position: 0.5; color: theme.colors.magenta || theme.accent }
                    GradientStop { position: 1.0; color: theme.accent }
                }
            }

            // Header
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 58
                color: theme.background

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 14
                    spacing: 10

                    Image {
                        source: "qrc:/cascade.svg"
                        sourceSize.width: 64
                        sourceSize.height: 64
                        Layout.preferredWidth: 30
                        Layout.preferredHeight: 30
                    }
                    Label {
                        text: "Cascade"
                        color: theme.foreground
                        font.pixelSize: 18
                        font.weight: Font.DemiBold
                        font.letterSpacing: -0.4
                    }

                    Rectangle {
                        Layout.leftMargin: 4
                        implicitWidth: statusRow.implicitWidth + 18
                        implicitHeight: 25
                        radius: 12.5
                        color: backend.activeCount > 0
                               ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.13)
                               : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.04)
                        border.width: 1
                        border.color: backend.activeCount > 0
                                      ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.4)
                                      : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)

                        RowLayout {
                            id: statusRow
                            anchors.centerIn: parent
                            spacing: 7
                            Rectangle {
                                Layout.preferredWidth: 6
                                Layout.preferredHeight: 6
                                radius: 3
                                color: backend.activeCount > 0 ? theme.accent
                                     : backend.queuedCount > 0 ? theme.colors.yellow
                                     : theme.colors.muted
                                SequentialAnimation on opacity {
                                    running: backend.activeCount > 0
                                    loops: -1
                                    NumberAnimation { to: 0.35; duration: 700; easing.type: Easing.InOutSine }
                                    NumberAnimation { to: 1.0; duration: 700; easing.type: Easing.InOutSine }
                                }
                            }
                            Label {
                                text: backend.activeCount > 0
                                      ? (backend.totalSpeed > 0
                                         ? Format.speed(backend.totalSpeed) + "  ·  " + backend.activeCount + " " + qsTr("active")
                                         : backend.activeCount + " " + qsTr("connecting"))
                                      : backend.queuedCount > 0
                                        ? qsTr("%n queued", "", backend.queuedCount)
                                        : qsTr("Idle")
                                color: backend.activeCount > 0 ? theme.accent : theme.colors.muted
                                font.pixelSize: 10
                                font.weight: Font.Medium
                            }
                        }
                    }

                    Item { Layout.fillWidth: true }

                    AppTextField {
                        id: searchField
                        Layout.preferredWidth: win.width >= 1120 ? 200 : 150
                        compact: true
                        iconName: "search"
                        placeholderText: qsTr("Search")
                        onTextChanged: backend.setSearch(text)
                    }

                    AppButton {
                        text: qsTr("New")
                        iconName: "plus"
                        primary: true
                        onClicked: addDialog.openManual()
                    }
                    AppButton {
                        visible: win.width >= 1120
                        text: qsTr("Batch")
                        iconName: "list"
                        ghost: true
                        onClicked: batchDialog.openManual()
                    }
                    AppButton {
                        visible: win.width >= 1120
                        text: qsTr("Grab")
                        iconName: "globe"
                        ghost: true
                        onClicked: grabberDialog.openGrabber()
                    }
                    AppButton {
                        visible: win.width >= 1120
                        text: qsTr("Video")
                        iconName: "video"
                        ghost: true
                        onClicked: videoDialog.openManual()
                    }

                    AppIconButton {
                        iconName: "sliders"
                        tip: qsTr("Settings")
                        onClicked: settingsDialog.openPage("settings")
                    }
                    AppIconButton {
                        iconName: "help"
                        tip: qsTr("Shortcuts and help")
                        onClicked: helpDialog.open()
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.09)
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                Sidebar {
                    id: sidebar
                    Layout.preferredWidth: 218
                    Layout.fillHeight: true
                    onBrowserSetup: settingsDialog.openPage("browserIntegration")
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    Layout.fillHeight: true
                    color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.07)
                    Layout.maximumWidth: 1
                }

                // Downloads
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 0

                    // Toolbar
                    Item {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 56
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 16
                            anchors.rightMargin: 14
                            spacing: 8
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 1
                                Label {
                                    Layout.fillWidth: true
                                    text: win.pageTitle
                                    color: theme.foreground
                                    font.pixelSize: 15
                                    font.weight: Font.DemiBold
                                    elide: Text.ElideRight
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("%n download(s)", "", backend.totalCount)
                                          + (backend.activeCount > 0
                                             ? "  ·  " + qsTr("%n active", "", backend.activeCount) : "")
                                    color: theme.colors.muted
                                    font.pixelSize: 10
                                    elide: Text.ElideRight
                                }
                            }
                            AppIconButton {
                                visible: backend.activeCount > 0
                                iconName: "pause"
                                tip: qsTr("Pause all")
                                onClicked: backend.pauseAll()
                            }
                            AppIconButton {
                                visible: backend.activeCount === 0 && (backend.queuedCount > 0)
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
                    Item {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 26
                        visible: downloadList.count > 0
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 18
                            anchors.rightMargin: 14
                            spacing: 12
                            Item { Layout.preferredWidth: 34; Layout.preferredHeight: 1 }
                            Label { Layout.fillWidth: true; text: qsTr("NAME"); color: theme.colors.muted; font.pixelSize: 9; font.letterSpacing: 0.8; font.weight: Font.DemiBold }
                            Label { Layout.preferredWidth: 66; horizontalAlignment: Text.AlignRight; text: qsTr("SIZE"); color: theme.colors.muted; font.pixelSize: 9; font.letterSpacing: 0.8; font.weight: Font.DemiBold }
                            Label { Layout.preferredWidth: 132; text: qsTr("PROGRESS"); color: theme.colors.muted; font.pixelSize: 9; font.letterSpacing: 0.8; font.weight: Font.DemiBold }
                            Label { Layout.preferredWidth: 76; horizontalAlignment: Text.AlignRight; text: qsTr("SPEED"); color: theme.colors.muted; font.pixelSize: 9; font.letterSpacing: 0.8; font.weight: Font.DemiBold }
                            Item { Layout.preferredWidth: 66; Layout.preferredHeight: 1 }
                        }
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        ListView {
                            id: downloadList
                            anchors.fill: parent
                            clip: true
                            model: backend
                            spacing: 0
                            boundsBehavior: Flickable.StopAtBounds
                            ScrollBar.vertical: AppScrollBar {}
                            currentIndex: -1
                            delegate: DownloadRow {
                                onRemoveRequested: function(id) { backend.removeDownload(id, false) }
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
                                width: Math.min(parent.width - 64, 400)
                                spacing: 10
                                Rectangle {
                                    Layout.alignment: Qt.AlignHCenter
                                    Layout.preferredWidth: 66
                                    Layout.preferredHeight: 66
                                    radius: 33
                                    color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.10)
                                    border.width: 1
                                    border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.28)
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
                                          : backend.filter === "active" ? qsTr("Nothing downloading")
                                          : backend.category !== "all" ? qsTr("Nothing in %1 yet").arg(sidebar.categoryLabel(backend.category))
                                          : qsTr("Nothing downloading")
                                    color: theme.foreground
                                    font.pixelSize: 19
                                    font.weight: Font.DemiBold
                                }
                                Label {
                                    Layout.fillWidth: true
                                    horizontalAlignment: Text.AlignHCenter
                                    wrapMode: Text.Wrap
                                    text: backend.filter === "all" && backend.category === "all"
                                          ? qsTr("Paste a link, drop one here, or let the browser extension hand it over.")
                                          : qsTr("Pick another filter, or start something new.")
                                    color: theme.colors.muted
                                    font.pixelSize: 11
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
                                        onClicked: settingsDialog.openPage("browserIntegration")
                                    }
                                }
                            }
                        }
                    }

                    // Footer
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 30
                        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.025)

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 16
                            anchors.rightMargin: 14
                            spacing: 10
                            Rectangle {
                                Layout.preferredWidth: 6
                                Layout.preferredHeight: 6
                                radius: 3
                                color: backend.browserConnected ? theme.colors.green : theme.colors.muted
                            }
                            Label {
                                text: backend.browserConnected
                                      ? qsTr("Browser connected%1").arg(backend.browserName !== "" ? " · " + backend.browserName : "")
                                      : qsTr("Browser not connected")
                                color: theme.colors.muted
                                font.pixelSize: 10
                            }
                            Item { Layout.fillWidth: true }
                            Label {
                                visible: backend.settings.globalSpeedLimit > 0
                                text: qsTr("Limit") + " " + (backend.settings.globalSpeedLimit / 1048576) + " MB/s"
                                color: theme.colors.muted
                                font.pixelSize: 10
                            }
                            Label {
                                text: backend.activeCount > 0 ? Format.speed(backend.totalSpeed) : ""
                                color: theme.accent
                                font.pixelSize: 10
                                font.weight: Font.Medium
                            }
                        }
                    }
                }

                // Inspector
                Rectangle {
                    Layout.preferredWidth: 1
                    Layout.fillHeight: true
                    color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.07)
                    visible: backend.selectedId !== "" && win.width >= 1180
                }
                DetailPane {
                    Layout.preferredWidth: 330
                    Layout.fillHeight: true
                    visible: backend.selectedId !== "" && win.width >= 1180
                    onCloseRequested: backend.selectDownload("")
                }
            }
        }

        // On a narrow tile the inspector becomes a drawer over the list,
        // rather than disappearing or squeezing the table to nothing.
        Rectangle {
            id: inspectorScrim
            anchors.fill: parent
            visible: win.narrowInspector
            color: Qt.rgba(0, 0, 0, theme.light ? 0.18 : 0.42)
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
            anchors.topMargin: 61
            width: Math.min(420, parent.width)
            visible: win.narrowInspector
            color: theme.background
            border.width: 1
            border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.12)
            z: 60

            DetailPane {
                anchors.fill: parent
                onCloseRequested: backend.selectDownload("")
            }
        }

        DropArea {
            anchors.fill: parent
            onEntered: dropOverlay.visible = true
            onExited: dropOverlay.visible = false
            onDropped: function(drop) {
                dropOverlay.visible = false
                var urls = []
                for (var i = 0; i < drop.urls.length; ++i)
                    urls.push(drop.urls[i].toString())
                backend.addUrls(urls)
            }
        }

        Rectangle {
            id: dropOverlay
            anchors.fill: parent
            visible: false
            color: Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.88)
            border.width: 2
            border.color: theme.accent
            z: 90
            ColumnLayout {
                anchors.centerIn: parent
                spacing: 10
                AppIcon { Layout.alignment: Qt.AlignHCenter; name: "download"; size: 40; color: theme.accent }
                Label { text: qsTr("Drop links to download"); color: theme.foreground; font.pixelSize: 20; font.weight: Font.DemiBold }
                Label { text: qsTr("They join the queue right away."); color: theme.colors.muted; font.pixelSize: 11 }
            }
        }

        Toast { id: toast; z: 100 }
    }

    AddDownloadDialog { id: addDialog; objectName: "addDialog" }
    BatchDialog { id: batchDialog }
    VideoDialog { id: videoDialog }
    GrabberDialog { id: grabberDialog }
    SettingsDialog { id: settingsDialog }
    HelpDialog {
        id: helpDialog
        objectName: "help"
        onBrowserSettingsRequested: settingsDialog.openPage("browserIntegration")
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
