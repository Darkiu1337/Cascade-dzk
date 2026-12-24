import QtQuick
import QtQuick.Controls

// Canonical Acervo HC-inspired slider: recessed 4px track with accent progress fill,
// crisp white circular thumb (14/15/16px) with a 2px accent ring, RTL-safe geometry,
// keyboard Left/Right support, and binding-preserving `moved(real newValue)` signal.
Item {
    id: slider
    property real from: 0
    property real to: 100
    property real value: 0
    property real stepSize: 0
    property string accessibleName: ""

    signal moved(real newValue)

    readonly property bool rtl: LayoutMirroring.enabled
    readonly property real norm: {
        const span = to - from
        if (span <= 0)
            return 0
        return Math.max(0, Math.min(1, (value - from) / span))
    }

    implicitWidth: 180
    implicitHeight: 24
    opacity: enabled ? 1.0 : 0.42
    activeFocusOnTab: enabled
    Accessible.role: Accessible.Slider
    Accessible.name: slider.accessibleName

    property bool keyboardFocused: false
    onActiveFocusChanged: {
        if (!activeFocus)
            keyboardFocused = false
    }

    function snapAndClamp(raw) {
        let next = raw
        if (stepSize > 0) {
            next = from + Math.round((next - from) / stepSize) * stepSize
            // Avoid binary float noise like 0.8999999999999999 when stepping decimals.
            next = Math.round(next * 1e6) / 1e6
        }
        return Math.max(from, Math.min(to, next))
    }

    function emitIfChanged(raw) {
        const next = snapAndClamp(raw)
        if (Math.abs(next - value) > 1e-6) {
            // Emit moved without imperatively assigning `value = next`, preserving external QML bindings.
            moved(next)
        }
    }

    function updateFromX(mx) {
        const usable = Math.max(1, width - 14)
        let t = Math.max(0, Math.min(1, (mx - 7) / usable))
        if (slider.rtl)
            t = 1 - t
        emitIfChanged(from + t * (to - from))
    }

    function stepBy(direction) {
        const delta = stepSize > 0 ? stepSize : (to - from) / 20
        emitIfChanged(value + direction * delta)
    }

    Keys.onPressed: function(event) {
        if (!slider.enabled)
            return
        if (event.key === Qt.Key_Left) {
            slider.keyboardFocused = true
            slider.stepBy(slider.rtl ? 1 : -1)
            event.accepted = true
        } else if (event.key === Qt.Key_Right) {
            slider.keyboardFocused = true
            slider.stepBy(slider.rtl ? -1 : 1)
            event.accepted = true
        } else if (event.key === Qt.Key_Home) {
            slider.keyboardFocused = true
            slider.emitIfChanged(slider.from)
            event.accepted = true
        } else if (event.key === Qt.Key_End) {
            slider.keyboardFocused = true
            slider.emitIfChanged(slider.to)
            event.accepted = true
        }
    }

    // Subtle keyboard-only focus ring
    Rectangle {
        anchors.fill: parent
        anchors.margins: -1
        radius: theme.controlRadius
        color: "transparent"
        border.width: 1
        border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.72)
        visible: slider.keyboardFocused && slider.activeFocus
    }

    // Track background
    Rectangle {
        id: track
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: 7
        anchors.rightMargin: 7
        anchors.verticalCenter: parent.verticalCenter
        height: 4
        radius: 2
        color: theme.surfaceRecessed
        border.width: 1
        border.color: theme.borderSubtle

        // Active fill
        Rectangle {
            width: parent.width * slider.norm
            height: parent.height
            x: slider.rtl ? parent.width - width : 0
            radius: 2
            color: theme.accent
        }
    }

    // Circular thumb with bright center and 2px accent ring
    Rectangle {
        id: thumb
        width: (slider.enabled && ma.pressed) ? 16 : ((slider.enabled && ma.containsMouse) ? 15 : 14)
        height: width
        radius: width / 2
        anchors.verticalCenter: parent.verticalCenter
        x: {
            const usable = Math.max(0, slider.width - 14)
            const t = slider.rtl ? (1 - slider.norm) : slider.norm
            return 7 + t * usable - width / 2
        }
        color: (slider.enabled && ma.pressed) ? theme.accentHover : "#ffffff"
        border.width: 2
        border.color: theme.accent

        Behavior on width {
            enabled: !theme.reducedMotion
            NumberAnimation { duration: 90 }
        }
    }

    MouseArea {
        id: ma
        anchors.fill: parent
        enabled: slider.enabled
        hoverEnabled: true
        cursorShape: slider.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        onPressed: function(m) {
            slider.keyboardFocused = false
            slider.updateFromX(m.x)
        }
        onPositionChanged: function(m) {
            if (pressed)
                slider.updateFromX(m.x)
        }
    }
}
