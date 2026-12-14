#include "backend.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLocalSocket>
#include <QNetworkReply>
#include <QPointer>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QUrl>
#include <QUuid>
#include <QVariant>
#include <QtMath>

#include <algorithm>

namespace {

QString configDirectory() {
    const QString override = qEnvironmentVariable("CASCADE_CONFIG_DIR");
    if (!override.isEmpty())
        return override;
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/cascade");
}

QString settingsPath() {
    return configDirectory() + QStringLiteral("/settings.json");
}

QString cleanFileName(QString name) {
    name.replace(QRegularExpression(QStringLiteral("[/\\\\\\x00-\\x1f]")), QStringLiteral("_"));
    return name.trimmed();
}

QString defaultDownloads() {
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (dir.isEmpty())
        dir = QDir::homePath() + QStringLiteral("/Downloads");
    QDir().mkpath(dir);
    return dir;
}

QVariantMap defaultCaptureSettings() {
    const QString extensions =
        QStringLiteral("3GP 7Z AAC ACE AIF APK ARJ ASF AVI BIN BZ2 EXE GZ GZIP IMG ISO LZH M4A M4V MKV MOV MP3 MP4 "
                       "MPA MPE MPEG MPG MSI MSU OGG OGV PDF PLJ PPS PPT QT R0* R1* RA RAR RM RMVB SEA SIT SITX TAR "
                       "TIF TIFF WAV WMA WMV Z ZIP DMG DEB RPM APPIMAGE FLAC OPUS WEBM ZST XZ");
    QVariantList extensionList;
    for (const QString &item : extensions.split(' '))
        extensionList << item;

    QVariantList mimeTypes;
    for (const QString &item :
         QStringList{QStringLiteral("video/"), QStringLiteral("audio/"),
                     QStringLiteral("application/octet-stream"), QStringLiteral("application/zip"),
                     QStringLiteral("application/x-zip-compressed"), QStringLiteral("application/x-7z-compressed"),
                     QStringLiteral("application/x-rar-compressed"), QStringLiteral("application/vnd.rar"),
                     QStringLiteral("application/x-tar"), QStringLiteral("application/gzip"),
                     QStringLiteral("application/x-gzip"), QStringLiteral("application/x-bzip2"),
                     QStringLiteral("application/x-xz"), QStringLiteral("application/zstd"),
                     QStringLiteral("application/x-msdownload"), QStringLiteral("application/x-msi"),
                     QStringLiteral("application/x-iso9660-image"), QStringLiteral("application/vnd.android.package-archive"),
                     QStringLiteral("application/vnd.debian.binary-package"), QStringLiteral("application/x-rpm")})
        mimeTypes << item;

    QVariantList videoSites;
    for (const QString &item :
         QStringList{QStringLiteral("youtube.com"), QStringLiteral("youtu.be"), QStringLiteral("vimeo.com"),
                     QStringLiteral("dailymotion.com"), QStringLiteral("twitch.tv"), QStringLiteral("x.com"),
                     QStringLiteral("twitter.com"), QStringLiteral("tiktok.com"), QStringLiteral("instagram.com"),
                     QStringLiteral("facebook.com"), QStringLiteral("reddit.com"), QStringLiteral("bilibili.com"),
                     QStringLiteral("soundcloud.com"), QStringLiteral("streamable.com"), QStringLiteral("rumble.com"),
                     QStringLiteral("vk.com"), QStringLiteral("nicovideo.jp"), QStringLiteral("bandcamp.com"),
                     QStringLiteral("ted.com"), QStringLiteral("odysee.com"), QStringLiteral("linkedin.com")})
        videoSites << item;

    QVariantMap capture;
    capture.insert(QStringLiteral("captureEnabled"), true);
    capture.insert(QStringLiteral("extensions"), extensionList);
    capture.insert(QStringLiteral("mimeTypes"), mimeTypes);
    capture.insert(QStringLiteral("minSize"), 0);
    capture.insert(QStringLiteral("excludedSites"), QVariantList{});
    capture.insert(QStringLiteral("bypassKey"), QStringLiteral("alt"));
    capture.insert(QStringLiteral("showVideoButton"), true);
    capture.insert(QStringLiteral("videoButtonStyle"), QStringLiteral("full"));
    capture.insert(QStringLiteral("videoSites"), videoSites);
    return capture;
}

QVariantMap defaultSettings() {
    QVariantMap settings;
    settings.insert(QStringLiteral("downloadDir"), defaultDownloads());
    settings.insert(QStringLiteral("connections"), 8);
    settings.insert(QStringLiteral("maxConcurrent"), 3);
    settings.insert(QStringLiteral("globalSpeedLimit"), 0);
    settings.insert(QStringLiteral("clipboardWatch"), false);
    settings.insert(QStringLiteral("autoResume"), true);
    settings.insert(QStringLiteral("askWhereToSave"), true);
    settings.insert(QStringLiteral("notifyOnComplete"), true);
    settings.insert(QStringLiteral("closeToTray"), true);
    settings.insert(QStringLiteral("scheduleEnabled"), false);
    settings.insert(QStringLiteral("scheduleStart"), QStringLiteral("22:00"));
    settings.insert(QStringLiteral("scheduleStop"), QStringLiteral("06:00"));
    settings.insert(QStringLiteral("themeMode"), QStringLiteral("omarchy"));
    settings.insert(QStringLiteral("organizeByCategory"), false);
    settings.insert(QStringLiteral("duplicateAction"), QStringLiteral("ask"));
    settings.insert(QStringLiteral("maxRetries"), 12);
    settings.insert(QStringLiteral("connectTimeout"), 25);
    settings.insert(QStringLiteral("proxyMode"), QStringLiteral("system"));
    settings.insert(QStringLiteral("proxyUrl"), QString());
    settings.insert(QStringLiteral("customUserAgent"), QString());
    settings.insert(QStringLiteral("videoQuality"), QStringLiteral("best"));
    settings.insert(QStringLiteral("videoContainer"), QStringLiteral("mp4"));
    settings.insert(QStringLiteral("audioFormat"), QStringLiteral("mp3"));
    settings.insert(QStringLiteral("embedSubtitles"), false);
    settings.insert(QStringLiteral("embedThumbnail"), false);
    settings.insert(QStringLiteral("embedMetadata"), true);
    settings.insert(QStringLiteral("capture"), defaultCaptureSettings());
    settings.insert(QStringLiteral("categoryFolders"), QVariantMap{});
    return settings;
}

QStringList chromiumBrowserDirs() {
    const QString configHome = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    QStringList dirs{
        QStringLiteral("google-chrome"),
        QStringLiteral("google-chrome-beta"),
        QStringLiteral("google-chrome-unstable"),
        QStringLiteral("chromium"),
        QStringLiteral("chromium-dev"),
        QStringLiteral("BraveSoftware/Brave-Browser"),
        QStringLiteral("BraveSoftware/Brave-Browser-Beta"),
        QStringLiteral("BraveSoftware/Brave-Browser-Nightly"),
        QStringLiteral("BraveSoftware/Brave-Origin"),
        QStringLiteral("BraveSoftware/Brave-Origin-Beta"),
        QStringLiteral("BraveSoftware/Brave-Origin-Nightly"),
        QStringLiteral("microsoft-edge"),
        QStringLiteral("microsoft-edge-beta"),
        QStringLiteral("microsoft-edge-dev"),
        QStringLiteral("vivaldi"),
        QStringLiteral("vivaldi-snapshot"),
        QStringLiteral("opera"),
        QStringLiteral("helium"),
        QStringLiteral("thorium"),
        QStringLiteral("ungoogled-chromium"),
    };

    // Also auto-discover any existing Chromium-family profile directory under ~/.config
    // (or ~/.config/BraveSoftware) that already holds a NativeMessagingHosts folder.
    const auto scanParent = [&](const QString &base, const QString &prefix) {
        QDir dir(base);
        if (!dir.exists())
            return;
        for (const QString &entry : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            if (QFileInfo::exists(dir.filePath(entry + QStringLiteral("/NativeMessagingHosts")))) {
                const QString rel = prefix.isEmpty() ? entry : (prefix + QStringLiteral("/") + entry);
                if (!dirs.contains(rel))
                    dirs << rel;
            }
        }
    };
    scanParent(configHome, {});
    scanParent(configHome + QStringLiteral("/BraveSoftware"), QStringLiteral("BraveSoftware"));
    return dirs;
}

QStringList firefoxHostDirs() {
    const QString home = QDir::homePath();
    QStringList dirs{home + QStringLiteral("/.mozilla/native-messaging-hosts")};
    for (const QString &fork : QStringList{QStringLiteral(".librewolf"), QStringLiteral(".zen"),
                                           QStringLiteral(".floorp"), QStringLiteral(".waterfox")}) {
        const QString base = home + QStringLiteral("/") + fork;
        if (QFileInfo::exists(base))
            dirs << base + QStringLiteral("/native-messaging-hosts");
    }
    return dirs;
}

QString hostOf(const QString &url) {
    return QUrl(url).host();
}

QString formatBytes(qint64 bytes) {
    if (bytes < 0)
        return QStringLiteral("—");
    static const char *units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        ++unit;
    }
    if (unit == 0)
        return QStringLiteral("%1 B").arg(bytes);
    return QStringLiteral("%1 %2").arg(QString::number(value, 'f', value >= 100 ? 0 : 1), units[unit]);
}

// file[001-010].zip and file{a-f}.zip style batches.
QStringList expandPattern(const QString &token) {
    static const QRegularExpression numeric(QStringLiteral("\\[(\\d+)-(\\d+)\\]"));
    static const QRegularExpression alpha(QStringLiteral("\\{([a-zA-Z])-([a-zA-Z])\\}"));
    QRegularExpressionMatch match = numeric.match(token);
    if (match.hasMatch()) {
        const qint64 from = match.captured(1).toLongLong();
        const qint64 to = match.captured(2).toLongLong();
        if (to < from || to - from > 5000)
            return {token};
        const int width = match.captured(1).size();
        QStringList out;
        for (qint64 i = from; i <= to; ++i) {
            QString value = QString::number(i);
            while (value.size() < width)
                value.prepend('0');
            out << token.left(match.capturedStart()) + value + token.mid(match.capturedEnd());
        }
        return out;
    }
    match = alpha.match(token);
    if (match.hasMatch()) {
        const QChar from = match.captured(1).at(0);
        const QChar to = match.captured(2).at(0);
        if (to < from || to.unicode() - from.unicode() > 100)
            return {token};
        QStringList out;
        for (int code = from.unicode(); code <= to.unicode(); ++code)
            out << token.left(match.capturedStart()) + QChar(code) + token.mid(match.capturedEnd());
        return out;
    }
    return {token};
}

} // namespace

Backend::Backend(QObject *parent) : QAbstractListModel(parent) {
    initialize();
}

Backend::~Backend() {

    m_quitting = true;
    if (m_db.isOpen())
        saveAll();
    m_ipc.stop();
    m_instance.close();
    if (m_engine && m_engineThread.isRunning()) {
        QMetaObject::invokeMethod(m_engine, &DownloadEngine::shutdown, Qt::BlockingQueuedConnection);
        m_engineThread.quit();
        m_engineThread.wait(6000);
    }
    delete m_engine;
    m_engine = nullptr;
    if (m_db.isOpen())
        m_db.close();
    m_db = QSqlDatabase();
    if (!m_dbConnection.isEmpty())
        QSqlDatabase::removeDatabase(m_dbConnection);
}

