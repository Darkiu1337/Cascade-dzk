import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

AppDialog {
    id: dialog
    dialogWidth: 660
    title: qsTr("Shortcuts and help")
    acceptText: qsTr("Done")
    showCancel: false
    signal browserSettingsRequested()

    readonly property var keys: [
        { key: "/", what: qsTr("Search downloads") },
        { key: "N", what: qsTr("New download") },
        { key: "B", what: qsTr("Batch links") },
        { key: "G", what: qsTr("Site grabber") },
        { key: "Space", what: qsTr("Pause or resume") },
        { key: "Enter", what: qsTr("Open the selected file") },
        { key: "Delete", what: qsTr("Remove from the list") },
        { key: ",", what: qsTr("Settings") },
        { key: "Ctrl+Q", what: qsTr("Quit") },
        { key: "↑ ↓", what: qsTr("Move through the list") },
        { key: "Home / End", what: qsTr("First or last download") },
        { key: "PageUp / PageDown", what: qsTr("Move a page in the list") },
        { key: "Ctrl+Shift+P", what: qsTr("Pause the queue") },
        { key: "Ctrl+Shift+R", what: qsTr("Resume the queue") },
        { key: "Ctrl+O", what: qsTr("Open download folder") },
        { key: "Tab", what: qsTr("Move focus between controls") },
        { key: "?", what: qsTr("This help") }
    ]

    component KeyCap: Rectangle {
        property string label
        implicitWidth: Math.max(28, keyLabel.implicitWidth + 14)
        implicitHeight: 24
        radius: theme.controlRadius
        color: theme.surfaceElevated
        border.width: 1
        border.color: theme.borderStrong
        Label {
            id: keyLabel
            anchors.centerIn: parent
            text: label
            color: theme.foreground
            font.pixelSize: Math.max(10, theme.textSize - 1)
            font.family: theme.monoFont
            font.weight: Font.DemiBold
        }
    }

    GridLayout {
        Layout.fillWidth: true
        columns: 2
        columnSpacing: 22
        rowSpacing: 8
        Repeater {
            model: dialog.keys
            RowLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 10
                KeyCap { label: modelData.key }
                Label {
                    Layout.fillWidth: true
                    text: modelData.what
                    color: theme.foreground
                    font.pixelSize: theme.textSize
                    elide: Text.ElideRight
                }
            }
        }
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 1
        color: theme.border
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 6
        Label {
            text: qsTr("Browser extension")
            color: theme.foreground
            font.pixelSize: theme.textSize + 1
            font.weight: Font.DemiBold
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("Settings › Browser has “Open extension folder”. In Chrome or Brave, open chrome://extensions, turn on Developer mode, choose Load unpacked and pick the chromium folder. Firefox: about:debugging → This Firefox → Load Temporary Add-on → firefox/manifest.json.")
            color: theme.muted
            font.pixelSize: Math.max(10, theme.textSize - 1)
            wrapMode: Text.Wrap
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("The extension captures downloads and the video button. Hold Alt while clicking a link to leave it to the browser.")
            color: theme.muted
            font.pixelSize: Math.max(10, theme.textSize - 1)
            wrapMode: Text.Wrap
        }
        Label {
            Layout.fillWidth: true
            visible: !backend.torrentsAvailable
            text: qsTr("Torrent support isn't available in this build. Install libtorrent-rasterbar and rebuild Cascade to enable it.")
            color: theme.warning
            font.pixelSize: Math.max(10, theme.textSize - 1)
            wrapMode: Text.Wrap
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
        AppButton {
            text: qsTr("Browser settings")
            small: true
            ghost: true
            onClicked: {
                dialog.close()
                dialog.browserSettingsRequested()
            }
        }
        Item { Layout.fillWidth: true }
        Label {
            text: qsTr("Cascade %1 · MIT").arg(Qt.application.version)
            color: theme.muted
            font.pixelSize: Math.max(10, theme.textSize - 1)
        }
    }
}
