
// Formatting helpers shared by the list, the inspector and the dialogs.

function bytes(n) {
    if (n === undefined || n === null || n < 0)
        return "—"
    if (n < 1024)
        return n + " B"
    var units = ["KiB", "MiB", "GiB", "TiB"]
    var value = n
    var unit = -1
    while (value >= 1024 && unit < units.length - 1) {
        value /= 1024
        unit++
    }
    return (value >= 100 ? value.toFixed(0) : value.toFixed(1)) + " " + units[unit]
}

function speed(n) {
    if (!n || n < 1)
        return ""
    return bytes(n) + "/s"
}

function eta(seconds) {
    if (seconds === undefined || seconds === null || seconds < 0)
        return ""
    var s = Math.round(seconds)
    if (s < 60)
        return s + "s"
    var m = Math.floor(s / 60)
    if (m < 60)
        return m + "m " + (s % 60) + "s"
    var h = Math.floor(m / 60)
    return h + "h " + (m % 60) + "m"
}

function percent(value) {
    if (value === undefined || value === null || value < 0)
        return ""
    return Math.round(value * 100) + "%"
}

function statusLabel(status, kind) {
    switch (status) {
    case "downloading": return qsTr("Downloading")
    case "probing": return kind === "torrent" ? qsTr("Fetching metadata") : qsTr("Connecting")
    case "seeding": return qsTr("Seeding")
    case "queued": return qsTr("Queued")
    case "paused": return qsTr("Paused")
    case "completed": return qsTr("Finished")
    case "failed": return qsTr("Error")
    default: return status
    }
}

function categoryIcon(category) {
    switch (category) {
    case "Video": return "video"
    case "Audio": return "audio"
    case "Archives": return "archive"
    case "Programs": return "app"
    case "Documents": return "doc"
    case "Images": return "image"
    case "Torrents": return "magnet"
    default: return "file"
    }
}

function fileNameFromUrl(url) {
    try {
        var path = decodeURIComponent(String(url).split("?")[0].split("#")[0])
        var name = path.substring(path.lastIndexOf("/") + 1)
        return name || String(url)
    } catch (e) {
        return String(url)
    }
}

function host(url) {
    try {
        var match = String(url).match(/^[a-z]+:\/\/([^\/]+)/i)
        return match ? match[1] : ""
    } catch (e) {
        return ""
    }
}

function shortDate(ms) {
    if (!ms)
        return ""
    return new Date(ms).toLocaleString(Qt.locale(), "d MMM, HH:mm")
}

function statusColor(status, colors) {
    switch (status) {
    case "downloading": return colors.accent
    case "probing": return colors.cyan
    case "seeding": return colors.green
    case "queued": return colors.muted
    case "paused": return colors.yellow
    case "completed": return colors.green
    case "failed": return colors.red
    default: return colors.muted
    }
}

function categoryColor(category, colors) {
    switch (category) {
    case "Video": return colors.accent
    case "Audio": return colors.cyan
    case "Archives": return colors.yellow
    case "Programs": return colors.green
    case "Documents": return colors.blue
    case "Images": return colors.magenta
    case "Torrents": return colors.accent
    default: return colors.muted
    }
}