void Backend::initialize() {
    loadSettings();
    openDatabase();
    loadRecords();

    m_engine = new DownloadEngine;
    m_engine->moveToThread(&m_engineThread);
    connect(m_engine, &DownloadEngine::probed, this, [this](const QString &id, const QVariantMap &info) {
        Record *record = this->record(id);
        if (!record)
            return;
        if (!info.value(QStringLiteral("fileName")).toString().isEmpty())
            record->fileName = info.value(QStringLiteral("fileName")).toString();
        record->partPath = info.value(QStringLiteral("partPath")).toString();
        record->size = info.value(QStringLiteral("size")).toLongLong();
        record->resumable = info.value(QStringLiteral("resumable")).toBool();
        record->etag = info.value(QStringLiteral("etag")).toString();
        record->lastModified = info.value(QStringLiteral("lastModified")).toString();
        record->contentType = info.value(QStringLiteral("contentType")).toString();
        const QString dir = info.value(QStringLiteral("saveDir")).toString();
        if (!dir.isEmpty())
            record->saveDir = dir;
        saveRecord(*record, false);
        emitRow(id, {FileNameRole, SizeRole, SaveDirRole, ResumableRole});
        if (id == m_selected)
            updateDetail();
    });
    connect(m_engine, &DownloadEngine::progress, this,
            [this](const QString &id, qint64 received, qint64 total, double speed, int active, qint64 eta) {
                Record *record = this->record(id);
                if (!record)
                    return;
                if (total > 0)
                    record->size = total;
                record->received = received;
                record->speed = speed;
                record->activeConnections = active;
                record->eta = eta;
                if (record->status == QStringLiteral("downloading")) {
                    record->speedHistory.append(speed);
                    while (record->speedHistory.size() > 80)
                        record->speedHistory.removeFirst();
                }
                emitRow(id, {ReceivedRole, SizeRole, ProgressRole, SpeedRole, EtaRole, ActiveConnectionsRole});
                emit speedChanged();
                if (id == m_selected)
                    updateDetail();
            });
    connect(m_engine, &DownloadEngine::stateChanged, this,
            [this](const QString &id, const QString &state, const QString &message) {
                Record *record = this->record(id);
                if (!record)
                    return;
                const QString previous = record->status;
                record->status = state;
                if (!message.isEmpty())
                    record->error = message;
                if (state == QStringLiteral("downloading") || state == QStringLiteral("probing"))
                    record->error.clear();
                if (state != previous)
                    refreshVisible();
                emitRow(id, {StatusRole, ErrorRole, PausedRole});
                emit countsChanged();
                if (id == m_selected)
                    updateDetail();
            });
    connect(m_engine, &DownloadEngine::checkpoint, this,
            [this](const QString &id, const QJsonArray &segments, qint64 received, qint64 total, bool resumable) {
                Record *record = this->record(id);
                if (!record)
                    return;
                record->segments = segments;
                record->received = received;
                if (total > 0)
                    record->size = total;
                record->resumable = resumable;
                if (!m_quitting)
                    saveRecord(*record, false);
            });
    connect(m_engine, &DownloadEngine::segments, this,
            [this](const QString &id, const QVariantList &segments, int active) {
                if (id != m_selected)
                    return;
                Record *record = this->record(id);
                if (!record)
                    return;
                record->activeConnections = active;
                m_liveSegments.insert(id, segments);
                m_detail.insert(QStringLiteral("segments"), segments);
                m_detail.insert(QStringLiteral("activeConnections"), active);
                emit detailChanged();
            });
    connect(m_engine, &DownloadEngine::completed, this,
            [this](const QString &id, const QString &path, qint64 size) {
                Record *record = this->record(id);
                if (!record)
                    return;
                record->status = QStringLiteral("completed");
                m_schedulePaused.remove(id);
                record->fileName = QFileInfo(path).fileName();
                record->saveDir = QFileInfo(path).absolutePath();
                record->partPath.clear();
                record->size = size;
                record->received = size;
                record->speed = 0;
                record->activeConnections = 0;
                record->eta = 0;
                record->segments = QJsonArray();
                m_liveSegments.remove(id);
                record->finishedAt = QDateTime::currentMSecsSinceEpoch();
                record->error.clear();
                saveRecord(*record, false);
                refreshVisible();
                emitRow(id, {FileNameRole, StatusRole, SizeRole, ReceivedRole, ProgressRole,
                             SpeedRole, EtaRole, SavePathRole, SaveDirRole, FinishedRole});
                emit countsChanged();
                if (id == m_selected)
                    updateDetail();
                if (m_settings.value(QStringLiteral("notifyOnComplete"), true).toBool()) {
                    const QString msg = tr("%1 finished").arg(record->fileName);
                    notify(msg, QStringLiteral("success"));
                    sendDesktopNotification(QStringLiteral("Cascade"), msg);
                }
                pumpQueue();
            });
    connect(m_engine, &DownloadEngine::failed, this,
            [this](const QString &id, const QString &error) {
                Record *record = this->record(id);
                if (!record)
                    return;
                record->status = QStringLiteral("failed");
                record->error = error;
                record->speed = 0;
                record->activeConnections = 0;
                m_liveSegments.remove(id);
                saveRecord(*record, false);
                refreshVisible();
                emitRow(id, {StatusRole, ErrorRole, SpeedRole, ActiveConnectionsRole});
                emit countsChanged();
                if (id == m_selected)
                    updateDetail();
                notify(error, QStringLiteral("error"));
                pumpQueue();
            });
    m_engineThread.start();
    QMetaObject::invokeMethod(m_engine, &DownloadEngine::start, Qt::QueuedConnection);
    // A limit saved from an earlier run has to reach the fresh engine too, not
    // only the next time the setting is edited.
    const qint64 savedLimit = m_settings.value(QStringLiteral("globalSpeedLimit")).toLongLong();
    QMetaObject::invokeMethod(m_engine, [engine = m_engine, savedLimit] { engine->setGlobalSpeedLimit(savedLimit); },
                              Qt::QueuedConnection);

    connect(&m_picker, &PortalDirectoryPicker::folderChosen, this,
            [this](const QUrl &url) { emit folderChosen(url); });
    connect(&m_picker, &PortalDirectoryPicker::failed, this,
            [this](const QString &message) { emit folderChoiceFailed(message); });

    m_ipc.setHandler([this](const QJsonObject &message, IpcServer::Reply reply) {
        handleIpc(message, std::move(reply));
    });
    m_ipc.start();

    // A second launch asks the running window to come forward instead of
    // starting a second copy that would fight over the database and port.
    if (m_instance.listen(QStringLiteral("cascade"))) {
        connect(&m_instance, &QLocalServer::newConnection, this, [this] {
            while (QLocalSocket *socket = m_instance.nextPendingConnection()) {
                connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
                    const QByteArray command = socket->readAll().trimmed();
                    if (command == "show" || command.isEmpty())
                        emit showRequested();
                    socket->disconnectFromServer();
                    socket->deleteLater();
                });
                connect(socket, &QLocalSocket::disconnected, socket, &QLocalSocket::deleteLater);
            }
        });
    }

    m_net = new QNetworkAccessManager(this);
    m_resolver = new LinkResolver(m_net, this);
    connect(m_resolver, &LinkResolver::progress, this, &Backend::grabProgress);
    connect(m_resolver, &LinkResolver::finished, this,
            [this](const QVariantList &items, const QString &packageName, const QString &provider) {
                m_grabActive = false;
                emit grabbingChanged();
                emit grabFinished(items, packageName, provider);
            });
    connect(m_resolver, &LinkResolver::failed, this, [this](const QString &message) {
        m_grabActive = false;
        emit grabbingChanged();
        emit grabFailed(message);
    });

    m_browserTimer.setInterval(30000);
    connect(&m_browserTimer, &QTimer::timeout, this, [this] {
        if (m_browserConnected && QDateTime::currentMSecsSinceEpoch() - m_lastHello > 150000) {
            m_browserConnected = false;
            emit browserChanged();
        }
    });
    m_browserTimer.start();

    m_scheduleTimer.setInterval(30000);
    connect(&m_scheduleTimer, &QTimer::timeout, this, &Backend::applySchedule);
    m_scheduleTimer.start();

    if (QGuiApplication::clipboard()) {
        m_clipboardTimer.setSingleShot(true);
        m_clipboardTimer.setInterval(350);
        connect(&m_clipboardTimer, &QTimer::timeout, this, [this] {
            if (!m_settings.value(QStringLiteral("clipboardWatch")).toBool())
                return;
            const QString text = QGuiApplication::clipboard()->text().trimmed();
            if (text.isEmpty() || text.contains('\n') || text == m_lastClipboard)
                return;
            const QUrl url(text);
            if (!url.isValid() || !(url.scheme() == QStringLiteral("http") || url.scheme() == QStringLiteral("https")))
                return;
            const QString path = url.path().toLower();
            static const QRegularExpression downloadable(
                QStringLiteral("\\.(zip|rar|7z|tar|gz|xz|zst|iso|img|mp4|mkv|webm|mp3|flac|opus|m4a|pdf|apk|deb|rpm|"
                               "appimage|exe|msi|dmg|epub|docx?|xlsx?|pptx?)$"));
            if (!downloadable.match(path).hasMatch() && !text.contains(QStringLiteral("/download")))
                return;
            m_lastClipboard = text;
            QVariantMap fields;
            fields.insert(QStringLiteral("url"), text);
            fields.insert(QStringLiteral("source"), QStringLiteral("clipboard"));
            addDownload(fields);
            notify(tr("Added a link from the clipboard"), QStringLiteral("info"));
        });
        connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this,
                [this] { m_clipboardTimer.start(); });
    }

    // Interrupted downloads come back as paused; pick them up again unless the
    // user turned that off.
    const bool autoResume = m_settings.value(QStringLiteral("autoResume")).toBool();
    for (auto it = m_records.begin(); it != m_records.end(); ++it) {
        if (it->status == QStringLiteral("downloading") || it->status == QStringLiteral("probing")) {
            it->status = QStringLiteral("paused");
            it->error = tr("Interrupted");
            if (autoResume)
                it->status = QStringLiteral("queued");
            saveRecord(*it, false);
        }
    }
    refreshVisible();
    emit countsChanged();
    pumpQueue();
    applySchedule();

    // `CASCADE_DEMO=1` fills the window with believable rows for screenshots
    // and visual checks. Nothing is written to the database.
    if (qEnvironmentVariableIsSet("CASCADE_DEMO")) {
        m_settings.insert(QStringLiteral("downloadDir"), QStringLiteral("/home/you/Downloads"));
        const auto demo = [this](const QString &id, const QString &name, const QString &host,
                                 qint64 size, qint64 received, const QString &status,
                                 const QString &category, const QString &error, double speed) {
            Record record;
            record.id = id;
            record.url = QStringLiteral("https://") + host + QStringLiteral("/") + name;
            record.fileName = name;
            record.saveDir = downloadDir();
            record.category = category;
            record.kind = category == QStringLiteral("Video") ? QStringLiteral("video") : QStringLiteral("http");
            record.status = status;
            record.size = size;
            record.received = received;
            record.speed = speed;
            record.error = error;
            record.addedAt = QDateTime::currentMSecsSinceEpoch() - 1000 * 60 * 17;
            record.finishedAt = status == QStringLiteral("completed") ? QDateTime::currentMSecsSinceEpoch() - 1000 * 60 * 2 : 0;
            record.connections = 8;
            record.activeConnections = status == QStringLiteral("downloading") ? 8 : 0;
            record.eta = speed > 0 ? static_cast<qint64>((size - received) / speed) : -1;
            if (status == QStringLiteral("downloading")) {
                const qint64 part = qMax<qint64>(1, received / 8);
                for (int i = 0; i < 8; ++i) {
                    const qint64 start = size / 8 * i;
                    const qint64 end = i == 7 ? size : size / 8 * (i + 1);
                    QJsonObject segment;
                    segment.insert(QStringLiteral("s"), static_cast<double>(start));
                    segment.insert(QStringLiteral("p"), static_cast<double>(qMin(end, start + part)));
                    segment.insert(QStringLiteral("e"), static_cast<double>(end));
                    segment.insert(QStringLiteral("d"), false);
                    record.segments.append(segment);
                }
                for (int i = 0; i < 60; ++i)
                    record.speedHistory.append(speed * (0.65 + 0.35 * qSin(i / 6.0)));
            }
            m_records.insert(id, record);
            m_order.append(id);
        };
        demo(QStringLiteral("demo-video"), QStringLiteral("Blender Open Movie - Sprite Fright.mp4"),
             QStringLiteral("download.blender.org"), 734003200, 452984832, QStringLiteral("downloading"),
             QStringLiteral("Video"), {}, 12.4 * 1024 * 1024);
        demo(QStringLiteral("demo-archive"), QStringLiteral("godot-4.4-stable.tar.xz"),
             QStringLiteral("github.com"), 108527616, 108527616, QStringLiteral("completed"),
             QStringLiteral("Archives"), {}, 0);
        demo(QStringLiteral("demo-doc"), QStringLiteral("Qt 6 Quick reference.pdf"),
             QStringLiteral("doc.qt.io"), 24117248, 9185525, QStringLiteral("paused"),
             QStringLiteral("Documents"), {}, 0);
        demo(QStringLiteral("demo-audio"), QStringLiteral("Nils Frahm - Says.mp3"),
             QStringLiteral("cdn.soundcloud.com"), 12582912, 5033164, QStringLiteral("failed"),
             QStringLiteral("Audio"), tr("The server closed the connection."), 0);
        m_selected = QStringLiteral("demo-video");
        refreshVisible();
        updateDetail();
        emit selectionChanged();
        emit countsChanged();
    }
}

// ---------------------------------------------------------------------------
// Settings and storage.

void Backend::loadSettings() {
    QVariantMap loaded = defaultSettings();
    QFile file(settingsPath());
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
        for (auto it = object.begin(); it != object.end(); ++it)
            loaded.insert(it.key(), it.value().toVariant());
    }
    // Merge capture defaults, so a new key reaches an older settings file.
    QVariantMap capture = defaultCaptureSettings();
    const QVariantMap saved = loaded.value(QStringLiteral("capture")).toMap();
    for (auto it = saved.begin(); it != saved.end(); ++it)
        capture.insert(it.key(), it.value());
    loaded.insert(QStringLiteral("capture"), capture);
    const QString configuredDir = loaded.value(QStringLiteral("downloadDir")).toString();
    if (configuredDir.isEmpty() || configuredDir == QStringLiteral("/home/you/Downloads"))
        loaded.insert(QStringLiteral("downloadDir"), defaultDownloads());
    m_settings = loaded;
}

void Backend::saveSettings() {
    if (qEnvironmentVariableIsSet("CASCADE_DEMO"))
        return;
    QDir().mkpath(configDirectory());
    QSaveFile file(settingsPath());
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(QJsonObject::fromVariantMap(m_settings))
                   .toJson(QJsonDocument::Indented));
    file.commit();
}

