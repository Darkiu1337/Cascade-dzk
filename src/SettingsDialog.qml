import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

AppDialog {
    id: dialog
    dialogWidth: 660
    title: qsTr("Settings")
    subtitle: qsTr("Cascade follows the Omarchy theme and language automatically.")
    acceptText: qsTr("Done")
    showCancel: false

    property int tab: 0
    property int globalLimitMb: Math.round((backend.settings.globalSpeedLimit || 0) / 1048576)

    Shortcut { sequence: "1"; enabled: dialog.visible; onActivated: dialog.tab = 0 }
    Shortcut { sequence: "2"; enabled: dialog.visible; onActivated: dialog.tab = 1 }
    Shortcut { sequence: "3"; enabled: dialog.visible; onActivated: dialog.tab = 2 }
    Shortcut { sequence: "4"; enabled: dialog.visible; onActivated: dialog.tab = 3 }

    function openPage(page) {
        if (page === "browserIntegration")
            tab = 2
        else if (page === "settings")
            tab = 0
        open()
    }

    function updateCapture(key, value) {
        var capture = Object.assign({}, backend.settings.capture)
        capture[key] = value
        backend.setSetting("capture", capture)
    }

    function validTime(value) {
        return /^([01][0-9]|2[0-3]):[0-5][0-9]$/.test(value)
    }

    function applyExcluded(text) {
        var lines = text.split("\n").map(function(line) { return line.trim() }).filter(function(line) { return line !== "" })
        updateCapture("excludedSites", lines)
    }

    Connections {
        target: backend
        function onFolderChosen(url) {
            if (!dialog.visible)
                return
            var path = decodeURIComponent(String(url).replace("file://", ""))
            if (dialog.tab === 0)
                folderField.text = path
            backend.setSetting("downloadDir", path)
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 4
        Repeater {
            model: [qsTr("General"), qsTr("Downloads"), qsTr("Browser"), qsTr("About")]
            AppButton {
                required property string modelData
                required property int index
                Layout.fillWidth: true
                text: modelData
                small: true
                primary: dialog.tab === index
                ghost: dialog.tab !== index
                onClicked: dialog.tab = index
            }
        }
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 1
        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
    }

    StackLayout {
        Layout.fillWidth: true
        Layout.preferredHeight: 410
        currentIndex: dialog.tab

        // General
        ColumnLayout {
            spacing: 14
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                Label { text: qsTr("Download folder"); color: theme.colors.muted; font.pixelSize: 10; font.letterSpacing: 0.4 }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    AppTextField {
                        id: folderField
                        Layout.fillWidth: true
                        text: backend.settings.downloadDir
                        onEditingFinished: backend.setSetting("downloadDir", text)
                    }
                    AppButton {
                        text: qsTr("Browse")
                        iconName: "folder"
                        onClicked: backend.chooseFolder(folderField.text)
                    }
                }
            }
            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("Ask where to save a browser download")
                checked: backend.settings.askWhereToSave
                onToggled: backend.setSetting("askWhereToSave", checked)
            }
            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("Resume interrupted downloads at startup")
                checked: backend.settings.autoResume
                onToggled: backend.setSetting("autoResume", checked)
            }
            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("Watch the clipboard for direct file links")
                checked: backend.settings.clipboardWatch
                onToggled: backend.setSetting("clipboardWatch", checked)
            }
            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("Show a message when a download finishes")
                checked: backend.settings.notifyOnComplete
                onToggled: backend.setSetting("notifyOnComplete", checked)
            }
            Item { Layout.fillHeight: true }
            Label {
                Layout.fillWidth: true
                text: qsTr("Nothing leaves this machine. There are no accounts, no telemetry and no AI.")
                color: theme.colors.muted
                font.pixelSize: 10
                wrapMode: Text.Wrap
            }
        }

        // Downloads
        ColumnLayout {
            spacing: 18
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4
                RowLayout {
                    Layout.fillWidth: true
                    Label { Layout.fillWidth: true; text: qsTr("Connections per download"); color: theme.foreground; font.pixelSize: 12 }
                    Label { text: backend.settings.connections; color: theme.accent; font.pixelSize: 12; font.weight: Font.Medium }
                }
                Slider {
                    Layout.fillWidth: true
                    from: 1
                    to: 16
                    stepSize: 1
                    value: backend.settings.connections
                    Material.accent: theme.accent
                    onMoved: backend.setSetting("connections", value)
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("More connections split the file into more ranges. 8 is a good default; some servers throttle anything above 4.")
                    color: theme.colors.muted
                    font.pixelSize: 10
                    wrapMode: Text.Wrap
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4
                RowLayout {
                    Layout.fillWidth: true
                    Label { Layout.fillWidth: true; text: qsTr("Downloads at the same time"); color: theme.foreground; font.pixelSize: 12 }
                    Label { text: backend.settings.maxConcurrent; color: theme.accent; font.pixelSize: 12; font.weight: Font.Medium }
                }
                Slider {
                    Layout.fillWidth: true
                    from: 1
                    to: 8
                    stepSize: 1
                    value: backend.settings.maxConcurrent
                    Material.accent: theme.accent
                    onMoved: backend.setSetting("maxConcurrent", value)
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4
                RowLayout {
                    Layout.fillWidth: true
                    Label { Layout.fillWidth: true; text: qsTr("Global speed limit"); color: theme.foreground; font.pixelSize: 12 }
                    Label {
                        text: dialog.globalLimitMb === 0 ? qsTr("Unlimited") : dialog.globalLimitMb + " MB/s"
                        color: theme.accent
                        font.pixelSize: 12
                        font.weight: Font.Medium
                    }
                }
                Slider {
                    Layout.fillWidth: true
                    from: 0
                    to: 100
                    stepSize: 1
                    value: dialog.globalLimitMb
                    Material.accent: theme.accent
                    onMoved: {
                        dialog.globalLimitMb = value
                        backend.setSetting("globalSpeedLimit", value * 1048576)
                    }
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("0 means no limit. The limit is shared by every open connection.")
                    color: theme.colors.muted
                    font.pixelSize: 10
                    wrapMode: Text.Wrap
                }
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
            }
            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("Only download inside a time window")
                checked: backend.settings.scheduleEnabled
                onToggled: backend.setSetting("scheduleEnabled", checked)
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Label { text: qsTr("From"); color: theme.colors.muted; font.pixelSize: 10 }
                AppTextField {
                    Layout.preferredWidth: 78
                    text: backend.settings.scheduleStart
                    inputMask: "99:99"
                    inputMethodHints: Qt.ImhDigitsOnly
                    enabled: backend.settings.scheduleEnabled
                    onEditingFinished: {
                        if (dialog.validTime(text))
                            backend.setSetting("scheduleStart", text)
                        else
                            text = backend.settings.scheduleStart
                    }
                }
                Label { text: qsTr("to"); color: theme.colors.muted; font.pixelSize: 10 }
                AppTextField {
                    Layout.preferredWidth: 78
                    text: backend.settings.scheduleStop
                    inputMask: "99:99"
                    inputMethodHints: Qt.ImhDigitsOnly
                    enabled: backend.settings.scheduleEnabled
                    onEditingFinished: {
                        if (dialog.validTime(text))
                            backend.setSetting("scheduleStop", text)
                        else
                            text = backend.settings.scheduleStop
                    }
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Overnight windows work: 22:00 to 06:00.")
                    color: theme.colors.muted
                    font.pixelSize: 10
                    wrapMode: Text.Wrap
                }
            }
            Item { Layout.fillHeight: true }
        }

        // Browser
        ColumnLayout {
            spacing: 12
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 62
                radius: Math.min(9, theme.radius)
                color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.035)
                border.width: 1
                border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 10
                    Rectangle {
                        Layout.preferredWidth: 9
                        Layout.preferredHeight: 9
                        radius: 4.5
                        color: backend.browserConnected ? theme.colors.green : theme.colors.muted
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            text: backend.browserConnected ? qsTr("Connected to %1").arg(backend.browserName || qsTr("your browser"))
                                                           : qsTr("Not connected")
                            color: theme.foreground
                            font.pixelSize: 12
                            font.weight: Font.Medium
                        }
                        Label {
                            text: backend.browserHostInstalled() ? qsTr("Native host installed. Load the extension from the folder below.")
                                                               : qsTr("The native host is not registered yet.")
                            color: theme.colors.muted
                            font.pixelSize: 10
                            elide: Text.ElideRight
                        }
                    }
                    AppButton {
                        text: qsTr("Repair")
                        small: true
                        iconName: "refresh"
                        onClicked: {
                            if (backend.installBrowserHost())
                                backend.showToast(qsTr("Browser host registered"), "success")
                            else
                                backend.showToast(qsTr("Could not register the host"), "error")
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                AppButton {
                    text: qsTr("Open extension folder")
                    small: true
                    iconName: "external"
                    onClicked: backend.openExtensionFolder()
                }
                Label {
                    Layout.fillWidth: true
                    text: backend.extensionPath()
                    color: theme.colors.muted
                    font.pixelSize: 9
                    elide: Text.ElideMiddle
                }
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
            }
            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("Capture browser downloads")
                checked: backend.settings.capture ? backend.settings.capture.captureEnabled : true
                onToggled: dialog.updateCapture("captureEnabled", checked)
            }
            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("Show the video button on supported sites")
                checked: backend.settings.capture ? backend.settings.capture.showVideoButton : true
                onToggled: dialog.updateCapture("showVideoButton", checked)
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 14
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label {
                        text: qsTr("Smallest file to capture")
                        color: theme.colors.muted
                        font.pixelSize: 10
                        font.letterSpacing: 0.4
                    }
                    RowLayout {
                        spacing: 6
                        AppTextField {
                            Layout.preferredWidth: 110
                            text: backend.settings.capture ? Math.round((backend.settings.capture.minSize || 0) / 1024) : 0
                            onEditingFinished: dialog.updateCapture("minSize", Math.max(0, parseInt(text || "0")) * 1024)
                        }
                        Label { text: qsTr("KiB"); color: theme.colors.muted; font.pixelSize: 10 }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label {
                        text: qsTr("Bypass key")
                        color: theme.colors.muted
                        font.pixelSize: 10
                        font.letterSpacing: 0.4
                    }
                    AppComboBox {
                        id: bypassBox
                        Layout.fillWidth: true
                        property var keys: ["alt", "shift", "ctrl", "meta", "none"]
                        model: ["Alt", "Shift", "Ctrl", "Meta", "None"]
                        currentIndex: {
                            var key = backend.settings.capture ? backend.settings.capture.bypassKey : "alt"
                            var index = keys.indexOf(key)
                            return index < 0 ? 0 : index
                        }
                        onActivated: dialog.updateCapture("bypassKey", keys[currentIndex])
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                Label {
                    text: qsTr("Sites never captured (one per line)")
                    color: theme.colors.muted
                    font.pixelSize: 10
                    font.letterSpacing: 0.4
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 64
                    radius: Math.min(8, theme.radius)
                    color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.045)
                    border.width: 1
                    border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.10)
                    ScrollView {
                        anchors.fill: parent
                        anchors.margins: 7
                        TextArea {
                            id: excludedArea
                            color: theme.foreground
                            placeholderText: "example.com\n*.bank.com"
                            placeholderTextColor: theme.colors.muted
                            selectionColor: theme.accent
                            selectedTextColor: theme.accentForeground
                            font.pixelSize: 10
                            font.family: "monospace"
                            wrapMode: TextArea.Wrap
                            background: null
                            text: backend.settings.capture ? (backend.settings.capture.excludedSites || []).join("\n") : ""
                            onActiveFocusChanged: if (!activeFocus) dialog.applyExcluded(text)
                        }
                    }
                }
            }
            Item { Layout.fillHeight: true }
            Label {
                Layout.fillWidth: true
                text: qsTr("Chrome, Edge, Brave, Opera, Vivaldi and Firefox. The extension asks Cascade only; it never opens a port of its own.")
                color: theme.colors.muted
                font.pixelSize: 10
                wrapMode: Text.Wrap
            }
        }

        // About
        ColumnLayout {
            spacing: 12
            RowLayout {
                spacing: 12
                Image {
                    source: "qrc:/cascade.svg"
                    sourceSize.width: 56
                    sourceSize.height: 56
                    Layout.preferredWidth: 44
                    Layout.preferredHeight: 44
                }
                ColumnLayout {
                    spacing: 2
                    Label { text: "Cascade"; color: theme.foreground; font.pixelSize: 18; font.weight: Font.DemiBold }
                    Label {
                        text: qsTr("A fast, native download manager for Linux.")
                        color: theme.colors.muted
                        font.pixelSize: 10
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Built with Qt Quick and libcurl. No web view, no AI, no accounts, no telemetry. MIT licensed.")
                color: theme.foreground
                font.pixelSize: 11
                wrapMode: Text.Wrap
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Video downloads use yt-dlp; audio is converted with ffmpeg. Both are ordinary system tools, not bundled binaries.")
                color: theme.colors.muted
                font.pixelSize: 10
                wrapMode: Text.Wrap
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
            }
            Label { text: qsTr("Version") + " " + Qt.application.version; color: theme.colors.muted; font.pixelSize: 10 }
            Item { Layout.fillHeight: true }
        }
    }
}
