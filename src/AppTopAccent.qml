import QtQuick

// Accent hairline that follows the dialog's rounded top corners instead of
// cutting across them. Works for both square and rounded theme radii.
Canvas {
    id: root
    property color color: theme.accent
    property real radius: 8
    property real lineWidth: 2

    implicitHeight: radius + lineWidth
    antialiasing: true

    onColorChanged: requestPaint()
    onRadiusChanged: requestPaint()
    onLineWidthChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()

    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        const w = width
        const lw = Math.max(1, root.lineWidth)
        const inset = lw / 2
        const r = Math.max(0, Math.min(root.radius, w / 2 - inset))
        ctx.strokeStyle = root.color
        ctx.lineWidth = lw
        ctx.lineCap = "round"
        ctx.lineJoin = "round"
        ctx.beginPath()
        if (r <= 0.5) {
            ctx.moveTo(inset, inset)
            ctx.lineTo(Math.max(inset, w - inset), inset)
        } else {
            ctx.moveTo(inset, inset + r)
            ctx.arc(inset + r, inset + r, r, Math.PI, Math.PI * 1.5)
            ctx.lineTo(w - inset - r, inset)
            ctx.arc(w - inset - r, inset + r, r, Math.PI * 1.5, Math.PI * 2)
        }
        ctx.stroke()
    }
}