void Backend::openDatabase() {
    QDir().mkpath(IpcServer::dataDirectory());
    m_dbConnection = QStringLiteral("cascade-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_dbConnection);
    m_db.setDatabaseName(IpcServer::dataDirectory() + QStringLiteral("/cascade.db"));
    if (!m_db.open()) {
        qWarning("cascade: cannot open the history database: %s", qPrintable(m_db.lastError().text()));
        return;
    }
    QSqlQuery query(m_db);
    query.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
    query.exec(QStringLiteral("PRAGMA synchronous=NORMAL"));
    query.exec(QStringLiteral(
        "CREATE TABLE IF NOT EXISTS downloads ("
        "id TEXT PRIMARY KEY, url TEXT, final_url TEXT, file_name TEXT, save_dir TEXT, part_path TEXT,"
        "size INTEGER, received INTEGER, status TEXT, kind TEXT, category TEXT, error TEXT,"
        "connections INTEGER, speed_limit INTEGER, resumable INTEGER, etag TEXT, last_modified TEXT,"
        "segments TEXT, request TEXT, added_at INTEGER, finished_at INTEGER, position INTEGER)"));
}

void Backend::loadRecords() {
    if (!m_db.isOpen())
        return;
    QSqlQuery query(m_db);
    if (!query.exec(QStringLiteral("SELECT * FROM downloads ORDER BY added_at DESC")))
        return;
    while (query.next()) {
        Record record;
        record.id = query.value(QStringLiteral("id")).toString();
        record.url = query.value(QStringLiteral("url")).toString();
        record.finalUrl = query.value(QStringLiteral("final_url")).toString();
        record.fileName = query.value(QStringLiteral("file_name")).toString();
        record.saveDir = query.value(QStringLiteral("save_dir")).toString();
        record.partPath = query.value(QStringLiteral("part_path")).toString();
        record.size = query.value(QStringLiteral("size")).toLongLong();
        record.received = query.value(QStringLiteral("received")).toLongLong();
        record.status = query.value(QStringLiteral("status")).toString();
        record.kind = query.value(QStringLiteral("kind")).toString();
        record.category = query.value(QStringLiteral("category")).toString();
        record.error = query.value(QStringLiteral("error")).toString();
        record.connections = query.value(QStringLiteral("connections")).toInt();
        record.speedLimit = query.value(QStringLiteral("speed_limit")).toLongLong();
        record.resumable = query.value(QStringLiteral("resumable")).toBool();
        record.etag = query.value(QStringLiteral("etag")).toString();
        record.lastModified = query.value(QStringLiteral("last_modified")).toString();
        record.addedAt = query.value(QStringLiteral("added_at")).toLongLong();
        record.finishedAt = query.value(QStringLiteral("finished_at")).toLongLong();
        record.position = query.value(QStringLiteral("position")).toInt();
        const QJsonArray segments = QJsonDocument::fromJson(query.value(QStringLiteral("segments")).toByteArray()).array();
        record.segments = segments;
        const QJsonObject request = QJsonDocument::fromJson(query.value(QStringLiteral("request")).toByteArray()).object();
        const DownloadSpec spec = specFromJson(request);
        record.referrer = spec.referrer;
        record.userAgent = spec.userAgent;
        record.cookies = spec.cookies;
        record.finalUrlCookies = spec.finalUrlCookies;
        record.headers = spec.headers;
        record.videoFormat = spec.videoFormat;
        record.videoTitle = spec.videoTitle;
        record.audioOnly = spec.audioOnly;
        if (record.connections <= 0)
            record.connections = qBound(1, m_settings.value(QStringLiteral("connections")).toInt(), 16);
        if (record.category.isEmpty())
            record.category = categoryFor(record.fileName);
        if (record.status.isEmpty())
            record.status = QStringLiteral("paused");
        m_records.insert(record.id, record);
        m_order.append(record.id);
    }
}

void Backend::saveRecord(const Record &record, bool insert) {
    if (!m_db.isOpen())
        return;
    QSqlQuery query(m_db);
    const QByteArray segments = QJsonDocument(record.segments).toJson(QJsonDocument::Compact);
    const QByteArray request = QJsonDocument(specJson(record)).toJson(QJsonDocument::Compact);
    if (insert) {
        query.prepare(QStringLiteral(
            "INSERT OR REPLACE INTO downloads (id, url, final_url, file_name, save_dir, part_path, size, received,"
            "status, kind, category, error, connections, speed_limit, resumable, etag, last_modified, segments,"
            "request, added_at, finished_at, position) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
    } else {
        query.prepare(QStringLiteral(
            "UPDATE downloads SET url=?, final_url=?, file_name=?, save_dir=?, part_path=?, size=?, received=?,"
            "status=?, kind=?, category=?, error=?, connections=?, speed_limit=?, resumable=?, etag=?,"
            "last_modified=?, segments=?, request=?, added_at=?, finished_at=?, position=? WHERE id=?"));
    }
    const QVariantList values{
        record.url, record.finalUrl, record.fileName, record.saveDir, record.partPath,
        record.size, record.received, record.status, record.kind, record.category,
        record.error, record.connections, record.speedLimit, record.resumable,
        record.etag, record.lastModified, QString::fromUtf8(segments), QString::fromUtf8(request),
        record.addedAt, record.finishedAt, record.position};
    if (insert) {
        query.addBindValue(record.id);
        for (const QVariant &value : values)
            query.addBindValue(value);
    } else {
        for (const QVariant &value : values)
            query.addBindValue(value);
        query.addBindValue(record.id);
    }
    if (!query.exec())
        qWarning("cascade: could not save %s: %s", qPrintable(record.id), qPrintable(query.lastError().text()));
}

void Backend::deleteRecord(const QString &id) {
    if (!m_db.isOpen())
        return;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("DELETE FROM downloads WHERE id=?"));
    query.addBindValue(id);
    query.exec();
}

QString Backend::categoryFor(const QString &fileName, const QString &mime) const {
    const QString suffix = QFileInfo(fileName).suffix().toLower();
    const QString type = mime.toLower();
    if (type.startsWith(QStringLiteral("video/")) || QStringList{"mp4", "mkv", "webm", "avi", "mov", "m4v", "mpg", "mpeg", "ts"}.contains(suffix))
        return QStringLiteral("Video");
    if (type.startsWith(QStringLiteral("audio/")) || QStringList{"mp3", "flac", "opus", "m4a", "wav", "ogg"}.contains(suffix))
        return QStringLiteral("Audio");
    if (QStringList{"zip", "rar", "7z", "tar", "gz", "xz", "zst", "bz2", "iso", "img", "dmg"}.contains(suffix))
        return QStringLiteral("Archives");
    if (QStringList{"exe", "msi", "apk", "deb", "rpm", "appimage", "pkg"}.contains(suffix))
        return QStringLiteral("Programs");
    if (QStringList{"pdf", "epub", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "txt", "md"}.contains(suffix))
        return QStringLiteral("Documents");
    if (QStringList{"png", "jpg", "jpeg", "gif", "webp", "svg", "tif", "tiff", "bmp"}.contains(suffix))
        return QStringLiteral("Images");
    return QStringLiteral("Other");
}

QString Backend::folderFor(const QString &category) const {
    const QVariantMap folders = m_settings.value(QStringLiteral("categoryFolders")).toMap();
    const QString folder = folders.value(category).toString();
    if (!folder.isEmpty())
        return folder;
    const QString base = m_settings.value(QStringLiteral("downloadDir")).toString();
    if (m_settings.value(QStringLiteral("organizeByCategory"), false).toBool()
        && !category.isEmpty() && category != QStringLiteral("Other")) {
        return QDir(base).filePath(category);
    }
    return base;
}

bool Backend::ytDlpAvailable() const {
    return !QStandardPaths::findExecutable(QStringLiteral("yt-dlp")).isEmpty();
}

bool Backend::ffmpegAvailable() const {
    return !QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty();
}

QString Backend::downloadDir() const {
    return m_settings.value(QStringLiteral("downloadDir")).toString();
}

void Backend::setFolder(const QString &folder) {
    if (m_folder == folder)
        return;
    m_folder = folder;
    emit settingsChanged();
}

// ---------------------------------------------------------------------------
// Model.

int Backend::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_visible.size();
}

QVariant Backend::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_visible.size())
        return {};
    const Record *record = this->record(m_visible.at(index.row()));
    if (!record)
        return {};
    const qint64 pathSize = record->size;
    switch (role) {
    case IdRole:
        return record->id;
    case FileNameRole:
        return record->fileName;
    case UrlRole:
        return record->url;
    case HostRole:
        return hostOf(record->finalUrl.isEmpty() ? record->url : record->finalUrl);
    case StatusRole:
        return record->status;
    case SizeRole:
        return pathSize;
    case ReceivedRole:
        return record->received;
    case ProgressRole:
        return pathSize > 0 ? qBound(0.0, static_cast<double>(record->received) / pathSize, 1.0) : -1.0;
    case SpeedRole:
        return record->speed;
    case EtaRole:
        return record->eta;
    case CategoryRole:
        return record->category;
    case KindRole:
        return record->kind;
    case ErrorRole:
        return record->error;
    case SavePathRole:
        return QDir(record->saveDir).filePath(record->fileName);
    case SaveDirRole:
        return record->saveDir;
    case ConnectionsRole:
        return record->connections;
    case ActiveConnectionsRole:
        return record->activeConnections;
    case AddedRole:
        return record->addedAt;
    case FinishedRole:
        return record->finishedAt;
    case ResumableRole:
        return record->resumable;
    case PausedRole:
        return record->status == QStringLiteral("paused");
    default:
        return {};
    }
}

QHash<int, QByteArray> Backend::roleNames() const {
    return {{IdRole, "downloadId"},
            {FileNameRole, "fileName"},
            {UrlRole, "url"},
            {HostRole, "host"},
            {StatusRole, "status"},
            {SizeRole, "size"},
            {ReceivedRole, "received"},
            {ProgressRole, "progress"},
            {SpeedRole, "speed"},
            {EtaRole, "eta"},
            {CategoryRole, "category"},
            {KindRole, "kind"},
            {ErrorRole, "error"},
            {SavePathRole, "savePath"},
            {SaveDirRole, "saveDir"},
            {ConnectionsRole, "connections"},
            {ActiveConnectionsRole, "activeConnections"},
            {AddedRole, "added"},
            {FinishedRole, "finished"},
            {ResumableRole, "resumable"},
            {PausedRole, "paused"}};
}

void Backend::refreshVisible() {
    QList<QString> next;
    next.reserve(m_order.size());
    const QString search = m_search.trimmed().toLower();
    for (const QString &id : m_order) {
        const Record *record = this->record(id);
        if (!record)
            continue;
        if (m_filter == QStringLiteral("active")
            && !(record->status == QStringLiteral("downloading") || record->status == QStringLiteral("probing")
                 || record->status == QStringLiteral("paused")))
            continue;
        if (m_filter == QStringLiteral("queued") && record->status != QStringLiteral("queued"))
            continue;
        if (m_filter == QStringLiteral("completed") && record->status != QStringLiteral("completed"))
            continue;
        if (m_filter == QStringLiteral("failed") && record->status != QStringLiteral("failed"))
            continue;
        if (m_category != QStringLiteral("all") && record->category != m_category)
            continue;
        if (!search.isEmpty() && !record->fileName.toLower().contains(search)
            && !record->url.toLower().contains(search))
            continue;
        next.append(id);
    }
    if (next == m_visible) {
        emit countsChanged();
        return;
    }
    beginResetModel();
    m_visible = std::move(next);
    endResetModel();
    emit countsChanged();
}

void Backend::emitRow(const QString &id, const QVector<int> &roles) {
    const int row = m_visible.indexOf(id);
    if (row < 0)
        return;
    emit dataChanged(index(row), index(row), roles);
}

int Backend::activeCount() const {
    int count = 0;
    for (const Record &record : m_records)
        if (record.status == QStringLiteral("downloading") || record.status == QStringLiteral("probing"))
            ++count;
    return count;
}

int Backend::queuedCount() const {
    int count = 0;
    for (const Record &record : m_records)
        if (record.status == QStringLiteral("queued"))
            ++count;
    return count;
}

int Backend::completedCount() const {
    int count = 0;
    for (const Record &record : m_records)
        if (record.status == QStringLiteral("completed"))
            ++count;
    return count;
}

int Backend::failedCount() const {
    int count = 0;
    for (const Record &record : m_records)
        if (record.status == QStringLiteral("failed"))
            ++count;
    return count;
}

int Backend::pausedCount() const {
    int count = 0;
    for (const Record &record : m_records)
        if (record.status == QStringLiteral("paused"))
            ++count;
    return count;
}

QVariantMap Backend::categoryCounts() const {
    QVariantMap counts;
    for (const Record &record : m_records) {
        const QString cat = record.category.isEmpty() ? QStringLiteral("Other") : record.category;
        counts.insert(cat, counts.value(cat, 0).toInt() + 1);
    }
    return counts;
}

QString Backend::themeMode() const {
    const QString mode = m_settings.value(QStringLiteral("themeMode"), QStringLiteral("omarchy")).toString();
    return mode == QStringLiteral("cascade") ? QStringLiteral("cascade") : QStringLiteral("omarchy");
}

void Backend::setThemeMode(const QString &mode) {
    const QString norm = mode == QStringLiteral("cascade") ? QStringLiteral("cascade") : QStringLiteral("omarchy");
    if (themeMode() == norm)
        return;
    setSetting(QStringLiteral("themeMode"), norm);
}

qint64 Backend::totalSpeed() const {
    double total = 0;
    for (const Record &record : m_records)
        if (record.status == QStringLiteral("downloading"))
            total += record.speed;
    return static_cast<qint64>(total);
}

bool Backend::isActive(const Record &record) const {
    return record.status == QStringLiteral("downloading") || record.status == QStringLiteral("probing");
}

Backend::Record *Backend::record(const QString &id) {
    auto it = m_records.find(id);
    return it == m_records.end() ? nullptr : &it.value();
}

const Backend::Record *Backend::record(const QString &id) const {
    auto it = m_records.constFind(id);
    return it == m_records.constEnd() ? nullptr : &it.value();
}

void Backend::markState(Record &record, const QString &status, const QString &error) {
    const bool wasVisible = m_visible.contains(record.id);
    record.status = status;
    if (!error.isEmpty())
        record.error = error;
    saveRecord(record, false);
    if (wasVisible != (status != QStringLiteral("hidden")))
        refreshVisible();
    emitRow(record.id, {StatusRole, ErrorRole, PausedRole});
    emit countsChanged();
}

void Backend::updateDetail() {
    const Record *record = this->record(m_selected);
    if (!record) {
        if (!m_detail.isEmpty()) {
            m_detail.clear();
            emit detailChanged();
        }
        return;
    }
    QVariantMap detail;
    detail.insert(QStringLiteral("id"), record->id);
    detail.insert(QStringLiteral("fileName"), record->fileName);
    detail.insert(QStringLiteral("url"), record->url);
    detail.insert(QStringLiteral("host"), hostOf(record->finalUrl.isEmpty() ? record->url : record->finalUrl));
    detail.insert(QStringLiteral("status"), record->status);
    detail.insert(QStringLiteral("size"), record->size);
    detail.insert(QStringLiteral("received"), record->received);
    detail.insert(QStringLiteral("speed"), record->speed);
    detail.insert(QStringLiteral("eta"), record->eta);
    detail.insert(QStringLiteral("progress"), record->size > 0
                                               ? qBound(0.0, static_cast<double>(record->received) / record->size, 1.0)
                                               : -1.0);
    detail.insert(QStringLiteral("savePath"), QDir(record->saveDir).filePath(record->fileName));
    detail.insert(QStringLiteral("saveDir"), record->saveDir);
    detail.insert(QStringLiteral("category"), record->category);
    detail.insert(QStringLiteral("kind"), record->kind);
    detail.insert(QStringLiteral("error"), record->error);
    detail.insert(QStringLiteral("connections"), record->connections);
    detail.insert(QStringLiteral("activeConnections"), record->activeConnections);
    detail.insert(QStringLiteral("speedLimit"), record->speedLimit);
    detail.insert(QStringLiteral("added"), record->addedAt);
    detail.insert(QStringLiteral("finished"), record->finishedAt);
    detail.insert(QStringLiteral("resumable"), record->resumable);
    QVariantList speeds;
    for (double speed : record->speedHistory)
        speeds << speed;
    detail.insert(QStringLiteral("speedHistory"), speeds);
    QVariantList segments;
    const QVariantList live = m_liveSegments.value(record->id);
    if (!live.isEmpty()) {
        segments = live;
    } else {
        for (const QJsonValue &value : record->segments) {
            const QJsonObject object = value.toObject();
            const qint64 start = static_cast<qint64>(object.value(QStringLiteral("s")).toDouble());
            const qint64 pos = static_cast<qint64>(object.value(QStringLiteral("p")).toDouble());
            qint64 end = static_cast<qint64>(object.value(QStringLiteral("e")).toDouble(-1));
            const bool done = object.value(QStringLiteral("d")).toBool();
            if (end < 0)
                end = record->size;
            QVariantMap segment;
            segment.insert(QStringLiteral("start"), start);
            segment.insert(QStringLiteral("pos"), pos);
            segment.insert(QStringLiteral("end"), end);
            segment.insert(QStringLiteral("done"), done);
            segment.insert(QStringLiteral("progress"), end > start
                                                           ? qBound(0.0, static_cast<double>(pos - start) / (end - start), 1.0)
                                                           : 1.0);
            segments << segment;
        }
    }
    detail.insert(QStringLiteral("segments"), segments);
    m_detail = detail;
    emit detailChanged();
}

// ---------------------------------------------------------------------------
// Actions.

