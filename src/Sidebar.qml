import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "Format.js" as Format

Rectangle {
    id: root
    signal browserSetup()

    color: theme.colors.dark_background || theme.colors.darker_background || theme.background

    function categoryLabel(category) {
        switch (category) {
        case "Video": return qsTr("Video")
        case "Audio": return qsTr("Audio")
        case "Archives": return qsTr("Archives")
        case "Programs": return qsTr("Programs")
        case "Documents": return qsTr("Documents")
        case "Images": return qsTr("Images")
        default: return qsTr("Other")
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.topMargin: 10
        anchors.bottomMargin: 10
        spacing: 4

        // A short tiled window scrolls the library instead of clipping the
        // bottom categories; the browser card stays pinned below.
        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: width
            contentHeight: navColumn.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: AppScrollBar {}

            ColumnLayout {
                id: navColumn
                width: parent.width
                spacing: 2

                Label {
                    text: qsTr("LIBRARY")
                    color: theme.colors.muted
                    font.pixelSize: 9
                    font.letterSpacing: 1.2
                    font.weight: Font.DemiBold
                    Layout.leftMargin: 18
                    Layout.topMargin: 4
                    Layout.bottomMargin: 4
                }

                NavItem {
                    Layout.fillWidth: true
                    label: qsTr("All downloads")
                    iconName: "list"
                    count: backend.totalCount
                    selected: backend.filter === "all" && backend.category === "all"
                    onClicked: {
                        backend.setCategory("all")
                        backend.setFilter("all")
                    }
                }
                NavItem {
                    Layout.fillWidth: true
                    label: qsTr("Downloading")
                    iconName: "download"
                    count: backend.activeCount
                    selected: backend.filter === "active" && backend.category === "all"
                    onClicked: {
                        backend.setCategory("all")
                        backend.setFilter("active")
                    }
                }
                NavItem {
                    Layout.fillWidth: true
                    label: qsTr("Queued")
                    iconName: "pause"
                    count: backend.queuedCount
                    selected: backend.filter === "queued" && backend.category === "all"
                    onClicked: {
                        backend.setCategory("all")
                        backend.setFilter("queued")
                    }
                }
                NavItem {
                    Layout.fillWidth: true
                    label: qsTr("Completed")
                    iconName: "check"
                    selected: backend.filter === "completed" && backend.category === "all"
                    onClicked: {
                        backend.setCategory("all")
                        backend.setFilter("completed")
                    }
                }
                NavItem {
                    Layout.fillWidth: true
                    label: qsTr("Failed")
                    iconName: "alert"
                    selected: backend.filter === "failed" && backend.category === "all"
                    onClicked: {
                        backend.setCategory("all")
                        backend.setFilter("failed")
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.topMargin: 8
                    Layout.bottomMargin: 8
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.preferredHeight: 1
                    color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.07)
                }

                Label {
                    text: qsTr("CATEGORIES")
                    color: theme.colors.muted
                    font.pixelSize: 9
                    font.letterSpacing: 1.2
                    font.weight: Font.DemiBold
                    Layout.leftMargin: 18
                    Layout.bottomMargin: 4
                }

                Repeater {
                    model: ["Video", "Audio", "Archives", "Programs", "Documents", "Images", "Other"]
                    NavItem {
                        required property string modelData
                        Layout.fillWidth: true
                        label: root.categoryLabel(modelData)
                        dotColor: Format.categoryColor(modelData, theme.colors)
                        selected: backend.category === modelData
                        onClicked: {
                            backend.setFilter("all")
                            backend.setCategory(modelData)
                        }
                    }
                }
            }
        }

        // Browser integration state: the one thing that makes this download
        // manager different, so it stays visible without opening Settings.
        Rectangle {
            Layout.fillWidth: true
            Layout.leftMargin: 10
            Layout.rightMargin: 10
            Layout.preferredHeight: 60
            radius: Math.min(9, theme.radius)
            color: hover.hovered
                   ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.055)
                   : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.03)
            border.width: 1
            border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.07)

            HoverHandler { id: hover }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: root.browserSetup()
            }
            RowLayout {
                anchors.fill: parent
                anchors.margins: 11
                spacing: 8
                Rectangle {
                    Layout.preferredWidth: 8
                    Layout.preferredHeight: 8
                    radius: 4
                    color: backend.browserConnected ? theme.colors.green : theme.colors.muted
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Label {
                        text: qsTr("Browser extension")
                        color: theme.foreground
                        font.pixelSize: 10
                        font.weight: Font.Medium
                    }
                    Label {
                        Layout.fillWidth: true
                        text: backend.browserConnected
                              ? qsTr("Connected%1").arg(backend.browserName !== "" ? " · " + backend.browserName : "")
                              : qsTr("Set up")
                        color: backend.browserConnected ? theme.colors.green : theme.colors.muted
                        font.pixelSize: 10
                        elide: Text.ElideRight
                    }
                }
                AppIcon {
                    name: "chevron"
                    size: 13
                    rotation: -90
                    color: theme.colors.muted
                }
            }
        }

        // Where downloads land, and a way to open the folder.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 30
            Layout.leftMargin: 16
            Layout.rightMargin: 10
            Label {
                anchors.left: parent.left
                anchors.right: openFolder.left
                anchors.verticalCenter: parent.verticalCenter
                text: backend.downloadDir
                color: theme.colors.muted
                font.pixelSize: 10
                elide: Text.ElideMiddle
            }
            AppIconButton {
                id: openFolder
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                iconName: "folder"
                tip: qsTr("Open download folder")
                iconSize: 14
                onClicked: backend.openDownloadFolder()
            }
        }
    }
}
