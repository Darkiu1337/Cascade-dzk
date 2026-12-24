import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

AppDialog {
    id: dialog
    objectName: "settingsDialog"
    dialogWidth: 660
    title: qsTr("Settings")
    acceptText: qsTr("Done")
    showCancel: false

    property int tab: 0
    property int globalLimitKb: Math.round((backend.settings.globalSpeedLimit || 0) / 1024)
    property string torrentRatioError: ""
    property string torrentMinutesError: ""
    property string torrentUploadError: ""
    property string torrentPortError: ""
    property string ratioDraft: "1"
    property string minutesDraft: "60"
    property string uploadDraft: "0"
    property string portDraft: "0"
    readonly property var pageTabs: [
        { label: qsTr("General"), torrent: false },
        { label: qsTr("Downloads"), torrent: false },
        { label: qsTr("Video"), torrent: false },
        { label: qsTr("Torrent"), torrent: true },
        { label: qsTr("Browser"), torrent: false },
        { label: qsTr("About"), torrent: false }
    ]

    readonly property bool textInputFocused: {
        const win = dialog.contentItem ? dialog.contentItem.Window.window : null
        const item = win ? win.activeFocusItem : null
        return Boolean(item && (item instanceof TextInput || item instanceof TextEdit))
    }

    Shortcut { sequence: "1"; enabled: dialog.visible && !dialog.textInputFocused; onActivated: dialog.tab = 0 }
    Shortcut { sequence: "2"; enabled: dialog.visible && !dialog.textInputFocused; onActivated: dialog.tab = 1 }
    Shortcut { sequence: "3"; enabled: dialog.visible && !dialog.textInputFocused; onActivated: dialog.tab = 2 }
    Shortcut { sequence: "4"; enabled: dialog.visible && !dialog.textInputFocused && backend.torrentsAvailable; onActivated: dialog.tab = 3 }
    Shortcut { sequence: "5"; enabled: dialog.visible && !dialog.textInputFocused; onActivated: dialog.tab = 4 }
    Shortcut { sequence: "6"; enabled: dialog.visible && !dialog.textInputFocused; onActivated: dialog.tab = 5 }
    onTabChanged: if (tab === 3 && !backend.torrentsAvailable) tab = 0

    function parsePositiveDecimal(raw) {
        const text = String(raw).trim().replace(",", ".")
        if (!/^[0-9]+([.][0-9]+)?$/.test(text))
            return NaN
        const value = Number(text)
        return isFinite(value) && value > 0 ? value : NaN
    }

    function parseNonNegativeInt(raw) {
        const text = String(raw).trim()
        if (!/^[0-9]+$/.test(text))
            return NaN
        const value = Number(text)
        return Number.isSafeInteger(value) && value >= 0 ? value : NaN
    }

    function resetTorrentDrafts() {
        ratioDraft = String(backend.settings.torrentSeedRatio !== undefined ? backend.settings.torrentSeedRatio : 1.0)
        minutesDraft = String(backend.settings.torrentSeedMinutes !== undefined ? backend.settings.torrentSeedMinutes : 60)
        uploadDraft = String(Math.round((backend.settings.torrentUploadLimit || 0) / 1024))
        portDraft = String(backend.settings.torrentListenPort !== undefined ? backend.settings.torrentListenPort : 0)
    }

    function openPage(page) {
        if (page === "browserIntegration")
            tab = 4
        else if (page === "settings")
            tab = 0
        if (tab === 3 && !backend.torrentsAvailable)
            tab = 0
        globalLimitKb = Math.round((backend.settings.globalSpeedLimit || 0) / 1024)
        torrentRatioError = ""
        torrentMinutesError = ""
        torrentUploadError = ""
        torrentPortError = ""
        resetTorrentDrafts()
        open()
    }

    function updateCapture(key, value) {
        const capture = Object.assign({}, backend.settings.capture)
        capture[key] = value
        backend.setSetting("capture", capture)
    }

    function validTime(value) {
        return /^([01][0-9]|2[0-3]):[0-5][0-9]$/.test(value)
    }

    function applyExcluded(text) {
        const lines = text.split("\n").map(function(line) { return line.trim() }).filter(function(line) { return line !== "" })
        updateCapture("excludedSites", lines)
    }

    function applyExtensions(text) {
        const list = text.split(/[\s,;]+/).map(function(x) { return x.trim().replace(/^\*?\./, "").toUpperCase() }).filter(function(x) { return x !== "" })
        updateCapture("extensions", list)
    }

    Connections {
        target: backend
        function onFolderChosen(url) {
            if (!dialog.visible)
                return
            const path = decodeURIComponent(String(url).replace("file://", ""))
            if (dialog.tab === 0)
                folderField.text = path
            backend.setSetting("downloadDir", path)
        }
        function onFolderChoiceFailed(message) {
            if (dialog.visible)
                backend.showToast(message, "error")
        }
        function onSettingsChanged() {
            if (!dialog.visible)
                return
            if (!ratioField.activeFocus && dialog.torrentRatioError === "")
                dialog.ratioDraft = String(backend.settings.torrentSeedRatio !== undefined ? backend.settings.torrentSeedRatio : 1.0)
            if (!minutesField.activeFocus && dialog.torrentMinutesError === "")
                dialog.minutesDraft = String(backend.settings.torrentSeedMinutes !== undefined ? backend.settings.torrentSeedMinutes : 60)
            if (!torrentUploadField.activeFocus && dialog.torrentUploadError === "")
                dialog.uploadDraft = String(Math.round((backend.settings.torrentUploadLimit || 0) / 1024))
            if (!portField.activeFocus && dialog.torrentPortError === "")
                dialog.portDraft = String(backend.settings.torrentListenPort !== undefined ? backend.settings.torrentListenPort : 0)
        }
        function onTorrentPortChangeFailed(message) {
            if (!dialog.visible)
                return
            dialog.torrentPortError = message
            dialog.portDraft = String(backend.settings.torrentListenPort !== undefined ? backend.settings.torrentListenPort : 0)
        }
    }

    // Segmented tab bar (6 stable indices, Torrent hidden without support)
    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 38
        radius: theme.controlRadius + 2
        color: theme.surfaceRecessed
        border.width: 1
        border.color: theme.borderSubtle

        RowLayout {
            anchors.fill: parent
            anchors.margins: 3
            spacing: 3
            Repeater {
                model: dialog.pageTabs
                AppButton {
                    required property var modelData
                    required property int index
                    Layout.fillWidth: true
                    visible: !modelData.torrent || backend.torrentsAvailable
                    text: modelData.label
                    small: true
                    primary: dialog.tab === index
                    ghost: dialog.tab !== index
                    onClicked: dialog.tab = index
                }
            }
        }
    }

    StackLayout {
        Layout.fillWidth: true
        Layout.preferredHeight: Math.max(380, currentIndex === 0 ? generalPage.implicitHeight
                                            : currentIndex === 1 ? downloadsPage.implicitHeight
                                            : currentIndex === 2 ? videoPage.implicitHeight
                                            : currentIndex === 3 ? torrentPage.implicitHeight
                                            : currentIndex === 4 ? browserPage.implicitHeight
                                            : aboutPage.implicitHeight)
        currentIndex: dialog.tab

        // 0 — General
        ColumnLayout {
            id: generalPage
            spacing: 12

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                Label { text: qsTr("Download folder"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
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

            RowLayout {
                Layout.fillWidth: true
                spacing: 14
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label { text: qsTr("Theme"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        AppButton {
                            Layout.fillWidth: true
                            text: qsTr("Cascade Crimson")
                            primary: backend.themeMode === "cascade"
                            onClicked: backend.themeMode = "cascade"
                        }
                        AppButton {
                            Layout.fillWidth: true
                            text: qsTr("Follow Omarchy")
                            primary: backend.themeMode === "omarchy"
                            onClicked: backend.themeMode = "omarchy"
                        }
                    }
                }
                ColumnLayout {
                    Layout.preferredWidth: 210
                    spacing: 6
                    Label { text: qsTr("Existing files"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    AppComboBox {
                        Layout.fillWidth: true
                        property var modes: ["ask", "rename", "overwrite", "skip"]
                        model: [qsTr("Ask what to do"), qsTr("Rename automatically"), qsTr("Overwrite"), qsTr("Skip")]
                        currentIndex: {
                            const idx = modes.indexOf(backend.settings.duplicateAction || "ask")
                            return idx >= 0 ? idx : 0
                        }
                        onActivated: function(idx) { backend.setSetting("duplicateAction", modes[idx]) }
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                Label { text: qsTr("Font"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                AppComboBox {
                    Layout.fillWidth: true
                    model: [qsTr("System default (%1)").arg(theme.systemFont)].concat(theme.availableFonts)
                    currentIndex: {
                        const current = String(backend.settings.fontFamily || "")
                        if (!current)
                            return 0
                        const needle = current.toLowerCase()
                        for (let i = 0; i < theme.availableFonts.length; ++i) {
                            if (theme.availableFonts[i].toLowerCase() === needle)
                                return i + 1
                        }
                        return 0
                    }
                    onActivated: function(idx) {
                        backend.setSetting("fontFamily", idx === 0 ? "" : theme.availableFonts[idx - 1])
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 16
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    RowLayout {
                        Layout.fillWidth: true
                        Label { Layout.fillWidth: true; text: qsTr("Text scale"); color: theme.foreground; font.pixelSize: theme.textSize; font.weight: Font.Medium }
                        Label { text: Math.round((backend.settings.fontScale || 1.0) * 100) + "%"; color: theme.accent; font.pixelSize: theme.textSize; font.weight: Font.DemiBold }
                    }
                    AppSlider {
                        Layout.fillWidth: true
                        from: 0.85; to: 1.4; stepSize: 0.05
                        value: backend.settings.fontScale || 1.0
                        onMoved: function(v) { backend.setSetting("fontScale", Math.round(v * 100) / 100) }
                    }
                }
                ColumnLayout {
                    Layout.preferredWidth: 220
                    spacing: 4
                    AppSwitch {
                        Layout.fillWidth: true
                        text: qsTr("Reduce motion")
                        checked: backend.settings.reducedMotion || false
                        onToggled: backend.setSetting("reducedMotion", checked)
                    }
                }
            }

            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.border }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                AppSwitch {
                    Layout.fillWidth: true
                    text: qsTr("Organize downloads into category subfolders")
                    checked: backend.settings.organizeByCategory || false
                    onToggled: backend.setSetting("organizeByCategory", checked)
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
                    text: qsTr("Retry transient failures automatically")
                    checked: backend.settings.autoRetry !== undefined ? backend.settings.autoRetry : true
                    onToggled: backend.setSetting("autoRetry", checked)
                }
                AppSwitch {
                    Layout.fillWidth: true
                    text: qsTr("Extract archives automatically after download")
                    checked: backend.settings.extractAfterDownload || false
                    onToggled: backend.setSetting("extractAfterDownload", checked)
                }
                AppSwitch {
                    Layout.fillWidth: true
                    text: qsTr("Keep the system awake while downloading")
                    checked: backend.settings.inhibitSleep !== undefined ? backend.settings.inhibitSleep : true
                    onToggled: backend.setSetting("inhibitSleep", checked)
                }
            }

            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.border }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 10
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 16
                    AppSwitch {
                        Layout.preferredWidth: 160
                        Layout.alignment: Qt.AlignVCenter
                        text: qsTr("Lane mode")
                        checked: backend.settings.caronaMode || false
                        onToggled: backend.setCaronaMode(checked)
                    }
                    Item { Layout.fillWidth: true }
                    RowLayout {
                        spacing: 10
                        Layout.alignment: Qt.AlignVCenter
                        Label {
                            text: qsTr("Lane mode limit (KiB/s)")
                            color: theme.muted
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            font.weight: Font.Medium
                            Layout.alignment: Qt.AlignVCenter
                        }
                        AppTextField {
                            Layout.preferredWidth: 160
                            compact: true
                            text: Math.round((backend.settings.caronaLimit || 204800) / 1024)
                            inputMethodHints: Qt.ImhDigitsOnly
                            onEditingFinished: backend.setSetting("caronaLimit", Math.max(16, parseInt(text || "200") || 200) * 1024)
                        }
                    }
                }
                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.border }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 16
                    Label {
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignVCenter
                        text: qsTr("Keep archived history (days, 0 = forever)")
                        color: theme.muted
                        font.pixelSize: Math.max(10, theme.textSize - 1)
                        font.weight: Font.Medium
                    }
                    AppTextField {
                        Layout.preferredWidth: 120
                        compact: true
                        text: backend.settings.historyRetentionDays !== undefined ? backend.settings.historyRetentionDays : 0
                        inputMethodHints: Qt.ImhDigitsOnly
                        onEditingFinished: backend.setSetting("historyRetentionDays", Math.max(0, parseInt(text || "0") || 0))
                    }
                }
            }

            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.border }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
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
                AppSwitch {
                    Layout.fillWidth: true
                    text: qsTr("Keep running in the system tray when closed")
                    checked: backend.settings.closeToTray !== false
                    onToggled: backend.setSetting("closeToTray", checked)
                }
            }
            Item { Layout.fillHeight: true }
        }

        // 1 — Downloads & Network
        ColumnLayout {
            id: downloadsPage
            spacing: 14

            RowLayout {
                Layout.fillWidth: true
                spacing: 16
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    RowLayout {
                        Layout.fillWidth: true
                        Label { Layout.fillWidth: true; text: qsTr("Connections per download"); color: theme.foreground; font.pixelSize: theme.textSize; font.weight: Font.Medium }
                        Label { text: backend.settings.connections; color: theme.accent; font.pixelSize: theme.textSize; font.weight: Font.DemiBold }
                    }
                    AppSlider {
                        Layout.fillWidth: true
                        from: 1; to: 16; stepSize: 1
                        value: backend.settings.connections
                        onMoved: function(v) { backend.setSetting("connections", Math.round(v)) }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    RowLayout {
                        Layout.fillWidth: true
                        Label { Layout.fillWidth: true; text: qsTr("Downloads at the same time"); color: theme.foreground; font.pixelSize: theme.textSize; font.weight: Font.Medium }
                        Label { text: backend.settings.maxConcurrent; color: theme.accent; font.pixelSize: theme.textSize; font.weight: Font.DemiBold }
                    }
                    AppSlider {
                        Layout.fillWidth: true
                        from: 1; to: 8; stepSize: 1
                        value: backend.settings.maxConcurrent
                        onMoved: function(v) { backend.setSetting("maxConcurrent", Math.round(v)) }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 14
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label { text: qsTr("Global speed limit"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    RowLayout {
                        spacing: 6
                        AppTextField {
                            id: limitField
                            Layout.preferredWidth: 110
                            compact: true
                            text: dialog.globalLimitKb
                            inputMethodHints: Qt.ImhDigitsOnly
                            onEditingFinished: {
                                const kb = Math.max(0, parseInt(text || "0") || 0)
                                dialog.globalLimitKb = kb
                                backend.setSetting("globalSpeedLimit", kb * 1024)
                            }
                        }
                        Label { text: "KiB/s"; color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
                        AppButton {
                            text: qsTr("Unlimited")
                            small: true
                            ghost: dialog.globalLimitKb > 0
                            primary: dialog.globalLimitKb === 0
                            onClicked: {
                                dialog.globalLimitKb = 0
                                limitField.text = "0"
                                backend.setSetting("globalSpeedLimit", 0)
                            }
                        }
                    }
                }
                ColumnLayout {
                    Layout.preferredWidth: 110
                    spacing: 6
                    Label { text: qsTr("Max retries"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    AppTextField {
                        Layout.fillWidth: true
                        compact: true
                        text: backend.settings.maxRetries !== undefined ? backend.settings.maxRetries : 12
                        inputMethodHints: Qt.ImhDigitsOnly
                        onEditingFinished: backend.setSetting("maxRetries", Math.max(0, Math.min(30, parseInt(text || "12") || 0)))
                    }
                }
                ColumnLayout {
                    Layout.preferredWidth: 120
                    spacing: 6
                    Label { text: qsTr("Timeout (s)"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    AppTextField {
                        Layout.fillWidth: true
                        compact: true
                        text: backend.settings.connectTimeout !== undefined ? backend.settings.connectTimeout : 25
                        inputMethodHints: Qt.ImhDigitsOnly
                        onEditingFinished: backend.setSetting("connectTimeout", Math.max(5, Math.min(180, parseInt(text || "25") || 25)))
                    }
                }
            }
            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("Discard cookies and auth headers when a download finishes")
                checked: backend.settings.clearCookiesOnComplete !== undefined ? backend.settings.clearCookiesOnComplete : true
                onToggled: backend.setSetting("clearCookiesOnComplete", checked)
            }

            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.border }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                ColumnLayout {
                    Layout.preferredWidth: 180
                    spacing: 6
                    Label { text: qsTr("Proxy"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    AppComboBox {
                        id: proxyModeBox
                        Layout.fillWidth: true
                        property var modes: ["system", "none", "custom"]
                        model: [qsTr("System default"), qsTr("No proxy"), qsTr("Custom proxy")]
                        currentIndex: {
                            const idx = modes.indexOf(backend.settings.proxyMode || "system")
                            return idx >= 0 ? idx : 0
                        }
                        onActivated: function(idx) { backend.setSetting("proxyMode", modes[idx]) }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label { text: qsTr("Proxy URL"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    AppTextField {
                        Layout.fillWidth: true
                        enabled: (backend.settings.proxyMode || "system") === "custom"
                        text: backend.settings.proxyUrl || ""
                        placeholderText: "socks5h://127.0.0.1:1080"
                        onEditingFinished: backend.setSetting("proxyUrl", text.trim())
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                Label { text: qsTr("Custom User-Agent"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                AppTextField {
                    Layout.fillWidth: true
                    compact: true
                    text: backend.settings.customUserAgent || ""
                    placeholderText: qsTr("Default browser agent")
                    onEditingFinished: backend.setSetting("customUserAgent", text.trim())
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                Label { text: qsTr("Site rules (host connections speedKiB [max])"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 58
                    radius: theme.controlRadius
                    color: siteRulesArea.activeFocus ? theme.background : theme.surfaceElevated
                    border.width: 1
                    border.color: siteRulesArea.activeFocus ? theme.accent : theme.borderSubtle
                    ScrollView {
                        anchors.fill: parent
                        anchors.margins: 7
                        ScrollBar.vertical: AppScrollBar { id: siteRulesScroll }
                        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                        TextArea {
                            id: siteRulesArea
                            rightPadding: siteRulesScroll.visible ? siteRulesScroll.width + 6 : 0
                            color: theme.foreground
                            placeholderText: "example.com 2 512 1"
                            placeholderTextColor: theme.muted
                            selectionColor: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.32)
                            selectedTextColor: theme.foreground
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            font.family: theme.monoFont
                            wrapMode: TextArea.Wrap
                            background: null
                            text: backend.settings.siteRules || ""
                            onActiveFocusChanged: if (!activeFocus) backend.setSetting("siteRules", text)
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                ColumnLayout {
                    Layout.preferredWidth: 180
                    spacing: 6
                    Label { text: qsTr("When the queue finishes"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    AppComboBox {
                        Layout.fillWidth: true
                        property var modes: ["none", "suspend", "poweroff", "command"]
                        model: [qsTr("Do nothing"), qsTr("Suspend"), qsTr("Power off"), qsTr("Run a command")]
                        currentIndex: {
                            const idx = modes.indexOf(backend.settings.postAction || "none")
                            return idx >= 0 ? idx : 0
                        }
                        onActivated: function(idx) { backend.setSetting("postAction", modes[idx]) }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label { text: qsTr("Command (arguments allowed, no shell)"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    AppTextField {
                        Layout.fillWidth: true
                        compact: true
                        enabled: (backend.settings.postAction || "none") === "command"
                        text: backend.settings.postCommand || ""
                        placeholderText: "/usr/bin/notify-send Done"
                        onEditingFinished: backend.setSetting("postCommand", text.trim())
                    }
                }
            }

            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.border }

            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("Only download inside a time window")
                checked: backend.settings.scheduleEnabled
                onToggled: backend.setSetting("scheduleEnabled", checked)
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Label { text: qsTr("From"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
                AppTextField {
                    Layout.preferredWidth: 82
                    compact: true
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
                Label { text: qsTr("to"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
                AppTextField {
                    Layout.preferredWidth: 82
                    compact: true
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
                Item { Layout.fillWidth: true }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Label { text: qsTr("Days"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
                AppTextField {
                    Layout.preferredWidth: 150
                    compact: true
                    text: backend.settings.scheduleDays || "1,2,3,4,5,6,7"
                    enabled: backend.settings.scheduleEnabled
                    placeholderText: "1,2,3,4,5"
                    onEditingFinished: backend.setSetting("scheduleDays", text.trim())
                }
                Label { text: qsTr("Windows"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
                AppTextField {
                    Layout.fillWidth: true
                    compact: true
                    text: backend.settings.scheduleWindows || ""
                    enabled: backend.settings.scheduleEnabled
                    placeholderText: "22:00-06:00; 12:00-13:00"
                    onEditingFinished: backend.setSetting("scheduleWindows", text.trim())
                }
            }
            Label {
                visible: backend.scheduleBlocked
                text: backend.scheduleStatus
                color: theme.warning
                font.pixelSize: Math.max(10, theme.textSize - 1)
            }
            Item { Layout.fillHeight: true }
        }

        // 2 — Video & Audio (yt-dlp / ffmpeg)
        ColumnLayout {
            id: videoPage
            spacing: 14

            // Tool status strip
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 46
                radius: theme.panelRadius
                color: theme.surfaceElevated
                border.width: 1
                border.color: theme.border

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 18
                    RowLayout {
                        spacing: 6
                        Rectangle {
                            Layout.preferredWidth: 8; Layout.preferredHeight: 8; radius: 4
                            color: backend.ytDlpAvailable ? theme.success : theme.danger
                        }
                        Label {
                            text: backend.ytDlpAvailable ? "yt-dlp · " + qsTr("Installed") : "yt-dlp · " + qsTr("Missing")
                            color: theme.foreground
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            font.weight: Font.Medium
                        }
                    }
                    RowLayout {
                        spacing: 6
                        Rectangle {
                            Layout.preferredWidth: 8; Layout.preferredHeight: 8; radius: 4
                            color: backend.ffmpegAvailable ? theme.success : theme.warning
                        }
                        Label {
                            text: backend.ffmpegAvailable ? "ffmpeg · " + qsTr("Installed") : "ffmpeg · " + qsTr("Missing")
                            color: theme.foreground
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            font.weight: Font.Medium
                        }
                    }
                    Item { Layout.fillWidth: true }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label { text: qsTr("Preferred quality"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    AppComboBox {
                        Layout.fillWidth: true
                        property var values: ["best", "2160", "1440", "1080", "720", "480"]
                        model: [qsTr("Best available"), "2160p (4K)", "1440p", "1080p", "720p", "480p"]
                        currentIndex: {
                            const idx = values.indexOf(backend.settings.videoQuality || "best")
                            return idx >= 0 ? idx : 0
                        }
                        onActivated: function(idx) { backend.setSetting("videoQuality", values[idx]) }
                    }
                }
                ColumnLayout {
                    Layout.preferredWidth: 145
                    spacing: 6
                    Label { text: qsTr("Video format"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    AppComboBox {
                        Layout.fillWidth: true
                        property var values: ["mp4", "mkv", "webm"]
                        model: ["MP4", "MKV", "WebM"]
                        currentIndex: {
                            const idx = values.indexOf(backend.settings.videoContainer || "mp4")
                            return idx >= 0 ? idx : 0
                        }
                        onActivated: function(idx) { backend.setSetting("videoContainer", values[idx]) }
                    }
                }
                ColumnLayout {
                    Layout.preferredWidth: 145
                    spacing: 6
                    Label { text: qsTr("Audio format"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    AppComboBox {
                        Layout.fillWidth: true
                        property var values: ["mp3", "m4a", "opus", "flac"]
                        model: ["MP3", "M4A", "OPUS", "FLAC"]
                        currentIndex: {
                            const idx = values.indexOf(backend.settings.audioFormat || "mp3")
                            return idx >= 0 ? idx : 0
                        }
                        onActivated: function(idx) { backend.setSetting("audioFormat", values[idx]) }
                    }
                }
            }

            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.border }

            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("Embed metadata")
                checked: backend.settings.embedMetadata !== undefined ? backend.settings.embedMetadata : true
                onToggled: backend.setSetting("embedMetadata", checked)
            }
            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("Embed thumbnail")
                checked: backend.settings.embedThumbnail || false
                onToggled: backend.setSetting("embedThumbnail", checked)
            }
            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("Embed subtitles when available")
                checked: backend.settings.embedSubtitles || false
                onToggled: backend.setSetting("embedSubtitles", checked)
            }
            Item { Layout.fillHeight: true }
        }

        // 3 — Torrent
        ColumnLayout {
            id: torrentPage
            objectName: "torrentPage"
            spacing: 14

            Label { text: qsTr("Seeding"); color: theme.foreground; font.pixelSize: theme.textSize; font.weight: Font.DemiBold }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                AppComboBox {
                    Layout.fillWidth: true
                    property var modes: ["off", "ratio", "time", "manual"]
                    model: [
                        qsTr("Stop when download completes"),
                        qsTr("Stop at ratio"),
                        qsTr("Stop after time"),
                        qsTr("Seed until stopped manually")
                    ]
                    currentIndex: {
                        const idx = modes.indexOf(backend.settings.torrentSeedMode || "off")
                        return idx >= 0 ? idx : 0
                    }
                    onActivated: function(idx) { backend.setSetting("torrentSeedMode", modes[idx]) }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Label { text: qsTr("Ratio target"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    AppTextField {
                        id: ratioField
                        Layout.fillWidth: true
                        compact: true
                        enabled: (backend.settings.torrentSeedMode || "off") === "ratio"
                        text: dialog.ratioDraft
                        inputMethodHints: Qt.ImhFormattedNumbersOnly
                        onTextEdited: dialog.ratioDraft = text
                        onEditingFinished: {
                            const value = dialog.parsePositiveDecimal(text)
                            if (isNaN(value)) {
                                dialog.torrentRatioError = qsTr("Enter a ratio greater than 0.")
                                return
                            }
                            dialog.torrentRatioError = ""
                            dialog.ratioDraft = String(value)
                            backend.setSetting("torrentSeedRatio", value)
                        }
                    }
                    Label {
                        visible: dialog.torrentRatioError !== ""
                        Layout.fillWidth: true
                        text: dialog.torrentRatioError
                        color: theme.danger
                        font.pixelSize: Math.max(9, theme.textSize - 2)
                        wrapMode: Text.Wrap
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Label { text: qsTr("Seed time (minutes)"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    AppTextField {
                        id: minutesField
                        Layout.fillWidth: true
                        compact: true
                        enabled: (backend.settings.torrentSeedMode || "off") === "time"
                        text: dialog.minutesDraft
                        inputMethodHints: Qt.ImhDigitsOnly
                        onTextEdited: dialog.minutesDraft = text
                        onEditingFinished: {
                            const value = dialog.parseNonNegativeInt(text)
                            if (isNaN(value) || value < 1) {
                                dialog.torrentMinutesError = qsTr("Enter at least 1 minute.")
                                return
                            }
                            dialog.torrentMinutesError = ""
                            dialog.minutesDraft = String(value)
                            backend.setSetting("torrentSeedMinutes", value)
                        }
                    }
                    Label {
                        visible: dialog.torrentMinutesError !== ""
                        Layout.fillWidth: true
                        text: dialog.torrentMinutesError
                        color: theme.danger
                        font.pixelSize: Math.max(9, theme.textSize - 2)
                        wrapMode: Text.Wrap
                    }
                }
            }

            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.border }

            Label { text: qsTr("Network"); color: theme.foreground; font.pixelSize: theme.textSize; font.weight: Font.DemiBold }

            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 12
                rowSpacing: 4

                Label {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 0
                    text: qsTr("Listen port")
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    font.weight: Font.Medium
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 0
                    text: qsTr("Upload limit (KiB/s)")
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    font.weight: Font.Medium
                    wrapMode: Text.Wrap
                }
                AppTextField {
                    id: portField
                    objectName: "torrentListenPortField"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 0
                    compact: true
                    text: dialog.portDraft
                    placeholderText: qsTr("0 picks a port automatically")
                    inputMethodHints: Qt.ImhDigitsOnly
                    onTextEdited: dialog.portDraft = text
                    onEditingFinished: {
                        const value = dialog.parseNonNegativeInt(text)
                        if (isNaN(value) || (value !== 0 && (value < 1024 || value > 65535))) {
                            dialog.torrentPortError = qsTr("Use a port between 1024 and 65535, or 0 for automatic.")
                            return
                        }
                        dialog.torrentPortError = ""
                        if (value === (backend.settings.torrentListenPort !== undefined ? backend.settings.torrentListenPort : 0)) {
                            dialog.portDraft = String(value)
                            return
                        }
                        backend.setSetting("torrentListenPort", value)
                    }
                }
                AppTextField {
                    id: torrentUploadField
                    Layout.fillWidth: true
                    Layout.preferredWidth: 0
                    compact: true
                    text: dialog.uploadDraft
                    inputMethodHints: Qt.ImhDigitsOnly
                    onTextEdited: dialog.uploadDraft = text
                    onEditingFinished: {
                        const value = dialog.parseNonNegativeInt(text)
                        if (isNaN(value)) {
                            dialog.torrentUploadError = qsTr("Enter a limit of 0 or greater.")
                            return
                        }
                        dialog.torrentUploadError = ""
                        dialog.uploadDraft = String(value)
                        backend.setSetting("torrentUploadLimit", value * 1024)
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 0
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("0 picks a port automatically")
                        color: theme.muted
                        font.pixelSize: Math.max(9, theme.textSize - 3)
                        wrapMode: Text.Wrap
                    }
                    Label {
                        visible: dialog.torrentPortError !== ""
                        Layout.fillWidth: true
                        text: dialog.torrentPortError
                        color: theme.danger
                        font.pixelSize: Math.max(9, theme.textSize - 2)
                        wrapMode: Text.Wrap
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 0
                    spacing: 2
                    Label {
                        visible: dialog.torrentUploadError !== ""
                        Layout.fillWidth: true
                        text: dialog.torrentUploadError
                        color: theme.danger
                        font.pixelSize: Math.max(9, theme.textSize - 2)
                        wrapMode: Text.Wrap
                    }
                }
            }

            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.border }

            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("DHT")
                checked: backend.settings.torrentDht !== undefined ? backend.settings.torrentDht : true
                onToggled: backend.setSetting("torrentDht", checked)
            }
            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("Peer exchange")
                checked: backend.settings.torrentPeX !== undefined ? backend.settings.torrentPeX : true
                onToggled: backend.setSetting("torrentPeX", checked)
            }
            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("Local peer discovery")
                checked: backend.settings.torrentLsd || false
                onToggled: backend.setSetting("torrentLsd", checked)
            }
            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("UPnP")
                checked: backend.settings.torrentUpnp || false
                onToggled: backend.setSetting("torrentUpnp", checked)
            }
            AppSwitch {
                Layout.fillWidth: true
                text: qsTr("NAT-PMP")
                checked: backend.settings.torrentNatPmp || false
                onToggled: backend.setSetting("torrentNatPmp", checked)
            }
            Item { Layout.fillHeight: true }
        }

        // 3 — Browser
        ColumnLayout {
            id: browserPage
            spacing: 12
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 62
                radius: theme.panelRadius
                color: theme.surfaceElevated
                border.width: 1
                border.color: backend.browserConnected
                              ? Qt.rgba(theme.success.r, theme.success.g, theme.success.b, 0.45)
                              : theme.border
                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 10
                    Rectangle {
                        Layout.preferredWidth: 9
                        Layout.preferredHeight: 9
                        radius: 4.5
                        color: backend.browserConnected ? theme.success
                             : backend.hostInstalled ? theme.warning : theme.muted
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            text: backend.browserConnected ? qsTr("Connected to %1").arg(backend.browserName || qsTr("your browser"))
                                                           : qsTr("Not connected")
                            color: theme.foreground
                            font.pixelSize: theme.textSize
                            font.weight: Font.DemiBold
                        }
                        Label {
                            Layout.fillWidth: true
                            text: backend.hostInstalled ? qsTr("Native host installed. Load the extension from the folder below.")
                                                        : qsTr("The native host is not registered yet.")
                            color: theme.muted
                            font.pixelSize: Math.max(10, theme.textSize - 1)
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
                    text: backend.extensionDir
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 2)
                    font.family: theme.monoFont
                    elide: Text.ElideMiddle
                }
            }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.border }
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
                spacing: 12
                ColumnLayout {
                    Layout.preferredWidth: 145
                    spacing: 6
                    Label { text: qsTr("Smallest file to capture"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    RowLayout {
                        spacing: 6
                        AppTextField {
                            Layout.fillWidth: true
                            compact: true
                            text: backend.settings.capture ? Math.round((backend.settings.capture.minSize || 0) / 1024) : 0
                            onEditingFinished: dialog.updateCapture("minSize", Math.max(0, parseInt(text || "0") || 0) * 1024)
                        }
                        Label { text: qsTr("KiB"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label { text: qsTr("Bypass key"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    AppComboBox {
                        Layout.fillWidth: true
                        implicitHeight: 32
                        property var keys: ["alt", "shift", "ctrl", "meta", "none"]
                        model: ["Alt", "Shift", "Ctrl", "Meta", "None"]
                        currentIndex: {
                            const key = backend.settings.capture ? backend.settings.capture.bypassKey : "alt"
                            const index = keys.indexOf(key)
                            return index < 0 ? 0 : index
                        }
                        onActivated: function(idx) { dialog.updateCapture("bypassKey", keys[idx]) }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label { text: qsTr("Video button style"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                    AppComboBox {
                        Layout.fillWidth: true
                        implicitHeight: 32
                        property var styles: ["full", "compact"]
                        model: [qsTr("Full button"), qsTr("Compact icon")]
                        currentIndex: (backend.settings.capture && backend.settings.capture.videoButtonStyle === "compact") ? 1 : 0
                        onActivated: function(idx) { dialog.updateCapture("videoButtonStyle", styles[idx]) }
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                Label { text: qsTr("Captured extensions"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.Medium }
                AppTextField {
                    Layout.fillWidth: true
                    compact: true
                    font.family: theme.monoFont
                    text: backend.settings.capture ? (backend.settings.capture.extensions || []).join(" ") : ""
                    onTextChanged: if (!activeFocus) cursorPosition = 0
                    onEditingFinished: dialog.applyExtensions(text)
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                Label {
                    text: qsTr("Sites never captured (one per line)")
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    font.weight: Font.Medium
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 62
                    radius: theme.controlRadius
                    color: excludedArea.activeFocus ? theme.background : theme.surfaceElevated
                    border.width: 1
                    border.color: excludedArea.activeFocus ? theme.accent : theme.borderSubtle
                    ScrollView {
                        anchors.fill: parent
                        anchors.margins: 7
                        ScrollBar.vertical: AppScrollBar { id: excludedScroll }
                        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                        TextArea {
                            id: excludedArea
                            rightPadding: excludedScroll.visible ? excludedScroll.width + 6 : 0
                            color: theme.foreground
                            placeholderText: "example.com\n*.bank.com"
                            placeholderTextColor: theme.muted
                            selectionColor: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.32)
                            selectedTextColor: theme.foreground
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            font.family: theme.monoFont
                            wrapMode: TextArea.Wrap
                            background: null
                            text: backend.settings.capture ? (backend.settings.capture.excludedSites || []).join("\n") : ""
                            onActiveFocusChanged: if (!activeFocus) dialog.applyExcluded(text)
                        }
                    }
                }
            }
            Item { Layout.fillHeight: true }
        }

        // 4 — About
        ColumnLayout {
            id: aboutPage
            spacing: 14
            RowLayout {
                spacing: 12
                Image {
                    source: "qrc:/cascade.svg"
                    sourceSize.width: 64
                    sourceSize.height: 64
                    Layout.preferredWidth: 46
                    Layout.preferredHeight: 46
                }
                ColumnLayout {
                    spacing: 2
                    Label { text: "Cascade"; color: theme.foreground; font.pixelSize: theme.textSize + 6; font.weight: Font.DemiBold }
                    Label {
                        text: qsTr("Version") + " " + Qt.application.version
                        color: theme.muted
                        font.pixelSize: Math.max(10, theme.textSize - 1)
                    }
                }
            }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.border }
            Label {
                Layout.fillWidth: true
                text: "Qt Quick · libcurl · yt-dlp · MIT"
                color: theme.muted
                font.pixelSize: Math.max(10, theme.textSize - 1)
            }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: theme.border }
            Label {
                text: qsTr("Local statistics")
                color: theme.foreground
                font.pixelSize: theme.textSize
                font.weight: Font.DemiBold
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 18
                rowSpacing: 6
                Label { text: qsTr("Completed downloads"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
                Label { text: (backend.stats.completed || 0) + ""; color: theme.foreground; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.DemiBold }
                Label { text: qsTr("Archived history"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
                Label { text: (backend.stats.archived || 0) + ""; color: theme.foreground; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.DemiBold }
                Label { text: qsTr("Total downloaded"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
                Label { text: backend.humanSize(backend.stats.totalBytes || 0); color: theme.foreground; font.pixelSize: Math.max(10, theme.textSize - 1); font.weight: Font.DemiBold }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                AppButton {
                    text: qsTr("Export queue…")
                    small: true
                    iconName: "external"
                    onClicked: backend.exportQueue()
                }
                AppButton {
                    text: qsTr("Import queue…")
                    small: true
                    iconName: "download"
                    onClicked: backend.importQueue()
                }
            }
            Item { Layout.fillHeight: true }
        }
    }
}
