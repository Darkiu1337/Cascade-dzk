#include "portalfilepicker.h"

#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QRandomGenerator>
#include <QStandardPaths>

// The xdg-desktop-portal FileChooser expects filters with the D-Bus
// signature a(sa(us)). A plain nested QVariantList serializes as av and the
// portal rejects it with InvalidArgument, so model the wire structs directly.
namespace PortalFileTypes {

struct Pattern {
    uint type = 0;
    QString pattern;
};

struct Filter {
    QString name;
    QList<Pattern> patterns;
};

using FilterList = QList<Filter>;

QDBusArgument &operator<<(QDBusArgument &arg, const Pattern &pattern) {
    arg.beginStructure();
    arg << pattern.type << pattern.pattern;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, Pattern &pattern) {
    arg.beginStructure();
    arg >> pattern.type >> pattern.pattern;
    arg.endStructure();
    return arg;
}

QDBusArgument &operator<<(QDBusArgument &arg, const Filter &filter) {
    arg.beginStructure();
    arg << filter.name << filter.patterns;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, Filter &filter) {
    arg.beginStructure();
    arg >> filter.name >> filter.patterns;
    arg.endStructure();
    return arg;
}

} // namespace PortalFileTypes

Q_DECLARE_METATYPE(PortalFileTypes::Pattern)
Q_DECLARE_METATYPE(PortalFileTypes::Filter)
Q_DECLARE_METATYPE(PortalFileTypes::FilterList)

namespace {

void ensurePortalFilterTypes() {
    static const bool registered = [] {
        using namespace PortalFileTypes;
        qDBusRegisterMetaType<Pattern>();
        QDBusMetaType::registerCustomType(QMetaType::fromType<Pattern>(), "(us)");
        qDBusRegisterMetaType<QList<Pattern>>();
        QDBusMetaType::registerCustomType(QMetaType::fromType<QList<Pattern>>(), "a(us)");
        qDBusRegisterMetaType<Filter>();
        QDBusMetaType::registerCustomType(QMetaType::fromType<Filter>(), "(sa(us))");
        qDBusRegisterMetaType<FilterList>();
        QDBusMetaType::registerCustomType(QMetaType::fromType<FilterList>(), "a(sa(us))");
        return true;
    }();
    Q_UNUSED(registered);
}

constexpr auto kPortalService = "org.freedesktop.portal.Desktop";
constexpr auto kPortalPath = "/org/freedesktop/portal/desktop";
constexpr auto kFileChooserIface = "org.freedesktop.portal.FileChooser";
constexpr auto kRequestIface = "org.freedesktop.portal.Request";

QByteArray portalPathBytes(const QString &path) {
    QByteArray bytes = QFile::encodeName(path);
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

PortalDirectoryPicker::PortalDirectoryPicker(QObject *parent)
    : QObject(parent),
      m_portalWatcher(QString::fromLatin1(kPortalService), QDBusConnection::sessionBus(),
                      QDBusServiceWatcher::WatchForOwnerChange, this) {
    connect(&m_portalWatcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this] {
        if (!m_pendingPath.isEmpty())
            disconnectPending();
    });
}

void PortalDirectoryPicker::disconnectPending() {
    if (m_pendingPath.isEmpty())
        return;
    QDBusConnection::sessionBus().disconnect(QString::fromLatin1(kPortalService), m_pendingPath,
                                             QString::fromLatin1(kRequestIface), QStringLiteral("Response"),
                                             this, SLOT(handleResponse(uint, QVariantMap)));
    m_pendingPath.clear();
}

void PortalDirectoryPicker::closePending() {
    if (m_pendingPath.isEmpty())
        return;
    const QString path = m_pendingPath;
    disconnectPending();
    QDBusConnection::sessionBus().send(QDBusMessage::createMethodCall(
        QString::fromLatin1(kPortalService), path,
        QString::fromLatin1(kRequestIface), QStringLiteral("Close")));
}

QVariant PortalDirectoryPicker::torrentFileFilters() {
    ensurePortalFilterTypes();
    PortalFileTypes::Filter filter{
        QStringLiteral("Torrent files"),
        {PortalFileTypes::Pattern{0u, QStringLiteral("*.torrent")},
         PortalFileTypes::Pattern{1u, QStringLiteral("application/x-bittorrent")}}};
    return QVariant::fromValue(PortalFileTypes::FilterList{filter});
}

void PortalDirectoryPicker::chooseFolder(const QString &current) {
    openChooser(true, tr("Choose folder"), tr("Choose download folder"), current, false);
}

void PortalDirectoryPicker::chooseTorrentFile(const QString &current) {
    openChooser(false, tr("Choose torrent"), tr("Choose a .torrent file"), current, true);
}

void PortalDirectoryPicker::openChooser(bool directory, const QString &acceptLabel,
                                        const QString &title, const QString &current,
                                        bool torrentFile) {
    if (!m_pendingPath.isEmpty())
        closePending();

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        emit failed(tr("The desktop file chooser is not available."));
        return;
    }

