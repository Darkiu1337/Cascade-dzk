import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "Format.js" as Format

// Standalone fixed-size floating prompt when a download already exists in the
// list or on disk. Works both when the main window is open and from the tray.
ApplicationWindow {
    id: dupWin

    property var info: ({})
    property bool resolvedOnce: false
    readonly property bool isTorrent: Boolean(info.torrent)
    readonly property bool canOverwriteTorrent: Boolean(info.canOverwrite)
    readonly property int baseWidth: 560
    readonly property int computedHeight: Math.max(304, Math.ceil(bodyCol.implicitHeight + 124))

    flags: Qt.Dialog | Qt.FramelessWindowHint
    visible: false
    title: (dupWin.isTorrent ? qsTr("Duplicate torrent") : qsTr("Duplicate download")) + " — Cascade"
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

    function openDuplicate(payload) {
        resolvedOnce = false
        info = payload || ({})
        nameField.text = info.suggestedName || info.fileName || ""
        Qt.callLater(function() {
            show()
            raise()
            requestActivate()
            nameField.forceActiveFocus()
            nameField.selectAll()
        })
    }

    function chooseRename() {
        resolvedOnce = true
        backend.resolveDuplicate("rename", nameField.text.trim())
        hide()
    }

    function chooseOverwrite() {
        resolvedOnce = true
        backend.resolveDuplicate("overwrite", "")
        hide()
    }

    function chooseIgnore() {
        if (!resolvedOnce) {
            resolvedOnce = true
            backend.resolveDuplicate("skip", "")
        }
        hide()
    }

    onClosing: function(close) {
        close.accepted = false
        chooseIgnore()
    }

    Shortcut {
        sequence: "Escape"
        onActivated: dupWin.chooseIgnore()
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

            // Compact draggable header
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: 46

                DragHandler {
                    target: null
                    onActiveChanged: if (active) dupWin.startSystemMove()
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 10
                    spacing: 8

                    Rectangle {
                        Layout.preferredWidth: 26
                        Layout.preferredHeight: 26
                        radius: theme.controlRadius
                        color: Qt.rgba(theme.warning.r, theme.warning.g, theme.warning.b, 0.16)
                        AppIcon {
                            anchors.centerIn: parent
                            name: "alert"
                            size: 15
                            color: theme.warning
                        }
                    }

                    Label {
                        text: dupWin.isTorrent ? qsTr("Duplicate torrent") : qsTr("Duplicate download")
                        color: theme.foreground
                        font.pixelSize: theme.textSize + 3
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }

                    AppIconButton {
                        iconName: "close"
                        iconSize: 14
                        tip: qsTr("Close")
                        onClicked: dupWin.chooseIgnore()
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

                // Existing item summary card
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: summaryCol.implicitHeight + 22
                    radius: theme.panelRadius
                    color: theme.background
                    border.width: 1
                    border.color: theme.border

                    ColumnLayout {
                        id: summaryCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 11
                        spacing: 4

                        Label {
                            Layout.fillWidth: true
                            text: dupWin.info.fileName || ""
                            color: theme.foreground
                            font.pixelSize: theme.textSize + 1
                            font.weight: Font.DemiBold
                            elide: Text.ElideMiddle
                        }

                        Label {
                            Layout.fillWidth: true
                            readonly property bool inList: !!dupWin.info.inList
                            readonly property bool onDisk: !!dupWin.info.onDisk
                            readonly property string reason: dupWin.isTorrent
                                                             ? qsTr("A file or folder with this name already exists.")
                                                             : (inList && onDisk
                                                                ? qsTr("Already in your download list and on disk")
                                                                : (onDisk ? qsTr("File already exists on disk")
                                                                          : qsTr("Already in your download list")))
                            readonly property string statusPart: dupWin.info.existingStatus
                                                                 ? Format.statusLabel(dupWin.info.existingStatus)
                                                                 : ""
                            readonly property real sz: dupWin.info.existingSize || 0
                            readonly property string sizePart: sz > 0 ? Format.bytes(sz) : ""
                            text: [reason, statusPart, sizePart]
                                  .filter(function(x) { return x !== "" })
                                  .join(" · ")
                            color: theme.warning
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            font.weight: Font.Medium
                            wrapMode: Text.WordWrap
                        }

                        Label {
                            Layout.fillWidth: true
                            visible: (dupWin.info.existingPath || "") !== ""
                            text: dupWin.info.existingPath || ""
                            color: theme.muted
                            font.family: theme.monoFont
                            font.pixelSize: Math.max(10, theme.textSize - 2)
                            elide: Text.ElideMiddle
                        }

                        Label {
                            Layout.fillWidth: true
                            visible: dupWin.isTorrent && !dupWin.canOverwriteTorrent
                            text: qsTr("That folder has other files. Choose another name or folder.")
                            color: theme.danger
                            font.pixelSize: Math.max(10, theme.textSize - 2)
                            wrapMode: Text.Wrap
                        }
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 5

                    Label {
                        text: dupWin.isTorrent ? qsTr("New name for torrent") : qsTr("New file name for redownload")
                        color: theme.muted
                        font.pixelSize: Math.max(10, theme.textSize - 1)
                        font.weight: Font.Medium
                    }

                    AppTextField {
                        id: nameField
                        Layout.fillWidth: true
                        placeholderText: dupWin.info.suggestedName || ""
                        onAccepted: dupWin.chooseRename()
                    }
                }
            }

            Item { Layout.fillHeight: true }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: theme.border
            }

            // Footer actions
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 18
                Layout.rightMargin: 18
                Layout.topMargin: 12
                Layout.bottomMargin: 14
                spacing: 8

                AppButton {
                    text: dupWin.isTorrent ? qsTr("Skip") : qsTr("Ignore")
                    ghost: true
                    onClicked: dupWin.chooseIgnore()
                }

                Item { Layout.fillWidth: true }

                AppButton {
                    visible: !dupWin.isTorrent
                    text: qsTr("Delete and redownload")
                    iconName: "trash"
                    danger: true
                    onClicked: dupWin.chooseOverwrite()
                }

                AppButton {
                    visible: dupWin.isTorrent
                    text: qsTr("Replace files")
                    iconName: "trash"
                    danger: true
                    enabled: dupWin.canOverwriteTorrent
                    onClicked: dupWin.chooseOverwrite()
                }

                AppButton {
                    text: dupWin.isTorrent ? qsTr("Rename") : qsTr("Download with new name")
                    iconName: "download"
                    primary: true
                    enabled: nameField.text.trim() !== ""
                    onClicked: dupWin.chooseRename()
                }
            }
        }
    }
}
