#include "portalfilepicker.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusMessage>
#include <QDir>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QStandardPaths>

namespace {
QByteArray portalPathBytes(const QString &path) {
    QByteArray bytes = path.toUtf8();
    bytes.append('\0');
    return bytes;
}

QString startFolder(const QString &current) {
    if (!current.isEmpty() && QFileInfo(current).isDir())
        return current;
    const QString downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    return QDir(downloads).exists() ? downloads : QDir::homePath();
}
} // namespace

PortalDirectoryPicker::PortalDirectoryPicker(QObject *parent) : QObject(parent) {}

void PortalDirectoryPicker::closePending() {
    if (m_pendingPath.isEmpty())
        return;
    QDBusConnection::sessionBus().send(QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.portal.Desktop"), m_pendingPath,
        QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Close")));
    m_pendingPath.clear();
}

void PortalDirectoryPicker::chooseFolder(const QString &current) {
    if (!m_pendingPath.isEmpty())
        closePending();

    QDBusConnection bus = QDBusConnection::sessionBus();
    QDBusInterface portal(QStringLiteral("org.freedesktop.portal.Desktop"),
                          QStringLiteral("/org/freedesktop/portal/desktop"),
                          QStringLiteral("org.freedesktop.portal.FileChooser"), bus);
    if (!portal.isValid()) {
        emit failed(tr("The desktop file chooser is not available."));
        return;
    }

    const QString token = QStringLiteral("cascade_%1").arg(QRandomGenerator::global()->generate());
    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), token);
    options.insert(QStringLiteral("accept_label"), tr("Choose folder"));
    options.insert(QStringLiteral("modal"), true);
    options.insert(QStringLiteral("current_folder"), portalPathBytes(startFolder(current)));

    QString sender = bus.baseService().mid(1);
    sender.replace(QLatin1Char('.'), QLatin1Char('_'));
    const QString predicted =
        QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
    m_pendingPath = predicted;
    const int generation = ++m_generation;

    const bool connected = bus.connect(QStringLiteral("org.freedesktop.portal.Desktop"), predicted,
                                       QStringLiteral("org.freedesktop.portal.Request"),
                                       QStringLiteral("Response"), this,
                                       SLOT(handleResponse(uint, QVariantMap)));
    if (!connected) {
        m_pendingPath.clear();
        emit failed(tr("Could not listen for the desktop file chooser."));
        return;
    }

    auto *watcher = new QDBusPendingCallWatcher(portal.asyncCall(QStringLiteral("SelectFolder"), QString(), tr("Choose download folder"), options), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, generation] {
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        watcher->deleteLater();
        if (generation != m_generation || m_pendingPath.isEmpty())
            return;
        if (reply.isError()) {
            closePending();
            emit failed(tr("The desktop file chooser failed: %1").arg(reply.error().message()));
        }
    });
}

void PortalDirectoryPicker::handleResponse(uint response, const QVariantMap &results) {
    QDBusConnection::sessionBus().disconnect(QStringLiteral("org.freedesktop.portal.Desktop"), m_pendingPath,
                                             QStringLiteral("org.freedesktop.portal.Request"),
                                             QStringLiteral("Response"), this,
                                             SLOT(handleResponse(uint, QVariantMap)));
    m_pendingPath.clear();
    if (response != 0)
        return;
    const QStringList uris = results.value(QStringLiteral("uris")).toStringList();
    if (uris.isEmpty())
        return;
    emit folderChosen(QUrl(uris.first()));
}
