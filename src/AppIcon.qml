import QtQuick
import QtQuick.Layouts

// Lightweight vector icon backed by the cached C++ IconImageProvider.
// Avoids per-hover QML Shape/SVG tessellation and keeps GPU textures cached.
Image {
    id: root
    property string name: "download"
    property color color: theme.foreground
    property int size: 16
    property bool filled: false

    readonly property string hexColor: {
        const ch = (v) => Math.max(0, Math.min(255, Math.round(v * 255))).toString(16).padStart(2, "0")
        return ch(root.color.r) + ch(root.color.g) + ch(root.color.b)
    }

    readonly property real dpr: Screen.devicePixelRatio > 0 ? Screen.devicePixelRatio : 2
    readonly property int renderPx: Math.max(16, Math.min(128, Math.ceil(root.size * Math.max(2, dpr))))

    width: size
    height: size
    Layout.preferredWidth: size
    Layout.preferredHeight: size
    smooth: true
    mipmap: true
    cache: true
    opacity: root.color.a
    fillMode: Image.PreserveAspectFit
    sourceSize: Qt.size(renderPx, renderPx)
    source: name.length > 0
            ? ("image://icon/" + root.name + "/" + root.renderPx + "/" + root.hexColor)
            : ""
}
