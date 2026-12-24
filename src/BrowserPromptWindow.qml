import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "Format.js" as Format

// Standalone fixed-size floating dialog window for browser-captured downloads.
// Setting minimum == maximum size lets tiling compositors (Hyprland, Sway, etc.)
// automatically float and center it without opening the main Cascade window.
ApplicationWindow {
    id: promptWin

    property var context: ({})
    property bool showAdvanced: false
    property bool acceptedOnce: false
    property bool popupOpen: false
    readonly property bool isTorrent: {
        const c = context || ({})
        if (c.kind === "torrent" || c.torrentFile || c.magnet)
            return true
        const url = String(c.url || "").toLowerCase()
        const path = url.split("?")[0].split("#")[0]
        return url.startsWith("magnet:") ||
               (path.startsWith("file:") && path.endsWith(".torrent"))
    }
    readonly property int baseWidth: 540
    readonly property int baseCollapsedHeight: 432
    readonly property int baseExpandedHeight: 616
    readonly property int computedHeight: showAdvanced
                                          ? Math.max(baseExpandedHeight, Math.ceil(bodyCol.implicitHeight + 128))
                                          : Math.max(baseCollapsedHeight, Math.ceil(bodyCol.implicitHeight + 128))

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

    signal openMainRequested()

    flags: Qt.Dialog | Qt.FramelessWindowHint
    visible: false
    title: qsTr("Download this file") + " — Cascade"
    color: theme.surface

    width: baseWidth
    minimumWidth: baseWidth
    maximumWidth: baseWidth
    height: computedHeight
    minimumHeight: computedHeight
    maximumHeight: computedHeight

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.surface
    Material.foreground: theme.foreground

    function openBrowser(payload) {
        showPayload(payload || ({}))
    }

    function showPayload(payload) {
        popupOpen = true
        acceptedOnce = false
        showAdvanced = false
        context = payload
        backend.activatePendingDownload(context)
        urlField.text = context.url || ""
        urlField.cursorPosition = 0
        const name = context.filename || context.fileName || Format.fileNameFromUrl(context.url || "")
        nameField.text = name
        folderField.text = context.saveDir || backend.downloadDir
        categoryBox.currentIndex = 0
        connectionsSlider.value = backend.settings.connections
        referrerField.text = context.referrer || ""
        cookiesField.text = context.cookies || ""
        speedLimitBox.currentIndex = 0
        startPausedSwitch.checked = false
        Qt.callLater(function() {
            if (!popupOpen)
                return
            show()
            raise()
            requestActivate()
            if (promptWin.isTorrent) {
                folderField.forceActiveFocus()
                folderField.selectAll()
            } else {
                nameField.forceActiveFocus()
                nameField.selectAll()
            }
        })
    }

    function hideAndAdvance() {
        popupOpen = false
        hide()
    }

    function submit() {
        const rawUrl = urlField.text.trim()
        if (rawUrl === "")
            return
        acceptedOnce = true
        const fields = {
            url: rawUrl,
            saveDir: folderField.text.trim(),
            speedLimit: speedLimitBox.limits[speedLimitBox.currentIndex],
            start: !startPausedSwitch.checked
        }
        if (!promptWin.isTorrent) {
            fields.fileName = nameField.text.trim()
            fields.category = categoryBox.currentValue
            fields.connections = connectionsSlider.value
            fields.size = context.fileSize || context.size || -1
            fields.mime = context.mime || ""
            if (referrerField.text.trim() !== "")
                fields.referrer = referrerField.text.trim()
            if (cookiesField.text.trim() !== "")
                fields.cookies = cookiesField.text.trim()
        }
        backend.acceptDownload(fields)
        hideAndAdvance()
    }

    function dismiss() {
        if (!acceptedOnce)
            backend.dismissPendingDownload()
        hideAndAdvance()
    }

    onClosing: function(close) {
        close.accepted = false
        dismiss()
    }

    Shortcut {
        sequence: "Escape"
        onActivated: promptWin.dismiss()
    }

    Connections {
        target: backend
        function onFolderChosen(url) {
            if (promptWin.visible)
                folderField.text = decodeURIComponent(String(url).replace("file://", ""))
        }
        function onFolderChoiceFailed(message) {
            if (promptWin.visible)
                backend.showToast(message, "error")
        }
    }

    Rectangle {
        anchors.fill: parent
        color: theme.surface
        border.width: 1
        border.color: theme.borderStrong

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 1
        spacing: 0

        // Compact draggable header (no system titlebar)
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 46

            DragHandler {
                target: null
                onActiveChanged: if (active) promptWin.startSystemMove()
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 10
                spacing: 8

                Image {
                    source: "qrc:/cascade.svg"
                    sourceSize.width: 40
                    sourceSize.height: 40
                    Layout.preferredWidth: 20
                    Layout.preferredHeight: 20
                }
                Label {
                    text: qsTr("Download this file")
                    color: theme.foreground
                    font.pixelSize: theme.textSize + 3
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Label {
                    readonly property real sz: promptWin.context.fileSize || promptWin.context.size || 0
                    visible: sz > 0 || (promptWin.context.mime !== undefined && promptWin.context.mime !== "")
                    text: [promptWin.context.mime || "", sz > 0 ? Format.bytes(sz) : ""]
                          .filter(function(x) { return x !== "" }).join(" · ")
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                }
                AppIconButton {
                    iconName: "external"
                    iconSize: 14
                    tip: qsTr("Show Cascade")
                    onClicked: promptWin.openMainRequested()
                }
                AppIconButton {
                    iconName: "close"
                    iconSize: 14
                    tip: qsTr("Close")
                    onClicked: promptWin.dismiss()
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: theme.border
        }

        // Body
        ColumnLayout {
            id: bodyCol
            Layout.fillWidth: true
            Layout.leftMargin: 18
            Layout.rightMargin: 18
            Layout.topMargin: 14
            Layout.bottomMargin: 14
            spacing: 12

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 5
                Label {
                    text: qsTr("Link")
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    font.weight: Font.Medium
                }
                AppTextField {
                    id: urlField
                    Layout.fillWidth: true
                    iconName: "link"
                    readOnly: true
                }
            }

            Rectangle {
                visible: promptWin.isTorrent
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
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            text: {
                                const c = promptWin.context || ({})
                                if (c.fileName || c.filename)
                                    return c.fileName || c.filename
                                return String(c.url || "").toLowerCase().startsWith("magnet:")
                                       ? qsTr("Torrent magnet link") : qsTr("Torrent file")
                            }
                            color: theme.foreground
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            font.weight: Font.Medium
                            elide: Text.ElideMiddle
                        }
                        Label {
                            readonly property string details: {
                                const c = promptWin.context || ({})
                                const parts = []
                                const sz = Number(c.fileSize || c.size || 0)
                                if (sz > 0)
                                    parts.push(Format.bytes(sz))
                                const count = Number(c.fileCount || 0)
                                if (count > 0)
                                    parts.push(qsTr("%n file(s)", "", count))
                                return parts.join(" · ")
                            }
                            visible: details !== ""
                            Layout.fillWidth: true
                            text: details
                            color: theme.muted
                            font.pixelSize: Math.max(10, theme.textSize - 2)
                            elide: Text.ElideRight
                        }
                    }
                }
            }

            ColumnLayout {
                visible: !promptWin.isTorrent
                Layout.fillWidth: true
                spacing: 5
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
                    onAccepted: promptWin.submit()
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 5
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
                visible: !promptWin.isTorrent
                Layout.fillWidth: true
                spacing: 14
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 5
                    Label {
                        text: qsTr("Category")
                        color: theme.muted
                        font.pixelSize: Math.max(10, theme.textSize - 1)
                        font.weight: Font.Medium
                    }
                    AppComboBox {
                        id: categoryBox
                        Layout.fillWidth: true
                        model: promptWin.categories
                        textRole: "label"
                        valueRole: "key"
                        onActivated: function(idx) { currentIndex = idx }
                    }
                }
                ColumnLayout {
                    Layout.preferredWidth: 200
                    spacing: 5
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

            RowLayout {
                Layout.fillWidth: true
                AppButton {
                    text: qsTr("Advanced")
                    small: true
                    ghost: true
                    iconName: "chevron"
                    onClicked: promptWin.showAdvanced = !promptWin.showAdvanced
                }
                Item { Layout.fillWidth: true }
            }

            Rectangle {
                visible: promptWin.showAdvanced
                Layout.fillWidth: true
                implicitHeight: advCol.implicitHeight + 22
                radius: theme.panelRadius
                color: theme.background
                border.width: 1
                border.color: theme.border

                ColumnLayout {
                    id: advCol
                    anchors.fill: parent
                    anchors.margins: 11
                    spacing: 10

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        ColumnLayout {
                            visible: !promptWin.isTorrent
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
                            Layout.preferredWidth: 155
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
                        visible: !promptWin.isTorrent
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

                    AppSwitch {
                        id: startPausedSwitch
                        Layout.fillWidth: true
                        text: qsTr("Add paused (start later)")
                        checked: false
                        onToggled: function(checked) { startPausedSwitch.checked = checked }
                    }
                }
            }
        }

        Item { Layout.fillHeight: true }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: theme.border
        }

        // Footer
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 48

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 18
                anchors.rightMargin: 18
                spacing: 8
                Item { Layout.fillWidth: true }
                AppButton {
                    text: qsTr("Cancel")
                    ghost: true
                    onClicked: promptWin.dismiss()
                }
                AppButton {
                    text: startPausedSwitch.checked ? qsTr("Add to queue") : qsTr("Download")
                    primary: true
                    enabled: urlField.text.trim() !== ""
                    onClicked: promptWin.submit()
                }
            }
        }
    }
    }
}
