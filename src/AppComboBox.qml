import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ComboBox {
    id: control
    implicitHeight: 36
    font.pixelSize: 12
    Material.accent: theme.accent
    Material.roundedScale: Math.min(8, theme.radius)

    contentItem: Label {
        leftPadding: 12
        rightPadding: 30
        text: control.displayText
        color: theme.foreground
        font.pixelSize: 12
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    indicator: AppIcon {
        name: "chevron"
        size: 14
        color: theme.colors.muted
        x: control.width - width - 11
        y: (control.height - height) / 2
    }

    background: Rectangle {
        anchors.fill: parent
        radius: Math.min(8, theme.radius)
        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.045)
        border.width: 1
        border.color: control.activeFocus
                      ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.75)
                      : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.10)
    }

    delegate: ItemDelegate {
        id: item
        width: control.width
        height: 32
        highlighted: control.highlightedIndex === index
        contentItem: Label {
            text: modelData
            color: item.highlighted ? theme.accentForeground : theme.foreground
            font.pixelSize: 12
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            leftPadding: 10
        }
        background: Rectangle {
            color: item.highlighted ? theme.accent
                   : item.hovered ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.07)
                   : "transparent"
            radius: Math.min(6, theme.radius)
        }
    }

    popup: Popup {
        y: control.height + 4
        width: control.width
        implicitHeight: contentItem.implicitHeight + 8
        padding: 4
        background: Rectangle {
            color: theme.colors.darker_background || theme.background
            radius: Math.min(8, theme.radius)
            border.width: 1
            border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.12)
        }
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: control.popup.visible ? control.delegateModel : null
            currentIndex: control.highlightedIndex
            boundsBehavior: Flickable.StopAtBounds
        }
    }
}
