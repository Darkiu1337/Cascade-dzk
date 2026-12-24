import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "Format.js" as Format

AppDialog {
    id: dialog
    dialogWidth: 640
    title: qsTr("Download video or audio")
    acceptText: qsTr("Download")
    acceptEnabled: selectedKey !== "" && !probing

    signal openGrabberRequested(string url)

    property bool browserMode: false
    property string pageUrl: ""
    property string cookies: ""
    property string userAgent: ""
    property string videoTitle: ""
    property bool probing: false
    property string errorText: ""
    property var result: ({})
    property var streams: []
    property var entries: []
    property string selectedKey: ""
    property bool selectedAudio: false
    property string selectedFormatId: ""
    property string selectedStreamUrl: ""
    property string selectedExt: ""
    property bool selectedPlaylist: false
    property bool selectedPlaylistNewOnly: false
    property string selectedSubtitles: ""
    property string playlistItems: ""

    function openManual() {
        browserMode = false
        pageUrl = ""
        cookies = ""
        userAgent = ""
        videoTitle = ""
        streams = []
        result = ({})
        entries = []
        selectedKey = ""
        selectedAudio = false
        selectedFormatId = ""
        selectedStreamUrl = ""
        selectedExt = ""
        errorText = ""
        selectedPlaylist = false
        selectedPlaylistNewOnly = false
        selectedSubtitles = ""
        playlistItems = ""
        urlField.text = ""
        open()
        urlField.forceActiveFocus()
    }

    function openUrl(url) {
        openManual()
        urlField.text = url
        check()
    }

    function openBrowser(payload) {
        browserMode = true
        pageUrl = payload.pageUrl || ""
        cookies = payload.cookies || ""
        userAgent = payload.userAgent || ""
        videoTitle = payload.title || ""
        streams = payload.streams || []
        result = ({})
        entries = []
        selectedKey = ""
        selectedAudio = false
        selectedFormatId = ""
        selectedStreamUrl = ""
        selectedExt = ""
        errorText = ""
        selectedPlaylist = false
        selectedPlaylistNewOnly = false
        selectedSubtitles = ""
        playlistItems = ""
        urlField.text = pageUrl
        if (streams.length > 0) {
            buildStreams()
        } else {
            open()
            check()
            return
        }
        open()
    }

    function buildStreams() {
        const list = []
        for (let i = 0; i < streams.length; ++i) {
            const stream = streams[i]
            list.push({
                header: false,
                key: "stream:" + i,
                label: stream.quality || (stream.kind ? stream.kind.toUpperCase() : Format.fileNameFromUrl(stream.url)),
                note: stream.mime || stream.kind || "",
                kind: stream.kind === "hls" || stream.kind === "dash" ? "stream" : "file",
                index: i
            })
        }
        entries = list
        if (list.length > 0)
            selectedKey = list[0].key
    }

    function buildEntries() {
        const list = []
        const formats = result.formats || []
        let videoHeader = false
        let audioHeader = false
        for (let i = 0; i < formats.length; ++i) {
            const format = formats[i]
            const audio = format.kind === "audio"
            if (audio && !audioHeader) {
                list.push({ header: true, label: qsTr("Audio only") })
                audioHeader = true
            } else if (!audio && !videoHeader) {
                list.push({ header: true, label: qsTr("Video") })
                videoHeader = true
            }
            list.push({
                header: false,
                key: (format.id || "") + "|" + (format.ext || ""),
                formatId: format.id || "",
                label: format.label || format.id,
                note: format.note || "",
                kind: format.kind,
                audio: audio,
                ext: format.ext || ""
            })
        }
        entries = list
        for (let j = 0; j < list.length; ++j) {
            if (!list[j].header) {
                selectedKey = list[j].key
                selectedFormatId = list[j].formatId
                selectedAudio = list[j].audio
                selectedExt = list[j].ext
                break
            }
        }
    }

    function check() {
        errorText = ""
        result = ({})
        entries = []
        selectedKey = ""
        selectedPlaylist = false
        selectedPlaylistNewOnly = false
        selectedSubtitles = ""
        playlistItems = ""
        probing = true
        backend.probeVideo(urlField.text.trim(), cookies, userAgent)
    }

    Connections {
        target: backend
        function onVideoProbeStarted(url) {
            if (dialog.visible)
                dialog.probing = true
        }
        function onVideoProbeReady(data) {
            if (!dialog.visible)
                return
            dialog.probing = false
            dialog.result = data
            dialog.videoTitle = data.title || ""
            dialog.pageUrl = urlField.text.trim()
            dialog.buildEntries()
        }
        function onVideoProbeFailed(message) {
            if (!dialog.visible)
                return
            dialog.probing = false
            dialog.errorText = message
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 8
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            AppTextField {
                id: urlField
                Layout.fillWidth: true
                placeholderText: qsTr("Paste a video page, or a direct .mp4/.m3u8 link")
                iconName: "video"
                showClear: !(dialog.browserMode && dialog.streams.length > 0)
                readOnly: dialog.browserMode && dialog.streams.length > 0
                onAccepted: if (!dialog.probing && urlField.text.trim() !== "") dialog.check()
            }
            AppButton {
                text: qsTr("Check")
                iconName: "search"
                primary: dialog.entries.length === 0
                enabled: urlField.text.trim() !== "" && !dialog.probing
                onClicked: dialog.check()
            }
        }
    }

    Rectangle {
        visible: dialog.probing
        Layout.fillWidth: true
        Layout.preferredHeight: 46
        radius: theme.panelRadius
        color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.08)
        border.width: 1
        border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.25)
        RowLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 12
            AppProgressBar {
                Layout.fillWidth: true
                indeterminate: true
            }
            Label {
                text: qsTr("Reading formats…")
                color: theme.muted
                font.pixelSize: Math.max(10, theme.textSize - 1)
            }
        }
    }

    RowLayout {
        visible: !dialog.probing && dialog.result.title !== undefined && dialog.result.title !== ""
        Layout.fillWidth: true
        spacing: 12
        Rectangle {
            Layout.preferredWidth: 112
            Layout.preferredHeight: 64
            radius: theme.controlRadius
            color: theme.surfaceElevated
            border.width: 1
            border.color: theme.border
            clip: true
            Image {
                anchors.fill: parent
                source: dialog.result.thumbnail || ""
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                visible: source !== ""
            }
            AppIcon {
                anchors.centerIn: parent
                visible: !dialog.result.thumbnail
                name: "video"
                size: 24
                color: theme.muted
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 3
            Label {
                Layout.fillWidth: true
                text: dialog.result.title || dialog.videoTitle
                color: theme.foreground
                font.pixelSize: theme.textSize + 1
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }
            RowLayout {
                spacing: 8
                Label {
                    visible: dialog.result.duration > 0
                    text: dialog.result.duration > 0 ? Format.eta(dialog.result.duration) : ""
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                }
                Label {
                    text: dialog.result.formats ? qsTr("%n format(s) available", "", dialog.result.formats.length) : ""
                    color: theme.muted
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                }
            }
        }
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 300
        radius: theme.panelRadius
        color: theme.background
        border.width: 1
        border.color: theme.border

        ColumnLayout {
            anchors.centerIn: parent
            visible: dialog.entries.length === 0 && !dialog.probing
            spacing: 8
            AppIcon { Layout.alignment: Qt.AlignHCenter; name: "video"; size: 30; color: theme.muted }
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Paste a video page above, then press Check.")
                color: theme.muted
                font.pixelSize: theme.textSize
            }
        }
        ListView {
            id: formatList
            anchors.fill: parent
            anchors.margins: 5
            clip: true
            pixelAligned: true
            model: dialog.entries
            spacing: 2
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: AppScrollBar { id: formatScroll }
            delegate: Item {
                required property int index
                required property var modelData
                width: formatList.width - (formatScroll.visible ? formatScroll.width + 4 : 0)
                height: modelData.header ? 28 : 38
                Label {
                    visible: modelData.header
                    anchors.left: parent.left
                    anchors.leftMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData.header ? modelData.label.toUpperCase() : ""
                    color: theme.muted
                    font.pixelSize: Math.max(9, theme.textSize - 2)
                    font.letterSpacing: 0.9
                    font.weight: Font.DemiBold
                }
                Rectangle {
                    visible: !modelData.header
                    anchors.fill: parent
                    anchors.margins: 1
                    radius: theme.controlRadius
                    color: dialog.selectedKey === modelData.key
                           ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.14)
                           : (rowHover.hovered ? theme.surfaceHover
                                               : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0))
                    border.width: dialog.selectedKey === modelData.key ? 1 : 0
                    border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.40)

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 10
                        Rectangle {
                            Layout.preferredWidth: 14
                            Layout.preferredHeight: 14
                            radius: 7
                            color: "transparent"
                            border.width: 1.5
                            border.color: dialog.selectedKey === modelData.key ? theme.accent : theme.borderStrong
                            Rectangle {
                                anchors.centerIn: parent
                                width: 6
                                height: 6
                                radius: 3
                                color: theme.accent
                                visible: dialog.selectedKey === modelData.key
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            text: modelData.label
                            color: modelData.audio ? theme.colors.cyan : theme.foreground
                            font.pixelSize: theme.textSize
                            font.weight: dialog.selectedKey === modelData.key ? Font.DemiBold : Font.Normal
                            elide: Text.ElideRight
                        }
                        Label {
                            text: modelData.note || ""
                            color: theme.muted
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            elide: Text.ElideRight
                            Layout.maximumWidth: 210
                        }
                    }
                    HoverHandler {
                        id: rowHover
                        cursorShape: Qt.PointingHandCursor
                    }
                    TapHandler {
                        onTapped: {
                            dialog.selectedKey = modelData.key
                            dialog.selectedFormatId = modelData.formatId || ""
                            dialog.selectedAudio = modelData.audio === true
                            dialog.selectedExt = modelData.ext || ""
                        }
                    }
                }
            }
        }
    }

    Rectangle {
        id: errBox
        visible: dialog.errorText !== ""
        Layout.fillWidth: true
        implicitHeight: errRow.implicitHeight + 16
        radius: theme.panelRadius
        color: Qt.rgba(theme.danger.r, theme.danger.g, theme.danger.b, 0.10)
        border.width: 1
        border.color: Qt.rgba(theme.danger.r, theme.danger.g, theme.danger.b, 0.35)
        readonly property bool canScanPost: (dialog.errorText.toLowerCase().indexOf("not a video") >= 0
                                             || dialog.errorText.toLowerCase().indexOf("no video") >= 0)
                                            && (urlField.text.toLowerCase().indexOf("x.com/") >= 0
                                                || urlField.text.toLowerCase().indexOf("twitter.com/") >= 0)
        RowLayout {
            id: errRow
            anchors.fill: parent
            anchors.margins: 8
            spacing: 10
            Label {
                Layout.fillWidth: true
                text: dialog.errorText
                color: theme.danger
                font.pixelSize: Math.max(10, theme.textSize - 1)
                wrapMode: Text.Wrap
            }
            AppButton {
                visible: errBox.canScanPost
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
        visible: !dialog.probing && dialog.result.formats !== undefined
        Layout.fillWidth: true
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Label { text: qsTr("Subtitles"); color: theme.muted; font.pixelSize: Math.max(10, theme.textSize - 1) }
            AppComboBox {
                id: subtitlesBox
                Layout.fillWidth: true
                implicitHeight: 30
                fontSize: Math.max(10, theme.textSize - 1)
                property var langs: dialog.result.subtitles || []
                model: {
                    const list = [qsTr("Default (settings)"), qsTr("None")]
                    for (let i = 0; i < langs.length; ++i)
                        list.push(langs[i])
                    return list
                }
                currentIndex: {
                    if (dialog.selectedSubtitles === "none")
                        return 1
                    if (dialog.selectedSubtitles === "")
                        return 0
                    const idx = langs.indexOf(dialog.selectedSubtitles)
                    return idx >= 0 ? idx + 2 : 0
                }
                onActivated: function(idx) {
                    const list = dialog.result.subtitles || []
                    if (idx === 0)
                        dialog.selectedSubtitles = ""
                    else if (idx === 1)
                        dialog.selectedSubtitles = "none"
                    else
                        dialog.selectedSubtitles = list[idx - 2] || ""
                }
            }
        }

        AppSwitch {
            Layout.fillWidth: true
            text: qsTr("Download entire playlist")
            checked: dialog.selectedPlaylist
            onToggled: dialog.selectedPlaylist = checked
        }
        RowLayout {
            visible: dialog.selectedPlaylist
            Layout.fillWidth: true
            spacing: 12
            AppTextField {
                Layout.fillWidth: true
                compact: true
                placeholderText: qsTr("Items (e.g. 1-5,8)")
                text: dialog.playlistItems
                onEditingFinished: dialog.playlistItems = text.trim()
            }
            AppSwitch {
                text: qsTr("Only new items")
                checked: dialog.selectedPlaylistNewOnly
                onToggled: dialog.selectedPlaylistNewOnly = checked
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Label {
            Layout.fillWidth: true
            text: dialog.selectedAudio ? qsTr("Saved as MP3, no video.")
                                     : qsTr("Saved as MP4 with the best audio track.")
            color: theme.muted
            font.pixelSize: Math.max(10, theme.textSize - 1)
        }
        Label {
            text: backend.downloadDir
            color: theme.muted
            font.pixelSize: Math.max(10, theme.textSize - 1)
            font.family: theme.monoFont
            elide: Text.ElideMiddle
            Layout.maximumWidth: 260
        }
    }

    onAccepted: {
        const fields = {
            pageUrl: dialog.pageUrl !== "" ? dialog.pageUrl : urlField.text.trim(),
            title: dialog.result.title || dialog.videoTitle,
            cookies: dialog.cookies,
            userAgent: dialog.userAgent,
            saveDir: backend.downloadDir,
            audioOnly: dialog.selectedAudio,
            formatId: dialog.selectedFormatId,
            ext: dialog.selectedExt,
            subtitles: dialog.selectedSubtitles,
            playlist: dialog.selectedPlaylist,
            playlistNewOnly: dialog.selectedPlaylistNewOnly,
            playlistItems: dialog.playlistItems
        }
        if (dialog.browserMode && dialog.streams.length > 0 && dialog.selectedKey.startsWith("stream:")) {
            const index = parseInt(dialog.selectedKey.split(":")[1])
            const stream = dialog.streams[index]
            fields.streamUrl = stream.url
            fields.formatId = ""
            fields.headers = stream.headers || ({})
            fields.ext = stream.mime && stream.mime.indexOf("mp4") >= 0 ? "mp4" : ""
            if (stream.quality)
                fields.title = dialog.videoTitle || stream.quality
        }
        backend.addVideoDownload(fields)
    }
}
