// Theme watching follows Omacut (MIT, David Heinemeier Hansson), extended
// with Migaki's semantic surface hierarchy and typography tokens.
#include "theme.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>

namespace {

// Without Omarchy: a dark surface and Omarchy's fallback yellow.
const QHash<QString, QColor> &fallbackColors() {
    static const QHash<QString, QColor> colors{
        {"accent", QColor("#FFD60A")},   {"background", QColor("#0e0e10")}, {"foreground", QColor("#e6e6e9")},
        {"selection", QColor("#3a3a40")}, {"muted", QColor("#8e8e98")},     {"red", QColor("#f7768e")},
        {"green", QColor("#9ece6a")},    {"yellow", QColor("#e0af68")},     {"orange", QColor("#ff9e64")},
        {"blue", QColor("#7aa2f7")},     {"magenta", QColor("#bb9af7")},    {"cyan", QColor("#7dcfff")},
    };
    return colors;
}

// Cascade Midnight signature palette derived directly from cascade.svg:
// deep obsidian-indigo surfaces with luminous sky-cyan (#38BDF8) and
// amethyst violet (#A78BFA) accents.
const QHash<QString, QColor> &cascadePalette() {
    static const QHash<QString, QColor> colors{
        {"accent", QColor("#38BDF8")},
        {"accent_hover", QColor("#56CCF9")},
        {"accent_secondary", QColor("#A78BFA")},
        {"background", QColor("#0B0D14")},
        {"sidebar", QColor("#10131E")},
        {"surface", QColor("#151927")},
        {"surface_raised", QColor("#1C2133")},
        {"surface_hover", QColor("#252C42")},
        {"border", QColor("#28304A")},
        {"border_strong", QColor("#394466")},
        {"foreground", QColor("#EEF2FF")},
        {"selection", QColor("#232C47")},
        {"muted", QColor("#8F98B8")},
        {"red", QColor("#F43F5E")},
        {"green", QColor("#34D399")},
        {"yellow", QColor("#FBBF24")},
        {"orange", QColor("#FB923C")},
        {"blue", QColor("#60A5FA")},
        {"magenta", QColor("#A78BFA")},
        {"cyan", QColor("#5EEAD4")},
    };
    return colors;
}

const QList<QStringList> &aliases() {
    static const QList<QStringList> aliases{
        {"background", "bg", "color0"}, {"foreground", "fg", "color7"}, {"red", "color1"},
        {"green", "color2"}, {"yellow", "color3"}, {"blue", "color4"}, {"magenta", "color5", "purple"},
        {"cyan", "color6"}, {"muted", "color8", "dark_foreground"},
        {"selection", "selection_background", "color8", "background"}, {"orange", "yellow"},
    };
    return aliases;
}

double luminance(const QColor &c) {
    auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    return .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) + .0722 * linear(c.blueF());
}

QColor blend(const QColor &a, const QColor &b, double t) {
    return QColor::fromRgbF(
        std::clamp(a.redF() + (b.redF() - a.redF()) * t, 0.0, 1.0),
        std::clamp(a.greenF() + (b.greenF() - a.greenF()) * t, 0.0, 1.0),
        std::clamp(a.blueF() + (b.blueF() - a.blueF()) * t, 0.0, 1.0),
        1.0);
}

QColor contrastOn(const QColor &bg) {
    return luminance(bg) > .179 ? QColor("black") : QColor("white");
}

} // namespace

QString Theme::resolvePreferredUiFont() {
    const QStringList installed = QFontDatabase::families();
    static const QStringList preferred{
        QStringLiteral("Adwaita Sans"),
        QStringLiteral("Inter"),
        QStringLiteral("Plus Jakarta Sans"),
        QStringLiteral("IBM Plex Sans"),
        QStringLiteral("Cantarell"),
        QStringLiteral("Noto Sans"),
    };
    for (const QString &name : preferred) {
        if (installed.contains(name, Qt::CaseInsensitive))
            return name;
    }
    return {};
}

QString Theme::resolvePreferredMonoFont() {
    const QStringList installed = QFontDatabase::families();
    static const QStringList preferred{
        QStringLiteral("JetBrainsMono Nerd Font"),
        QStringLiteral("JetBrains Mono"),
        QStringLiteral("Adwaita Mono"),
        QStringLiteral("Fira Code"),
        QStringLiteral("Noto Sans Mono"),
    };
    for (const QString &name : preferred) {
        if (installed.contains(name, Qt::CaseInsensitive))
            return name;
    }
    return QStringLiteral("monospace");
}

