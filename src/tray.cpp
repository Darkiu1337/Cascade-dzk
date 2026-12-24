#include "tray.h"

#include "backend.h"

#include <QGuiApplication>
#include <QIcon>
#include <QPainter>
#include <QPixmap>

namespace {

QIcon buildTrayIcon() {
    QIcon icon(QStringLiteral(":/cascade.svg"));
    // Render crisp explicit sizes so StatusNotifierItem (Waybar/Quickshell/etc.)
    // always receives clean RGBA pixmaps instead of falling back to a missing icon.
    QIcon sized;
    for (int px : {22, 32, 48, 64}) {
        const QPixmap pm = icon.pixmap(px, px);
        if (!pm.isNull())
            sized.addPixmap(pm);
    }
    return sized.isNull() ? QIcon::fromTheme(QStringLiteral("cascade"), icon) : sized;
}

} // namespace

Tray::Tray(Backend *backend, std::function<bool()> isWindowVisible, QObject *parent)
    : QObject(parent), m_backend(backend), m_isWindowVisible(std::move(isWindowVisible)) {
    if (QGuiApplication::platformName() == QStringLiteral("offscreen"))
        return;

    m_tray = new QSystemTrayIcon(buildTrayIcon(), this);
    m_toggleAction = m_menu.addAction(QString());
    m_newAction = m_menu.addAction(QString());
    m_menu.addSeparator();
    m_pauseAllAction = m_menu.addAction(QString());
    m_resumeAllAction = m_menu.addAction(QString());
    m_openFolderAction = m_menu.addAction(QString());
    m_caronaAction = m_menu.addAction(QString());
    m_caronaAction->setCheckable(true);
    m_menu.addSeparator();
    m_quitAction = m_menu.addAction(QString());

    connect(m_toggleAction, &QAction::triggered, this, &Tray::toggleRequested);
    connect(m_newAction, &QAction::triggered, this, &Tray::newDownloadRequested);
    connect(m_pauseAllAction, &QAction::triggered, this, [this] {
        if (m_backend)
            m_backend->pauseAll();
    });
    connect(m_resumeAllAction, &QAction::triggered, this, [this] {
        if (m_backend)
            m_backend->resumeAll();
    });
    connect(m_openFolderAction, &QAction::triggered, this, [this] {
        if (m_backend)
            m_backend->openDownloadFolder();
    });
    connect(m_caronaAction, &QAction::triggered, this, [this](bool checked) {
        if (m_backend)
            m_backend->setCaronaMode(checked);
    });
    connect(m_quitAction, &QAction::triggered, this, &Tray::quitRequested);

    connect(&m_menu, &QMenu::aboutToShow, this, &Tray::updateMenuState);
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            emit toggleRequested();
    });

    if (m_backend) {
        connect(m_backend, &Backend::countsChanged, this, &Tray::updateTooltip);
        connect(m_backend, &Backend::speedChanged, this, &Tray::updateTooltip);
    }

    m_tray->setContextMenu(&m_menu);
    retranslate();
    updateTooltip();
    m_tray->show();
}

Tray::~Tray() {
    if (m_tray)
        m_tray->hide();
}

void Tray::retranslate() {
    if (!m_tray)
        return;
    updateMenuState();
    m_newAction->setText(tr("New download"));
    m_pauseAllAction->setText(tr("Pause all"));
    m_resumeAllAction->setText(tr("Resume all"));
    m_openFolderAction->setText(tr("Open downloads folder"));
    m_caronaAction->setText(tr("Lane mode"));
    m_quitAction->setText(tr("Quit"));
}

void Tray::updateMenuState() {
    if (!m_tray)
        return;
    const bool visible = m_isWindowVisible && m_isWindowVisible();
    m_toggleAction->setText(visible ? tr("Hide Cascade") : tr("Show Cascade"));
    if (m_backend) {
        m_pauseAllAction->setEnabled(m_backend->activeCount() > 0 || m_backend->queuedCount() > 0);
        m_resumeAllAction->setEnabled(m_backend->pausedCount() > 0 || m_backend->failedCount() > 0
                                      || m_backend->queuePaused());
        m_caronaAction->setChecked(m_backend->caronaMode());
    }
}

void Tray::updateTooltip() {
    if (!m_tray || !m_backend)
        return;
    QString tip;
    if (m_backend->activeCount() > 0) {
        const QString speed = m_backend->totalSpeed() > 0
                                  ? m_backend->humanSize(static_cast<qint64>(m_backend->totalSpeed())) + QStringLiteral("/s")
                                  : tr("connecting");
        tip = QStringLiteral("Cascade · %1 (%2)").arg(speed).arg(m_backend->activeCount());
    } else {
        tip = QStringLiteral("Cascade");
    }
    if (tip == m_lastTooltip)
        return;
    m_lastTooltip = tip;
    m_tray->setToolTip(tip);
}