    const int generation = ++m_generation;
    m_pendingKind = torrentFile ? PendingKind::TorrentFile : PendingKind::Folder;
    const QString token = QStringLiteral("cascade_%1_%2")
                              .arg(QCoreApplication::applicationPid())
                              .arg(QRandomGenerator::global()->generate());
    QString sender = bus.baseService();
    if (sender.startsWith(QLatin1Char(':')))
        sender.remove(0, 1);
    sender.replace(QLatin1Char('.'), QLatin1Char('_'));
    const QString predicted =
        QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
    m_pendingPath = predicted;

    const bool connected = bus.connect(QString::fromLatin1(kPortalService), predicted,
                                       QString::fromLatin1(kRequestIface), QStringLiteral("Response"),
                                       this, SLOT(handleResponse(uint, QVariantMap)));
    if (!connected) {
        m_pendingPath.clear();
        emit failed(tr("Could not listen for the desktop file chooser."));
        return;
    }

    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), token);
    options.insert(QStringLiteral("accept_label"), acceptLabel);
    options.insert(QStringLiteral("modal"), true);
    options.insert(QStringLiteral("multiple"), false);
    if (directory) {
        options.insert(QStringLiteral("directory"), true);
        options.insert(QStringLiteral("current_folder"), portalPathBytes(startFolder(current)));
    } else {
        QString base = current;
        if (base.isEmpty() || !QFileInfo(base).isDir())
            base = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        if (base.isEmpty() || !QDir(base).exists())
            base = QDir::homePath();
        options.insert(QStringLiteral("current_folder"), portalPathBytes(base));
        options.insert(QStringLiteral("filters"), torrentFileFilters());
    }

    QDBusInterface portal(QString::fromLatin1(kPortalService), QString::fromLatin1(kPortalPath),
                          QString::fromLatin1(kFileChooserIface), bus);
    auto *watcher = new QDBusPendingCallWatcher(
        portal.asyncCall(QStringLiteral("OpenFile"), QString(), title, options), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, generation] {
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        watcher->deleteLater();
        if (generation != m_generation || m_pendingPath.isEmpty())
            return;
        if (reply.isError()) {
            disconnectPending();
            emit failed(tr("The desktop file chooser failed: %1").arg(reply.error().message()));
            return;
        }
        const QString actualPath = reply.value().path();
        if (!actualPath.isEmpty() && actualPath != m_pendingPath) {
            auto bus = QDBusConnection::sessionBus();
            bus.disconnect(QString::fromLatin1(kPortalService), m_pendingPath,
                           QString::fromLatin1(kRequestIface), QStringLiteral("Response"),
                           this, SLOT(handleResponse(uint, QVariantMap)));
            m_pendingPath = actualPath;
            bus.connect(QString::fromLatin1(kPortalService), m_pendingPath,
                        QString::fromLatin1(kRequestIface), QStringLiteral("Response"),
                        this, SLOT(handleResponse(uint, QVariantMap)));
        }
    });
}

void PortalDirectoryPicker::handleResponse(uint response, const QVariantMap &results) {
    disconnectPending();
    if (response != 0)
        return;
    const QStringList uris = results.value(QStringLiteral("uris")).toStringList();
    if (uris.isEmpty())
        return;
    if (m_pendingKind == PendingKind::TorrentFile)
        emit torrentFileChosen(QUrl(uris.first()));
    else
        emit folderChosen(QUrl(uris.first()));
    m_pendingKind = PendingKind::Folder;
}