Theme::Theme(const QString &directory, QObject *parent, const QString &hyprctl, const QString &hyprlandEvents)
    : QObject(parent),
      m_directory(directory.isEmpty() ? QDir::homePath() + "/.local/state/omarchy/current" : directory),
      m_uiFont(resolvePreferredUiFont()),
      m_monoFont(resolvePreferredMonoFont()) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &Theme::reload);

    const bool hyprland = directory.isEmpty() && !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE");
    m_hyprctl = !hyprctl.isEmpty() ? hyprctl : hyprland ? QStandardPaths::findExecutable("hyprctl") : QString();
    m_roundingTimeout.setSingleShot(true);
    m_roundingTimeout.setInterval(500);
    connect(&m_roundingTimeout, &QTimer::timeout, &m_roundingProcess, &QProcess::kill);
    connect(&m_roundingProcess, &QProcess::errorOccurred, this, [this] { m_roundingTimeout.stop(); });
    connect(&m_roundingProcess, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_roundingTimeout.stop();
        const auto value = QJsonDocument::fromJson(m_roundingProcess.readAllStandardOutput()).object().value("int");
        if (code == 0 && status == QProcess::NormalExit && value.isDouble() && value.toInt(-1) >= 0
            && value.toInt() != m_radius) {
            m_radius = value.toInt();
            rebuildCache();
            emit changed();
        }
        if (m_roundingAgain) {
            m_roundingAgain = false;
            refreshRounding();
        }
    });

    const QString events = !hyprlandEvents.isEmpty() ? hyprlandEvents
                         : hyprland ? qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/"
                                          + qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE") + "/.socket2.sock"
                                    : QString();
    connect(&m_events, &QLocalSocket::readyRead, this, [this] {
        while (m_events.canReadLine())
            if (m_events.readLine().startsWith("configreloaded>>"))
                refreshRounding();
    });
    connect(&m_events, &QLocalSocket::connected, this, [this] {
        m_reconnect.setInterval(1000);
        refreshRounding();
    });
    m_reconnect.setSingleShot(true);
    m_reconnect.setInterval(1000);
    connect(&m_events, &QLocalSocket::disconnected, &m_reconnect, qOverload<>(&QTimer::start));
    connect(&m_events, &QLocalSocket::errorOccurred, &m_reconnect, qOverload<>(&QTimer::start));
    connect(&m_reconnect, &QTimer::timeout, this, [this, events] {
        m_reconnect.setInterval(std::min(m_reconnect.interval() * 2, 60000));
        m_events.abort();
        m_events.connectToServer(events, QIODevice::ReadOnly);
    });
    if (!events.isEmpty())
        m_events.connectToServer(events, QIODevice::ReadOnly);
    rebuildCache();
    refreshRounding();
    reload();
}

Theme::~Theme() {
    m_events.disconnect();
    m_roundingProcess.disconnect();
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_roundingProcess.kill();
        m_roundingProcess.waitForFinished(1000);
    }
}

void Theme::setMode(const QString &mode) {
    const QString norm = (mode == QStringLiteral("cascade")) ? QStringLiteral("cascade") : QStringLiteral("omarchy");
    if (norm == m_mode)
        return;
    m_mode = norm;
    rebuildCache();
    emit changed();
}

void Theme::refreshRounding() {
    if (m_hyprctl.isEmpty())
        return;
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_roundingAgain = true;
        return;
    }
    m_roundingProcess.start(m_hyprctl, {"-j", "getoption", "decoration:rounding"});
    m_roundingTimeout.start();
}

