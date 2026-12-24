import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "Format.js" as Format

Rectangle {
    id: root

    color: theme.sidebar

    function categoryLabel(category) {
        switch (category) {
        case "Video": return qsTr("Video")
        case "Audio": return qsTr("Audio")
        case "Archives": return qsTr("Archives")
        case "Programs": return qsTr("Programs")
        case "Documents": return qsTr("Documents")
        case "Images": return qsTr("Images")
        case "Torrents": return qsTr("Torrents")
        default: return qsTr("Other")
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.topMargin: 12
        anchors.bottomMargin: 10
        spacing: 6

        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: width
            contentHeight: navColumn.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: AppScrollBar { id: sidebarScroll }

            ColumnLayout {
                id: navColumn
                width: parent.width - (sidebarScroll.visible ? sidebarScroll.width + 2 : 0)
                spacing: 2

                Label {
                    text: qsTr("LIBRARY")
                    color: theme.muted
                    font.pixelSize: Math.max(9, theme.textSize - 2)
                    font.letterSpacing: 1.1
                    font.weight: Font.DemiBold
                    Layout.leftMargin: 18
                    Layout.topMargin: 2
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
                    count: backend.activeCount + backend.pausedCount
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
                    count: backend.completedCount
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
                    count: backend.failedCount
                    selected: backend.filter === "failed" && backend.category === "all"
                    onClicked: {
                        backend.setCategory("all")
                        backend.setFilter("failed")
                    }
                }
                NavItem {
                    Layout.fillWidth: true
                    label: qsTr("History")
                    iconName: "archive"
                    count: backend.stats.archived || 0
                    selected: backend.filter === "history" && backend.category === "all"
                    onClicked: {
                        backend.setCategory("all")
                        backend.setFilter("history")
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.topMargin: 10
                    Layout.bottomMargin: 8
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.preferredHeight: 1
                    color: theme.border
                }

                Label {
                    text: qsTr("CATEGORIES")
                    color: theme.muted
                    font.pixelSize: Math.max(9, theme.textSize - 2)
                    font.letterSpacing: 1.1
                    font.weight: Font.DemiBold
                    Layout.leftMargin: 18
                    Layout.bottomMargin: 4
                }

                Repeater {
                    model: backend.torrentsAvailable
                           ? ["Video", "Audio", "Archives", "Programs", "Documents", "Images", "Torrents", "Other"]
                           : ["Video", "Audio", "Archives", "Programs", "Documents", "Images", "Other"]
                    NavItem {
                        required property string modelData
                        Layout.fillWidth: true
                        label: root.categoryLabel(modelData)
                        iconName: Format.categoryIcon(modelData)
                        iconTint: Format.categoryColor(modelData, theme.colors)
                        count: backend.categoryCounts[modelData] || 0
                        selected: backend.category === modelData
                        onClicked: {
                            backend.setFilter("all")
                            backend.setCategory(modelData)
                        }
                    }
                }
            }
        }

        // Download folder footer
        Rectangle {
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.preferredHeight: 1
            color: theme.border
        }
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 32
            Layout.leftMargin: 14
            Layout.rightMargin: 10
            Label {
                anchors.left: parent.left
                anchors.right: openFolder.left
                anchors.rightMargin: 4
                anchors.verticalCenter: parent.verticalCenter
                text: backend.downloadDir
                color: theme.muted
                font.pixelSize: Math.max(10, theme.textSize - 2)
                font.family: theme.monoFont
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
