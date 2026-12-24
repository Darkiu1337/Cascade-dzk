// Theme watching follows Omacut (MIT, David Heinemeier Hansson), extended
// with Migaki's semantic surface hierarchy and typography tokens.
#include "theme.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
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

// Cascade Crimson signature palette:
// near-OLED neutral black surfaces with refined scarlet (#C8323C)
// and muted ember (#D46238) secondary accents.
const QHash<QString, QColor> &cascadePalette() {
    static const QHash<QString, QColor> colors{
        {"accent", QColor("#C8323C")},
        {"accent_hover", QColor("#DB4650")},
        {"accent_secondary", QColor("#D46238")},
        {"background", QColor("#070707")},
        {"sidebar", QColor("#030303")},
        {"surface", QColor("#0E0E0E")},
        {"surface_raised", QColor("#151515")},
        {"surface_hover", QColor("#1E1E1E")},
        {"border", QColor("#242424")},
        {"border_strong", QColor("#363636")},
        {"foreground", QColor("#FAFAFA")},
        {"selection", QColor("#1E1E1E")},
        {"muted", QColor("#8E8E8E")},
        {"red", QColor("#C8323C")},
        {"green", QColor("#00E676")},
        {"yellow", QColor("#FFD600")},
        {"orange", QColor("#FF6D00")},
        {"blue", QColor("#2979FF")},
        {"magenta", QColor("#D500F9")},
        {"cyan", QColor("#00E5FF")},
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

QColor withAlpha(const QColor &c, double a) {
    QColor out = c;
    out.setAlphaF(static_cast<float>(std::clamp(a, 0.0, 1.0)));
    return out;
}

QColor contrastOn(const QColor &bg) {
    return luminance(bg) > .179 ? QColor("black") : QColor("white");
}

QColor contrastOnDanger(const QColor &bg) {
    return luminance(bg) > .179 ? QColor("#0a0a0c") : QColor("#ffffff");
}

QString fontconfigPath() {
    return QDir::homePath() + QStringLiteral("/.config/fontconfig/fonts.conf");
}

QString unescapeXml(QString text) {
    text.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
    text.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    text.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    text.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    text.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    return text;
}

QString readFontconfigFamily() {
    QFile file(fontconfigPath());
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QString content = QString::fromUtf8(file.readAll());
    static const QRegularExpression re(
        QStringLiteral(R"re(<edit[^>]*name=["']family["'][^>]*>[\s\S]*?<string>([^<]+)</string>)re"));
    const auto match = re.match(content);
    if (!match.hasMatch())
        return {};
    return unescapeXml(match.captured(1)).trimmed();
}

QString matchInstalledFamily(const QString &candidate, const QStringList &installed) {
    const QString trimmed = candidate.trimmed();
    if (trimmed.isEmpty())
        return {};
    for (const QString &family : installed) {
        if (family.compare(trimmed, Qt::CaseInsensitive) == 0)
            return family;
    }
    return {};
}

bool isExcludedNotoFamily(const QString &family) {
    if (!family.startsWith(QStringLiteral("Noto ")))
        return false;
    if (family == QStringLiteral("Noto Sans") || family == QStringLiteral("Noto Sans Mono")
        || family == QStringLiteral("Noto Serif") || family.startsWith(QStringLiteral("Noto Sans CJK")))
        return false;
    return true;
}

bool isWeightOrWidthVariant(const QString &family, const QSet<QString> &installedLower) {
    static const QStringList suffixes{
        QStringLiteral(" ExtraLight"),
        QStringLiteral(" UltraLight"),
        QStringLiteral(" ExtraBold"),
        QStringLiteral(" SemiBold"),
        QStringLiteral(" DemiBold"),
        QStringLiteral(" Condensed"),
        QStringLiteral(" Compressed"),
        QStringLiteral(" Regular"),
        QStringLiteral(" Medium"),
        QStringLiteral(" Light"),
        QStringLiteral(" SemBd"),
        QStringLiteral(" Heavy"),
        QStringLiteral(" Black"),
        QStringLiteral(" Ultra"),
        QStringLiteral(" Eight"),
        QStringLiteral(" Thin"),
        QStringLiteral(" Hair"),
        QStringLiteral(" Book"),
        QStringLiteral(" Bold"),
        QStringLiteral(" Four"),
        QStringLiteral(" Med"),
        QStringLiteral(" Ret"),
        QStringLiteral(" Two"),
    };
    for (const QString &suffix : suffixes) {
        if (family.endsWith(suffix)) {
            const QString base = family.left(family.size() - suffix.size()).trimmed();
            if (!base.isEmpty() && installedLower.contains(base.toLower()))
                return true;
        }
    }
    return false;
}

QStringList buildAvailableFonts(const QString &systemFont, const QString &currentFont) {
    const QStringList installed = QFontDatabase::families();
    QSet<QString> installedLower;
    installedLower.reserve(installed.size());
    for (const QString &family : installed)
        installedLower.insert(family.toLower());

    QStringList out;
    QSet<QString> seenLower;
    const auto addUnique = [&](const QString &family) {
        const QString trimmed = family.trimmed();
        if (trimmed.isEmpty())
            return;
        const QString key = trimmed.toLower();
        if (seenLower.contains(key))
            return;
        seenLower.insert(key);
        out << trimmed;
    };

    for (const QString &family : installed) {
        if (family.isEmpty() || family.contains(',') || family.startsWith('.'))
            continue;
        if (isExcludedNotoFamily(family))
            continue;
        if (isWeightOrWidthVariant(family, installedLower))
            continue;
        addUnique(family);
    }

    addUnique(systemFont);
    if (!currentFont.isEmpty())
        addUnique(currentFont);

    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    return out;
}

} // namespace

QString Theme::resolveSystemUiFont() {
    const QStringList installed = QFontDatabase::families();
    const QString fcFamily = readFontconfigFamily();
    if (!fcFamily.isEmpty()) {
        const QString matched = matchInstalledFamily(fcFamily, installed);
        if (!matched.isEmpty())
            return matched;
    }
    const QString general = QFontDatabase::systemFont(QFontDatabase::GeneralFont).family().trimmed();
    if (!general.isEmpty() && !general.contains(','))
        return general;
    const QString appFont = QGuiApplication::font().family().trimmed();
    return appFont.isEmpty() ? QStringLiteral("sans-serif") : appFont;
}

QString Theme::resolveSystemMonoFont(const QString &activeUiFont) {
    if (!activeUiFont.isEmpty() && QFontDatabase::isFixedPitch(activeUiFont))
        return activeUiFont;
    const QStringList installed = QFontDatabase::families();
    const QString fcFamily = readFontconfigFamily();
    if (!fcFamily.isEmpty()) {
        const QString matched = matchInstalledFamily(fcFamily, installed);
        if (!matched.isEmpty() && QFontDatabase::isFixedPitch(matched))
            return matched;
    }
    const QString fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont).family().trimmed();
    if (!fixed.isEmpty() && !fixed.contains(','))
        return fixed;
    return QStringLiteral("monospace");
}