QString Backend::addDownload(const QVariantMap &fields) {
    const QString url = fields.value(QStringLiteral("url")).toString().trimmed();
    const QUrl parsed(url);
    if (!parsed.isValid() || parsed.scheme().isEmpty()
        || !(parsed.scheme() == QStringLiteral("http") || parsed.scheme() == QStringLiteral("https")
             || parsed.scheme() == QStringLiteral("ftp") || parsed.scheme() == QStringLiteral("ftps"))) {
        notify(tr("That is not a downloadable link."), QStringLiteral("error"));
        return {};
    }
    QString fileName = cleanFileName(fields.value(QStringLiteral("fileName")).toString());
    if (fileName.isEmpty())
        fileName = cleanFileName(fields.value(QStringLiteral("filename")).toString());
    if (fileName.isEmpty())
        fileName = cleanFileName(QUrl(url).fileName());
    const QString mime = fields.value(QStringLiteral("mime")).toString();
    QString category = fields.value(QStringLiteral("category")).toString();
    if (category.isEmpty())
        category = categoryFor(fileName, mime);
    if (category == QStringLiteral("Auto"))
        category = categoryFor(fileName, mime);

    QString saveDir = fields.value(QStringLiteral("saveDir")).toString();
    const QString baseDownloadDir = m_settings.value(QStringLiteral("downloadDir")).toString();
    if (saveDir.isEmpty() || QDir::cleanPath(saveDir) == QDir::cleanPath(baseDownloadDir))
        saveDir = folderFor(category);
    QDir().mkpath(saveDir);

    const QString resolution = fields.value(QStringLiteral("duplicateResolution")).toString();
    const QString source = fields.value(QStringLiteral("source")).toString();
    const QString duplicateMode = m_settings.value(QStringLiteral("duplicateAction"), QStringLiteral("ask")).toString();
    if (resolution.isEmpty() && source != QStringLiteral("batch") && duplicateMode == QStringLiteral("ask")) {
        const QString cleanSaveDir = QDir::cleanPath(saveDir);
        const Record *matched = nullptr;
        for (const QString &existingId : m_order) {
            const Record *rec = this->record(existingId);
            if (!rec)
                continue;
            const bool sameUrl = (rec->url == url || (!rec->finalUrl.isEmpty() && rec->finalUrl == url));
            const bool samePath = !fileName.isEmpty()
                                  && QDir::cleanPath(rec->saveDir) == cleanSaveDir
                                  && rec->fileName == fileName;
            if (sameUrl || samePath) {
                matched = rec;
                break;
            }
        }

        const QString effectiveName = !fileName.isEmpty()
                                          ? fileName
                                          : (matched && !matched->fileName.isEmpty() ? matched->fileName : QString());
        QString existingPath;
        bool onDisk = false;
        if (!effectiveName.isEmpty()) {
            const QString candidate = QDir(saveDir).filePath(effectiveName);
            if (QFileInfo::exists(candidate) || QFileInfo::exists(candidate + QStringLiteral(".cascadepart"))) {
                onDisk = true;
                existingPath = candidate;
            }
        }
        if (matched && !matched->fileName.isEmpty()) {
            const QString matchedPath = QDir(matched->saveDir).filePath(matched->fileName);
            if (QFileInfo::exists(matchedPath)
                || (!matched->partPath.isEmpty() && QFileInfo::exists(matched->partPath))) {
                onDisk = true;
                if (existingPath.isEmpty())
                    existingPath = matchedPath;
            }
        }

        if (matched || onDisk) {
            QVariantMap pending = fields;
            pending.insert(QStringLiteral("url"), url);
            pending.insert(QStringLiteral("saveDir"), saveDir);
            if (!effectiveName.isEmpty())
                pending.insert(QStringLiteral("fileName"), effectiveName);

            const QString displayName = effectiveName.isEmpty() ? hostOf(url) : effectiveName;
            const QString fallbackPath = !existingPath.isEmpty()
                                             ? existingPath
                                             : (!effectiveName.isEmpty() ? QDir(saveDir).filePath(effectiveName) : saveDir);
            qint64 existingSize = -1;
            if (!existingPath.isEmpty() && QFileInfo::exists(existingPath))
                existingSize = QFileInfo(existingPath).size();
            else if (matched)
                existingSize = matched->size;

            QVariantMap info;
            info.insert(QStringLiteral("fileName"), displayName);
            info.insert(QStringLiteral("url"), url);
            info.insert(QStringLiteral("saveDir"), saveDir);
            info.insert(QStringLiteral("existingPath"), fallbackPath);
            info.insert(QStringLiteral("existingId"), matched ? matched->id : QString());
            info.insert(QStringLiteral("existingStatus"), matched ? matched->status : QString());
            info.insert(QStringLiteral("existingSize"), existingSize);
            info.insert(QStringLiteral("inList"), matched != nullptr);
            info.insert(QStringLiteral("onDisk"), onDisk);
            info.insert(QStringLiteral("suggestedName"),
                        suggestRedownloadName(saveDir, effectiveName.isEmpty() ? QStringLiteral("download") : effectiveName));

            m_pendingDuplicateFields = pending;
            m_pendingDuplicateInfo = info;
            emit duplicateDetected(info);
            return {};
        }
    }

    Record record;
    record.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    record.url = url;
    record.finalUrl = fields.value(QStringLiteral("finalUrl")).toString();
    record.fileName = fileName;
    record.saveDir = saveDir;
    record.category = category;
    record.kind = fields.value(QStringLiteral("kind")).toString();
    if (record.kind.isEmpty())
        record.kind = QStringLiteral("http");
    record.status = QStringLiteral("queued");
    const QVariant rawSize = fields.contains(QStringLiteral("size"))
                                 ? fields.value(QStringLiteral("size"))
                                 : fields.value(QStringLiteral("fileSize"), -1);
    record.size = rawSize.toLongLong();
    record.connections = qBound(1, fields.value(QStringLiteral("connections"),
                                                m_settings.value(QStringLiteral("connections")).toInt()).toInt(), 16);
    record.speedLimit = fields.value(QStringLiteral("speedLimit"), 0).toLongLong();
    record.addedAt = QDateTime::currentMSecsSinceEpoch();
    record.position = m_order.size();
    record.referrer = fields.value(QStringLiteral("referrer")).toString();
    record.userAgent = fields.value(QStringLiteral("userAgent")).toString();
    record.cookies = fields.value(QStringLiteral("cookies")).toString();
    record.finalUrlCookies = fields.value(QStringLiteral("finalUrlCookies")).toString();
    const QVariantMap headers = fields.value(QStringLiteral("headers")).toMap();
    for (auto it = headers.begin(); it != headers.end(); ++it)
        record.headers << QStringLiteral("%1: %2").arg(it.key(), it.value().toString());
    record.videoFormat = fields.value(QStringLiteral("formatId")).toString();
    record.videoTitle = fields.value(QStringLiteral("title")).toString();
    record.audioOnly = fields.value(QStringLiteral("audioOnly")).toBool();
    if (!resolution.isEmpty())
        record.duplicateAction = resolution;

    m_records.insert(record.id, record);
    m_order.prepend(record.id);
    saveRecord(record, true);
    refreshVisible();
    m_selected = record.id;
    emit selectionChanged();
    updateDetail();
    if (source != QStringLiteral("batch"))
        notify(tr("Added %1").arg(record.fileName), QStringLiteral("info"));
    if (fields.value(QStringLiteral("start"), true).toBool())
        pumpQueue();
    return record.id;
}

QString Backend::acceptDownload(const QVariantMap &fields) {
    QVariantMap merged = m_pendingDownload;
    for (auto it = fields.begin(); it != fields.end(); ++it)
        merged.insert(it.key(), it.value());
    if (!fields.value(QStringLiteral("fileName")).toString().isEmpty())
        merged.insert(QStringLiteral("fileName"), fields.value(QStringLiteral("fileName")));
    m_pendingDownload.clear();
    return addDownload(merged);
}

void Backend::dismissPendingDownload() {
    m_pendingDownload.clear();
}

QString Backend::suggestRedownloadName(const QString &directory, const QString &fileName) const {
    const QString clean = cleanFileName(fileName);
    const QString baseName = clean.isEmpty() ? QStringLiteral("download") : clean;
    QString stem = baseName;
    QString ext;
    static const QStringList compoundExts = {
        QStringLiteral(".tar.gz"),  QStringLiteral(".tar.xz"),  QStringLiteral(".tar.bz2"),
        QStringLiteral(".tar.zst"), QStringLiteral(".tar.lz4"), QStringLiteral(".tar.lz")
    };
    const QString lower = baseName.toLower();
    for (const QString &ce : compoundExts) {
        if (lower.endsWith(ce) && baseName.size() > ce.size()) {
            stem = baseName.left(baseName.size() - ce.size());
            ext = baseName.right(ce.size());
            break;
        }
    }
    if (ext.isEmpty()) {
        const int dot = baseName.lastIndexOf('.');
        if (dot > 0) {
            stem = baseName.left(dot);
            ext = baseName.mid(dot);
        }
    }
    static const QRegularExpression existingTag(QStringLiteral("\\s*\\(redownload(?:\\s+\\d+)?\\)$"),
                                                QRegularExpression::CaseInsensitiveOption);
    stem.remove(existingTag);
    if (stem.isEmpty())
        stem = QStringLiteral("download");

    const QString cleanDir = QDir::cleanPath(directory);
    const auto isTaken = [&](const QString &candidate) {
        const QString full = QDir(directory).filePath(candidate);
        if (QFileInfo::exists(full) || QFileInfo::exists(full + QStringLiteral(".cascadepart")))
            return true;
        for (const Record &rec : m_records) {
            if (QDir::cleanPath(rec.saveDir) == cleanDir && rec.fileName == candidate)
                return true;
        }
        return false;
    };

    QString first = QStringLiteral("%1 (redownload)%2").arg(stem, ext);
    if (!isTaken(first))
        return first;
    for (int i = 2; i < 10000; ++i) {
        const QString candidate = QStringLiteral("%1 (redownload %2)%3").arg(stem).arg(i).arg(ext);
        if (!isTaken(candidate))
            return candidate;
    }
    return first;
}

QString Backend::resolveDuplicate(const QString &action, const QString &customName) {
    if (m_pendingDuplicateFields.isEmpty())
        return {};
    QVariantMap fields = m_pendingDuplicateFields;
    const QVariantMap info = m_pendingDuplicateInfo;
    m_pendingDuplicateFields.clear();
    m_pendingDuplicateInfo.clear();

    if (action == QStringLiteral("skip") || action == QStringLiteral("ignore") || action.isEmpty())
        return {};

    if (action == QStringLiteral("overwrite")) {
        const QString existingId = info.value(QStringLiteral("existingId")).toString();
        const QString existingPath = info.value(QStringLiteral("existingPath")).toString();
        if (!existingId.isEmpty())
            removeDownload(existingId, true);
        if (!existingPath.isEmpty()) {
            const QString cleanExisting = QDir::cleanPath(existingPath);
            QStringList duplicateIds;
            for (const QString &id : m_order) {
                const Record *rec = this->record(id);
                if (rec && QDir::cleanPath(QDir(rec->saveDir).filePath(rec->fileName)) == cleanExisting)
                    duplicateIds << id;
            }
            for (const QString &id : duplicateIds)
                removeDownload(id, true);
            if (QFileInfo::exists(existingPath))
                QFile::remove(existingPath);
            if (QFileInfo::exists(existingPath + QStringLiteral(".cascadepart")))
                QFile::remove(existingPath + QStringLiteral(".cascadepart"));
        }
        fields.insert(QStringLiteral("duplicateResolution"), QStringLiteral("overwrite"));
        return addDownload(fields);
    }

    if (action == QStringLiteral("rename")) {
        QString chosen = cleanFileName(customName);
        if (chosen.isEmpty())
            chosen = info.value(QStringLiteral("suggestedName")).toString();
        fields.insert(QStringLiteral("fileName"), chosen);
        fields.remove(QStringLiteral("filename"));
        fields.insert(QStringLiteral("duplicateResolution"), QStringLiteral("rename_custom"));
        return addDownload(fields);
    }

    return {};
}

void Backend::dismissDuplicate() {
    m_pendingDuplicateFields.clear();
    m_pendingDuplicateInfo.clear();
}

void Backend::setThemeTokens(const QVariantMap &tokens) {
    m_themeTokens = tokens;
}

int Backend::addBatchText(const QString &text, const QString &saveDir) {
    const QStringList tokens = text.split(QRegularExpression(QStringLiteral("[\\s]+")), Qt::SkipEmptyParts);
    int count = 0;
    for (const QString &token : tokens) {
        for (const QString &expanded : expandPattern(token)) {
            if (count >= 500)
                break;
            QVariantMap fields;
            fields.insert(QStringLiteral("url"), expanded);
            fields.insert(QStringLiteral("saveDir"), saveDir);
            fields.insert(QStringLiteral("source"), QStringLiteral("batch"));
            if (!addDownload(fields).isEmpty())
                ++count;
        }
    }
    if (count > 0)
        notify(tr("Queued %n link(s)", "", count), QStringLiteral("success"));
    return count;
}

int Backend::addBatchItems(const QVariantList &items) {
    int count = 0;
    for (const QVariant &value : items) {
        const QVariantMap item = value.toMap();
        QVariantMap fields = item;
        if (!fields.contains(QStringLiteral("fileName")) && fields.contains(QStringLiteral("filename")))
            fields.insert(QStringLiteral("fileName"), fields.value(QStringLiteral("filename")));
        fields.remove(QStringLiteral("text"));
        fields.remove(QStringLiteral("kind"));
        fields.insert(QStringLiteral("source"), QStringLiteral("batch"));
        if (!addDownload(fields).isEmpty())
            ++count;
    }
    return count;
}

QString Backend::addVideoDownload(const QVariantMap &fields) {
    const QString pageUrl = fields.value(QStringLiteral("pageUrl")).toString();
    const QString streamUrl = fields.value(QStringLiteral("streamUrl")).toString();
    QString formatId = fields.value(QStringLiteral("formatId")).toString();
    const QString formatLabel = fields.value(QStringLiteral("formatLabel")).toString();
    bool audioOnly = fields.value(QStringLiteral("audioOnly")).toBool()
                     || formatLabel.startsWith(QStringLiteral("Audio"), Qt::CaseInsensitive);
    const QString title = fields.value(QStringLiteral("title")).toString();
    if (formatId == QStringLiteral("best")) {
        const QString prefQ = m_settings.value(QStringLiteral("videoQuality"), QStringLiteral("best")).toString();
        if (prefQ != QStringLiteral("best") && prefQ.toInt() > 0)
            formatId = QStringLiteral("bestvideo[height<=%1]+bestaudio/best[height<=%1]/best").arg(prefQ);
        else
            formatId = QStringLiteral("bestvideo*+bestaudio/best");
    } else if (formatId == QStringLiteral("bestaudio")) {
        formatId = QStringLiteral("bestaudio/best");
        audioOnly = true;
    }

    // A sniffed stream is its own URL; a site page goes back to yt-dlp with
    // the chosen format selector.
    QString url = streamUrl.isEmpty() ? pageUrl : streamUrl;
    if (url.isEmpty())
        url = pageUrl;
    if (url.isEmpty())
        return {};

    QVariantMap download;
    download.insert(QStringLiteral("url"), url);
    download.insert(QStringLiteral("referrer"), fields.value(QStringLiteral("referrer")));
    download.insert(QStringLiteral("userAgent"), fields.value(QStringLiteral("userAgent")));
    download.insert(QStringLiteral("cookies"), fields.value(QStringLiteral("cookies")));
    download.insert(QStringLiteral("headers"), fields.value(QStringLiteral("headers")));
    download.insert(QStringLiteral("saveDir"), fields.value(QStringLiteral("saveDir")));
    download.insert(QStringLiteral("category"), audioOnly ? QStringLiteral("Audio") : QStringLiteral("Video"));
    download.insert(QStringLiteral("start"), true);
    download.insert(QStringLiteral("connections"), 1);

    const QString ext = fields.value(QStringLiteral("ext")).toString().toLower();
    if (!streamUrl.isEmpty() && formatId.isEmpty()
        && (streamUrl.contains(QStringLiteral(".mp4")) || streamUrl.contains(QStringLiteral(".webm"))
            || ext == QStringLiteral("mp4") || ext == QStringLiteral("webm"))) {
        // A plain file: our own segmented engine is faster than a muxer.
        download.insert(QStringLiteral("kind"), QStringLiteral("http"));
        download.insert(QStringLiteral("fileName"), title.isEmpty() ? cleanFileName(QUrl(streamUrl).fileName())
                                                                    : cleanFileName(title) + QStringLiteral(".") + (ext.isEmpty() ? QStringLiteral("mp4") : ext));
    } else {
        download.insert(QStringLiteral("kind"), audioOnly ? QStringLiteral("audio") : QStringLiteral("video"));
        download.insert(QStringLiteral("formatId"), formatId);
        download.insert(QStringLiteral("audioOnly"), audioOnly);
        download.insert(QStringLiteral("title"), title);
        if (!title.isEmpty())
            download.insert(QStringLiteral("fileName"), cleanFileName(title) + (audioOnly ? QStringLiteral(".mp3") : QStringLiteral(".mp4")));
    }
    return addDownload(download);
}

