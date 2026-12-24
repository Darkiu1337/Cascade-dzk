import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "Format.js" as Format

AppDialog {
    id: dialog
    dialogWidth: 560
    title: browserMode ? qsTr("Download this file") : qsTr("New download")
    acceptText: startPausedSwitch.checked ? qsTr("Add to queue") : qsTr("Download")
    acceptEnabled: urlField.text.trim() !== "" || torrentFile !== ""
    closeOnAccept: false

    signal openVideoRequested(string url)
    signal openGrabberRequested(string url)

    property bool browserMode: false
    property bool showAdvanced: false
    property var context: ({})
    property string formError: ""
    property string torrentFile: ""
    property string torrentFileName: ""
    property string torrentError: ""
    readonly property bool isMagnet: !browserMode && urlField.text.trim().toLowerCase().startsWith("magnet:")
    readonly property bool isTorrent: isMagnet || torrentFile !== ""
    readonly property bool looksLikeVideo: !browserMode && urlField.text.trim() !== "" && !isMagnet && backend.isVideoSiteUrl(urlField.text)
    readonly property bool looksLikeFolder: !browserMode && urlField.text.trim() !== "" && !isMagnet && backend.isFolderUrl(urlField.text)
    property var categories: [
        { key: "Auto", label: qsTr("Automatic") },
        { key: "Video", label: qsTr("Video") },
        { key: "Audio", label: qsTr("Audio") },
        { key: "Archives", label: qsTr("Archives") },
        { key: "Programs", label: qsTr("Programs") },
        { key: "Documents", label: qsTr("Documents") },
        { key: "Images", label: qsTr("Images") },
        { key: "Other", label: qsTr("Other") }
    ]

    function openManual() {
        browserMode = false
        showAdvanced = false
        context = ({})
        formError = ""
        torrentFile = ""
        torrentFileName = ""
        torrentError = ""
        urlField.text = ""
        nameField.text = ""
        folderField.text = backend.downloadDir
        categoryBox.currentIndex = 0
        connectionsSlider.value = backend.settings.connections
        referrerField.text = ""
        cookiesField.text = ""
        checksumField.text = ""
        usernameField.text = ""
        passwordField.text = ""
        extractSwitch.checked = false
        speedLimitBox.currentIndex = 0
        startPausedSwitch.checked = false
        open()
        urlField.forceActiveFocus()
    }

    function openBrowser(payload) {
        browserMode = true
        showAdvanced = false
        formError = ""
        torrentFile = ""
        torrentFileName = ""
        torrentError = ""
        context = payload
        urlField.text = payload.url || ""
        const name = payload.filename || payload.fileName || Format.fileNameFromUrl(payload.url || "")
        nameField.text = name
        folderField.text = payload.saveDir || backend.downloadDir
        categoryBox.currentIndex = 0
        connectionsSlider.value = backend.settings.connections
        referrerField.text = payload.referrer || ""
        cookiesField.text = payload.cookies || ""
        checksumField.text = ""
        usernameField.text = ""
        passwordField.text = ""
        extractSwitch.checked = false
        speedLimitBox.currentIndex = 0
        startPausedSwitch.checked = false
        open()
        nameField.forceActiveFocus()
        nameField.selectAll()
    }

    Connections {
        target: backend
        function onFolderChosen(url) {
            if (dialog.visible)
                folderField.text = decodeURIComponent(String(url).replace("file://", ""))
        }
        function onFolderChoiceFailed(message) {
            if (dialog.visible)
                dialog.formError = message
        }
        function onTorrentFileChosen(url) {
            if (!dialog.visible)
                return
            const path = decodeURIComponent(String(url).replace("file://", ""))
            const info = backend.checkTorrentFile(path)
            if (!info.ok) {
                dialog.torrentFile = ""
                dialog.torrentFileName = ""
                dialog.torrentError = info.errorMessage || qsTr("Could not read this torrent file. Try another file.")
                return
            }
            dialog.torrentFile = path
            dialog.torrentFileName = info.fileName || path.split("/").pop()
            dialog.torrentError = ""
            dialog.formError = ""
            dialog.urlField.text = ""
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 6
        Label {
            text: qsTr("Link")
            color: theme.muted
            font.pixelSize: Math.max(10, theme.textSize - 1)
            font.weight: Font.Medium
        }
        AppTextField {
            id: urlField
            Layout.fillWidth: true
            placeholderText: qsTr("https://… or magnet:…")
            iconName: "link"
            showClear: !dialog.browserMode
            readOnly: dialog.browserMode
            onTextChanged: {
                if (text.trim() !== "") {
                    dialog.formError = ""
                    if (dialog.torrentFile !== "") {
                        dialog.torrentFile = ""
                        dialog.torrentFileName = ""
                        dialog.torrentError = ""
                    }
                }
            }
            onAccepted: if (dialog.acceptEnabled) { dialog.accepted(); if (dialog.formError === "") dialog.close() }
        }
        RowLayout {
            visible: backend.torrentsAvailable && !dialog.browserMode
            Layout.fillWidth: true
            spacing: 8
            AppButton {
                objectName: "chooseTorrentButton"
                text: qsTr("Choose .torrent…")
                small: true
                iconName: "folder"
                onClicked: {
                    dialog.formError = ""
                    dialog.torrentError = ""
                    backend.chooseTorrentFile()
                }
            }
            Label {
                Layout.fillWidth: true
                visible: dialog.torrentFile !== ""
                text: dialog.torrentFileName
                color: theme.foreground
                font.pixelSize: Math.max(10, theme.textSize - 1)
                elide: Text.ElideMiddle
            }
            AppIconButton {
                visible: dialog.torrentFile !== ""
                iconName: "close"
                iconSize: 13
                tip: qsTr("Clear")
                onClicked: {
                    dialog.torrentFile = ""
                    dialog.torrentFileName = ""
                    dialog.torrentError = ""
                }
            }
        }
        Label {
            visible: dialog.torrentError !== ""
            Layout.fillWidth: true
            text: dialog.torrentError
            color: theme.danger
            font.pixelSize: Math.max(10, theme.textSize - 2)
            wrapMode: Text.Wrap
        }
        Label {
            visible: dialog.isMagnet && !backend.torrentsAvailable
            Layout.fillWidth: true
            text: qsTr("Torrent support isn't available in this build.")
            color: theme.danger
            font.pixelSize: Math.max(10, theme.textSize - 1)
            wrapMode: Text.Wrap
        }
        Label {
            visible: dialog.formError !== ""
            Layout.fillWidth: true
            text: dialog.formError
            color: theme.danger
            font.pixelSize: Math.max(10, theme.textSize - 1)
            wrapMode: Text.Wrap
        }
    }

    Rectangle {
        visible: dialog.isTorrent
        Layout.fillWidth: true
        implicitHeight: torrentHintRow.implicitHeight + 18
        radius: theme.panelRadius
        color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.10)
        border.width: 1
        border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.35)

        RowLayout {
            id: torrentHintRow
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 10
            spacing: 10
            AppIcon { name: "magnet"; size: 16; color: theme.accent }
            Label {
                Layout.fillWidth: true
                text: dialog.isMagnet
                      ? qsTr("Torrent magnet link")
                      : qsTr("Torrent file") + " · " + dialog.torrentFileName
                color: theme.foreground
                font.pixelSize: Math.max(10, theme.textSize - 1)
                wrapMode: Text.Wrap
            }
        }
    }

    Rectangle {
        visible: dialog.looksLikeVideo
        Layout.fillWidth: true
        implicitHeight: videoHintRow.implicitHeight + 18
        radius: theme.panelRadius
        color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.10)
        border.width: 1
        border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.35)

        RowLayout {
            id: videoHintRow
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 10
            spacing: 10
            AppIcon { name: "video"; size: 16; color: theme.accent }
            Label {
                Layout.fillWidth: true
                text: qsTr("This looks like a video page. Open the video picker to choose quality or MP3.")
                color: theme.foreground
                font.pixelSize: Math.max(10, theme.textSize - 1)
                wrapMode: Text.Wrap
            }
            AppButton {
                text: qsTr("Video picker")
                small: true
                primary: true
                onClicked: {
                    const targetUrl = urlField.text.trim()
                    dialog.close()
                    dialog.openVideoRequested(targetUrl)
                }
            }
        }
    }

    Rectangle {
        visible: dialog.looksLikeFolder
        Layout.fillWidth: true
        implicitHeight: folderHintRow.implicitHeight + 18
        radius: theme.panelRadius
        color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.10)
        border.width: 1
        border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.35)

        RowLayout {
            id: folderHintRow
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 10
            spacing: 10
            AppIcon { name: "folder"; size: 16; color: theme.accent }
            Label {
                Layout.fillWidth: true
                text: qsTr("This looks like a %1 folder link. Scan it to pick files and keep subfolders.")
                      .arg(backend.folderProvider(urlField.text))
                color: theme.foreground
                font.pixelSize: Math.max(10, theme.textSize - 1)
                wrapMode: Text.Wrap
            }
            AppButton {
                text: qsTr("Scan folder")
                small: true
                primary: true
                onClicked: {
                    const targetUrl = urlField.text.trim()
                    dialog.close()
                    dialog.openGrabberRequested(targetUrl)
                }
            }
        }
    }

    ColumnLayout {
        visible: !dialog.isTorrent
        Layout.fillWidth: true
        spacing: 6
        Label {
            text: qsTr("File name")
            color: theme.muted
            font.pixelSize: Math.max(10, theme.textSize - 1)
            font.weight: Font.Medium
        }
        AppTextField {
            id: nameField
            Layout.fillWidth: true
            placeholderText: qsTr("Leave empty to use the server's name")
            onAccepted: if (dialog.acceptEnabled) { dialog.accepted(); if (dialog.formError === "") dialog.close() }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 6
        Label {
            text: qsTr("Save in")
            color: theme.muted
            font.pixelSize: Math.max(10, theme.textSize - 1)
            font.weight: Font.Medium
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            AppTextField {
                id: folderField
                Layout.fillWidth: true
                placeholderText: backend.downloadDir
            }
            AppButton {
                text: qsTr("Browse")
                iconName: "folder"
                onClicked: backend.chooseFolder(folderField.text)
            }
        }
    }

    RowLayout {
        visible: !dialog.isTorrent
        Layout.fillWidth: true
        spacing: 14
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            Label {
                text: qsTr("Category")
                color: theme.muted
                font.pixelSize: Math.max(10, theme.textSize - 1)
                font.weight: Font.Medium
            }
            AppComboBox {
                id: categoryBox
                Layout.fillWidth: true
                model: dialog.categories
                textRole: "label"
                valueRole: "key"
                onActivated: function(idx) { currentIndex = idx }
            }
        }
        ColumnLayout {
            Layout.preferredWidth: 210
            spacing: 6
            Label {
                text: qsTr("Connections") + " · " + connectionsSlider.value
                color: theme.muted
                font.pixelSize: Math.max(10, theme.textSize - 1)
                font.weight: Font.Medium
            }
            AppSlider {
                id: connectionsSlider
                Layout.fillWidth: true
                from: 1
                to: 16
                stepSize: 1
                onMoved: function(v) { connectionsSlider.value = Math.round(v) }
            }
        }
    }

    // Collapsible advanced options
    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        AppButton {
            text: qsTr("Advanced")
            small: true
            ghost: true
            iconName: "chevron"
            onClicked: dialog.showAdvanced = !dialog.showAdvanced
        }
        Item { Layout.fillWidth: true }
        Label {
            visible: dialog.browserMode && ((dialog.context.fileSize || dialog.context.size || 0) > 0
                                           || (dialog.context.mime !== undefined && dialog.context.mime !== ""))
            readonly property real sz: dialog.context.fileSize || dialog.context.size || 0
            text: [dialog.context.mime || "", sz > 0 ? Format.bytes(sz) : ""]
                  .filter(function(x) { return x !== "" }).join(" · ")
            color: theme.muted
            font.pixelSize: Math.max(10, theme.textSize - 1)
        }
    }

    Rectangle {
        visible: dialog.showAdvanced
        Layout.fillWidth: true
        implicitHeight: advCol.implicitHeight + 24
        radius: theme.panelRadius
        color: theme.background
        border.width: 1
        border.color: theme.border

        ColumnLayout {
            id: advCol
            anchors.fill: parent
            anchors.margins: 12
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                ColumnLayout {
                    visible: !dialog.isTorrent
                    Layout.fillWidth: true
                    spacing: 4
                    Label { text: qsTr("Referrer"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
                    AppTextField {
                        id: referrerField
                        Layout.fillWidth: true
                        compact: true
                        placeholderText: "https://…"
                    }
                }
                ColumnLayout {
                    Layout.preferredWidth: 160
                    spacing: 4
                    Label { text: qsTr("Speed limit"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
                    AppComboBox {
                        id: speedLimitBox
                        Layout.fillWidth: true
                        implicitHeight: 32
                        property var limits: [0, 512 * 1024, 1024 * 1024, 5 * 1024 * 1024, 10 * 1024 * 1024, 25 * 1024 * 1024]
                        model: [qsTr("Unlimited"), "512 KiB/s", "1 MiB/s", "5 MiB/s", "10 MiB/s", "25 MiB/s"]
                        onActivated: function(idx) { currentIndex = idx }
                    }
                }
            }

            ColumnLayout {
                visible: !dialog.isTorrent
                Layout.fillWidth: true
                spacing: 4
                Label { text: qsTr("Cookies"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
                AppTextField {
                    id: cookiesField
                    Layout.fillWidth: true
                    compact: true
                    placeholderText: "session=…"
                }
            }

            ColumnLayout {
                visible: !dialog.isTorrent
                Layout.fillWidth: true
                spacing: 4
                Label { text: qsTr("Checksum (optional)"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
                AppTextField {
                    id: checksumField
                    Layout.fillWidth: true
                    compact: true
                    placeholderText: qsTr("sha256:… or paste a hash")
                }
            }

            RowLayout {
                visible: !dialog.isTorrent
                Layout.fillWidth: true
                spacing: 12
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Label { text: qsTr("Username"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
                    AppTextField {
                        id: usernameField
                        Layout.fillWidth: true
                        compact: true
                        placeholderText: qsTr("HTTP authentication")
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Label { text: qsTr("Password"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
                    AppTextField {
                        id: passwordField
                        Layout.fillWidth: true
                        compact: true
                        echoMode: TextInput.Password
                    }
                }
            }

            AppSwitch {
                id: startPausedSwitch
                Layout.fillWidth: true
                text: qsTr("Add paused (start later)")
                checked: false
                onToggled: function(checked) { startPausedSwitch.checked = checked }
            }
            AppSwitch {
                id: extractSwitch
                visible: !dialog.isTorrent
                Layout.fillWidth: true
                text: qsTr("Extract archive when finished")
                checked: false
                onToggled: function(checked) { extractSwitch.checked = checked }
            }
        }
    }

    onClosed: {
        if (browserMode)
            backend.dismissPendingDownload()
    }

    onAccepted: {
        const rawUrl = urlField.text.trim()
        dialog.formError = ""
        if (dialog.looksLikeFolder) {
            dialog.close()
            dialog.openGrabberRequested(rawUrl)
            return
        }
        if (dialog.looksLikeVideo) {
            dialog.close()
            dialog.openVideoRequested(rawUrl)
            return
        }
        if (dialog.isTorrent) {
            if (!backend.torrentsAvailable) {
                dialog.formError = qsTr("Torrent support isn't available in this build.")
                return
            }
            const torrentFields = {
                url: rawUrl,
                saveDir: folderField.text.trim(),
                speedLimit: speedLimitBox.limits[speedLimitBox.currentIndex],
                start: !startPausedSwitch.checked,
                source: dialog.browserMode ? "browser" : "manual"
            }
            if (rawUrl === "" && dialog.torrentFile !== "")
                torrentFields.torrentFile = dialog.torrentFile
            const result = backend.addDownloadChecked(torrentFields)
            if (result.errorMessage !== "") {
                dialog.formError = result.errorMessage
                return
            }
            dialog.close()
            return
        }
        const fields = {
            url: rawUrl,
            fileName: nameField.text.trim(),
            saveDir: folderField.text.trim(),
            category: categoryBox.currentValue,
            connections: connectionsSlider.value,
            speedLimit: speedLimitBox.limits[speedLimitBox.currentIndex],
            start: !startPausedSwitch.checked
        }
        if (referrerField.text.trim() !== "")
            fields.referrer = referrerField.text.trim()
        if (cookiesField.text.trim() !== "")
            fields.cookies = cookiesField.text.trim()
        if (checksumField.text.trim() !== "")
            fields.checksum = checksumField.text.trim()
        if (usernameField.text !== "")
            fields.username = usernameField.text
        if (passwordField.text !== "")
            fields.password = passwordField.text
        if (extractSwitch.checked)
            fields.extractAfter = true
        if (dialog.browserMode) {
            fields.size = dialog.context.fileSize || dialog.context.size || -1
            fields.mime = dialog.context.mime || ""
            backend.acceptDownload(fields)
            dialog.close()
            return
        }
        const result = backend.addDownloadChecked(fields)
        if (result.errorMessage !== "") {
            dialog.formError = result.errorMessage
            return
        }
        dialog.close()
    }
}
