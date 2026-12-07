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
        color: theme.muted
        font.pixelSize: theme.textSize
        wrapMode: Text.Wrap
    }

    onAccepted: {
        if (dialog.confirmAction)
            dialog.confirmAction()
    }
}