void Backend::pauseDownload(const QString &id) {
    Record *record = this->record(id);
    if (!record)
        return;
    if (record->status == QStringLiteral("queued")) {
        record->status = QStringLiteral("paused");
        saveRecord(*record, false);
        refreshVisible();
        emitRow(id, {StatusRole, PausedRole});
        emit countsChanged();
        return;
    }
    if (isActive(*record) || record->status == QStringLiteral("paused")) {
        if (m_engine)
            QMetaObject::invokeMethod(m_engine, [engine = m_engine, id] { engine->pause(id); }, Qt::QueuedConnection);
        record->status = QStringLiteral("paused");
        record->speed = 0;
        record->activeConnections = 0;
        saveRecord(*record, false);
        refreshVisible();
        emitRow(id, {StatusRole, SpeedRole, PausedRole, ActiveConnectionsRole});
        emit countsChanged();
        if (id == m_selected)
            updateDetail();
        pumpQueue();
    }
}

void Backend::resumeDownload(const QString &id) {
    Record *record = this->record(id);
    if (!record)
        return;
    if (record->status == QStringLiteral("completed")) {
        openFile(id);
        return;
    }
    if (record->status == QStringLiteral("downloading") || record->status == QStringLiteral("probing"))
        return;
    if (!record->resumable && !record->partPath.isEmpty()) {
        QFile::remove(record->partPath);
        record->segments = QJsonArray();
        record->received = 0;
    }
    record->status = QStringLiteral("queued");
    record->error.clear();
    saveRecord(*record, false);
    refreshVisible();
    emitRow(id, {StatusRole, ErrorRole, PausedRole});
    emit countsChanged();
    pumpQueue();
}

void Backend::toggleDownload(const QString &id) {
    const Record *record = this->record(id);
    if (!record)
        return;
    if (record->status == QStringLiteral("downloading") || record->status == QStringLiteral("probing")
        || record->status == QStringLiteral("queued"))
        pauseDownload(id);
    else
        resumeDownload(id);
}

void Backend::removeDownload(const QString &id, bool removeFile) {
    Record *record = this->record(id);
    if (!record)
        return;
    if (m_engine)
        QMetaObject::invokeMethod(m_engine, [engine = m_engine, id, removeFile] { engine->cancel(id, removeFile); },
                                  Qt::QueuedConnection);
    if (removeFile) {
        if (!record->partPath.isEmpty())
            QFile::remove(record->partPath);
        const QString path = QDir(record->saveDir).filePath(record->fileName);
        if (QFileInfo::exists(path))
            QFile::remove(path);
    }
    const QString removed = record->id;
    m_records.remove(removed);
    m_order.removeOne(removed);
    m_schedulePaused.remove(removed);
    deleteRecord(removed);
    if (m_selected == removed) {
        m_selected.clear();
        emit selectionChanged();
        updateDetail();
    }
    refreshVisible();
    emit countsChanged();
    pumpQueue();
}

void Backend::restartDownload(const QString &id) {
    Record *record = this->record(id);
    if (!record)
        return;
    if (m_engine)
        QMetaObject::invokeMethod(m_engine, [engine = m_engine, id] { engine->cancel(id, false); }, Qt::QueuedConnection);
    if (!record->partPath.isEmpty())
        QFile::remove(record->partPath);
    record->segments = QJsonArray();
    record->received = 0;
    record->size = -1;
    record->error.clear();
    record->speed = 0;
    record->status = QStringLiteral("queued");
    record->finishedAt = 0;
    saveRecord(*record, false);
    refreshVisible();
    emitRow(id, {StatusRole, ErrorRole, ReceivedRole, ProgressRole, SpeedRole, FinishedRole});
    emit countsChanged();
    pumpQueue();
}

void Backend::setDownloadConnections(const QString &id, int connections) {
    Record *record = this->record(id);
    if (!record)
        return;
    const int clamped = qBound(1, connections, 16);
    if (record->connections == clamped)
        return;
    record->connections = clamped;
    saveRecord(*record, false);
    emitRow(id, {ConnectionsRole});
    if (id == m_selected)
        updateDetail();
    if (m_engine)
        QMetaObject::invokeMethod(m_engine, [engine = m_engine, id, clamped] {
            engine->setConnectionCount(id, clamped);
        }, Qt::QueuedConnection);
}

void Backend::setDownloadSpeedLimit(const QString &id, qint64 bytesPerSecond) {
    Record *record = this->record(id);
    if (!record)
        return;
    const qint64 clamped = qMax<qint64>(0, bytesPerSecond);
    if (record->speedLimit == clamped)
        return;
    record->speedLimit = clamped;
    saveRecord(*record, false);
    if (id == m_selected)
        updateDetail();
    if (m_engine)
        QMetaObject::invokeMethod(m_engine, [engine = m_engine, id, clamped] {
            engine->setSpeedLimit(id, clamped);
        }, Qt::QueuedConnection);
}

bool Backend::isVideoSiteUrl(const QString &url) const {
    const QUrl parsed(url.trimmed());
    if (!parsed.isValid())
        return false;
    const QString host = parsed.host().toLower();
    if (host.isEmpty())
        return false;
    // Direct images and X/Twitter photo links should never be routed to yt-dlp.
    const QString path = parsed.path().toLower();
    static const QRegularExpression directImage(QStringLiteral("\\.(jpe?g|png|webp|gif|bmp|svg|avif)$"));
    if (directImage.match(path).hasMatch())
        return false;
    int photoIndex = 0;
    if (LinkResolver::extractTwitterStatus(url, nullptr, nullptr, &photoIndex) && photoIndex > 0)
        return false;
    const QVariantList sites = captureSettings().value(QStringLiteral("videoSites")).toList();
    for (const QVariant &v : sites) {
        const QString site = v.toString().trimmed().toLower();
        if (site.isEmpty())
            continue;
        if (host == site || host.endsWith(QStringLiteral(".") + site))
            return true;
    }
    return false;
}

void Backend::openFile(const QString &id) {
    const Record *record = this->record(id);
    if (!record)
        return;
    const QString path = QDir(record->saveDir).filePath(record->fileName);
    if (QFileInfo::exists(path))
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    else
        notify(tr("The file is no longer there."), QStringLiteral("error"));
}

void Backend::revealFile(const QString &id) {
    const Record *record = this->record(id);
    if (!record)
        return;
    const QString filePath = QDir(record->saveDir).filePath(record->fileName);
    const QString dirPath = record->saveDir;
    if (!QFileInfo::exists(filePath)) {
        openFolderFor(id);
        return;
    }
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.FileManager1"),
        QStringLiteral("/org/freedesktop/FileManager1"),
        QStringLiteral("org.freedesktop.FileManager1"),
        QStringLiteral("ShowItems"));
    msg << QStringList{QUrl::fromLocalFile(filePath).toString()} << QString();
    QDBusPendingCall call = QDBusConnection::sessionBus().asyncCall(msg, 1500);
    auto *watcher = new QDBusPendingCallWatcher(call, this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [watcher, dirPath] {
        if (watcher->isError())
            QDesktopServices::openUrl(QUrl::fromLocalFile(dirPath));
        watcher->deleteLater();
    });
}

void Backend::sendDesktopNotification(const QString &title, const QString &body) {
    if (!QDBusConnection::sessionBus().isConnected())
        return;
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.Notifications"),
        QStringLiteral("/org/freedesktop/Notifications"),
        QStringLiteral("org.freedesktop.Notifications"),
        QStringLiteral("Notify"));
    msg << QStringLiteral("Cascade")
        << static_cast<uint>(0)
        << QStringLiteral("cascade")
        << title
        << body
        << QStringList{}
        << QVariantMap{}
        << static_cast<int>(4500);
    QDBusConnection::sessionBus().asyncCall(msg);
}

void Backend::openFolderFor(const QString &id) {
    const Record *record = this->record(id);
    if (!record)
        return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(record->saveDir));
}

void Backend::openUrl(const QString &url) {
    QDesktopServices::openUrl(QUrl(url));
}

void Backend::copyText(const QString &text) {
    if (QGuiApplication::clipboard())
        QGuiApplication::clipboard()->setText(text);
    notify(tr("Copied"), QStringLiteral("info"));
}

void Backend::selectDownload(const QString &id) {
    if (m_selected == id)
        return;
    m_selected = id;
    emit selectionChanged();
    updateDetail();
}

void Backend::setFilter(const QString &filter) {
    if (m_filter == filter)
        return;
    m_filter = filter;
    refreshVisible();
    emit filterChanged();
}

void Backend::setCategory(const QString &category) {
    if (m_category == category)
        return;
    m_category = category;
    refreshVisible();
    emit filterChanged();
}

void Backend::setSearch(const QString &search) {
    if (m_search == search)
        return;
    m_search = search;
    refreshVisible();
    emit filterChanged();
}

void Backend::setSetting(const QString &key, const QVariant &value) {
    m_settings.insert(key, value);
    saveSettings();
    emit settingsChanged();
    if (key == QStringLiteral("globalSpeedLimit") && m_engine) {
        const qint64 limit = value.toLongLong();
        QMetaObject::invokeMethod(m_engine, [engine = m_engine, limit] { engine->setGlobalSpeedLimit(limit); },
                                  Qt::QueuedConnection);
    } else if (key == QStringLiteral("maxConcurrent")) {
        pumpQueue();
    } else if (key == QStringLiteral("scheduleEnabled") || key == QStringLiteral("scheduleStart")
               || key == QStringLiteral("scheduleStop")) {
        applySchedule();
    }
}

void Backend::chooseFolder(const QString &current) {
    m_picker.chooseFolder(current);
}

void Backend::applySchedule() {
    const bool enabled = m_settings.value(QStringLiteral("scheduleEnabled")).toBool();
    if (!enabled) {
        m_scheduleBlocked = false;
        if (!m_schedulePaused.isEmpty()) {
            const QList<QString> ids = m_schedulePaused.values();
            m_schedulePaused.clear();
            for (const QString &id : ids)
                resumeDownload(id);
        }
        pumpQueue();
        return;
    }
    const QTime start = QTime::fromString(m_settings.value(QStringLiteral("scheduleStart")).toString(),
                                          QStringLiteral("HH:mm"));
    const QTime stop = QTime::fromString(m_settings.value(QStringLiteral("scheduleStop")).toString(),
                                         QStringLiteral("HH:mm"));
    if (!start.isValid() || !stop.isValid() || start == stop) {
        m_scheduleBlocked = false;
        pumpQueue();
        return;
    }
    const QTime now = QTime::currentTime();
    const bool inside = start < stop ? (now >= start && now < stop)
                                     : (now >= start || now < stop);
    if (!inside) {
        m_scheduleBlocked = true;
        const QList<QString> ids = m_order;
        for (const QString &id : ids) {
            Record *record = this->record(id);
            if (!record)
                continue;
            if (isActive(*record) || record->status == QStringLiteral("queued")) {
                m_schedulePaused.insert(id);
                pauseDownload(id);
            }
        }
        return;
    }
    m_scheduleBlocked = false;
    if (!m_schedulePaused.isEmpty()) {
        const QList<QString> ids = m_schedulePaused.values();
        m_schedulePaused.clear();
        for (const QString &id : ids) {
            const Record *record = this->record(id);
            if (record && record->status == QStringLiteral("paused"))
                resumeDownload(id);
        }
    }
    pumpQueue();
}

void Backend::pumpQueue() {
    if (!m_engine || m_scheduleBlocked)
        return;
    int active = activeCount();
    const int maximum = qMax(1, m_settings.value(QStringLiteral("maxConcurrent"), 3).toInt());
    for (const QString &id : m_order) {
        if (active >= maximum)
            break;
        Record *record = this->record(id);
        if (!record || record->status != QStringLiteral("queued"))
            continue;
        startRecord(*record);
        ++active;
    }
}

void Backend::startRecord(Record &record) {
    record.status = QStringLiteral("probing");
    record.error.clear();
    record.speed = 0;
    record.activeConnections = 0;
    saveRecord(record, false);
    refreshVisible();
    emitRow(record.id, {StatusRole, ErrorRole, SpeedRole});
    emit countsChanged();

    // Just-in-time file host resolution (e.g. MediaFire file page / Pixeldrain /u/<id>).
    if (record.kind == QStringLiteral("http") && record.finalUrl.isEmpty()
        && m_resolver && LinkResolver::isResolvableFileUrl(record.url)) {
        const QString id = record.id;
        const QString ua = record.userAgent.isEmpty()
                               ? m_settings.value(QStringLiteral("customUserAgent")).toString().trimmed()
                               : record.userAgent;
        m_resolver->resolveFileUrl(record.url, record.cookies, ua, [this, id](const LinkResolver::ResolveResult &res) {
            Record *rec = this->record(id);
            if (!rec || rec->status != QStringLiteral("probing"))
                return;
            if (!res.ok || res.directUrl.isEmpty()) {
                rec->status = QStringLiteral("failed");
                rec->error = res.error.isEmpty() ? tr("Could not resolve the download link.") : res.error;
                saveRecord(*rec, false);
                refreshVisible();
                emitRow(id, {StatusRole, ErrorRole, PausedRole});
                emit countsChanged();
                if (id == m_selected)
                    updateDetail();
                pumpQueue();
                return;
            }
            rec->finalUrl = res.directUrl;
            if (!res.fileName.isEmpty() && QFileInfo(rec->fileName).suffix().isEmpty()) {
                rec->fileName = res.fileName;
                rec->category = categoryFor(rec->fileName, {});
                emitRow(id, {FileNameRole, CategoryRole});
            }
            saveRecord(*rec, false);
            DownloadSpec spec = specFor(*rec);
            spec.url = res.directUrl;
            QMetaObject::invokeMethod(m_engine, [engine = m_engine, spec] { engine->enqueue(spec); },
                                      Qt::QueuedConnection);
        });
        return;
    }

    const DownloadSpec spec = specFor(record);
    QMetaObject::invokeMethod(m_engine, [engine = m_engine, spec] { engine->enqueue(spec); }, Qt::QueuedConnection);
}

