import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "Format.js" as Format

AppDialog {
    id: dialog
    dialogWidth: 660
    title: qsTr("Site grabber")
    acceptText: qsTr("Add selected")
    acceptEnabled: results.count > 0 && selectedCount > 0

    property int selectedCount: 0
    property real selectedBytes: 0
    property int pages: 0
    property int found: 0
    property string current: ""
    property string errorText: ""
    property string detectedProvider: ""
    property bool saveInSubfolder: false
    property var rawItems: []
    readonly property bool isProviderUrl: urlField.text.trim() !== "" && backend.isFolderUrl(urlField.text)

    ListModel { id: results }

    function resetState() {
        results.clear()
        rawItems = []
        selectedCount = 0
        selectedBytes = 0
        pages = 0
        found = 0
        current = ""
        errorText = ""
        detectedProvider = ""
        saveInSubfolder = false
        packageField.text = ""
        filterField.text = ""
    }

    function openGrabber() {
        resetState()
        urlField.text = ""
        open()
        urlField.forceActiveFocus()
    }

    function openUrl(url) {
        resetState()
        urlField.text = url || ""
        open()
        if (urlField.text.trim() !== "")
            startScan()
        else
            urlField.forceActiveFocus()
    }

    function startScan() {
        errorText = ""
        results.clear()
        rawItems = []
        selectedCount = 0
        selectedBytes = 0
        detectedProvider = backend.folderProvider(urlField.text.trim())
        backend.startGrab(urlField.text.trim(), depthBox.currentIndex, extensionsField.text, sameHost.checked)
    }

    function setAllSelected(val) {
        const q = filterField.text.trim().toLowerCase()
        for (let i = 0; i < results.count; ++i) {
            const row = results.get(i)
            if (q === "" || row.fileName.toLowerCase().indexOf(q) >= 0)
                results.setProperty(i, "selected", val)
        }
        recount()
    }

    function recount() {
        let count = 0
        let total = 0
        for (let i = 0; i < results.count; ++i) {
            const row = results.get(i)
            if (row.selected) {
                count++
                if (row.size > 0)
                    total += row.size
            }
        }
        selectedCount = count
        selectedBytes = total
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
        function onGrabFinished(urls, packageName, provider) {
            if (!dialog.visible)
                return
            results.clear()
            const list = urls || []
            dialog.rawItems = list
            dialog.detectedProvider = provider || ""
            if (packageName && packageName !== "") {
                packageField.text = packageName
                dialog.saveInSubfolder = true
            }
            for (let i = 0; i < list.length; ++i) {
                const it = list[i]
                results.append({
                    idx: i,
                    url: it.url || "",
                    fileName: it.fileName || Format.fileNameFromUrl(it.url || ""),
                    subFolder: it.subFolder || "",
                    size: it.size !== undefined ? it.size : -1,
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
        RowLayout {
            Layout.fillWidth: true
            Label {
                text: qsTr("Folder or page link")
                color: theme.muted
                font.pixelSize: Math.max(10, theme.textSize - 1)
                font.weight: Font.Medium
            }
            Item { Layout.fillWidth: true }
            Label {
                visible: dialog.isProviderUrl
                text: backend.folderProvider(urlField.text)
                color: theme.accent
                font.pixelSize: Math.max(10, theme.textSize - 1)
                font.weight: Font.DemiBold
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            AppTextField {
                id: urlField
                Layout.fillWidth: true
                placeholderText: "https://mediafire.com/folder/… · gofile.io · pixeldrain.com · archive.org"
                iconName: "globe"
                showClear: true
                onAccepted: if (!backend.grabbing && text.trim() !== "") dialog.startScan()
            }
            AppButton {
                text: backend.grabbing ? qsTr("Stop") : qsTr("Scan")
                iconName: backend.grabbing ? "stop" : "search"
                primary: !backend.grabbing && results.count === 0
                danger: backend.grabbing
                onClicked: {
                    if (backend.grabbing)
                        backend.cancelGrab()
                    else
                        dialog.startScan()
                }
            }
        }
    }

    // HTML crawler options — hidden when a direct folder/host provider is detected.
    RowLayout {
        visible: !dialog.isProviderUrl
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
                onActivated: function(idx) { currentIndex = idx }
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
                onToggled: function(checked) { sameHost.checked = checked }
            }
        }
    }

    ColumnLayout {
        visible: !dialog.isProviderUrl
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

    // Subfolder saving option when files are found
    RowLayout {
        visible: results.count > 0
        Layout.fillWidth: true
        spacing: 10
        AppSwitch {
            id: subfolderSwitch
            text: qsTr("Save in subfolder")
            checked: dialog.saveInSubfolder
            onToggled: function(checked) { dialog.saveInSubfolder = checked }
        }
        AppTextField {
            id: packageField
            Layout.fillWidth: true
            compact: true
            enabled: dialog.saveInSubfolder
            placeholderText: qsTr("Folder name")
        }
    }

    // Progress or selection summary bar
    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 38
        visible: backend.grabbing || results.count > 0 || pages > 0
        radius: theme.controlRadius
        color: theme.surfaceElevated
        border.width: 1
        border.color: theme.border
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 8
            spacing: 8
            Label {
                text: backend.grabbing
                      ? qsTr("%1 page(s) · %2 file(s)").arg(dialog.pages).arg(dialog.found)
                      : (qsTr("%n file(s) selected", "", dialog.selectedCount)
                         + (dialog.selectedBytes > 0 ? " · " + Format.bytes(dialog.selectedBytes) : ""))
                color: theme.foreground
                font.pixelSize: Math.max(10, theme.textSize - 1)
                font.weight: Font.Medium
            }
            Label {
                visible: backend.grabbing
                Layout.fillWidth: true
                text: dialog.current
                color: theme.muted
                font.pixelSize: Math.max(9, theme.textSize - 2)
                font.family: theme.monoFont
                elide: Text.ElideMiddle
            }
            Item { visible: !backend.grabbing; Layout.fillWidth: true }
            AppTextField {
                id: filterField
                visible: !backend.grabbing && results.count > 4
                Layout.preferredWidth: 145
                compact: true
                iconName: "search"
                showClear: true
                placeholderText: qsTr("Filter")
            }
            AppButton {
                visible: !backend.grabbing && results.count > 0
                text: dialog.selectedCount === results.count ? qsTr("None") : qsTr("Select all")
                small: true
                ghost: true
                onClicked: dialog.setAllSelected(dialog.selectedCount !== results.count)
            }
            AppProgressBar {
                visible: backend.grabbing
                Layout.preferredWidth: 80
                indeterminate: true
                value: 0
            }
        }
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 240
        radius: theme.panelRadius
        color: theme.background
        border.width: 1
        border.color: theme.border
        ListView {
            id: grabList
            anchors.fill: parent
            anchors.margins: 4
            clip: true
            pixelAligned: true
            model: results
            spacing: 2
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: AppScrollBar { id: grabListScroll }
            delegate: Rectangle {
                required property int index
                required property string url
                required property string fileName
                required property string subFolder
                required property real size
                required property bool selected
                readonly property bool matchesFilter: filterField.text.trim() === ""
                                                      || fileName.toLowerCase().indexOf(filterField.text.trim().toLowerCase()) >= 0
                                                      || subFolder.toLowerCase().indexOf(filterField.text.trim().toLowerCase()) >= 0
                visible: matchesFilter
                width: grabList.width - (grabListScroll.visible ? grabListScroll.width + 4 : 0)
                height: matchesFilter ? 40 : 0
                radius: theme.controlRadius
                color: rowHover.hovered ? theme.surfaceHover
                                        : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0)
                HoverHandler { id: rowHover }
                RowLayout {
                    visible: parent.matchesFilter
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    anchors.rightMargin: 10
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
                            font.weight: Font.Medium
                            elide: Text.ElideMiddle
                        }
                        Label {
                            Layout.fillWidth: true
                            text: subFolder !== "" ? subFolder + " · " + url : url
                            color: theme.muted
                            font.pixelSize: Math.max(9, theme.textSize - 2)
                            font.family: theme.monoFont
                            elide: Text.ElideMiddle
                        }
                    }
                    Label {
                        visible: size > 0
                        text: Format.bytes(size)
                        color: theme.muted
                        font.pixelSize: Math.max(10, theme.textSize - 1)
                        font.family: theme.monoFont
                        font.weight: Font.Medium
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
            if (row.selected) {
                const full = dialog.rawItems[row.idx] || { url: row.url, fileName: row.fileName, size: row.size }
                list.push(full)
            }
        }
        backend.addGrabResults(list, dialog.saveInSubfolder ? packageField.text.trim() : "")
        backend.cancelGrab()
    }
}
