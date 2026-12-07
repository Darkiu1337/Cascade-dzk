import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "Format.js" as Format

AppDialog {
    id: dialog
    dialogWidth: 620
    title: browserMode ? qsTr("Download from this page") : qsTr("Batch download")
    subtitle: browserMode
              ? qsTr("Pick what to send to Cascade.")
              : qsTr("Paste links, one per line. file[001-100].zip and file{a-f}.zip expand automatically.")
    acceptText: qsTr("Download")
    acceptEnabled: browserMode ? selectedCount > 0 : textArea.text.trim() !== ""

    property bool browserMode: false
    property string pageUrl: ""
    property string batchUserAgent: ""
    property int selectedCount: 0

    ListModel { id: items }

    function recount() {
        var count = 0
        for (var i = 0; i < items.count; ++i)
            if (items.get(i).selected)
                count++
        selectedCount = count
    }

    function openManual() {
        browserMode = false
        pageUrl = ""
        items.clear()
        textArea.text = ""
        folderField.text = backend.downloadDir
        open()
        textArea.forceActiveFocus()
    }

    function openBrowser(payload) {
        browserMode = true
        pageUrl = payload.pageUrl || ""
        batchUserAgent = payload.userAgent || ""
        items.clear()
        var list = payload.items || []
        for (var i = 0; i < list.length; ++i) {
            var item = list[i]
            items.append({
                url: item.url || "",
                fileName: item.filename || Format.fileNameFromUrl(item.url || ""),
                selected: true,
                payload: item
            })
        }
        folderField.text = backend.downloadDir
        recount()
        open()
    }

    function selectAll(value) {
        for (var i = 0; i < items.count; ++i)
            items.setProperty(i, "selected", value)
        recount()
    }

    Connections {
        target: backend
        function onFolderChosen(url) {
            if (dialog.visible)
                folderField.text = decodeURIComponent(String(url).replace("file://", ""))
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: !dialog.browserMode
        spacing: 6
        Label {
            text: qsTr("Links")
            color: theme.colors.muted
            font.pixelSize: 10
            font.letterSpacing: 0.4
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 190
            radius: Math.min(8, theme.radius)
            color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.045)
            border.width: 1
            border.color: textArea.activeFocus
                          ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.75)
                          : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.10)
            ScrollView {
                anchors.fill: parent
                anchors.margins: 8
                TextArea {
                    id: textArea
                    placeholderText: "https://example.com/file.zip\nhttps://example.com/set[01-20].rar"
                    color: theme.foreground
                    placeholderTextColor: theme.colors.muted
                    selectionColor: theme.accent
                    selectedTextColor: theme.accentForeground
                    font.pixelSize: 12
                    font.family: translator.language === "en" ? "monospace" : "monospace"
                    wrapMode: TextArea.Wrap
                    background: null
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: dialog.browserMode
        spacing: 8
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("%n item(s) found", "", items.count)
                color: theme.colors.muted
                font.pixelSize: 10
            }
            AppButton {
                text: qsTr("Select all")
                small: true
                ghost: true
                onClicked: dialog.selectAll(true)
            }
            AppButton {
                text: qsTr("None")
                small: true
                ghost: true
                onClicked: dialog.selectAll(false)
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 260
            radius: Math.min(8, theme.radius)
            color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.03)
            border.width: 1
            border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
            ListView {
                id: itemList
                anchors.fill: parent
                anchors.margins: 4
                clip: true
                model: items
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
                                items.setProperty(index, "selected", checked)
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
                        Label {
                            text: selected ? "" : qsTr("skip")
                            color: theme.colors.muted
                            font.pixelSize: 9
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        z: -1
                        onClicked: {
                            items.setProperty(index, "selected", !selected)
                            dialog.recount()
                        }
                    }
                }
            }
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

    onAccepted: {
        if (browserMode) {
            var list = []
            for (var i = 0; i < items.count; ++i) {
                var row = items.get(i)
                if (!row.selected)
                    continue
                var payload = row.payload || {}
                payload.url = row.url
                payload.fileName = row.fileName
                payload.saveDir = folderField.text
                if (!payload.referrer)
                    payload.referrer = dialog.pageUrl
                if (!payload.userAgent)
                    payload.userAgent = dialog.batchUserAgent
                list.push(payload)
            }
            backend.addBatchItems(list)
        } else {
            backend.addBatchText(textArea.text, folderField.text)
        }
    }
}
