import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "Format.js" as Format

AppDialog {
    id: dialog
    dialogWidth: 620
    title: qsTr("Site grabber")
    subtitle: qsTr("Walk a page and collect files by extension. Same site only, by default.")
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
        urlField.text = ""
        open()
        urlField.forceActiveFocus()
    }

    function recount() {
        var count = 0
        for (var i = 0; i < results.count; ++i)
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
            var list = urls || []
            for (var i = 0; i < list.length; ++i) {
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
            color: theme.colors.muted
            font.pixelSize: 10
            font.letterSpacing: 0.4
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            AppTextField {
                id: urlField
                Layout.fillWidth: true
                placeholderText: "https://example.com/downloads"
                iconName: "globe"
            }
            AppButton {
                text: backend.grabbing ? qsTr("Stop") : qsTr("Scan")
                iconName: backend.grabbing ? "stop" : "search"
                onClicked: {
                    if (backend.grabbing) {
                        backend.cancelGrab()
                    } else {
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
                color: theme.colors.muted
                font.pixelSize: 10
                font.letterSpacing: 0.4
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
                color: theme.colors.muted
                font.pixelSize: 10
                font.letterSpacing: 0.4
            }
            AppSwitch {
                id: sameHost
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
            color: theme.colors.muted
            font.pixelSize: 10
            font.letterSpacing: 0.4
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
        Layout.preferredHeight: 34
        visible: backend.grabbing || pages > 0
        radius: Math.min(8, theme.radius)
        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.03)
        RowLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 10
            Label {
                text: qsTr("%1 page(s) · %2 file(s)").arg(dialog.pages).arg(dialog.found)
                color: theme.colors.muted
                font.pixelSize: 10
            }
            Label {
                Layout.fillWidth: true
                text: dialog.current
                color: theme.colors.muted
                font.pixelSize: 9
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
        radius: Math.min(8, theme.radius)
        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.03)
        border.width: 1
        border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
        ListView {
            anchors.fill: parent
            anchors.margins: 4
            clip: true
            model: results
            spacing: 1
            ScrollBar.vertical: AppScrollBar {}
            delegate: Rectangle {
                required property int index
                required property string url
                required property string fileName
                required property bool selected
                width: ListView.view.width
                height: 32
                radius: Math.min(5, theme.radius)
                color: rowHover.hovered ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05)
                                        : "transparent"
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
                        spacing: 0
                        Label {
                            Layout.fillWidth: true
                            text: fileName
                            color: theme.foreground
                            font.pixelSize: 11
                            elide: Text.ElideMiddle
                        }
                        Label {
                            Layout.fillWidth: true
                            text: url
                            color: theme.colors.muted
                            font.pixelSize: 9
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
            color: theme.colors.muted
            font.pixelSize: 11
        }
    }

    Label {
        visible: dialog.errorText !== undefined && dialog.errorText !== ""
        Layout.fillWidth: true
        text: dialog.errorText || ""
        color: theme.colors.red
        font.pixelSize: 10
        wrapMode: Text.Wrap
    }

    onAccepted: {
        var list = []
        for (var i = 0; i < results.count; ++i) {
            var row = results.get(i)
            if (row.selected)
                list.push({ url: row.url, fileName: row.fileName })
        }
        backend.addGrabResults(list)
        backend.cancelGrab()
    }
}
