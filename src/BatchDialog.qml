import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "Format.js" as Format

AppDialog {
    id: dialog
    dialogWidth: 620
    title: browserMode ? qsTr("Download from this page") : qsTr("Batch download")
    subtitle: browserMode ? "" : qsTr("Paste links, one per line. file[001-100].zip and file{a-f}.zip expand automatically.")
    acceptText: qsTr("Download")
    acceptEnabled: browserMode ? selectedCount > 0 : textArea.text.trim() !== ""

    property bool browserMode: false
    property string pageUrl: ""
    property string batchUserAgent: ""
    property int selectedCount: 0

    ListModel { id: items }

    function recount() {
        let count = 0
        for (let i = 0; i < items.count; ++i)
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
        const list = payload.items || []
        for (let i = 0; i < list.length; ++i) {
            const item = list[i]
            items.append({
                url: item.url || "",
                fileName: item.filename || item.fileName || Format.fileNameFromUrl(item.url || ""),
                selected: true,
                payload: item
            })
        }
        folderField.text = backend.downloadDir
        recount()
        open()
    }

    function selectAll(value) {
        for (let i = 0; i < items.count; ++i)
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
            color: theme.muted
            font.pixelSize: Math.max(10, theme.textSize - 1)
            font.weight: Font.Medium
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 196
            radius: theme.controlRadius
            color: textArea.activeFocus ? theme.background : theme.surfaceElevated
            border.width: 1
            border.color: textArea.activeFocus ? theme.accent : theme.borderSubtle
            ScrollView {
                anchors.fill: parent
                anchors.margins: 8
                ScrollBar.vertical: AppScrollBar { id: batchTextScroll }
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                TextArea {
                    id: textArea
                    rightPadding: batchTextScroll.visible ? batchTextScroll.width + 6 : 0
                    placeholderText: "https://example.com/file.zip\nhttps://example.com/set[01-20].rar"
                    color: theme.foreground
                    placeholderTextColor: theme.muted
                    selectionColor: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.32)
                    selectedTextColor: theme.foreground
                    font.pixelSize: theme.textSize
                    font.family: theme.monoFont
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
                color: theme.muted
                font.pixelSize: Math.max(10, theme.textSize - 1)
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
            radius: theme.panelRadius
            color: theme.background
            border.width: 1
            border.color: theme.border
            ListView {
                id: itemList
                anchors.fill: parent
                anchors.margins: 4
                clip: true
                pixelAligned: true
                model: items
                spacing: 2
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: AppScrollBar { id: batchListScroll }
                delegate: Rectangle {
                    required property int index
                    required property string url
                    required property string fileName
                    required property bool selected
                    width: itemList.width - (batchListScroll.visible ? batchListScroll.width + 4 : 0)
                    height: 38
                    radius: theme.controlRadius
                    color: rowHover.hovered
                           ? theme.surfaceHover
                           : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0)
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
                        Label {
                            text: selected ? "" : qsTr("skip")
                            color: theme.muted
                            font.pixelSize: Math.max(9, theme.textSize - 2)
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

    onAccepted: {
        if (browserMode) {
            const list = []
            for (let i = 0; i < items.count; ++i) {
                const row = items.get(i)
                if (!row.selected)
                    continue
                const payload = row.payload || {}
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
