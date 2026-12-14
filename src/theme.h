#pragma once

#include <QColor>
#include <QFileSystemWatcher>
#include <QHash>
#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantMap>

// Follows the Omarchy theme live (palette, light/dark, Hyprland rounding, and
// shell base-size) with a full semantic surface hierarchy, plus an optional
// Cascade Midnight signature palette inspired by cascade.svg.
class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY changed)
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor accentHover READ accentHover NOTIFY changed)
    Q_PROPERTY(QColor accentSecondary READ accentSecondary NOTIFY changed)
    Q_PROPERTY(QColor accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor sidebar READ sidebar NOTIFY changed)
    Q_PROPERTY(QColor surface READ surface NOTIFY changed)
    Q_PROPERTY(QColor surfaceRaised READ surfaceRaised NOTIFY changed)
    Q_PROPERTY(QColor surfaceHover READ surfaceHover NOTIFY changed)
    Q_PROPERTY(QColor border READ border NOTIFY changed)
    Q_PROPERTY(QColor borderStrong READ borderStrong NOTIFY changed)
    Q_PROPERTY(QColor scrim READ scrim NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QColor muted READ muted NOTIFY changed)
    Q_PROPERTY(QColor success READ success NOTIFY changed)
    Q_PROPERTY(QColor warning READ warning NOTIFY changed)
    Q_PROPERTY(QColor danger READ danger NOTIFY changed)
    Q_PROPERTY(QColor dangerHover READ dangerHover NOTIFY changed)
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY changed)
    Q_PROPERTY(bool light READ light NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)
    Q_PROPERTY(int radiusSm READ radiusSm NOTIFY changed)
    Q_PROPERTY(int radiusLg READ radiusLg NOTIFY changed)
    Q_PROPERTY(int textSize READ textSize NOTIFY changed)
    Q_PROPERTY(qreal fontScale READ fontScale WRITE setFontScale NOTIFY changed)
    Q_PROPERTY(bool reducedMotion READ reducedMotion WRITE setReducedMotion NOTIFY changed)
    Q_PROPERTY(QString uiFont READ uiFont CONSTANT)
    Q_PROPERTY(QString monoFont READ monoFont CONSTANT)

public:
    // Tests pass a temp directory, a fake hyprctl, and their own event socket.
    explicit Theme(const QString &currentDirectory = {}, QObject *parent = nullptr, const QString &hyprctl = {},
                   const QString &hyprlandEvents = {});
    ~Theme() override;

    QString mode() const { return m_mode; }
    void setMode(const QString &mode);

    QColor accent() const { return m_accent; }
    QColor accentHover() const { return m_accentHover; }
    QColor accentSecondary() const { return m_accentSecondary; }
    QColor accentForeground() const { return m_accentForeground; }
    QColor background() const { return m_background; }
    QColor sidebar() const { return m_sidebar; }
    QColor surface() const { return m_surface; }
    QColor surfaceRaised() const { return m_surfaceRaised; }
    QColor surfaceHover() const { return m_surfaceHover; }
    QColor border() const { return m_border; }
    QColor borderStrong() const { return m_borderStrong; }
    QColor scrim() const { return m_scrim; }
    QColor foreground() const { return m_foreground; }
    QColor muted() const { return m_muted; }
    QColor success() const { return m_success; }
    QColor warning() const { return m_warning; }
    QColor danger() const { return m_danger; }
    QColor dangerHover() const { return m_dangerHover; }
    QVariantMap colors() const { return m_colorsMap; }
    bool light() const { return m_light; }
    int radius() const { return m_effectiveRadius; }
    int radiusSm() const { return m_radiusSm; }
    int radiusLg() const { return m_radiusLg; }
    int textSize() const { return qMax(8, qRound(m_textSize * m_fontScale)); }
    qreal fontScale() const { return m_fontScale; }
    void setFontScale(qreal scale);
    bool reducedMotion() const { return m_reducedMotion; }
    void setReducedMotion(bool reduced);
    QString uiFont() const { return m_uiFont; }
    QString monoFont() const { return m_monoFont; }

    struct Palette {
        QHash<QString, QColor> colors;
        bool light = false;
    };
    static Palette readThemeColors(const QString &path);
    static int readShellBaseSize(const QString &path);
    static QString resolvePreferredUiFont();
    static QString resolvePreferredMonoFont();

signals:
    void changed();

private:
    QColor color(const QString &key) const;
    void rebuildCache();
    void reload();
    void refreshRounding();

    QString m_mode = QStringLiteral("omarchy");
    QString m_directory;
    QHash<QString, QColor> m_colors;
    QColor m_accent;
    QColor m_accentHover;
    QColor m_accentSecondary;
    QColor m_accentForeground;
    QColor m_background;
    QColor m_sidebar;
    QColor m_surface;
    QColor m_surfaceRaised;
    QColor m_surfaceHover;
    QColor m_border;
    QColor m_borderStrong;
    QColor m_scrim;
    QColor m_foreground;
    QColor m_muted;
    QColor m_success;
    QColor m_warning;
    QColor m_danger;
    QColor m_dangerHover;
    QVariantMap m_colorsMap;
    bool m_omarchyLight = false;
    bool m_light = false;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QString m_hyprctl;
    int m_radius = 0;
    int m_effectiveRadius = 0;
    int m_radiusSm = 0;
    int m_radiusLg = 0;
    int m_textSize = 12;
    qreal m_fontScale = 1.0;
    bool m_reducedMotion = false;
    QString m_uiFont;
    QString m_monoFont;
    bool m_roundingAgain = false;
    QProcess m_roundingProcess;
    QTimer m_roundingTimeout;
    QLocalSocket m_events;
    QTimer m_reconnect;
};