DownloadSpec Backend::specFor(const Record &record) const {
    DownloadSpec spec;
    spec.id = record.id;
    spec.url = record.url;
    spec.finalUrl = record.finalUrl;
    spec.fileName = record.fileName;
    spec.saveDir = record.saveDir;
    spec.partPath = record.partPath;
    spec.category = record.category;
    spec.kind = record.kind;
    spec.referrer = record.referrer;
    spec.userAgent = record.userAgent.isEmpty()
                         ? m_settings.value(QStringLiteral("customUserAgent")).toString().trimmed()
                         : record.userAgent;
    spec.cookies = record.cookies;
    spec.finalUrlCookies = record.finalUrlCookies;
    spec.headers = record.headers;
    spec.etag = record.etag;
    spec.lastModified = record.lastModified;
    spec.size = record.size;
    spec.connections = record.connections;
    spec.speedLimit = record.speedLimit;
    spec.resumable = record.resumable;
    spec.audioOnly = record.audioOnly;
    spec.videoFormat = record.videoFormat;
    spec.videoTitle = record.videoTitle;
    spec.videoContainer = m_settings.value(QStringLiteral("videoContainer"), QStringLiteral("mp4")).toString();
    spec.audioFormat = m_settings.value(QStringLiteral("audioFormat"), QStringLiteral("mp3")).toString();
    spec.embedSubtitles = m_settings.value(QStringLiteral("embedSubtitles"), false).toBool();
    spec.embedThumbnail = m_settings.value(QStringLiteral("embedThumbnail"), false).toBool();
    spec.embedMetadata = m_settings.value(QStringLiteral("embedMetadata"), true).toBool();
    QString dupAction = record.duplicateAction.isEmpty()
                            ? m_settings.value(QStringLiteral("duplicateAction"), QStringLiteral("ask")).toString()
                            : record.duplicateAction;
    if (dupAction == QStringLiteral("ask"))
        dupAction = QStringLiteral("rename");
    spec.duplicateAction = dupAction;
    spec.maxRetries = m_settings.value(QStringLiteral("maxRetries"), 12).toInt();
    spec.connectTimeout = m_settings.value(QStringLiteral("connectTimeout"), 25).toInt();
    spec.proxyMode = m_settings.value(QStringLiteral("proxyMode"), QStringLiteral("system")).toString();
    spec.proxyUrl = m_settings.value(QStringLiteral("proxyUrl")).toString();
    spec.segments = record.segments;
    return spec;
}

QJsonObject Backend::specJson(const Record &record) const {
    QJsonObject object;
    object.insert(QStringLiteral("url"), record.url);
    object.insert(QStringLiteral("finalUrl"), record.finalUrl);
    object.insert(QStringLiteral("referrer"), record.referrer);
    object.insert(QStringLiteral("userAgent"), record.userAgent);
    object.insert(QStringLiteral("cookies"), record.cookies);
    object.insert(QStringLiteral("finalUrlCookies"), record.finalUrlCookies);
    object.insert(QStringLiteral("headers"), QJsonArray::fromStringList(record.headers));
    object.insert(QStringLiteral("videoFormat"), record.videoFormat);
    object.insert(QStringLiteral("videoTitle"), record.videoTitle);
    object.insert(QStringLiteral("audioOnly"), record.audioOnly);
    object.insert(QStringLiteral("connections"), record.connections);
    object.insert(QStringLiteral("speedLimit"), static_cast<double>(record.speedLimit));
    object.insert(QStringLiteral("size"), static_cast<double>(record.size));
    object.insert(QStringLiteral("partPath"), record.partPath);
    object.insert(QStringLiteral("saveDir"), record.saveDir);
    object.insert(QStringLiteral("fileName"), record.fileName);
    object.insert(QStringLiteral("kind"), record.kind);
    object.insert(QStringLiteral("etag"), record.etag);
    object.insert(QStringLiteral("lastModified"), record.lastModified);
    return object;
}

DownloadSpec Backend::specFromJson(const QJsonObject &object) const {
    DownloadSpec spec;
    spec.url = object.value(QStringLiteral("url")).toString();
    spec.finalUrl = object.value(QStringLiteral("finalUrl")).toString();
    spec.referrer = object.value(QStringLiteral("referrer")).toString();
    spec.userAgent = object.value(QStringLiteral("userAgent")).toString();
    spec.cookies = object.value(QStringLiteral("cookies")).toString();
    spec.finalUrlCookies = object.value(QStringLiteral("finalUrlCookies")).toString();
    for (const QJsonValue &value : object.value(QStringLiteral("headers")).toArray())
        spec.headers << value.toString();
    spec.videoFormat = object.value(QStringLiteral("videoFormat")).toString();
    spec.videoTitle = object.value(QStringLiteral("videoTitle")).toString();
    spec.audioOnly = object.value(QStringLiteral("audioOnly")).toBool();
    spec.connections = object.value(QStringLiteral("connections")).toInt(8);
    spec.speedLimit = static_cast<qint64>(object.value(QStringLiteral("speedLimit")).toDouble());
    spec.size = static_cast<qint64>(object.value(QStringLiteral("size")).toDouble(-1));
    spec.partPath = object.value(QStringLiteral("partPath")).toString();
    spec.saveDir = object.value(QStringLiteral("saveDir")).toString();
    spec.fileName = object.value(QStringLiteral("fileName")).toString();
    spec.kind = object.value(QStringLiteral("kind")).toString(QStringLiteral("http"));
    spec.etag = object.value(QStringLiteral("etag")).toString();
    spec.lastModified = object.value(QStringLiteral("lastModified")).toString();
    return spec;
}

void Backend::clearFinished() {
    const QList<QString> ids = m_order;
    for (const QString &id : ids) {
        const Record *record = this->record(id);
        if (record && record->status == QStringLiteral("completed"))
            removeDownload(id, false);
    }
}

void Backend::saveAll() {
    for (const Record &record : m_records) {
        if (record.id.startsWith(QStringLiteral("demo-")))
            continue;
        if (record.status == QStringLiteral("downloading") || record.status == QStringLiteral("probing")
            || record.status == QStringLiteral("paused") || record.status == QStringLiteral("queued"))
            saveRecord(record, false);
    }
    saveSettings();
}

void Backend::notify(const QString &message, const QString &kind) {
    emit toast(message, kind);
}

void Backend::showToast(const QString &message, const QString &kind) {
    notify(message, kind);
}

QString Backend::humanSize(qint64 bytes) const {
    return formatBytes(bytes);
}

int Backend::rowForDownload(const QString &id) const {
    return m_visible.indexOf(id);
}

QString Backend::idAtRow(int row) const {
    return row >= 0 && row < m_visible.size() ? m_visible.at(row) : QString();
}

void Backend::pauseAll() {
    const QList<QString> ids = m_order;
    for (const QString &id : ids) {
        const Record *record = this->record(id);
        if (record && (isActive(*record) || record->status == QStringLiteral("queued")))
            pauseDownload(id);
    }
}

void Backend::resumeAll() {
    const QList<QString> ids = m_order;
    for (const QString &id : ids) {
        const Record *record = this->record(id);
        if (record && (record->status == QStringLiteral("paused") || record->status == QStringLiteral("failed")))
            resumeDownload(id);
    }
}

void Backend::openDownloadFolder() {
    QDesktopServices::openUrl(QUrl::fromLocalFile(downloadDir()));
}

bool Backend::browserHostInstalled() const {
    const QString configHome = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    for (const QString &browser : chromiumBrowserDirs()) {
        if (QFileInfo::exists(configHome + QStringLiteral("/") + browser
                              + QStringLiteral("/NativeMessagingHosts/dev.cascade.host.json")))
            return true;
    }
    for (const QString &dir : firefoxHostDirs()) {
        if (QFileInfo::exists(dir + QStringLiteral("/dev.cascade.host.json")))
            return true;
    }
    return false;
}

QString Backend::extensionPath() const {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
           + QStringLiteral("/cascade/extension");
}

bool Backend::installBrowserHost() {
    const QString extensionId = QStringLiteral("mfnbbccdojpoliahghmaedkjccgognfo");
    QString binary = QCoreApplication::applicationDirPath() + QStringLiteral("/cascade-native-host");
    if (!QFileInfo::exists(binary))
        binary = QStandardPaths::findExecutable(QStringLiteral("cascade-native-host"));
    if (binary.isEmpty()) {
        const QString localBin = QDir::homePath() + QStringLiteral("/.local/bin/cascade-native-host");
        if (QFileInfo::exists(localBin))
            binary = localBin;
    }
    if (binary.isEmpty())
        return false;

    QJsonObject manifest;
    manifest.insert(QStringLiteral("name"), QStringLiteral("dev.cascade.host"));
    manifest.insert(QStringLiteral("description"), QStringLiteral("Cascade download manager"));
    manifest.insert(QStringLiteral("path"), binary);
    manifest.insert(QStringLiteral("type"), QStringLiteral("stdio"));
    manifest.insert(QStringLiteral("allowed_origins"),
                    QJsonArray{QStringLiteral("chrome-extension://") + extensionId + QStringLiteral("/")});

    QJsonObject firefox = manifest;
    firefox.remove(QStringLiteral("allowed_origins"));
    firefox.insert(QStringLiteral("allowed_extensions"),
                   QJsonArray{QStringLiteral("cascade@cascade.local")});

    const QString configHome = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    bool wrote = false;
    for (const QString &browser : chromiumBrowserDirs()) {
        const QString profileDir = configHome + QStringLiteral("/") + browser;
        // Write to standard mainstream browsers unconditionally, and to variant/discovered
        // browser dirs if the browser's config dir exists on this machine.
        const bool alwaysCreate = (browser == QStringLiteral("google-chrome")
                                   || browser == QStringLiteral("chromium")
                                   || browser == QStringLiteral("BraveSoftware/Brave-Browser")
                                   || browser == QStringLiteral("BraveSoftware/Brave-Origin"));
        if (!alwaysCreate && !QFileInfo::exists(profileDir))
            continue;
        QDir directory(profileDir + QStringLiteral("/NativeMessagingHosts"));
        if (!directory.exists() && !directory.mkpath(QStringLiteral(".")))
            continue;
        QSaveFile file(directory.filePath(QStringLiteral("dev.cascade.host.json")));
        file.setDirectWriteFallback(false);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            file.write(QJsonDocument(manifest).toJson(QJsonDocument::Indented));
            if (file.commit()) {
                QFile::setPermissions(directory.filePath(QStringLiteral("dev.cascade.host.json")),
                                      QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);
                wrote = true;
            }
        }
    }
    for (const QString &ffDirPath : firefoxHostDirs()) {
        QDir firefoxDirectory(ffDirPath);
        if (!firefoxDirectory.mkpath(QStringLiteral(".")))
            continue;
        QSaveFile file(firefoxDirectory.filePath(QStringLiteral("dev.cascade.host.json")));
        file.setDirectWriteFallback(false);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            file.write(QJsonDocument(firefox).toJson(QJsonDocument::Indented));
            if (file.commit()) {
                QFile::setPermissions(firefoxDirectory.filePath(QStringLiteral("dev.cascade.host.json")),
                                      QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);
                wrote = true;
            }
        }
    }
    if (wrote)
        emit browserChanged();
    return wrote;
}