Theme::Theme(const QString &directory, QObject *parent, const QString &hyprctl, const QString &hyprlandEvents)
    : QObject(parent),
      m_mode(directory.isEmpty() ? QStringLiteral("cascade") : QStringLiteral("omarchy")),
      m_directory(directory.isEmpty() ? QDir::homePath() + "/.local/state/omarchy/current" : directory),
      m_trackSystemFonts(directory.isEmpty()) {
    refreshFonts();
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
    const QString norm = (mode == QStringLiteral("omarchy")) ? QStringLiteral("omarchy") : QStringLiteral("cascade");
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

void Theme::setFontFamily(const QString &family) {
    const QString trimmed = family.trimmed();
    if (trimmed == m_fontFamily)
        return;
    m_fontFamily = trimmed;
    refreshFonts();
    emit changed();
}

bool Theme::refreshFonts() {
    const QString nextSystem = resolveSystemUiFont();
    const QString nextUi = m_fontFamily.isEmpty() ? nextSystem : m_fontFamily;
    const QString nextMono = resolveSystemMonoFont(nextUi);
    const QStringList nextAvailable = buildAvailableFonts(nextSystem, m_fontFamily);
    const bool updated = nextSystem != m_systemFont || nextUi != m_uiFont
                         || nextMono != m_monoFont || nextAvailable != m_availableFonts;
    m_systemFont = nextSystem;
    m_uiFont = nextUi;
    m_monoFont = nextMono;
    m_availableFonts = nextAvailable;
    return updated;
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
        m_foreground = p.value("foreground");
        m_sidebar = p.value("sidebar");
        m_surface = p.value("surface");
        m_surfaceElevated = p.value("surface_raised");
        m_surfaceRaised = m_surfaceElevated;
        m_surfaceElevatedHover = blend(m_surfaceElevated, m_foreground, 0.09);
        m_surfaceElevatedPressed = blend(m_surfaceElevated, m_foreground, 0.15);
        m_surfaceRecessed = blend(m_background, QColor("#000000"), 0.42);
        m_surfaceHover = withAlpha(m_foreground, 0.09);
        m_ghostPressed = withAlpha(m_foreground, 0.15);
        m_surfaceHighlight = withAlpha(QColor("#ffffff"), 0.07);
        m_borderSubtle = withAlpha(m_foreground, 0.11);
        m_border = m_borderSubtle;
        m_borderStrong = withAlpha(m_foreground, 0.22);
        m_scrim = QColor(0, 0, 0, 200);
        m_textSecondary = withAlpha(m_foreground, 0.72);
        m_textMuted = withAlpha(m_foreground, 0.48);
        m_muted = p.value("muted");
        m_success = p.value("green");
        m_warning = p.value("yellow");
        m_danger = p.value("red");
        m_dangerHover = QColor("#DB4650");
        m_dangerForeground = contrastOnDanger(m_danger);
        m_accentForeground = QColor("#FFFFFF");
        m_effectiveRadius = 5;
        m_radiusSm = 4;
        m_radiusLg = 6;
        m_controlRadius = 6;
        m_panelRadius = 10;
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
    m_background = color("background");
    m_foreground = color("foreground");
    m_accentForeground = contrastOn(m_accent);
    m_success = color("green");
    m_warning = color("yellow");
    m_danger = color("red");
    m_dangerHover = m_light ? m_danger.darker(110) : m_danger.lighter(112);
    m_dangerForeground = contrastOnDanger(m_danger);

    // Unified Omarchy/Rune surface ramp (matches img-dzk).
    m_surface = m_light ? blend(m_background, QColor("#ffffff"), 0.45)
                        : blend(m_background, m_foreground, 0.045);
    m_surfaceElevated = m_light ? blend(m_background, QColor("#ffffff"), 0.72)
                                : blend(m_background, m_foreground, 0.085);
    m_surfaceRaised = m_surfaceElevated;
    m_surfaceElevatedHover = blend(m_surfaceElevated, m_foreground, m_light ? 0.07 : 0.09);
    m_surfaceElevatedPressed = blend(m_surfaceElevated, m_foreground, m_light ? 0.12 : 0.15);
    m_surfaceRecessed = m_light ? blend(m_background, m_foreground, 0.06)
                                : blend(m_background, QColor("#000000"), 0.42);
    m_sidebar = m_surfaceRecessed;
    m_surfaceHover = withAlpha(m_foreground, m_light ? 0.07 : 0.09);
    m_ghostPressed = withAlpha(m_foreground, m_light ? 0.12 : 0.15);
    m_surfaceHighlight = m_light ? withAlpha(QColor("#ffffff"), 0.70)
                                 : withAlpha(QColor("#ffffff"), 0.07);
    m_borderSubtle = withAlpha(m_foreground, m_light ? 0.12 : 0.11);
    m_border = m_borderSubtle;
    m_borderStrong = withAlpha(m_foreground, m_light ? 0.24 : 0.22);
    m_textSecondary = withAlpha(m_foreground, m_light ? 0.74 : 0.72);
    m_textMuted = withAlpha(m_foreground, m_light ? 0.50 : 0.48);

    if (m_light) {
        m_scrim = QColor(15, 20, 35, 115);
        m_muted = blend(m_foreground, m_background, 0.38);
    } else {
        m_scrim = QColor(0, 0, 0, 175);
        // Ensure secondary text stays crisp and legible over elevated dark cards.
        const QColor rawMuted = m_colors.value("dark_foreground", color("muted"));
        const double contrast = std::abs(luminance(rawMuted) - luminance(m_surface));
        m_muted = contrast >= 0.20 ? rawMuted : blend(m_foreground, m_surface, 0.32);
    }

    m_effectiveRadius = m_radius;
    m_radiusSm = std::min(6, m_effectiveRadius);
    m_radiusLg = std::min(12, m_effectiveRadius);
    m_controlRadius = std::clamp(m_radius > 0 ? m_radius : 6, 4, 8);
    m_panelRadius = std::clamp(m_radius > 0 ? m_radius + 2 : 10, 6, 14);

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
    if (m_trackSystemFonts) {
        const QString fcPath = fontconfigPath();
        candidates << QFileInfo(fcPath).absolutePath() << fcPath;
    }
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

    const bool fontsChanged = refreshFonts();
    if (palette.colors != m_colors || light != m_omarchyLight || textSize != m_textSize || fontsChanged) {
        m_colors = palette.colors;
        m_omarchyLight = light;
        m_textSize = textSize;
        rebuildCache();
        emit changed();
    }
}
