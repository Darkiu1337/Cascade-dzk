import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

AppDialog {
    id: dialog
    dialogWidth: 440
    property string message: ""
    property var confirmAction: null

    Label {
        Layout.fillWidth: true
        text: dialog.message
        color: theme.colors.muted
        font.pixelSize: 12
        wrapMode: Text.Wrap
    }

    onAccepted: {
        if (dialog.confirmAction)
            dialog.confirmAction()
    }
}