void Backend::openExtensionFolder() {
    const QString path = extensionPath();
    QDir().mkpath(path);
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

// ---------------------------------------------------------------------------
// Browser integration.

QVariantMap Backend::captureSettings() const {
    return m_settings.value(QStringLiteral("capture")).toMap();
}

void Backend::handleIpc(const QJsonObject &message, IpcServer::Reply reply) {
    const QString type = message.value(QStringLiteral("type")).toString();
    QJsonObject answer;
    answer.insert(QStringLiteral("ok"), true);

    if (type == QStringLiteral("hello")) {
        m_browserConnected = true;
        m_browserName = message.value(QStringLiteral("browser")).toString();
        m_lastHello = QDateTime::currentMSecsSinceEpoch();
        emit browserChanged();
        answer.insert(QStringLiteral("app"),
                      QJsonObject{{QStringLiteral("name"), QStringLiteral("Cascade")},
                                  {QStringLiteral("version"), QCoreApplication::applicationVersion()}});
        answer.insert(QStringLiteral("protocol"), 1);
        answer.insert(QStringLiteral("settings"), QJsonObject::fromVariantMap(captureSettings()));
        if (!m_themeTokens.isEmpty())
            answer.insert(QStringLiteral("theme"), QJsonObject::fromVariantMap(m_themeTokens));
        reply(answer);
        return;
    }
    if (type == QStringLiteral("status")) {
        m_browserConnected = true;
        m_lastHello = QDateTime::currentMSecsSinceEpoch();
        emit browserChanged();
        answer.insert(QStringLiteral("app"),
                      QJsonObject{{QStringLiteral("name"), QStringLiteral("Cascade")},
                                  {QStringLiteral("version"), QCoreApplication::applicationVersion()}});
        answer.insert(QStringLiteral("captureEnabled"),
                      captureSettings().value(QStringLiteral("captureEnabled")).toBool());
        if (!m_themeTokens.isEmpty())
            answer.insert(QStringLiteral("theme"), QJsonObject::fromVariantMap(m_themeTokens));
        reply(answer);
        return;
    }
    if (type == QStringLiteral("download")) {
        m_browserConnected = true;
        if (!message.value(QStringLiteral("browser")).toString().isEmpty())
            m_browserName = message.value(QStringLiteral("browser")).toString();
        m_lastHello = QDateTime::currentMSecsSinceEpoch();
        emit browserChanged();

        // Respect browser capture deadline so both the browser and Cascade
        // never download the same file simultaneously.
        const qint64 deadline = static_cast<qint64>(message.value(QStringLiteral("deadline")).toDouble(0));
        if (deadline > 0 && QDateTime::currentMSecsSinceEpoch() > deadline) {
            answer.insert(QStringLiteral("accepted"), false);
            reply(answer);
            return;
        }

        QVariantMap payload = message.toVariantMap();
        if (!payload.contains(QStringLiteral("fileName")) && payload.contains(QStringLiteral("filename")))
            payload.insert(QStringLiteral("fileName"), payload.value(QStringLiteral("filename")));
        if (!payload.contains(QStringLiteral("size")) && payload.contains(QStringLiteral("fileSize")))
            payload.insert(QStringLiteral("size"), payload.value(QStringLiteral("fileSize")));
        payload.insert(QStringLiteral("source"), QStringLiteral("browser"));
        QString downloadId;
        if (!m_settings.value(QStringLiteral("askWhereToSave")).toBool()) {
            downloadId = addDownload(payload);
        } else {
            m_pendingDownload = payload;
            emit downloadRequested(payload);
        }
        answer.insert(QStringLiteral("accepted"), true);
        if (!downloadId.isEmpty())
            answer.insert(QStringLiteral("downloadId"), downloadId);
        reply(answer);
        return;
    }
    if (type == QStringLiteral("batch")) {
        m_browserConnected = true;
        m_lastHello = QDateTime::currentMSecsSinceEpoch();
        emit browserChanged();
        const QVariantMap payload = message.toVariantMap();
        emit showRequested();
        emit batchRequested(payload);
        answer.insert(QStringLiteral("accepted"), true);
        answer.insert(QStringLiteral("count"), message.value(QStringLiteral("items")).toArray().size());
        reply(answer);
        return;
    }
    if (type == QStringLiteral("video")) {
        m_browserConnected = true;
        m_lastHello = QDateTime::currentMSecsSinceEpoch();
        emit browserChanged();
        QVariantMap payload = message.toVariantMap();
        const QVariantList streams = payload.value(QStringLiteral("streams")).toList();
        if (!payload.value(QStringLiteral("formatId")).toString().isEmpty()) {
            addVideoDownload(payload);
        } else if (streams.size() == 1) {
            // The user picked a specific stream/quality directly in the browser menu or popup.
            const QVariantMap stream = streams.first().toMap();
            QVariantMap direct = payload;
            direct.insert(QStringLiteral("streamUrl"), stream.value(QStringLiteral("url")));
            direct.insert(QStringLiteral("headers"), stream.value(QStringLiteral("headers")));
            const QString mime = stream.value(QStringLiteral("mime")).toString().toLower();
            if (mime.contains(QStringLiteral("mp4")))
                direct.insert(QStringLiteral("ext"), QStringLiteral("mp4"));
            else if (mime.contains(QStringLiteral("webm")))
                direct.insert(QStringLiteral("ext"), QStringLiteral("webm"));
            addVideoDownload(direct);
        } else {
            emit showRequested();
            emit videoRequested(payload);
        }
        answer.insert(QStringLiteral("accepted"), true);
        reply(answer);
        return;
    }
    if (type == QStringLiteral("probeVideo")) {
        const QString url = message.value(QStringLiteral("pageUrl")).toString();
        const QString cookies = message.value(QStringLiteral("cookies")).toString();
        const QString userAgent = message.value(QStringLiteral("userAgent")).toString();
        if (url.isEmpty()) {
            answer.insert(QStringLiteral("ok"), false);
            answer.insert(QStringLiteral("error"),
                          QJsonObject{{QStringLiteral("code"), QStringLiteral("bad_request")},
                                      {QStringLiteral("message"), QStringLiteral("pageUrl is missing")}});
            reply(answer);
            return;
        }
        runVideoProbe(url, cookies, userAgent, [reply](const QJsonObject &result) { reply(result); });
        return;
    }
    if (type == QStringLiteral("probeStream")) {
        runStreamProbe(message.value(QStringLiteral("url")).toString(), message, std::move(reply));
        return;
    }
    if (type == QStringLiteral("open")) {
        emit showRequested();
        const QString page = message.value(QStringLiteral("page")).toString();
        if (!page.isEmpty())
            emit openPage(page);
        reply(answer);
        return;
    }

    answer.insert(QStringLiteral("ok"), false);
    answer.insert(QStringLiteral("error"),
                  QJsonObject{{QStringLiteral("code"), QStringLiteral("unsupported")},
                              {QStringLiteral("message"), QStringLiteral("Unknown request type")}});
    reply(answer);
}

// ---------------------------------------------------------------------------
// Video probing through yt-dlp.

void Backend::probeVideo(const QString &url, const QString &cookies, const QString &userAgent) {
    emit videoProbeStarted(url);
    runVideoProbe(url, cookies, userAgent, [this](const QJsonObject &result) {
        if (result.value(QStringLiteral("ok")).toBool()) {
            emit videoProbeReady(result.toVariantMap());
        } else {
            emit videoProbeFailed(result.value(QStringLiteral("error")).toObject()
                                      .value(QStringLiteral("message")).toString());
        }
    });
}

void Backend::runVideoProbe(const QString &url, const QString &cookies, const QString &userAgent,
                            std::function<void(const QJsonObject &)> done) {
    const QString tool = QStandardPaths::findExecutable(QStringLiteral("yt-dlp"));
    if (tool.isEmpty()) {
        done(QJsonObject{{QStringLiteral("ok"), false},
                         {QStringLiteral("error"),
                          QJsonObject{{QStringLiteral("code"), QStringLiteral("yt_dlp_missing")},
                                      {QStringLiteral("message"), tr("yt-dlp is not installed.")}}}});
        return;
    }
    auto *process = new QProcess(this);
    process->setProgram(tool);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    process->setProcessEnvironment(env);
    QStringList args{QStringLiteral("-J"), QStringLiteral("--no-warnings"), QStringLiteral("--no-playlist"),
                     QStringLiteral("--skip-download")};
    const QString proxyMode = m_settings.value(QStringLiteral("proxyMode"), QStringLiteral("system")).toString();
    const QString proxyUrl = m_settings.value(QStringLiteral("proxyUrl")).toString().trimmed();
    if (proxyMode == QStringLiteral("none"))
        args << QStringLiteral("--proxy") << QStringLiteral("");
    else if (proxyMode == QStringLiteral("custom") && !proxyUrl.isEmpty())
        args << QStringLiteral("--proxy") << proxyUrl;
    if (!cookies.isEmpty()) {
        const QString host = QUrl(url).host().toLower();
        if (!host.isEmpty()) {
            const QStringList parts = host.split('.');
            const QString domain = parts.size() >= 2
                                       ? QStringLiteral(".") + parts.at(parts.size() - 2) + QStringLiteral(".") + parts.last()
                                       : host;
            auto *cookieFile = new QTemporaryFile(QDir::tempPath() + QStringLiteral("/cascade-probe-XXXXXX.txt"),
                                                  process);
            cookieFile->setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            if (cookieFile->open()) {
                cookieFile->write("# Netscape HTTP Cookie File\n");
                for (const QString &pair : cookies.split(';')) {
                    const QString trimmed = pair.trimmed();
                    const int eq = trimmed.indexOf('=');
                    if (eq <= 0)
                        continue;
                    const QString k = trimmed.left(eq).trimmed();
                    const QString v = trimmed.mid(eq + 1).trimmed();
                    if (!k.isEmpty())
                        cookieFile->write(QStringLiteral("%1\tTRUE\t/\tTRUE\t0\t%2\t%3\n").arg(domain, k, v).toUtf8());
                }
                cookieFile->flush();
                cookieFile->close();
                args << QStringLiteral("--cookies") << cookieFile->fileName();
            }
        }
    }
    if (!userAgent.isEmpty())
        args << QStringLiteral("--user-agent") << userAgent;
    args << url;
    process->start(tool, args);

    auto finished = std::make_shared<bool>(false);
    auto reply = [done, finished](const QJsonObject &object) {
        if (*finished)
            return;
        *finished = true;
        done(object);
    };
    auto *timer = new QTimer(process);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, process, [process, reply] {
        process->kill();
        reply(QJsonObject{{QStringLiteral("ok"), false},
                          {QStringLiteral("error"),
                           QJsonObject{{QStringLiteral("code"), QStringLiteral("timeout")},
                                       {QStringLiteral("message"), tr("The video site took too long to answer.")}}}});
    });
    connect(process, &QProcess::finished, process,
            [this, process, reply](int code, QProcess::ExitStatus status) {
                const QByteArray out = process->readAllStandardOutput();
                const QByteArray err = process->readAllStandardError();
                if (code == 0 && status == QProcess::NormalExit && !out.trimmed().isEmpty()) {
                    QJsonObject parsed = parseVideoJson(out);
                    if (parsed.value(QStringLiteral("ok")).toBool(true))
                        reply(parsed);
                    else
                        reply(parsed);
                } else {
                    QString message = QString::fromUtf8(err).trimmed();
                    if (message.isEmpty())
                        message = tr("The video could not be read (yt-dlp exit %1).").arg(code);
                    const QStringList lines = message.split('\n');
                    reply(QJsonObject{{QStringLiteral("ok"), false},
                                      {QStringLiteral("error"),
                                       QJsonObject{{QStringLiteral("code"), QStringLiteral("video_failed")},
                                                   {QStringLiteral("message"), lines.last()}}}});
                }
                process->deleteLater();
            });
    connect(process, &QProcess::errorOccurred, process, [process, reply](QProcess::ProcessError) {
        if (process->state() == QProcess::NotRunning) {
            reply(QJsonObject{{QStringLiteral("ok"), false},
                              {QStringLiteral("error"),
                               QJsonObject{{QStringLiteral("code"), QStringLiteral("video_failed")},
                                           {QStringLiteral("message"), tr("yt-dlp could not be started.")}}}});
            process->deleteLater();
        }
    });
    timer->start(90000);
}

QJsonObject Backend::parseVideoJson(const QByteArray &json) {
    QJsonParseError error;
    const QJsonObject root = QJsonDocument::fromJson(json, &error).object();
    if (error.error != QJsonParseError::NoError || root.isEmpty()) {
        return QJsonObject{{QStringLiteral("ok"), false},
                           {QStringLiteral("error"),
                            QJsonObject{{QStringLiteral("code"), QStringLiteral("bad_json")},
                                        {QStringLiteral("message"), QObject::tr("yt-dlp sent an invalid answer.")}}}};
    }

    QVariantList videos;
    QVariantList audios;
    QHash<QString, QVariantMap> bestVideoByKey;
    QHash<QString, QVariantMap> bestAudioByExt;
    const QJsonArray formats = root.value(QStringLiteral("formats")).toArray();
    for (const QJsonValue &value : formats) {
        const QJsonObject format = value.toObject();
        QString id = format.value(QStringLiteral("format_id")).toString();
        if (id.isEmpty())
            id = format.value(QStringLiteral("id")).toString();
        if (id.isEmpty())
            continue;
        const QString vcodec = format.value(QStringLiteral("vcodec")).toString();
        const QString acodec = format.value(QStringLiteral("acodec")).toString();
        const QString ext = format.value(QStringLiteral("ext")).toString();
        if (ext == QStringLiteral("mhtml"))
            continue;
        qint64 size = static_cast<qint64>(format.value(QStringLiteral("filesize")).toDouble());
        if (size <= 0)
            size = static_cast<qint64>(format.value(QStringLiteral("filesize_approx")).toDouble());
        const int height = format.value(QStringLiteral("height")).toInt();
        const double fps = format.value(QStringLiteral("fps")).toDouble();
        const double tbr = format.value(QStringLiteral("tbr")).toDouble();
        if (vcodec != QStringLiteral("none") && !vcodec.isEmpty()) {
            const bool needsAudio = acodec == QStringLiteral("none") || acodec.isEmpty();
            const int roundedFps = fps > 30 ? qRound(fps) : 0;
            const QString key = QStringLiteral("%1|%2|%3").arg(height).arg(roundedFps).arg(ext);
            if (bestVideoByKey.contains(key)) {
                const QVariantMap prev = bestVideoByKey.value(key);
                if (tbr <= prev.value(QStringLiteral("tbr")).toDouble())
                    continue;
            }
            QString label;
            if (height > 0) {
                label = QStringLiteral("%1p").arg(height);
                if (roundedFps > 0)
                    label += QString::number(roundedFps);
            } else {
                label = format.value(QStringLiteral("format_note")).toString();
                if (label.isEmpty())
                    label = QStringLiteral("Video");
            }
            if (!ext.isEmpty())
                label += QStringLiteral(" · ") + ext.toUpper();
            if (size > 0)
                label += QStringLiteral(" · ") + formatBytes(size);
            QString note = format.value(QStringLiteral("format_note")).toString();
            if (format.value(QStringLiteral("dynamic_range")).toString().contains(QStringLiteral("HDR")))
                note = note.isEmpty() ? QStringLiteral("HDR") : note + QStringLiteral(" · HDR");
            QVariantMap entry;
            entry.insert(QStringLiteral("id"), needsAudio ? id + QStringLiteral("+bestaudio/best") : id);
            entry.insert(QStringLiteral("label"), label);
            entry.insert(QStringLiteral("kind"), needsAudio ? QStringLiteral("video") : QStringLiteral("muxed"));
            entry.insert(QStringLiteral("ext"), ext);
            entry.insert(QStringLiteral("height"), height);
            entry.insert(QStringLiteral("fps"), fps);
            entry.insert(QStringLiteral("tbr"), tbr);
            entry.insert(QStringLiteral("size"), size);
            if (!note.isEmpty())
                entry.insert(QStringLiteral("note"), note);
            bestVideoByKey.insert(key, entry);
        } else if (acodec != QStringLiteral("none") && !acodec.isEmpty()) {
            const double abr = format.value(QStringLiteral("abr")).toDouble();
            const QString key = ext.isEmpty() ? QStringLiteral("audio") : ext;
            if (bestAudioByExt.contains(key)) {
                const QVariantMap prev = bestAudioByExt.value(key);
                if (abr <= prev.value(QStringLiteral("abr")).toDouble()
                    && size <= prev.value(QStringLiteral("size")).toLongLong())
                    continue;
            }
            QString label = QStringLiteral("Audio");
            if (!ext.isEmpty())
                label += QStringLiteral(" · ") + ext.toUpper();
            if (size > 0)
                label += QStringLiteral(" · ") + formatBytes(size);
            QVariantMap entry;
            entry.insert(QStringLiteral("id"), id);
            entry.insert(QStringLiteral("label"), label);
            entry.insert(QStringLiteral("kind"), QStringLiteral("audio"));
            entry.insert(QStringLiteral("ext"), ext);
            entry.insert(QStringLiteral("abr"), abr);
            entry.insert(QStringLiteral("size"), size);
            if (abr > 0)
                entry.insert(QStringLiteral("note"), QStringLiteral("%1 kbps").arg(qRound(abr)));
            bestAudioByExt.insert(key, entry);
        }
    }
    for (const QVariantMap &entry : bestVideoByKey)
        videos.append(entry);
    for (const QVariantMap &entry : bestAudioByExt)
        audios.append(entry);

    std::sort(videos.begin(), videos.end(), [](const QVariant &a, const QVariant &b) {
        const QVariantMap left = a.toMap();
        const QVariantMap right = b.toMap();
        if (left.value(QStringLiteral("height")).toInt() != right.value(QStringLiteral("height")).toInt())
            return left.value(QStringLiteral("height")).toInt() > right.value(QStringLiteral("height")).toInt();
        if (left.value(QStringLiteral("fps")).toDouble() != right.value(QStringLiteral("fps")).toDouble())
            return left.value(QStringLiteral("fps")).toDouble() > right.value(QStringLiteral("fps")).toDouble();
        return left.value(QStringLiteral("tbr")).toDouble() > right.value(QStringLiteral("tbr")).toDouble();
    });
    std::sort(audios.begin(), audios.end(), [](const QVariant &a, const QVariant &b) {
        const QVariantMap left = a.toMap();
        const QVariantMap right = b.toMap();
        if (left.value(QStringLiteral("abr")).toDouble() != right.value(QStringLiteral("abr")).toDouble())
            return left.value(QStringLiteral("abr")).toDouble() > right.value(QStringLiteral("abr")).toDouble();
        return left.value(QStringLiteral("size")).toLongLong() > right.value(QStringLiteral("size")).toLongLong();
    });

    QVariantList formatsOut;
    formatsOut << QVariantMap{{QStringLiteral("id"), QStringLiteral("bestvideo*+bestaudio/best")},
                              {QStringLiteral("label"), QObject::tr("Best quality") + QStringLiteral(" · MP4")},
                              {QStringLiteral("kind"), QStringLiteral("video")},
                              {QStringLiteral("ext"), QStringLiteral("mp4")}};
    for (const QVariant &video : videos)
        formatsOut << video;
    formatsOut << QVariantMap{{QStringLiteral("id"), QStringLiteral("bestaudio")},
                              {QStringLiteral("label"), QObject::tr("Audio only") + QStringLiteral(" · MP3")},
                              {QStringLiteral("kind"), QStringLiteral("audio")},
                              {QStringLiteral("ext"), QStringLiteral("mp3")}};
    for (const QVariant &audio : audios)
        formatsOut << audio;

    QJsonObject answer;
    answer.insert(QStringLiteral("ok"), true);
    answer.insert(QStringLiteral("title"), root.value(QStringLiteral("title")).toString());
    const QString thumbnail = root.value(QStringLiteral("thumbnail")).toString();
    if (!thumbnail.isEmpty())
        answer.insert(QStringLiteral("thumbnail"), thumbnail);
    answer.insert(QStringLiteral("duration"), root.value(QStringLiteral("duration")).toDouble());
    answer.insert(QStringLiteral("formats"), QJsonArray::fromVariantList(formatsOut));
    return answer;
}

