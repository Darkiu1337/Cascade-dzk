import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "Format.js" as Format

AppDialog {
    id: dialog
    dialogWidth: 620
    title: qsTr("Site grabber")
    acceptText: qsTr("Add selected")
    acceptEnabled: results.count > 0 && selectedCount > 0

    property int selectedCount: 0
    property int pages: 0
    property int found: 0
    property string current: ""
    property string errorText: ""

    ListModel { id: results }

    function openGrabber() {
        results.clear()
        selectedCount = 0
        pages = 0
        found = 0
        current = ""
        errorText = ""
        urlField.text = ""
        open()
        urlField.forceActiveFocus()
    }

    function recount() {
        let count = 0
        for (let i = 0; i < results.count; ++i)
            if (results.get(i).selected)
                count++
        selectedCount = count
    }

    Connections {
        target: backend
        function onGrabProgress(pageCount, resultCount, url) {
            if (!dialog.visible)
                return
            dialog.pages = pageCount
            dialog.found = resultCount
            dialog.current = url
        }
        function onGrabFinished(urls) {
            if (!dialog.visible)
                return
            results.clear()
            const list = urls || []
            for (let i = 0; i < list.length; ++i) {
                results.append({
                    url: list[i].url,
                    fileName: list[i].fileName || Format.fileNameFromUrl(list[i].url),
                    selected: true
                })
            }
            dialog.recount()
        }
        function onGrabFailed(message) {
            if (dialog.visible)
                dialog.errorText = message
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 6
        Label {
            text: qsTr("Start page")
            color: theme.muted
            font.pixelSize: Math.max(10, theme.textSize - 1)
            font.weight: Font.Medium
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            AppTextField {
                id: urlField
                Layout.fillWidth: true
                placeholderText: "https://example.com/downloads"
                iconName: "globe"
                showClear: true
            }
            AppButton {
                text: backend.grabbing ? qsTr("Stop") : qsTr("Scan")
                iconName: backend.grabbing ? "stop" : "search"
                primary: !backend.grabbing && results.count === 0
                danger: backend.grabbing
                onClicked: {
                    if (backend.grabbing) {
                        backend.cancelGrab()
                    } else {
                        dialog.errorText = ""
                        results.clear()
                        selectedCount = 0
                        backend.startGrab(urlField.text.trim(), depthBox.currentIndex, extensionsField.text, sameHost.checked)
                    }
                }
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 14
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            Label {
                text: qsTr("Follow links")
                color: theme.muted
                font.pixelSize: Math.max(10, theme.textSize - 1)
                font.weight: Font.Medium
            }
            AppComboBox {
                id: depthBox
                Layout.fillWidth: true
                model: [qsTr("This page only"), qsTr("One level"), qsTr("Two levels"), qsTr("Three levels")]
                currentIndex: 0
            }
        }
        ColumnLayout {
            Layout.preferredWidth: 230
            spacing: 6
            Label {
                text: qsTr("Same site only")
                color: theme.muted
                font.pixelSize: Math.max(10, theme.textSize - 1)
                font.weight: Font.Medium
            }
            AppSwitch {
                id: sameHost
                Layout.fillWidth: true
                checked: true
                text: qsTr("Stay on this host")
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 6
        Label {
            text: qsTr("Extensions")
            color: theme.muted
            font.pixelSize: Math.max(10, theme.textSize - 1)
            font.weight: Font.Medium
        }
        AppTextField {
            id: extensionsField
            Layout.fillWidth: true
            text: "zip, rar, 7z, tar, gz, iso, mp4, mkv, mp3, pdf, apk, deb, rpm, exe, dmg"
            placeholderText: "zip, pdf, mp4"
        }
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 38
        visible: backend.grabbing || pages > 0
        radius: theme.radiusSm
        color: theme.surfaceRaised
        border.width: 1
        border.color: theme.border
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            spacing: 10
            Label {
                text: qsTr("%1 page(s) · %2 file(s)").arg(dialog.pages).arg(dialog.found)
                color: theme.foreground
                font.pixelSize: Math.max(10, theme.textSize - 1)
                font.weight: Font.Medium
            }
            Label {
                Layout.fillWidth: true
                text: dialog.current
                color: theme.muted
                font.pixelSize: Math.max(9, theme.textSize - 2)
                font.family: theme.monoFont
                elide: Text.ElideMiddle
            }
            AppProgressBar {
                Layout.preferredWidth: 80
                indeterminate: backend.grabbing
                value: 0
            }
        }
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 220
        radius: theme.radiusSm
        color: theme.background
        border.width: 1
        border.color: theme.border
        ListView {
            anchors.fill: parent
            anchors.margins: 4
            clip: true
            model: results
            spacing: 2
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: AppScrollBar {}
            delegate: Rectangle {
                required property int index
                required property string url
                required property string fileName
                required property bool selected
                width: ListView.view.width
                height: 38
                radius: theme.radiusSm
                color: rowHover.hovered ? theme.surfaceHover : "transparent"
                HoverHandler { id: rowHover }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 8
                    spacing: 6
                    CheckBox {
                        checked: selected
                        Material.accent: theme.accent
                        onToggled: {
                            results.setProperty(index, "selected", checked)
                            dialog.recount()
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        Label {
                            Layout.fillWidth: true
                            text: fileName
                            color: theme.foreground
                            font.pixelSize: theme.textSize
                            elide: Text.ElideMiddle
                        }
                        Label {
                            Layout.fillWidth: true
                            text: url
                            color: theme.muted
                            font.pixelSize: Math.max(9, theme.textSize - 2)
                            font.family: theme.monoFont
                            elide: Text.ElideMiddle
                        }
                    }
                }
            }
        }
        Label {
            anchors.centerIn: parent
            visible: results.count === 0
            text: backend.grabbing ? qsTr("Looking for files…") : qsTr("No results yet")
            color: theme.muted
            font.pixelSize: theme.textSize
        }
    }

    Label {
        visible: dialog.errorText !== undefined && dialog.errorText !== ""
        Layout.fillWidth: true
        text: dialog.errorText || ""
        color: theme.danger
        font.pixelSize: Math.max(10, theme.textSize - 1)
        wrapMode: Text.Wrap
    }

    onAccepted: {
        const list = []
        for (let i = 0; i < results.count; ++i) {
            const row = results.get(i)
            if (row.selected)
                list.push({ url: row.url, fileName: row.fileName })
        }
        backend.addGrabResults(list)
        backend.cancelGrab()
    }
}
