import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "Format.js" as Format

AppDialog {
    id: dialog
    dialogWidth: 560
    title: browserMode ? qsTr("Download this file") : qsTr("New download")
    subtitle: browserMode
              ? qsTr("Captured in your browser. The link, cookies and referrer come from that tab.")
              : qsTr("A direct link, a video page, or anything the server can send.")
    acceptText: qsTr("Download")
    acceptEnabled: urlField.text.trim() !== ""

    property bool browserMode: false
    property var context: ({})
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
        context = ({})
        urlField.text = ""
        nameField.text = ""
        folderField.text = backend.downloadDir
        categoryBox.currentIndex = 0
        connectionsSlider.value = backend.settings.connections
        open()
        urlField.forceActiveFocus()
    }

    function openBrowser(payload) {
        browserMode = true
        context = payload
        urlField.text = payload.url || ""
        var name = payload.filename || Format.fileNameFromUrl(payload.url || "")
        nameField.text = name
        folderField.text = payload.saveDir || backend.downloadDir
        categoryBox.currentIndex = 0
        connectionsSlider.value = backend.settings.connections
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
                backend.showToast(message, "error")
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 6
        Label {
            text: qsTr("Link")
            color: theme.colors.muted
            font.pixelSize: 10
            font.letterSpacing: 0.4
        }
        AppTextField {
            id: urlField
            Layout.fillWidth: true
            placeholderText: "https://…"
            iconName: "link"
            readOnly: dialog.browserMode
            onAccepted: if (dialog.acceptEnabled) dialog.accepted()
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 6
        Label {
            text: qsTr("File name")
            color: theme.colors.muted
            font.pixelSize: 10
            font.letterSpacing: 0.4
        }
        AppTextField {
            id: nameField
            Layout.fillWidth: true
            placeholderText: qsTr("Leave empty to use the server's name")
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 6
        Label {
            text: qsTr("Save in")
            color: theme.colors.muted
            font.pixelSize: 10
            font.letterSpacing: 0.4
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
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
        Layout.fillWidth: true
        spacing: 14
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            Label {
                text: qsTr("Category")
                color: theme.colors.muted
                font.pixelSize: 10
                font.letterSpacing: 0.4
            }
            AppComboBox {
                id: categoryBox
                Layout.fillWidth: true
                model: dialog.categories
                textRole: "label"
                valueRole: "key"
            }
        }
        ColumnLayout {
            Layout.preferredWidth: 210
            spacing: 6
            Label {
                text: qsTr("Connections") + " · " + connectionsSlider.value
                color: theme.colors.muted
                font.pixelSize: 10
                font.letterSpacing: 0.4
            }
            Slider {
                id: connectionsSlider
                Layout.fillWidth: true
                from: 1
                to: 16
                stepSize: 1
                Material.accent: theme.accent
            }
        }
    }

    Rectangle {
        visible: dialog.browserMode && ((dialog.context.fileSize || 0) > 0
                                       || (dialog.context.mime !== undefined && dialog.context.mime !== ""))
        Layout.fillWidth: true
        Layout.preferredHeight: 34
        radius: Math.min(8, theme.radius)
        color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.06)
        border.width: 1
        border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.2)
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            spacing: 8
            AppIcon { name: "globe"; size: 13; color: theme.accent }
            Label {
                Layout.fillWidth: true
                text: [dialog.context.mime || "", dialog.context.fileSize > 0 ? Format.bytes(dialog.context.fileSize) : ""]
                      .filter(function(x) { return x !== "" }).join("  ·  ")
                color: theme.colors.muted
                font.pixelSize: 10
                elide: Text.ElideRight
            }
        }
    }

    onAccepted: {
        var fields = {
            url: urlField.text.trim(),
            fileName: nameField.text.trim(),
            saveDir: folderField.text.trim(),
            category: categoryBox.currentValue,
            connections: connectionsSlider.value,
            start: true
        }
        if (dialog.browserMode) {
            fields.size = dialog.context.fileSize
            fields.mime = dialog.context.mime
            backend.acceptDownload(fields)
        } else {
            backend.addDownload(fields)
        }
    }
}