void Backend::runStreamProbe(const QString &url, const QJsonObject &message, IpcServer::Reply reply) {
    if (url.isEmpty()) {
        reply(QJsonObject{{QStringLiteral("ok"), false},
                          {QStringLiteral("error"),
                           QJsonObject{{QStringLiteral("code"), QStringLiteral("bad_request")},
                                       {QStringLiteral("message"), QStringLiteral("url is missing")}}}});
        return;
    }
    QNetworkRequest request{QUrl(url)};
    const QString userAgent = message.value(QStringLiteral("userAgent")).toString();
    if (!userAgent.isEmpty())
        request.setHeader(QNetworkRequest::UserAgentHeader, userAgent);
    const QString cookies = message.value(QStringLiteral("cookies")).toString();
    if (!cookies.isEmpty())
        request.setRawHeader("Cookie", cookies.toUtf8());
    const QJsonObject headers = message.value(QStringLiteral("headers")).toObject();
    for (auto it = headers.begin(); it != headers.end(); ++it)
        request.setRawHeader(it.key().toUtf8(), it.value().toString().toUtf8());
    request.setTransferTimeout(30000);
    QNetworkReply *networkReply = m_net->get(request);
    connect(networkReply, &QNetworkReply::finished, this, [reply, networkReply, url] {
        const QByteArray data = networkReply->readAll().left(4 * 1024 * 1024);
        if (networkReply->error() != QNetworkReply::NoError && data.isEmpty()) {
            reply(QJsonObject{{QStringLiteral("ok"), false},
                              {QStringLiteral("error"),
                               QJsonObject{{QStringLiteral("code"), QStringLiteral("stream_failed")},
                                           {QStringLiteral("message"), networkReply->errorString()}}}});
            networkReply->deleteLater();
            return;
        }
        const QString text = QString::fromUtf8(data);
        QVariantList variants;
        if (text.contains(QStringLiteral("#EXTM3U"))) {
            const QStringList lines = text.split('\n');
            int index = 0;
            for (int i = 0; i < lines.size(); ++i) {
                const QString line = lines.at(i).trimmed();
                if (!line.startsWith(QStringLiteral("#EXT-X-STREAM-INF:")))
                    continue;
                const QString attrs = line.mid(18);
                const QRegularExpression bandwidth(QStringLiteral("BANDWIDTH=(\\d+)"));
                const QRegularExpression resolution(QStringLiteral("RESOLUTION=(\\d+)x(\\d+)"));
                const auto bw = bandwidth.match(attrs);
                const auto res = resolution.match(attrs);
                QString uri;
                for (int j = i + 1; j < lines.size(); ++j) {
                    const QString candidate = lines.at(j).trimmed();
                    if (!candidate.isEmpty() && !candidate.startsWith('#')) {
                        uri = candidate;
                        break;
                    }
                }
                if (uri.isEmpty())
                    continue;
                QVariantMap variant;
                variant.insert(QStringLiteral("index"), index++);
                variant.insert(QStringLiteral("url"), QUrl(url).resolved(QUrl(uri)).toString());
                if (bw.hasMatch())
                    variant.insert(QStringLiteral("bandwidth"), bw.captured(1).toLongLong());
                if (res.hasMatch()) {
                    variant.insert(QStringLiteral("width"), res.captured(1).toInt());
                    variant.insert(QStringLiteral("height"), res.captured(2).toInt());
                }
                variants << variant;
            }
        } else if (text.contains(QStringLiteral("<MPD"))) {
            static const QRegularExpression representation(
                QStringLiteral("<Representation\\b([^>]*)>([\\s\\S]*?)</Representation>"));
            auto it = representation.globalMatch(text);
            int index = 0;
            while (it.hasNext()) {
                const auto match = it.next();
                const QString attrs = match.captured(1);
                const QString body = match.captured(2);
                const QRegularExpression attr(QStringLiteral("(\\w+)=\"([^\"]*)\""));
                QHash<QString, QString> values;
                auto attrIt = attr.globalMatch(attrs);
                while (attrIt.hasNext()) {
                    const auto a = attrIt.next();
                    values.insert(a.captured(1), a.captured(2));
                }
                const auto base = QRegularExpression(QStringLiteral("<BaseURL>([^<]+)</BaseURL>")).match(body);
                QVariantMap variant;
                variant.insert(QStringLiteral("index"), index++);
                if (base.hasMatch())
                    variant.insert(QStringLiteral("url"), QUrl(url).resolved(QUrl(base.captured(1).trimmed())).toString());
                else
                    variant.insert(QStringLiteral("url"), url);
                if (!values.value(QStringLiteral("bandwidth")).isEmpty())
                    variant.insert(QStringLiteral("bandwidth"), values.value(QStringLiteral("bandwidth")).toLongLong());
                if (!values.value(QStringLiteral("width")).isEmpty())
                    variant.insert(QStringLiteral("width"), values.value(QStringLiteral("width")).toInt());
                if (!values.value(QStringLiteral("height")).isEmpty())
                    variant.insert(QStringLiteral("height"), values.value(QStringLiteral("height")).toInt());
                variants << variant;
                if (variants.size() >= 100)
                    break;
            }
        }
        QJsonObject answer;
        answer.insert(QStringLiteral("ok"), true);
        answer.insert(QStringLiteral("variants"), QJsonArray::fromVariantList(variants));
        reply(answer);
        networkReply->deleteLater();
    });
}

// ---------------------------------------------------------------------------
// Site grabber.

bool Backend::isFolderUrl(const QString &url) const {
    return LinkResolver::isSupportedFolderUrl(url);
}

QString Backend::folderProvider(const QString &url) const {
    return LinkResolver::providerName(url);
}

void Backend::startGrab(const QString &url, int depth, const QString &extensions, bool sameHost) {
    const QUrl start(url.trimmed());
    if (!start.isValid() || start.scheme().isEmpty()
        || !(start.scheme() == QStringLiteral("http") || start.scheme() == QStringLiteral("https"))) {
        emit grabFailed(tr("That is not a web page address."));
        return;
    }
    m_grabQueue.clear();
    m_grabSeen.clear();
    m_grabResults.clear();
    if (m_resolver)
        m_resolver->cancel();

    // Known file-host folder / package URLs (and X/Twitter media posts) use their structured APIs directly.
    if (m_resolver && (LinkResolver::isSupportedFolderUrl(url) || LinkResolver::extractTwitterStatus(url))) {
        m_grabActive = true;
        emit grabbingChanged();
        m_resolver->resolveFolder(url);
        return;
    }

    m_grabPages = 0;
    m_grabDepth = qBound(0, depth, 4);
    m_grabHost = start.host();
    m_grabSameHost = sameHost;
    m_grabExtensions.clear();
    for (const QString &item : extensions.split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts))
        m_grabExtensions << item.toLower().remove(QRegularExpression(QStringLiteral("^\\*?\\.")));
    if (m_grabExtensions.isEmpty())
        m_grabExtensions = QStringList{"zip", "rar", "7z", "tar", "gz", "xz", "iso", "img", "mp4", "mkv",
                                       "webm", "mp3", "flac", "opus", "m4a", "pdf", "apk", "deb", "rpm",
                                       "appimage", "exe", "msi", "dmg", "epub"};
    m_grabActive = true;
    m_grabQueue.append({start, 0});
    emit grabbingChanged();
    emit grabProgress(0, 0, start.toString());
    fetchNextGrab();
}

void Backend::cancelGrab() {
    m_grabQueue.clear();
    if (m_resolver)
        m_resolver->cancel();
    if (m_grabActive) {
        m_grabActive = false;
        emit grabbingChanged();
        emit grabFinished(QVariantList{}, QString(), QString());
    }
}

void Backend::fetchNextGrab() {
    if (!m_grabActive)
        return;
    if (m_grabQueue.isEmpty() || m_grabPages >= m_grabMaxPages || m_grabResults.size() >= 500) {
        finishGrab();
        return;
    }
    const GrabPage page = m_grabQueue.takeFirst();
    const QString url = page.url.toString();
    if (m_grabSeen.contains(url)) {
        fetchNextGrab();
        return;
    }
    m_grabSeen.insert(url);
    QNetworkRequest request(page.url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Mozilla/5.0 (X11; Linux x86_64) Cascade/1.0"));
    request.setTransferTimeout(20000);
    QNetworkReply *reply = m_net->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, page] {
        reply->deleteLater();
        if (!m_grabActive)
            return;
        ++m_grabPages;
        const QByteArray data = reply->readAll().left(4 * 1024 * 1024);
        const QString contentType = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
        const QString text = QString::fromUtf8(data);
        const bool html = contentType.contains(QStringLiteral("html")) || text.contains(QStringLiteral("<html"), Qt::CaseInsensitive);
        if (html) {
            static const QRegularExpression link(
                QStringLiteral("(?:href|src)\\s*=\\s*[\"']([^\"'#]+)[\"']"),
                QRegularExpression::CaseInsensitiveOption);
            auto it = link.globalMatch(text);
            while (it.hasNext()) {
                const auto match = it.next();
                QString candidate = match.captured(1);
                candidate.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
                if (candidate.startsWith(QStringLiteral("javascript:")) || candidate.startsWith(QStringLiteral("mailto:"))
                    || candidate.startsWith(QStringLiteral("data:")))
                    continue;
                const QUrl resolved = page.url.resolved(QUrl(candidate));
                if (!resolved.isValid() || !(resolved.scheme() == QStringLiteral("http") || resolved.scheme() == QStringLiteral("https")))
                    continue;
                const QString suffix = QFileInfo(resolved.path()).suffix().toLower();
                if (!suffix.isEmpty() && m_grabExtensions.contains(suffix)) {
                    m_grabResults.insert(resolved.toString());
                } else if (page.depth < m_grabDepth
                           && (!m_grabSameHost || resolved.host() == m_grabHost)
                           && !m_grabSeen.contains(resolved.toString())
                           && m_grabQueue.size() < 2000) {
                    m_grabQueue.append({resolved, page.depth + 1});
                }
            }
        }
        emit grabProgress(m_grabPages, m_grabResults.size(), page.url.toString());
        fetchNextGrab();
    });
}

void Backend::finishGrab() {
    if (!m_grabActive)
        return;
    m_grabActive = false;
    QVariantList results;
    for (const QString &url : m_grabResults) {
        QVariantMap item;
        item.insert(QStringLiteral("url"), url);
        item.insert(QStringLiteral("fileName"), QFileInfo(QUrl(url).path()).fileName());
        item.insert(QStringLiteral("size"), -1);
        results << item;
    }
    emit grabbingChanged();
    emit grabFinished(results, QString(), QString());
}

void Backend::addGrabResults(const QVariantList &urls, const QString &packageFolder) {
    QString cleanPkg = packageFolder.trimmed();
    cleanPkg.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|\\x00-\\x1f]")), QStringLiteral("_"));
    while (cleanPkg.startsWith('.'))
        cleanPkg.remove(0, 1);

    const QString baseRoot = cleanPkg.isEmpty() ? downloadDir() : QDir(downloadDir()).filePath(cleanPkg);
    int count = 0;
    for (const QVariant &entry : urls) {
        QVariantMap item = entry.toMap();
        if (item.value(QStringLiteral("url")).toString().trimmed().isEmpty())
            continue;
        QString targetDir = baseRoot;
        const QString sub = item.value(QStringLiteral("subFolder")).toString().trimmed();
        if (!sub.isEmpty()) {
            const QStringList parts = sub.split('/', Qt::SkipEmptyParts);
            for (QString part : parts) {
                part.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|\\x00-\\x1f]")), QStringLiteral("_"));
                if (!part.isEmpty() && part != QStringLiteral(".") && part != QStringLiteral(".."))
                    targetDir = QDir(targetDir).filePath(part);
            }
        }
        if (!cleanPkg.isEmpty() || !sub.isEmpty())
            item.insert(QStringLiteral("saveDir"), targetDir);
        item.insert(QStringLiteral("source"), QStringLiteral("batch"));
        if (!addDownload(item).isEmpty())
            ++count;
    }
    if (count > 0)
        notify(tr("Queued %n file(s)", "", count), QStringLiteral("success"));
}

void Backend::addUrls(const QVariantList &urls) {
    int count = 0;
    for (const QVariant &value : urls) {
        const QString url = value.toString();
        QVariantMap fields;
        fields.insert(QStringLiteral("url"), url);
        fields.insert(QStringLiteral("source"), QStringLiteral("drop"));
        if (!addDownload(fields).isEmpty())
            ++count;
    }
    if (count > 0)
        notify(tr("Queued %n link(s)", "", count), QStringLiteral("success"));
}