Theme::Palette Theme::readThemeColors(const QString &path) {
    Palette palette;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return palette;
    static const QRegularExpression entry(R"re(^\s*([a-z0-9_]+)\s*=\s*(["']?)(#[0-9a-fA-F]{6}|light|dark)\2\s*(#.*)?$)re");
    QHash<QString, QString> modes;
    while (!file.atEnd()) {
        const auto match = entry.match(QString::fromUtf8(file.readLine()).trimmed());
        if (!match.hasMatch())
            continue;
        const QString key = match.captured(1), value = match.captured(3);
        if (value.startsWith('#'))
            palette.colors.insert(key, QColor(value));
        else
            modes.insert(key, value);
    }
    for (const QStringList &names : aliases())
        for (const QString &name : names.mid(1))
            if (!palette.colors.contains(names.first()) && palette.colors.contains(name))
                palette.colors.insert(names.first(), palette.colors.value(name));

    QString mode = modes.value("mode", modes.value("theme_type"));
    if (mode.isEmpty() && QFileInfo::exists(QFileInfo(path).absolutePath() + "/light.mode"))
        mode = "light";
    if (mode.isEmpty() && palette.colors.contains("background")) {
        const QColor background = palette.colors.value("background");
        mode = background.red() + background.green() + background.blue() > 382 ? "light" : "dark";
    }
    palette.light = mode == "light";
    return palette;
}

void Theme::setFontScale(qreal scale) {
    const qreal normalized = qBound<qreal>(0.85, scale, 1.4);
    if (qFuzzyCompare(m_fontScale, normalized))
        return;
    m_fontScale = normalized;
    emit changed();
}

void Theme::setReducedMotion(bool reduced) {
    if (m_reducedMotion == reduced)
        return;
    m_reducedMotion = reduced;
    emit changed();
}

int Theme::readShellBaseSize(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return 0;
    static const QRegularExpression re(QStringLiteral("^\\s*base-size\\s*=\\s*([0-9]+)"));
    while (!file.atEnd()) {
        const auto m = re.match(QString::fromUtf8(file.readLine()));
        if (m.hasMatch()) {
            const int v = m.captured(1).toInt();
            if (v >= 9 && v <= 22)
                return v;
        }
    }
    return 0;
}

QColor Theme::color(const QString &key) const {
    if (const auto it = m_colors.constFind(key); it != m_colors.constEnd())
        return *it;
    return fallbackColors().value(key, fallbackColors().value("foreground"));
}

void Theme::rebuildCache() {
    if (m_mode == QStringLiteral("cascade")) {
        const auto &p = cascadePalette();
        m_light = false;
        m_accent = p.value("accent");
        m_accentHover = p.value("accent_hover");
        m_accentSecondary = p.value("accent_secondary");
        m_background = p.value("background");
        m_sidebar = p.value("sidebar");
        m_surface = p.value("surface");
        m_surfaceRaised = p.value("surface_raised");
        m_surfaceHover = p.value("surface_hover");
        m_border = p.value("border");
        m_borderStrong = p.value("border_strong");
        m_scrim = QColor(5, 7, 14, 175);
        m_foreground = p.value("foreground");
        m_muted = p.value("muted");
        m_success = p.value("green");
        m_warning = p.value("yellow");
        m_danger = p.value("red");
        m_dangerHover = QColor("#FB7185");
        m_accentForeground = QColor("#06131C");
        m_effectiveRadius = m_radius > 0 ? m_radius : 8;
        m_radiusSm = std::min(6, m_effectiveRadius);
        m_radiusLg = std::min(12, std::max(m_effectiveRadius, 8));
        m_colorsMap.clear();
        for (auto it = p.begin(); it != p.end(); ++it)
            m_colorsMap.insert(it.key(), it.value());
        return;
    }

    m_light = m_omarchyLight;
    m_accent = color("accent");
    m_accentHover = m_light ? m_accent.darker(108) : m_accent.lighter(112);
    m_accentSecondary = color("magenta");
    if (m_accentSecondary == m_accent)
        m_accentSecondary = color("cyan");
    m_foreground = m_colors.value("light_foreground", color("foreground"));
    m_accentForeground = contrastOn(m_accent);
    m_success = color("green");
    m_warning = color("yellow");
    m_danger = color("red");
    m_dangerHover = m_light ? m_danger.darker(110) : m_danger.lighter(112);

    if (m_light) {
        m_background = color("background");
        m_sidebar = m_colors.value("dark_background", blend(m_background, m_foreground, 0.055));
        m_surface = m_colors.value("lighter_background", blend(m_background, QColor("white"), 0.72));
        m_surfaceRaised = blend(m_background, m_foreground, 0.07);
        m_surfaceHover = blend(m_background, m_foreground, 0.125);
        m_border = blend(m_background, m_foreground, 0.16);
        m_borderStrong = blend(m_background, m_foreground, 0.28);
        m_scrim = QColor(15, 20, 35, 115);
        m_muted = blend(m_foreground, m_background, 0.38);
    } else {
        const QColor baseBg = color("background");
        const bool hasTonalRamp = m_colors.contains("dark_background") || m_colors.contains("darker_background");
        if (hasTonalRamp) {
            // Honor Omarchy's full dark tonal ramp for crisp surface separation:
            // darker_background (chrome/sidebar) -> dark_background (canvas)
            // -> background (elevated cards/dialogs) -> lighter_background (inputs/controls)
            // -> selection (hover).
            m_sidebar = m_colors.value("darker_background", blend(baseBg, QColor("black"), 0.42));
            m_background = m_colors.value("dark_background", blend(baseBg, QColor("black"), 0.20));
            m_surface = baseBg;
            m_surfaceRaised = m_colors.value("lighter_background", blend(baseBg, m_foreground, 0.11));
            const QColor rawSel = m_colors.value("selection");
            m_surfaceHover = (rawSel.isValid() && rawSel != m_surfaceRaised && rawSel != baseBg)
                                 ? rawSel
                                 : blend(m_surfaceRaised, m_foreground, 0.10);
            m_border = blend(m_surface, m_foreground, 0.15);
            m_borderStrong = blend(m_surfaceRaised, m_foreground, 0.24);
        } else {
            m_background = baseBg;
            m_sidebar = blend(baseBg, QColor("black"), 0.38);
            m_surface = blend(baseBg, m_foreground, 0.075);
            m_surfaceRaised = blend(baseBg, m_foreground, 0.14);
            m_surfaceHover = blend(baseBg, m_foreground, 0.20);
            m_border = blend(baseBg, m_foreground, 0.16);
            m_borderStrong = blend(baseBg, m_foreground, 0.30);
        }
        m_scrim = QColor(0, 0, 0, 175);
        // Ensure secondary text stays crisp and legible over elevated dark cards.
        const QColor rawMuted = m_colors.value("dark_foreground", color("muted"));
        const double contrast = std::abs(luminance(rawMuted) - luminance(m_surface));
        m_muted = contrast >= 0.20 ? rawMuted : blend(m_foreground, m_surface, 0.32);
    }

    m_effectiveRadius = m_radius;
    m_radiusSm = std::min(6, m_effectiveRadius);
    m_radiusLg = std::min(12, m_effectiveRadius);

    m_colorsMap.clear();
    for (auto it = fallbackColors().begin(); it != fallbackColors().end(); ++it)
        m_colorsMap.insert(it.key(), it.value());
    for (auto it = m_colors.begin(); it != m_colors.end(); ++it)
        m_colorsMap.insert(it.key(), it.value());
    m_colorsMap.insert("muted", m_muted);
}

void Theme::reload() {
    const auto paths = m_watcher.files() + m_watcher.directories();
    if (!paths.isEmpty())
        m_watcher.removePaths(paths);

    QString ancestor = m_directory;
    while (!QFileInfo::exists(ancestor) && ancestor != "/")
        ancestor = QFileInfo(ancestor).absolutePath();
    const QString shellConfig = QDir::homePath() + QStringLiteral("/.config/omarchy/shell.toml");
    QStringList candidates{ancestor, QFileInfo(ancestor).absolutePath(), m_directory,
                           m_directory + "/theme", m_directory + "/theme/colors.toml",
                           m_directory + "/theme/shell.toml", shellConfig};
    candidates.removeDuplicates();
    for (const auto &path : candidates)
        if (QFileInfo::exists(path))
            m_watcher.addPath(path);

    const Palette palette = readThemeColors(m_directory + "/theme/colors.toml");
    const bool light = palette.colors.isEmpty() ? false : palette.light;
    int textSize = readShellBaseSize(shellConfig);
    if (textSize == 0)
        textSize = readShellBaseSize(m_directory + "/theme/shell.toml");
    if (textSize == 0)
        textSize = 12;

    if (palette.colors != m_colors || light != m_omarchyLight || textSize != m_textSize) {
        m_colors = palette.colors;
        m_omarchyLight = light;
        m_textSize = textSize;
        rebuildCache();
        emit changed();
    }
}
