import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "Format.js" as Format

AppDialog {
    id: dialog
    dialogWidth: 640
    title: qsTr("Download video or audio")
    subtitle: qsTr("yt-dlp reads the page; Cascade downloads and muxes the result.")
    acceptText: qsTr("Download")
    acceptEnabled: selectedKey !== "" && !probing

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
        errorText = ""
        urlField.text = ""
        open()
        urlField.forceActiveFocus()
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
        errorText = ""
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
        var list = []
        for (var i = 0; i < streams.length; ++i) {
            var stream = streams[i]
            list.push({
                header: false,
                key: "stream:" + i,
                label: stream.quality || stream.kind.toUpperCase() || Format.fileNameFromUrl(stream.url),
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
        var list = []
        var formats = result.formats || []
        var videoHeader = false
        var audioHeader = false
        for (var i = 0; i < formats.length; ++i) {
            var format = formats[i]
            var audio = format.kind === "audio"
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
        for (var j = 0; j < list.length; ++j) {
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
            spacing: 6
            AppTextField {
                id: urlField
                Layout.fillWidth: true
                placeholderText: qsTr("Paste a video page, or a direct .mp4/.m3u8 link")
                iconName: "video"
                readOnly: dialog.browserMode && dialog.streams.length > 0
                onAccepted: if (!dialog.probing) dialog.check()
            }
            AppButton {
                text: qsTr("Check")
                iconName: "search"
                enabled: urlField.text.trim() !== "" && !dialog.probing
                onClicked: dialog.check()
            }
        }
    }

    Rectangle {
        visible: dialog.probing
        Layout.fillWidth: true
        Layout.preferredHeight: 44
        radius: Math.min(8, theme.radius)
        color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.06)
        RowLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 10
            AppProgressBar {
                Layout.fillWidth: true
                indeterminate: true
            }
            Label {
                text: qsTr("Reading formats…")
                color: theme.colors.muted
                font.pixelSize: 10
            }
        }
    }

    RowLayout {
        visible: !dialog.probing && dialog.result.title !== undefined && dialog.result.title !== ""
        Layout.fillWidth: true
        spacing: 12
        Rectangle {
            Layout.preferredWidth: 108
            Layout.preferredHeight: 62
            radius: Math.min(8, theme.radius)
            color: theme.colors.lighter_background || theme.colors.surface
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
                color: theme.colors.muted
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 3
            Label {
                Layout.fillWidth: true
                text: dialog.result.title || dialog.videoTitle
                color: theme.foreground
                font.pixelSize: 12
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }
            Label {
                text: dialog.result.duration > 0 ? Format.eta(dialog.result.duration) : ""
                color: theme.colors.muted
                font.pixelSize: 10
            }
            Label {
                text: dialog.result.formats ? qsTr("%n format(s) available", "", dialog.result.formats.length) : ""
                color: theme.colors.muted
                font.pixelSize: 10
            }
        }
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 300
        radius: Math.min(8, theme.radius)
        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.03)
        border.width: 1
        border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
        ColumnLayout {
            anchors.centerIn: parent
            visible: dialog.entries.length === 0 && !dialog.probing
            spacing: 8
            AppIcon { Layout.alignment: Qt.AlignHCenter; name: "video"; size: 30; color: theme.colors.muted }
            Label {
                text: qsTr("Paste a video page above, then press Check.")
                color: theme.colors.muted
                font.pixelSize: 11
            }
            Label {
                text: qsTr("YouTube, Vimeo, SoundCloud and 1,800 more sites.")
                color: theme.colors.muted
                font.pixelSize: 10
            }
        }
        ListView {
            id: formatList
            anchors.fill: parent
            anchors.margins: 4
            clip: true
            model: dialog.entries
            spacing: 1
            ScrollBar.vertical: AppScrollBar {}
            delegate: Item {
                required property int index
                required property var modelData
                width: ListView.view.width
                height: modelData.header ? 26 : 38
                Label {
                    visible: modelData.header
                    anchors.left: parent.left
                    anchors.leftMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData.header ? modelData.label : ""
                    color: theme.colors.muted
                    font.pixelSize: 9
                    font.letterSpacing: 0.8
                    font.weight: Font.DemiBold
                }
                Rectangle {
                    visible: !modelData.header
                    anchors.fill: parent
                    anchors.margins: 1
                    radius: Math.min(6, theme.radius)
                    color: dialog.selectedKey === modelData.key
                           ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.11)
                           : rowHover.hovered
                             ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05)
                             : "transparent"
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 9
                        Rectangle {
                            Layout.preferredWidth: 12
                            Layout.preferredHeight: 12
                            radius: 6
                            color: "transparent"
                            border.width: 1.5
                            border.color: dialog.selectedKey === modelData.key ? theme.accent : theme.colors.muted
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
                            font.pixelSize: 11
                            elide: Text.ElideRight
                        }
                        Label {
                            text: modelData.note || ""
                            color: theme.colors.muted
                            font.pixelSize: 10
                            elide: Text.ElideRight
                            Layout.maximumWidth: 210
                        }
                    }
                    HoverHandler { id: rowHover }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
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

    Label {
        visible: dialog.errorText !== ""
        Layout.fillWidth: true
        text: dialog.errorText
        color: theme.colors.red
        font.pixelSize: 10
        wrapMode: Text.Wrap
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Label {
            Layout.fillWidth: true
            text: dialog.selectedAudio ? qsTr("Saved as MP3, no video.")
                                     : qsTr("Saved as MP4 with the best audio track.")
            color: theme.colors.muted
            font.pixelSize: 10
        }
        Label {
            text: backend.downloadDir
            color: theme.colors.muted
            font.pixelSize: 10
            elide: Text.ElideMiddle
            Layout.maximumWidth: 260
        }
    }

    onAccepted: {
        var fields = {
            pageUrl: dialog.pageUrl !== "" ? dialog.pageUrl : urlField.text.trim(),
            title: dialog.result.title || dialog.videoTitle,
            cookies: dialog.cookies,
            userAgent: dialog.userAgent,
            saveDir: backend.downloadDir,
            audioOnly: dialog.selectedAudio,
            formatId: dialog.selectedFormatId,
            ext: dialog.selectedExt
        }
        if (dialog.browserMode && dialog.streams.length > 0 && dialog.selectedKey.startsWith("stream:")) {
            var index = parseInt(dialog.selectedKey.split(":")[1])
            var stream = dialog.streams[index]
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
