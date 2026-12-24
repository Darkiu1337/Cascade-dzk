#include "backend.h"

#include "extractor.h"
#include "metalink.h"
#include "torrentengine.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusReply>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLocalSocket>
#include <QNetworkProxy>
#include <QNetworkProxyFactory>
#include <QNetworkProxyQuery>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTime>
#include <QUrl>
#include <QUuid>
#include <QVariant>
#include <QtConcurrent>
#include <QtMath>
#include <QXmlStreamReader>

#include <algorithm>
#include <cmath>
#include <memory>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

namespace {

QString normalizeTorrentSaveDir(const QString &raw);

QString configDirectory() {
    const QString override = qEnvironmentVariable("CASCADE_CONFIG_DIR");
    if (!override.isEmpty())
        return override;
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/cascade");
}

QString settingsPath() {
    return configDirectory() + QStringLiteral("/settings.json");
}

constexpr qint64 kMetalinkLimit = 8 * 1024 * 1024;
constexpr qint64 kManifestLimit = 4 * 1024 * 1024;
constexpr qint64 kGrabPageLimit = 4 * 1024 * 1024;

struct CappedBody {
    QByteArray data;
    bool overflow = false;
};
using CappedBodyPtr = std::shared_ptr<CappedBody>;

void attachCappedBody(QNetworkReply *reply, QObject *context, const CappedBodyPtr &body, qint64 limit) {
    QObject::connect(reply, &QNetworkReply::readyRead, context, [reply, body, limit] {
        if (body->overflow) {
            reply->readAll();
            return;
        }
        const QByteArray chunk = reply->readAll();
        if (body->data.size() + chunk.size() > limit) {
            body->data.clear();
            body->overflow = true;
            reply->abort();
        } else {
            body->data.append(chunk);
        }
    });
}

void finishCappedBody(QNetworkReply *reply, const CappedBodyPtr &body, qint64 limit) {
    if (body->overflow) {
        reply->readAll();
        return;
    }
    const QByteArray chunk = reply->readAll();
    if (body->data.size() + chunk.size() > limit) {
        body->data.clear();
        body->overflow = true;
    } else {
        body->data.append(chunk);
    }
}

QString cleanFileName(QString name) {
    name.replace(QRegularExpression(QStringLiteral("[/\\\\\\x00-\\x1f]")), QStringLiteral("_"));
    return name.trimmed();
}

QString defaultDownloads() {
    QString dir = qEnvironmentVariable("XDG_DOWNLOAD_DIR").trimmed();
    if (dir.isEmpty())
        dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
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
    settings.insert(QStringLiteral("themeMode"), QStringLiteral("cascade"));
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
    settings.insert(QStringLiteral("autoRetry"), true);
    settings.insert(QStringLiteral("historyRetentionDays"), 0);
    settings.insert(QStringLiteral("extractAfterDownload"), false);
    settings.insert(QStringLiteral("postAction"), QStringLiteral("none"));
    settings.insert(QStringLiteral("postCommand"), QString());
    settings.insert(QStringLiteral("inhibitSleep"), true);
    settings.insert(QStringLiteral("caronaMode"), false);
    settings.insert(QStringLiteral("caronaLimit"), 200 * 1024);
    settings.insert(QStringLiteral("scheduleDays"), QStringLiteral("1,2,3,4,5,6,7"));
    settings.insert(QStringLiteral("scheduleWindows"), QString());
    settings.insert(QStringLiteral("siteRules"), QString());
    settings.insert(QStringLiteral("clearCookiesOnComplete"), true);
    settings.insert(QStringLiteral("reducedMotion"), false);
    settings.insert(QStringLiteral("fontScale"), 1.0);
    settings.insert(QStringLiteral("fontFamily"), QString());
    settings.insert(QStringLiteral("verifySidecar"), true);
    settings.insert(QStringLiteral("torrentSeedMode"), QStringLiteral("off"));
    settings.insert(QStringLiteral("torrentSeedRatio"), 1.0);
    settings.insert(QStringLiteral("torrentSeedMinutes"), 60);
    settings.insert(QStringLiteral("torrentListenPort"), 0);
    settings.insert(QStringLiteral("torrentDht"), true);
    settings.insert(QStringLiteral("torrentPeX"), true);
    settings.insert(QStringLiteral("torrentLsd"), false);
    settings.insert(QStringLiteral("torrentUpnp"), false);
    settings.insert(QStringLiteral("torrentNatPmp"), false);
    settings.insert(QStringLiteral("torrentUploadLimit"), 0);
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

struct ChecksumSpec {
    QString algorithm;
    QString expected;
    bool valid() const { return !algorithm.isEmpty() && !expected.isEmpty(); }
};

QString normalizeHashAlgorithm(QString algo) {
    algo = algo.trimmed().toLower();
    algo.remove('-');
    if (algo == QStringLiteral("sha256") || algo == QStringLiteral("sha256sum"))
        return QStringLiteral("sha256");
    if (algo == QStringLiteral("sha512") || algo == QStringLiteral("sha512sum"))
        return QStringLiteral("sha512");
    if (algo == QStringLiteral("sha1") || algo == QStringLiteral("sha1sum"))
        return QStringLiteral("sha1");
    if (algo == QStringLiteral("md5") || algo == QStringLiteral("md5sum"))
        return QStringLiteral("md5");
    return {};
}

int expectedChecksumLength(const QString &algorithm) {
    if (algorithm == QStringLiteral("sha512"))
        return 128;
    if (algorithm == QStringLiteral("sha256"))
        return 64;
    if (algorithm == QStringLiteral("sha1"))
        return 40;
    if (algorithm == QStringLiteral("md5"))
        return 32;
    return 0;
}

ChecksumSpec parseChecksumSpec(const QString &raw) {
    ChecksumSpec result;
    QString text = raw.trimmed();
    if (text.isEmpty())
        return result;
    static const QRegularExpression prefixed(
        QStringLiteral("^([A-Za-z0-9-]+)\\s*[:=]\\s*([0-9a-fA-F]{32,128})$"));
    auto match = prefixed.match(text);
    if (match.hasMatch()) {
        result.algorithm = normalizeHashAlgorithm(match.captured(1));
        result.expected = match.captured(2).toLower();
        if (result.algorithm.isEmpty() || result.expected.size() != expectedChecksumLength(result.algorithm)) {
            result.algorithm.clear();
            result.expected.clear();
        }
        return result;
    }
    // openssl / GNU style: "SHA256 (file) = <hex>" or "<hex>  filename"
    static const QRegularExpression gnuStyle(
        QStringLiteral("^(SHA(?:1|256|512)|MD5)\\s*\\([^)]*\\)\\s*=\\s*([0-9a-fA-F]{32,128})$"),
        QRegularExpression::CaseInsensitiveOption);
    match = gnuStyle.match(text);
    if (match.hasMatch()) {
        result.algorithm = normalizeHashAlgorithm(match.captured(1));
        result.expected = match.captured(2).toLower();
        if (result.algorithm.isEmpty() || result.expected.size() != expectedChecksumLength(result.algorithm)) {
            result.algorithm.clear();
            result.expected.clear();
        }
        return result;
    }
    if (text.contains(QRegularExpression(QStringLiteral("^[0-9a-fA-F]{32,128}(\\s|$)"))))
        result.expected = text.section(QRegularExpression(QStringLiteral("\\s+")), 0, 0).toLower();
    if (result.expected.isEmpty())
        return result;
    if (result.expected.size() == 64)
        result.algorithm = QStringLiteral("sha256");
    else if (result.expected.size() == 128)
        result.algorithm = QStringLiteral("sha512");
    else if (result.expected.size() == 40)
        result.algorithm = QStringLiteral("sha1");
    else if (result.expected.size() == 32)
        result.algorithm = QStringLiteral("md5");
    else
        result.expected.clear();
    return result;
}

QString checksumFromDigestHeader(const QString &header) {
    if (header.trimmed().isEmpty())
        return {};
    static const QRegularExpression entry(QStringLiteral("(sha-256|sha-512|sha-1|md5)=:?([^,\\s]+):?"),
                                          QRegularExpression::CaseInsensitiveOption);
    QHash<QString, QString> found;
    for (const QString &part : header.split(',')) {
        const auto match = entry.match(part.trimmed());
        if (!match.hasMatch())
            continue;
        const QString algo = normalizeHashAlgorithm(match.captured(1));
        const QString encoded = match.captured(2);
        const QByteArray bytes = QByteArray::fromBase64(encoded.toLatin1());
        if (algo.isEmpty() || bytes.size() * 2 != expectedChecksumLength(algo))
            continue;
        found.insert(algo, algo + QStringLiteral(":") + QString::fromLatin1(bytes.toHex()));
    }
    for (const QString &preferred : {QStringLiteral("sha512"), QStringLiteral("sha256"),
                                     QStringLiteral("sha1"), QStringLiteral("md5")}) {
        if (found.contains(preferred))
            return found.value(preferred);
    }
    return {};
}

QString checksumFromContentMd5(const QString &header) {
    const QByteArray bytes = QByteArray::fromBase64(header.trimmed().toLatin1());
    if (bytes.size() != 16)
        return {};
    return QStringLiteral("md5:") + QString::fromLatin1(bytes.toHex());
}

QString computeFileChecksum(const QString &algorithm, const QString &path) {
    QCryptographicHash::Algorithm algo = QCryptographicHash::Sha256;
    if (algorithm == QStringLiteral("sha512"))
        algo = QCryptographicHash::Sha512;
    else if (algorithm == QStringLiteral("sha1"))
        algo = QCryptographicHash::Sha1;
    else if (algorithm == QStringLiteral("md5"))
        algo = QCryptographicHash::Md5;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(algo);
    if (!hash.addData(&file))
        return {};
    return QString::fromLatin1(hash.result().toHex());
}

QString base64Auth(const QString &user, const QString &password) {
    return QString::fromLatin1(QStringLiteral("%1:%2").arg(user, password).toUtf8().toBase64());
}

bool headerPresent(const QStringList &headers, const QString &name) {
    for (const QString &line : headers) {
        if (line.section(':', 0, 0).trimmed().compare(name, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

QString sanitizePackageName(QString name) {
    name = name.trimmed();
    name.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|\\x00-\\x1f]")), QStringLiteral("_"));
    while (name.startsWith('.'))
        name.remove(0, 1);
    return name.left(120);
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
    if (m_torrentEngine && m_torrentThread.isRunning()) {
        QMetaObject::invokeMethod(m_torrentEngine, &TorrentEngine::shutdown, Qt::BlockingQueuedConnection);
        m_torrentThread.quit();
        m_torrentThread.wait(6000);
    }
    delete m_torrentEngine;
    m_torrentEngine = nullptr;
    if (m_db.isOpen())
        m_db.close();
    m_db = QSqlDatabase();
    if (!m_dbConnection.isEmpty())
        QSqlDatabase::removeDatabase(m_dbConnection);
}

QString Backend::instanceServerName() {
#ifdef Q_OS_UNIX
    return QStringLiteral("cascade-%1").arg(static_cast<qulonglong>(::getuid()));
#else
    return QStringLiteral("cascade");
#endif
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
        if (record->checksumExpected.isEmpty()) {
            QString parsed = checksumFromDigestHeader(info.value(QStringLiteral("digest")).toString());
            if (parsed.isEmpty())
                parsed = checksumFromContentMd5(info.value(QStringLiteral("contentMd5")).toString());
            if (!parsed.isEmpty()) {
                const ChecksumSpec spec = parseChecksumSpec(parsed);
                if (spec.valid()) {
                    record->checksumAlgo = spec.algorithm;
                    record->checksumExpected = spec.expected;
                    record->checksumStatus = QStringLiteral("pending");
                }
            }
        }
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
                const qint64 nextSize = total > 0 ? total : record->size;
                const bool aggregatesSame = record->received == received && record->size == nextSize
                                            && record->speed == speed && record->activeConnections == active
                                            && record->eta == eta;
                const bool segmentsDirty = id == m_selected && m_liveSegmentsDirty;
                if (record->status == QStringLiteral("downloading")) {
                    record->speedHistory.append(speed);
                    while (record->speedHistory.size() > 80)
                        record->speedHistory.removeFirst();
                }
                if (aggregatesSame && !segmentsDirty) {
                    if (record->status == QStringLiteral("completed"))
                        m_countsCache.valid = false;
                    return;
                }
                record->size = nextSize;
                record->received = received;
                record->speed = speed;
                record->activeConnections = active;
                record->eta = eta;
                if (segmentsDirty)
                    m_liveSegmentsDirty = false;
                emitRow(id, {ReceivedRole, SizeRole, ProgressRole, SpeedRole, EtaRole, ActiveConnectionsRole});
                if (!aggregatesSame)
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
                    saveHttpCheckpoint(*record);
            });
    connect(m_engine, &DownloadEngine::segments, this,
            [this](const QString &id, const QVariantList &segments, int active) {
                Q_UNUSED(active);
                if (id != m_selected)
                    return;
                Record *record = this->record(id);
                if (!record)
                    return;
                if (m_liveSegments.value(id) != segments) {
                    m_liveSegments.insert(id, segments);
                    m_liveSegmentsDirty = true;
                }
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
                if (id == m_selected)
                    m_liveSegmentsDirty = false;
                record->finishedAt = QDateTime::currentMSecsSinceEpoch();
                record->error.clear();
                record->errorCode.clear();
                record->retryCount = 0;
                if (m_settings.value(QStringLiteral("clearCookiesOnComplete"), true).toBool()) {
                    record->cookies.clear();
                    record->finalUrlCookies.clear();
                    record->headers.erase(std::remove_if(record->headers.begin(), record->headers.end(),
                                                         [](const QString &line) {
                                                             const QString key = line.section(':', 0, 0).trimmed().toLower();
                                                             return key == QStringLiteral("authorization")
                                                                    || key == QStringLiteral("cookie")
                                                                    || key == QStringLiteral("proxy-authorization");
                                                         }),
                                          record->headers.end());
                }
                if (record->checksumExpected.isEmpty()
                    && m_settings.value(QStringLiteral("verifySidecar"), true).toBool()) {
                    for (const QString &suffix : {QStringLiteral(".sha256"), QStringLiteral(".sha512"),
                                                  QStringLiteral(".sha1"), QStringLiteral(".md5")}) {
                        QFile sidecar(path + suffix);
                        if (!sidecar.open(QIODevice::ReadOnly))
                            continue;
                        const ChecksumSpec sideSpec = parseChecksumSpec(
                            QString::fromUtf8(sidecar.readLine(512)).trimmed());
                        if (sideSpec.valid()) {
                            record->checksumAlgo = sideSpec.algorithm;
                            record->checksumExpected = sideSpec.expected;
                        }
                        break;
                    }
                }
                const bool needsVerification = !record->checksumExpected.isEmpty();
                if (needsVerification) {
                    record->checksumStatus = QStringLiteral("pending");
                    record->checksumActual.clear();
                }
                if (!record->archiveId.isEmpty()) {
                    QFile archive(QDir(record->saveDir).filePath(QStringLiteral(".cascade-archive.txt")));
                    if (archive.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
                        archive.write(QStringLiteral("cascade %1\n").arg(record->archiveId).toUtf8());
                }
                const bool shouldExtract = record->extractAfter
                    || (m_settings.value(QStringLiteral("extractAfterDownload"), false).toBool()
                        && Extractor::isSupportedArchive(path));
                const QString verifyId = record->id;
                const QString verifyAlgo = record->checksumAlgo;
                const QString verifyExpected = record->checksumExpected;
                saveRecord(*record, false);
                refreshVisible();
                emitRow(id, {FileNameRole, StatusRole, SizeRole, ReceivedRole, ProgressRole,
                             SpeedRole, EtaRole, SavePathRole, SaveDirRole, FinishedRole, ChecksumStatusRole});
                emit countsChanged();
                if (id == m_selected)
                    updateDetail();
                if (needsVerification)
                    verifyFileAsync(verifyId, path, verifyAlgo, verifyExpected);
                if (m_settings.value(QStringLiteral("notifyOnComplete"), true).toBool()) {
                    const QString msg = tr("%1 finished").arg(record->fileName);
                    notify(msg, QStringLiteral("success"));
                    sendDesktopNotification(QStringLiteral("Cascade"), msg);
                }
                if (m_settings.value(QStringLiteral("postAction"), QStringLiteral("none")).toString()
                    != QStringLiteral("none"))
                    m_postActionArmed = true;
                if (!needsVerification && shouldExtract && Extractor::isSupportedArchive(path))
                    extractDownload(id);
                updateSleepInhibitor();
                pumpQueue();
                runPostActions();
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
                if (id == m_selected)
                    m_liveSegmentsDirty = false;
                saveRecord(*record, false);
                refreshVisible();
                emitRow(id, {StatusRole, ErrorRole, SpeedRole, ActiveConnectionsRole});
                emit countsChanged();
                if (id == m_selected)
                    updateDetail();
                notify(error, QStringLiteral("error"));
                updateSleepInhibitor();
                pumpQueue();
            });
    connect(m_engine, &DownloadEngine::failedWithCode, this,
            [this](const QString &id, const QString &error, const QString &code) {
                Record *record = this->record(id);
                if (!record)
                    return;
                record->errorCode = code;
                if (code != QStringLiteral("auth_expired") && !record->error.isEmpty())
                    record->error = error;
                saveRecord(*record, false);
                if (id == m_selected)
                    updateDetail();
                scheduleRetry(id, code);
            });
    m_engineThread.start();
    QMetaObject::invokeMethod(m_engine, &DownloadEngine::start, Qt::QueuedConnection);
    // A limit saved from an earlier run has to reach the fresh engine too, not
    // only the next time the setting is edited.
    const qint64 savedLimit = m_settings.value(QStringLiteral("globalSpeedLimit")).toLongLong();
    QMetaObject::invokeMethod(m_engine, [engine = m_engine, savedLimit] { engine->setGlobalSpeedLimit(savedLimit); },
                              Qt::QueuedConnection);

    if (TorrentEngine::available()) {
        m_torrentEngine = new TorrentEngine;
        m_torrentEngine->moveToThread(&m_torrentThread);
        connect(m_torrentEngine, &TorrentEngine::metadataReady, this,
                [this](const QString &id, const QString &infoHash, const QString &hashV1,
                       const QString &hashV2, const QString &rootName, const QJsonArray &files,
                       qint64 totalSize, const QString &torrentPath) {
                    handleTorrentMetadata(id, infoHash, hashV1, hashV2, rootName, files, totalSize,
                                          torrentPath);
                });
        connect(m_torrentEngine, &TorrentEngine::progress, this,
                [this](const QString &id, const QVariantMap &stats) {
                    Record *record = this->record(id);
                    if (!record || record->kind != QStringLiteral("torrent") || m_removingIds.contains(id))
                        return;
                    if (stats.value(QStringLiteral("filesProgressOnly")).toBool()) {
                        if (stats.contains(QStringLiteral("filesProgress"))) {
                            const QVariantList nextFiles = stats.value(QStringLiteral("filesProgress")).toList();
                            if (m_torrentFileProgress.value(id) == nextFiles)
                                return;
                            m_torrentFileProgress.insert(id, nextFiles);
                        }
                        if (id == m_selected)
                            updateDetail();
                        return;
                    }
                    const qint64 nextSize = static_cast<qint64>(stats.value(QStringLiteral("size")).toDouble());
                    const qint64 resolvedSize = nextSize > 0 ? nextSize : record->size;
                    const qint64 received = static_cast<qint64>(stats.value(QStringLiteral("received")).toDouble());
                    const double downloadRate = stats.value(QStringLiteral("downloadRate")).toDouble();
                    const double uploadRate = stats.value(QStringLiteral("uploadRate")).toDouble();
                    const int peers = stats.value(QStringLiteral("peers")).toInt();
                    const int seeds = stats.value(QStringLiteral("seeds")).toInt();
                    const qint64 uploaded = static_cast<qint64>(stats.value(QStringLiteral("uploaded")).toDouble());
                    const qint64 downloaded = static_cast<qint64>(stats.value(QStringLiteral("downloaded")).toDouble());
                    const qint64 seedSeconds = static_cast<qint64>(stats.value(QStringLiteral("seedSeconds")).toDouble());
                    const double ratio = stats.value(QStringLiteral("ratio")).toDouble();
                    const QString tracker = stats.value(QStringLiteral("tracker")).toString();
                    const int trackerCount = stats.value(QStringLiteral("trackerCount")).toInt();
                    const qint64 eta = stats.contains(QStringLiteral("eta"))
                                           ? static_cast<qint64>(stats.value(QStringLiteral("eta")).toDouble())
                                           : -1;
                    const bool hasFilesProgress = stats.contains(QStringLiteral("filesProgress"));
                    const QVariantList nextFilesProgress = hasFilesProgress
                                                               ? stats.value(QStringLiteral("filesProgress")).toList()
                                                               : QVariantList();
                    const bool filesChanged = hasFilesProgress && (m_torrentFileProgress.value(id) != nextFilesProgress);
                    const bool speedChangedNow = !qFuzzyCompare(record->speed + 1.0, downloadRate + 1.0);
                    const bool uploadRateChanged = !qFuzzyCompare(record->torrentUploadRate + 1.0, uploadRate + 1.0);
                    const bool ratioChanged = !qFuzzyCompare(record->torrentRatio + 1.0, ratio + 1.0);
                    const bool fieldsChanged = resolvedSize != record->size
                                               || received != record->received
                                               || speedChangedNow
                                               || uploadRateChanged
                                               || peers != record->torrentPeers
                                               || seeds != record->torrentSeeds
                                               || uploaded != record->torrentUploaded
                                               || downloaded != record->torrentDownloaded
                                               || seedSeconds != record->torrentSeedSeconds
                                               || ratioChanged
                                               || tracker != record->torrentTracker
                                               || trackerCount != record->torrentTrackerCount
                                               || eta != record->eta
                                               || filesChanged;
                    const bool statusDownloading = record->status == QStringLiteral("downloading");
                    if (!fieldsChanged && (!statusDownloading || downloadRate <= 0.0))
                        return;
                    if (statusDownloading) {
                        record->speedHistory.append(downloadRate);
                        while (record->speedHistory.size() > 80)
                            record->speedHistory.removeFirst();
                    }
                    record->size = resolvedSize;
                    record->received = received;
                    record->speed = downloadRate;
                    record->torrentUploadRate = uploadRate;
                    record->torrentPeers = peers;
                    record->torrentSeeds = seeds;
                    record->torrentUploaded = uploaded;
                    record->torrentDownloaded = downloaded;
                    record->torrentSeedSeconds = seedSeconds;
                    record->torrentRatio = ratio;
                    record->torrentTracker = tracker;
                    record->torrentTrackerCount = trackerCount;
                    record->eta = eta;
                    if (filesChanged)
                        m_torrentFileProgress.insert(id, nextFilesProgress);
                    persistTorrentRecord(*record, false);
                    emitRow(id, {ReceivedRole, SizeRole, ProgressRole, SpeedRole, EtaRole,
                                 TorrentUploadRateRole, TorrentRatioRole, TorrentPeersRole,
                                 TorrentSeedsRole, TorrentUploadedRole, TorrentDownloadedRole,
                                 TorrentSeedSecondsRole, TorrentTrackerRole});
                    if (speedChangedNow || uploadRateChanged)
                        emit speedChanged();
                    if (id == m_selected)
                        updateDetail();
                });
        connect(m_torrentEngine, &TorrentEngine::stateChanged, this,
                [this](const QString &id, const QString &state, const QString &errorCode,
                       const QString &errorMessage) {
                    Record *record = this->record(id);
                    if (!record || record->kind != QStringLiteral("torrent") || m_removingIds.contains(id))
                        return;
                    if (record->status == QStringLiteral("paused") || record->status == QStringLiteral("completed"))
                        return;
                    if (state == QStringLiteral("seeding")) {
                        if (record->status != QStringLiteral("seeding")) {
                            record->status = QStringLiteral("seeding");
                            record->torrentPayloadComplete = true;
                            record->torrentPrevStatus.clear();
                            record->speed = 0;
                            record->error.clear();
                            record->errorCode.clear();
                            persistTorrentRecord(*record, true);
                            refreshVisible();
                            emitRow(id, {StatusRole, ErrorRole, SpeedRole, ProgressRole,
                                         TorrentPayloadCompleteRole});
                            emit countsChanged();
                            emit speedChanged();
                            updateSleepInhibitor();
                            if (id == m_selected)
                                updateDetail();
                            pumpQueue();
                        }
                    } else if (state == QStringLiteral("downloading") || state == QStringLiteral("probing")) {
                        if (record->status != state) {
                            record->status = state;
                            record->error.clear();
                            record->errorCode.clear();
                            record->torrentPrevStatus = state;
                            persistTorrentRecord(*record, true);
                            refreshVisible();
                            emitRow(id, {StatusRole, ErrorRole, PausedRole});
                            emit countsChanged();
                            if (id == m_selected)
                                updateDetail();
                        }
                    }
                    Q_UNUSED(errorCode);
                    Q_UNUSED(errorMessage);
                });
        connect(m_torrentEngine, &TorrentEngine::completed, this,
                [this](const QString &id, qint64 received, qint64 size, qint64 uploaded,
                       qint64 downloaded, qint64 seedSeconds) {
                    Record *record = this->record(id);
                    if (!record || record->kind != QStringLiteral("torrent"))
                        return;
                    record->status = QStringLiteral("completed");
                    record->torrentPayloadComplete = true;
                    record->torrentPrevStatus.clear();
                    record->size = size > 0 ? size : record->size;
                    record->received = received;
                    record->torrentUploaded = uploaded;
                    record->torrentDownloaded = downloaded;
                    record->torrentSeedSeconds = seedSeconds;
                    record->torrentRatio = downloaded > 0
                                               ? static_cast<double>(uploaded) / static_cast<double>(downloaded)
                                               : 0.0;
                    record->speed = 0;
                    record->torrentUploadRate = 0;
                    record->eta = 0;
                    record->error.clear();
                    record->errorCode.clear();
                    record->finishedAt = QDateTime::currentMSecsSinceEpoch();
                    QVariantList progress;
                    for (int i = 0; i < record->torrentFiles.size(); ++i) {
                        const bool selected = record->torrentFiles.at(i).toObject()
                                                  .value(QStringLiteral("selected")).toBool(true);
                        progress.append(selected ? 1.0 : 0.0);
                    }
                    if (!progress.isEmpty())
                        m_torrentFileProgress.insert(id, progress);
                    persistTorrentRecord(*record, true);
                    refreshVisible();
                    emitRow(id, {StatusRole, ErrorRole, SizeRole, ReceivedRole, ProgressRole, SpeedRole,
                                 EtaRole, FinishedRole, TorrentUploadRateRole, TorrentRatioRole,
                                 TorrentUploadedRole, TorrentDownloadedRole, TorrentSeedSecondsRole,
                                 TorrentPayloadCompleteRole, TorrentFilesRole});
                    emit countsChanged();
                    emit speedChanged();
                    if (id == m_selected)
                        updateDetail();
                    if (m_settings.value(QStringLiteral("notifyOnComplete"), true).toBool()) {
                        const QString msg = tr("%1 finished").arg(record->fileName);
                        notify(msg, QStringLiteral("success"));
                        sendDesktopNotification(QStringLiteral("Cascade"), msg);
                    }
                    updateSleepInhibitor();
                    pumpQueue();
                });
        connect(m_torrentEngine, &TorrentEngine::failed, this,
                [this](const QString &id, const QString &errorCode, const QString &errorMessage) {
                    Record *record = this->record(id);
                    if (!record || record->kind != QStringLiteral("torrent"))
                        return;
                    if (record->status == QStringLiteral("completed") || record->status == QStringLiteral("paused"))
                        return;
                    record->status = QStringLiteral("failed");
                    record->errorCode = errorCode;
                    record->error = torrentErrorMessage(errorCode, errorMessage);
                    record->speed = 0;
                    record->torrentUploadRate = 0;
                    persistTorrentRecord(*record, true);
                    refreshVisible();
                    emitRow(id, {StatusRole, ErrorRole, SpeedRole, TorrentUploadRateRole});
                    emit countsChanged();
                    emit speedChanged();
                    if (id == m_selected)
                        updateDetail();
                    notify(record->error, QStringLiteral("error"));
                    updateSleepInhibitor();
                    pumpQueue();
                });
        connect(m_torrentEngine, &TorrentEngine::removed, this,
                [this](const QString &id, bool ok, const QString &error) {
                    if (!m_removingIds.contains(id))
                        return;
                    if (!ok) {
                        m_removingIds.remove(id);
                        m_removingDeleteFiles.remove(id);
                        notify(error.isEmpty() ? tr("Could not remove the torrent. Try again.") : error,
                               QStringLiteral("error"));
                        emitRow(id, {RemovingRole});
                        if (id == m_selected)
                            updateDetail();
                        return;
                    }
                    confirmTorrentRemoval(id, m_removingDeleteFiles.value(id, false));
                });
        connect(m_torrentEngine, &TorrentEngine::discarded, this,
                [this](const QString &id, bool ok, const QString &error) {
                    Record *record = this->record(id);
                    if (!record || record->kind != QStringLiteral("torrent"))
                        return;
                    if (!ok) {
                        m_removingIds.remove(id);
                        m_removingDeleteFiles.remove(id);
                        notify(error.isEmpty() ? tr("Could not restart the torrent. Try again.") : error,
                               QStringLiteral("error"));
                        emitRow(id, {RemovingRole});
                        if (id == m_selected)
                            updateDetail();
                        return;
                    }
                    m_removingIds.remove(id);
                    m_removingDeleteFiles.remove(id);
                    removeTorrentManifestFiles(record->saveDir, record->torrentFiles, false);
                    QFile::remove(TorrentEngine::privateDirectory() + QLatin1Char('/') + id + QStringLiteral(".fastresume"));
                    record->received = 0;
                    record->torrentUploaded = 0;
                    record->torrentDownloaded = 0;
                    record->torrentSeedSeconds = 0;
                    record->torrentRatio = 0;
                    record->torrentUploadRate = 0;
                    record->torrentPayloadComplete = false;
                    record->torrentPrevStatus = QStringLiteral("downloading");
                    record->speed = 0;
                    record->finishedAt = 0;
                    record->archived = false;
                    record->retryCount = 0;
                    record->error.clear();
                    record->errorCode.clear();
                    m_torrentFileProgress.remove(id);
                    record->status = QStringLiteral("queued");
                    persistTorrentRecord(*record, true);
                    refreshVisible();
                    emitRow(id, {StatusRole, ErrorRole, ReceivedRole, SizeRole, ProgressRole, SpeedRole,
                                 ArchivedRole, TorrentUploadRateRole, TorrentRatioRole, TorrentUploadedRole,
                                 TorrentDownloadedRole, TorrentSeedSecondsRole,
                                 TorrentPayloadCompleteRole, TorrentFilesRole});
                    emit countsChanged();
                    if (id == m_selected)
                        updateDetail();
                    pumpQueue();
                });
        connect(m_torrentEngine, &TorrentEngine::listenPortResult, this,
                [this](int requestId, int port, bool ok, const QString &error) {
                    if (requestId != m_torrentPortRequest)
                        return;
                    m_pendingListenPort = -1;
                    if (ok) {
                        m_settings.insert(QStringLiteral("torrentListenPort"), port);
                        saveSettings();
                        emit settingsChanged();
                    } else {
                        Q_UNUSED(error);
                        emit settingsChanged();
                        const QString message = tr("Could not listen on port %1. Choose another port.").arg(port);
                        notify(message, QStringLiteral("error"));
                        emit torrentPortChangeFailed(message);
                    }
                });
        m_torrentThread.start();
        QMetaObject::invokeMethod(m_torrentEngine, &TorrentEngine::start, Qt::QueuedConnection);
        configureTorrentEngine();
    }

    connect(&m_picker, &PortalDirectoryPicker::folderChosen, this,
            [this](const QUrl &url) { emit folderChosen(url); });
    connect(&m_picker, &PortalDirectoryPicker::failed, this,
            [this](const QString &message) { emit folderChoiceFailed(message); });
    connect(&m_picker, &PortalDirectoryPicker::torrentFileChosen, this,
            [this](const QUrl &url) { emit torrentFileChosen(url); });

    m_ipc.setHandler([this](const QJsonObject &message, IpcServer::Reply reply) {
        handleIpc(message, std::move(reply));
    });
    m_ipc.start();

    // A second launch asks the running window to come forward instead of
    // starting a second copy that would fight over the database and port.
    m_instance.setSocketOptions(QLocalServer::UserAccessOption);
    if (m_instance.listen(Backend::instanceServerName())) {
        connect(&m_instance, &QLocalServer::newConnection, this, [this] {
            while (QLocalSocket *socket = m_instance.nextPendingConnection()) {
                const auto buffer = std::make_shared<QByteArray>();
                const auto handled = std::make_shared<bool>(false);
                connect(socket, &QLocalSocket::readyRead, this, [this, socket, buffer, handled] {
                    if (*handled) {
                        socket->readAll();
                        return;
                    }
                    buffer->append(socket->readAll());
                    const QByteArray raw = buffer->trimmed();
                    if (raw.startsWith('{') && !raw.contains('\n')) {
                        QJsonParseError pending{};
                        QJsonDocument::fromJson(raw, &pending);
                        if (pending.error != QJsonParseError::NoError)
                            return;
                    }
                    *handled = true;
                    if (raw.startsWith('{')) {
                        const QJsonParseError parseError = [&] {
                            QJsonParseError e{};
                            QJsonDocument::fromJson(raw, &e);
                            return e;
                        }();
                        if (parseError.error != QJsonParseError::NoError) {
                            socket->write("{\"ok\":false,\"error\":\"Invalid request\"}\n");
                            socket->flush();
                            socket->disconnectFromServer();
                            socket->deleteLater();
                            return;
                        }
                        const QJsonObject request = QJsonDocument::fromJson(raw).object();
                        const QString command = request.value(QStringLiteral("command")).toString();
                        const QVariantMap args = request.value(QStringLiteral("args")).toObject().toVariantMap();
                        const QByteArray response = handleCommand(command, args).toUtf8() + '\n';
                        socket->write(response);
                        socket->flush();
                        socket->waitForBytesWritten(500);
                    } else if (raw == "show" || raw.isEmpty()) {
                        emit showRequested();
                    } else {
                        const QString response = handleCommand(QString::fromUtf8(raw), {});
                        socket->write(response.toUtf8() + '\n');
                        socket->flush();
                        socket->waitForBytesWritten(500);
                    }
                    socket->disconnectFromServer();
                    socket->deleteLater();
                });
                connect(socket, &QLocalSocket::disconnected, socket, &QLocalSocket::deleteLater);
            }
        });
    }

    m_net = new QNetworkAccessManager(this);
    applyNetworkProxy();
    m_resolver = new LinkResolver(m_net, this);
    connect(m_resolver, &LinkResolver::progress, this, &Backend::grabProgress);
    connect(m_resolver, &LinkResolver::finished, this,
            [this](const QVariantList &items, const QString &packageName, const QString &provider) {
                m_grabActive = false;
                const bool autoAdd = m_grabFromBrowser;
                m_grabFromBrowser = false;
                emit grabbingChanged();
                if (autoAdd) {
                    if (!items.isEmpty())
                        addGrabResults(items, packageName);
                    else
                        notify(tr("No files were found in that folder."), QStringLiteral("info"));
                }
                emit grabFinished(items, packageName, provider);
            });
    connect(m_resolver, &LinkResolver::failed, this, [this](const QString &message) {
        m_grabActive = false;
        const bool wasBrowser = m_grabFromBrowser;
        m_grabFromBrowser = false;
        emit grabbingChanged();
        if (wasBrowser)
            notify(message.isEmpty() ? tr("Could not resolve that folder.") : message, QStringLiteral("error"));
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
            if (text.startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive)) {
                m_lastClipboard = text;
                QVariantMap fields;
                fields.insert(QStringLiteral("url"), text);
                fields.insert(QStringLiteral("source"), QStringLiteral("clipboard"));
                const QVariantMap result = addDownloadChecked(fields);
                if (!result.value(QStringLiteral("id")).toString().isEmpty())
                    notify(tr("Added a link from the clipboard"), QStringLiteral("info"));
                else if (!result.value(QStringLiteral("errorMessage")).toString().isEmpty())
                    notify(result.value(QStringLiteral("errorMessage")).toString(), QStringLiteral("error"));
                return;
            }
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
            if (it->kind == QStringLiteral("torrent"))
                it->torrentPrevStatus = QStringLiteral("downloading");
            it->status = QStringLiteral("paused");
            it->error = tr("Interrupted");
            if (autoResume)
                it->status = QStringLiteral("queued");
            saveRecord(*it, false);
        } else if (it->kind == QStringLiteral("torrent") && it->status == QStringLiteral("seeding")
                   && !autoResume) {
            it->status = QStringLiteral("paused");
            it->torrentPrevStatus = QStringLiteral("seeding");
            it->error = tr("Interrupted");
            saveRecord(*it, false);
        }
    }
    const int retentionDays = m_settings.value(QStringLiteral("historyRetentionDays"), 0).toInt();
    if (retentionDays > 0 && m_db.isOpen()) {
        const qint64 cutoff = QDateTime::currentMSecsSinceEpoch()
                              - static_cast<qint64>(retentionDays) * 86400000LL;
        QList<QString> expired;
        for (auto it = m_records.begin(); it != m_records.end(); ++it) {
            if (it->archived && it->finishedAt > 0 && it->finishedAt < cutoff)
                expired << it.key();
        }
        for (const QString &id : expired) {
            const Record *rec = this->record(id);
            if (rec && rec->kind == QStringLiteral("torrent"))
                removeTorrentPrivateFiles(rec->id, rec->torrentPath);
            m_records.remove(id);
            m_order.removeOne(id);
            m_torrentSources.remove(id);
            m_torrentFileProgress.remove(id);
            deleteRecord(id);
        }
    }

    refreshVisible();
    emit countsChanged();
    applyEffectiveLimit();
    applySchedule();
    if (m_torrentEngine) {
        const QList<QString> restoreIds = m_order;
        for (const QString &id : restoreIds) {
            const Record *record = this->record(id);
            if (record && record->kind == QStringLiteral("torrent")
                && record->status == QStringLiteral("seeding"))
                dispatchTorrentRestore(id);
        }
    }
    pumpQueue();
    updateSleepInhibitor();
    for (auto it = m_records.begin(); it != m_records.end(); ++it) {
        if (it->status == QStringLiteral("completed") && it->checksumStatus == QStringLiteral("pending")
            && !it->checksumExpected.isEmpty() && !it->checksumAlgo.isEmpty()) {
            const QString id = it->id;
            const QString path = QDir(it->saveDir).filePath(it->fileName);
            const QString algo = it->checksumAlgo;
            const QString expected = it->checksumExpected;
            QTimer::singleShot(0, this, [this, id, path, algo, expected] {
                verifyFileAsync(id, path, algo, expected);
            });
        }
    }

    // Retry failed transient jobs on startup when auto-retry is enabled.
    if (m_settings.value(QStringLiteral("autoRetry"), true).toBool()) {
        for (auto it = m_records.begin(); it != m_records.end(); ++it) {
            if (it->status == QStringLiteral("failed") && !it->errorCode.isEmpty())
                scheduleRetry(it->id, it->errorCode);
        }
    }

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
            record.position = m_nextPosition++;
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
        if (TorrentEngine::available()) {
            Record torrent;
            torrent.id = QStringLiteral("demo-torrent");
            torrent.url = QStringLiteral("magnet:?xt=urn:btih:6f1c2a9d4b8e7f3051c2d3e4f5a6b7c8d9e0f1a2");
            torrent.fileName = QStringLiteral("Cascade-1.0-linux-x86_64");
            torrent.saveDir = downloadDir();
            torrent.category = QStringLiteral("Torrents");
            torrent.kind = QStringLiteral("torrent");
            torrent.status = QStringLiteral("seeding");
            torrent.size = 2147483648LL;
            torrent.received = torrent.size;
            torrent.torrentInfoHash = QStringLiteral("6f1c2a9d4b8e7f3051c2d3e4f5a6b7c8d9e0f1a2");
            torrent.torrentUploaded = 402653184LL;
            torrent.torrentDownloaded = 1073741824LL;
            torrent.torrentRatio = 0.375;
            torrent.torrentPeers = 18;
            torrent.torrentSeeds = 7;
            torrent.torrentUploadRate = 1261568;
            torrent.torrentSeedSeconds = 5400;
            torrent.torrentTracker = QStringLiteral("https://tracker.example.org/announce");
            torrent.torrentTrackerCount = 2;
            torrent.torrentPayloadComplete = true;
            torrent.addedAt = QDateTime::currentMSecsSinceEpoch() - 1000 * 60 * 42;
            torrent.finishedAt = QDateTime::currentMSecsSinceEpoch() - 1000 * 60 * 9;
            torrent.position = m_nextPosition++;
            const auto fileEntry = [](const QString &path, double size, bool selected) {
                QJsonObject entry;
                entry.insert(QStringLiteral("path"), path);
                entry.insert(QStringLiteral("size"), size);
                entry.insert(QStringLiteral("selected"), selected);
                return entry;
            };
            torrent.torrentFiles.append(fileEntry(QStringLiteral("Cascade-1.0-linux-x86_64/cascade-1.0.iso"),
                                                  1879048192.0, true));
            torrent.torrentFiles.append(fileEntry(QStringLiteral("Cascade-1.0-linux-x86_64/README.txt"),
                                                  65536.0, true));
            torrent.torrentFiles.append(fileEntry(QStringLiteral("Cascade-1.0-linux-x86_64/SHA256SUMS"),
                                                  2048.0, true));
            m_records.insert(torrent.id, torrent);
            m_order.append(torrent.id);
            m_torrentFileProgress.insert(torrent.id, QVariantList{1.0, 1.0, 1.0});
        }
        m_selected = qEnvironmentVariableIsSet("CASCADE_DEMO_TORRENT") ? QStringLiteral("demo-torrent")
                                                                       : QStringLiteral("demo-video");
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
    const QString seedMode = loaded.value(QStringLiteral("torrentSeedMode"), QStringLiteral("off")).toString();
    if (seedMode != QStringLiteral("ratio") && seedMode != QStringLiteral("time")
        && seedMode != QStringLiteral("manual"))
        loaded.insert(QStringLiteral("torrentSeedMode"), QStringLiteral("off"));
    bool ok = false;
    const double seedRatio = loaded.value(QStringLiteral("torrentSeedRatio"), 1.0).toDouble(&ok);
    if (!ok || !std::isfinite(seedRatio) || seedRatio <= 0.0)
        loaded.insert(QStringLiteral("torrentSeedRatio"), 1.0);
    const double seedMinutes = loaded.value(QStringLiteral("torrentSeedMinutes"), 60).toDouble(&ok);
    if (!ok || !std::isfinite(seedMinutes) || seedMinutes < 1.0 || seedMinutes != std::floor(seedMinutes))
        loaded.insert(QStringLiteral("torrentSeedMinutes"), 60);
    const double uploadLimit = loaded.value(QStringLiteral("torrentUploadLimit"), 0).toDouble(&ok);
    if (!ok || !std::isfinite(uploadLimit) || uploadLimit < 0.0 || uploadLimit != std::floor(uploadLimit))
        loaded.insert(QStringLiteral("torrentUploadLimit"), 0);
    const int listenPort = loaded.value(QStringLiteral("torrentListenPort"), 0).toInt(&ok);
    if (!ok || !(listenPort == 0 || (listenPort >= 1024 && listenPort <= 65535)))
        loaded.insert(QStringLiteral("torrentListenPort"), 0);
    m_settings = loaded;
}

void Backend::saveSettings() {
    if (qEnvironmentVariableIsSet("CASCADE_DEMO"))
        return;
    QDir().mkpath(configDirectory());
    QFile::setPermissions(configDirectory(), QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                                    | QFileDevice::ExeOwner);
    QSaveFile file(settingsPath());
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(QJsonObject::fromVariantMap(m_settings))
                   .toJson(QJsonDocument::Indented));
    file.commit();
    QFile::setPermissions(settingsPath(), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

void Backend::openDatabase() {
    QDir().mkpath(IpcServer::dataDirectory());
    QFile::setPermissions(IpcServer::dataDirectory(), QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                                           | QFileDevice::ExeOwner);
    m_dbConnection = QStringLiteral("cascade-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_dbConnection);
    m_db.setDatabaseName(IpcServer::dataDirectory() + QStringLiteral("/cascade.db"));
    if (!m_db.open()) {
        qWarning("cascade: cannot open the history database: %s", qPrintable(m_db.lastError().text()));
        return;
    }
    QFile::setPermissions(IpcServer::dataDirectory() + QStringLiteral("/cascade.db"),
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QSqlQuery query(m_db);
    query.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
    query.exec(QStringLiteral("PRAGMA synchronous=NORMAL"));
    query.exec(QStringLiteral(
        "CREATE TABLE IF NOT EXISTS downloads ("
        "id TEXT PRIMARY KEY, url TEXT, final_url TEXT, file_name TEXT, save_dir TEXT, part_path TEXT,"
        "size INTEGER, received INTEGER, status TEXT, kind TEXT, category TEXT, error TEXT,"
        "connections INTEGER, speed_limit INTEGER, resumable INTEGER, etag TEXT, last_modified TEXT,"
        "segments TEXT, request TEXT, added_at INTEGER, finished_at INTEGER, position INTEGER,"
        "priority INTEGER DEFAULT 1, package_id TEXT, package_name TEXT,"
        "checksum_algo TEXT, checksum_expected TEXT, checksum_actual TEXT, checksum_status TEXT,"
        "mirrors TEXT, archived INTEGER DEFAULT 0, extracted INTEGER DEFAULT 0, error_code TEXT, retry_count INTEGER DEFAULT 0,"
        "info_hash TEXT, torrent_path TEXT, torrent_files TEXT, torrent_uploaded INTEGER DEFAULT 0,"
        "torrent_downloaded INTEGER DEFAULT 0, torrent_seed_seconds INTEGER DEFAULT 0,"
        "torrent_prev_status TEXT, torrent_payload_complete INTEGER DEFAULT 0, info_hash_v1 TEXT, info_hash_v2 TEXT)"));
    // Additive, idempotent schema migrations for databases created by older builds.
    QSet<QString> existing;
    if (query.exec(QStringLiteral("PRAGMA table_info(downloads)"))) {
        while (query.next())
            existing.insert(query.value(1).toString());
    }
    const auto ensureColumn = [&](const QString &name, const QString &definition) {
        if (existing.contains(name))
            return;
        QSqlQuery alter(m_db);
        alter.exec(QStringLiteral("ALTER TABLE downloads ADD COLUMN %1 %2").arg(name, definition));
    };
    ensureColumn(QStringLiteral("priority"), QStringLiteral("INTEGER DEFAULT 1"));
    ensureColumn(QStringLiteral("package_id"), QStringLiteral("TEXT"));
    ensureColumn(QStringLiteral("package_name"), QStringLiteral("TEXT"));
    ensureColumn(QStringLiteral("checksum_algo"), QStringLiteral("TEXT"));
    ensureColumn(QStringLiteral("checksum_expected"), QStringLiteral("TEXT"));
    ensureColumn(QStringLiteral("checksum_actual"), QStringLiteral("TEXT"));
    ensureColumn(QStringLiteral("checksum_status"), QStringLiteral("TEXT"));
    ensureColumn(QStringLiteral("mirrors"), QStringLiteral("TEXT"));
    ensureColumn(QStringLiteral("archived"), QStringLiteral("INTEGER DEFAULT 0"));
    ensureColumn(QStringLiteral("extracted"), QStringLiteral("INTEGER DEFAULT 0"));
    ensureColumn(QStringLiteral("error_code"), QStringLiteral("TEXT"));
    ensureColumn(QStringLiteral("retry_count"), QStringLiteral("INTEGER DEFAULT 0"));
    ensureColumn(QStringLiteral("info_hash"), QStringLiteral("TEXT"));
    ensureColumn(QStringLiteral("torrent_path"), QStringLiteral("TEXT"));
    ensureColumn(QStringLiteral("torrent_files"), QStringLiteral("TEXT"));
    ensureColumn(QStringLiteral("torrent_uploaded"), QStringLiteral("INTEGER DEFAULT 0"));
    ensureColumn(QStringLiteral("torrent_downloaded"), QStringLiteral("INTEGER DEFAULT 0"));
    ensureColumn(QStringLiteral("torrent_seed_seconds"), QStringLiteral("INTEGER DEFAULT 0"));
    ensureColumn(QStringLiteral("torrent_prev_status"), QStringLiteral("TEXT"));
    ensureColumn(QStringLiteral("torrent_payload_complete"), QStringLiteral("INTEGER DEFAULT 0"));
    ensureColumn(QStringLiteral("info_hash_v1"), QStringLiteral("TEXT"));
    ensureColumn(QStringLiteral("info_hash_v2"), QStringLiteral("TEXT"));
    QSqlQuery version(m_db);
    version.exec(QStringLiteral("PRAGMA user_version = 3"));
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
        const QVariant priorityValue = query.value(QStringLiteral("priority"));
        record.priority = priorityValue.isNull() ? 1 : qBound(0, priorityValue.toInt(), 2);
        record.packageId = query.value(QStringLiteral("package_id")).toString();
        record.packageName = query.value(QStringLiteral("package_name")).toString();
        record.checksumAlgo = query.value(QStringLiteral("checksum_algo")).toString();
        record.checksumExpected = query.value(QStringLiteral("checksum_expected")).toString();
        record.checksumActual = query.value(QStringLiteral("checksum_actual")).toString();
        record.checksumStatus = query.value(QStringLiteral("checksum_status")).toString();
        if (record.checksumStatus.isEmpty())
            record.checksumStatus = QStringLiteral("none");
        record.errorCode = query.value(QStringLiteral("error_code")).toString();
        record.retryCount = query.value(QStringLiteral("retry_count")).toInt();
        record.archived = query.value(QStringLiteral("archived")).toBool();
        record.extracted = query.value(QStringLiteral("extracted")).toBool();
        record.torrentInfoHash = query.value(QStringLiteral("info_hash")).toString();
        record.torrentHashV1 = query.value(QStringLiteral("info_hash_v1")).toString();
        record.torrentHashV2 = query.value(QStringLiteral("info_hash_v2")).toString();
        record.torrentPath = query.value(QStringLiteral("torrent_path")).toString();
        record.torrentUploaded = query.value(QStringLiteral("torrent_uploaded")).toLongLong();
        record.torrentDownloaded = query.value(QStringLiteral("torrent_downloaded")).toLongLong();
        record.torrentSeedSeconds = query.value(QStringLiteral("torrent_seed_seconds")).toLongLong();
        record.torrentPrevStatus = query.value(QStringLiteral("torrent_prev_status")).toString();
        record.torrentPayloadComplete = query.value(QStringLiteral("torrent_payload_complete")).toBool();
        const QJsonArray manifest = QJsonDocument::fromJson(query.value(QStringLiteral("torrent_files")).toByteArray()).array();
        record.torrentFiles = manifest;
        if (record.kind == QStringLiteral("torrent")) {
            const QString normalized = normalizeTorrentSaveDir(record.saveDir);
            if (!normalized.isEmpty())
                record.saveDir = normalized;
        }
        if (record.kind == QStringLiteral("torrent"))
            record.torrentRatio = record.torrentDownloaded > 0
                                      ? static_cast<double>(record.torrentUploaded) / static_cast<double>(record.torrentDownloaded)
                                      : 0.0;
        const QJsonArray mirrorArray = QJsonDocument::fromJson(query.value(QStringLiteral("mirrors")).toByteArray()).array();
        for (const QJsonValue &value : mirrorArray)
            record.mirrors << value.toString();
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
        record.subtitles = spec.subtitles;
        record.audioTrack = spec.audioTrack;
        record.playlist = spec.playlist;
        record.playlistNewOnly = spec.playlistNewOnly;
        record.playlistItems = spec.playlistItems;
        record.pageUrl = request.value(QStringLiteral("pageUrl")).toString();
        record.incognito = request.value(QStringLiteral("incognito")).toBool();
        record.extractAfter = request.value(QStringLiteral("extractAfter")).toBool();
        record.archiveId = request.value(QStringLiteral("archiveId")).toString();
        if (record.connections <= 0)
            record.connections = qBound(1, m_settings.value(QStringLiteral("connections")).toInt(), 16);
        if (record.category.isEmpty())
            record.category = categoryFor(record.fileName);
        if (record.status.isEmpty())
            record.status = QStringLiteral("paused");
        if (record.kind == QStringLiteral("torrent")
            && record.errorCode == QStringLiteral("path_conflict")
            && record.status != QStringLiteral("failed")) {
            record.status = QStringLiteral("failed");
            if (record.error.isEmpty())
                record.error = tr("A file or folder with this name already exists.");
        }
        if (record.kind == QStringLiteral("torrent") && !TorrentEngine::available()) {
            // Keep records created by a libtorrent build hidden in builds
            // without torrent support so no dead controls are shown. They stay
            // in the database and return when a capable build opens it again.
            m_nextPosition = qMax(m_nextPosition, record.position + 1);
            continue;
        }
        m_records.insert(record.id, record);
        m_order.append(record.id);
        m_nextPosition = qMax(m_nextPosition, record.position + 1);
    }
}

void Backend::saveRecord(const Record &record, bool insert) {
    if (!m_db.isOpen())
        return;
    QSqlQuery query(m_db);
    const QByteArray segments = QJsonDocument(record.segments).toJson(QJsonDocument::Compact);
    const QByteArray request = QJsonDocument(specJson(record)).toJson(QJsonDocument::Compact);
    const QByteArray mirrors = QJsonDocument(QJsonArray::fromStringList(record.mirrors)).toJson(QJsonDocument::Compact);
    const QByteArray torrentFiles = QJsonDocument(record.torrentFiles).toJson(QJsonDocument::Compact);
    if (insert) {
        query.prepare(QStringLiteral(
            "INSERT OR REPLACE INTO downloads (id, url, final_url, file_name, save_dir, part_path, size, received,"
            "status, kind, category, error, connections, speed_limit, resumable, etag, last_modified, segments,"
            "request, added_at, finished_at, position, priority, package_id, package_name, checksum_algo,"
            "checksum_expected, checksum_actual, checksum_status, mirrors, archived, extracted, error_code, retry_count,"
            "info_hash, torrent_path, torrent_files, torrent_uploaded, torrent_downloaded, torrent_seed_seconds,"
            "torrent_prev_status, torrent_payload_complete, info_hash_v1, info_hash_v2)"
            " VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
    } else {
        query.prepare(QStringLiteral(
            "UPDATE downloads SET url=?, final_url=?, file_name=?, save_dir=?, part_path=?, size=?, received=?,"
            "status=?, kind=?, category=?, error=?, connections=?, speed_limit=?, resumable=?, etag=?,"
            "last_modified=?, segments=?, request=?, added_at=?, finished_at=?, position=?, priority=?,"
            "package_id=?, package_name=?, checksum_algo=?, checksum_expected=?, checksum_actual=?,"
            "checksum_status=?, mirrors=?, archived=?, extracted=?, error_code=?, retry_count=?,"
            "info_hash=?, torrent_path=?, torrent_files=?, torrent_uploaded=?, torrent_downloaded=?,"
            "torrent_seed_seconds=?, torrent_prev_status=?, torrent_payload_complete=?,"
            "info_hash_v1=?, info_hash_v2=? WHERE id=?"));
    }
    const QVariantList values{
        record.url, record.finalUrl, record.fileName, record.saveDir, record.partPath,
        record.size, record.received, record.status, record.kind, record.category,
        record.error, record.connections, record.speedLimit, record.resumable,
        record.etag, record.lastModified, QString::fromUtf8(segments), QString::fromUtf8(request),
        record.addedAt, record.finishedAt, record.position, record.priority, record.packageId,
        record.packageName, record.checksumAlgo, record.checksumExpected, record.checksumActual,
        record.checksumStatus, QString::fromUtf8(mirrors), record.archived ? 1 : 0,
        record.extracted ? 1 : 0, record.errorCode, record.retryCount,
        record.torrentInfoHash, record.torrentPath, QString::fromUtf8(torrentFiles),
        record.torrentUploaded, record.torrentDownloaded, record.torrentSeedSeconds,
        record.torrentPrevStatus, record.torrentPayloadComplete ? 1 : 0,
        record.torrentHashV1, record.torrentHashV2};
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

void Backend::saveHttpCheckpoint(const Record &record) {
    if (!m_db.isOpen())
        return;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE downloads SET segments=?, received=?, size=?, resumable=? WHERE id=?"));
    query.addBindValue(QString::fromUtf8(QJsonDocument(record.segments).toJson(QJsonDocument::Compact)));
    query.addBindValue(record.received);
    query.addBindValue(record.size);
    query.addBindValue(record.resumable);
    query.addBindValue(record.id);
    if (!query.exec())
        qWarning("cascade: could not checkpoint %s: %s", qPrintable(record.id), qPrintable(query.lastError().text()));
}

void Backend::saveTorrentCheckpoint(const Record &record) {
    if (!m_db.isOpen())
        return;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE downloads SET received=?, size=?, torrent_uploaded=?, torrent_downloaded=?,"
        " torrent_seed_seconds=? WHERE id=?"));
    query.addBindValue(record.received);
    query.addBindValue(record.size);
    query.addBindValue(record.torrentUploaded);
    query.addBindValue(record.torrentDownloaded);
    query.addBindValue(record.torrentSeedSeconds);
    query.addBindValue(record.id);
    if (!query.exec())
        qWarning("cascade: could not checkpoint torrent %s: %s",
                 qPrintable(record.id), qPrintable(query.lastError().text()));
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
    case PriorityRole:
        return record->priority;
    case PackageRole:
        return record->packageName;
    case ChecksumStatusRole:
        return record->checksumStatus;
    case ArchivedRole:
        return record->archived;
    case ExtractedRole:
        return record->extracted;
    case TorrentUploadRateRole:
        return record->torrentUploadRate;
    case TorrentRatioRole:
        return record->torrentRatio;
    case TorrentPeersRole:
        return record->torrentPeers;
    case TorrentSeedsRole:
        return record->torrentSeeds;
    case TorrentUploadedRole:
        return record->torrentUploaded;
    case TorrentDownloadedRole:
        return record->torrentDownloaded;
    case TorrentSeedSecondsRole:
        return record->torrentSeedSeconds;
    case TorrentInfoHashRole:
        return record->torrentInfoHash;
    case TorrentTrackerRole:
        return record->torrentTracker;
    case TorrentMetadataRole:
        return !record->torrentFiles.isEmpty();
    case TorrentPayloadCompleteRole:
        return record->torrentPayloadComplete;
    case TorrentFilesRole:
        return record->torrentFiles.toVariantList();
    case RemovingRole:
        return m_removingIds.contains(record->id);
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
            {PausedRole, "paused"},
            {PriorityRole, "priority"},
            {PackageRole, "packageName"},
            {ChecksumStatusRole, "checksumStatus"},
            {ArchivedRole, "archived"},
            {ExtractedRole, "extracted"},
            {TorrentUploadRateRole, "torrentUploadRate"},
            {TorrentRatioRole, "torrentRatio"},
            {TorrentPeersRole, "torrentPeers"},
            {TorrentSeedsRole, "torrentSeeds"},
            {TorrentUploadedRole, "torrentUploaded"},
            {TorrentDownloadedRole, "torrentDownloaded"},
            {TorrentSeedSecondsRole, "torrentSeedSeconds"},
            {TorrentInfoHashRole, "torrentInfoHash"},
            {TorrentTrackerRole, "torrentTracker"},
            {TorrentMetadataRole, "torrentMetadataAvailable"},
            {TorrentPayloadCompleteRole, "torrentPayloadComplete"},
            {TorrentFilesRole, "torrentFiles"},
            {RemovingRole, "removing"}};
}

void Backend::refreshVisible() {
    m_countsCache.valid = false;
    m_speedCacheValid = false;
    struct VisibleEntry {
        QString id;
        QString textKey;
        double numberKey = 0.0;
        int order = 0;
    };
    const QString search = m_search.trimmed().toLower();
    const bool showHistory = m_filter == QStringLiteral("history");
    const bool filterActive = m_filter == QStringLiteral("active");
    const bool filterQueued = m_filter == QStringLiteral("queued");
    const bool filterCompleted = m_filter == QStringLiteral("completed");
    const bool filterFailed = m_filter == QStringLiteral("failed");
    const bool filterCategory = m_category != QStringLiteral("all");
    const bool stringSort = m_sortKey == QStringLiteral("name") || m_sortKey == QStringLiteral("status")
                            || m_sortKey == QStringLiteral("host") || m_sortKey == QStringLiteral("category");
    QList<VisibleEntry> entries;
    entries.reserve(m_order.size());
    int order = 0;
    for (const QString &id : m_order) {
        const Record *record = this->record(id);
        if (!record)
            continue;
        ++order;
        if (showHistory) {
            if (!record->archived)
                continue;
        } else {
            if (record->archived)
                continue;
            if (filterActive
                && !(record->status == QStringLiteral("downloading") || record->status == QStringLiteral("probing")
                     || record->status == QStringLiteral("seeding") || record->status == QStringLiteral("paused")))
                continue;
            if (filterQueued && record->status != QStringLiteral("queued"))
                continue;
            if (filterCompleted && record->status != QStringLiteral("completed"))
                continue;
            if (filterFailed && record->status != QStringLiteral("failed"))
                continue;
        }
        if (filterCategory && record->category != m_category)
            continue;
        if (!search.isEmpty()) {
            const QString host = hostOf(record->finalUrl.isEmpty() ? record->url : record->finalUrl);
            const bool matched = record->fileName.contains(search, Qt::CaseInsensitive)
                                 || record->url.contains(search, Qt::CaseInsensitive)
                                 || record->finalUrl.contains(search, Qt::CaseInsensitive)
                                 || host.contains(search, Qt::CaseInsensitive)
                                 || record->category.contains(search, Qt::CaseInsensitive)
                                 || record->status.contains(search, Qt::CaseInsensitive)
                                 || record->error.contains(search, Qt::CaseInsensitive)
                                 || record->packageName.contains(search, Qt::CaseInsensitive)
                                 || record->saveDir.contains(search, Qt::CaseInsensitive);
            if (!matched)
                continue;
        }
        VisibleEntry entry;
        entry.id = id;
        entry.order = order;
        if (stringSort) {
            if (m_sortKey == QStringLiteral("name"))
                entry.textKey = record->fileName.toLower();
            else if (m_sortKey == QStringLiteral("status"))
                entry.textKey = record->status;
            else if (m_sortKey == QStringLiteral("host"))
                entry.textKey = hostOf(record->finalUrl.isEmpty() ? record->url : record->finalUrl).toLower();
            else
                entry.textKey = record->category.toLower();
        } else if (m_sortKey == QStringLiteral("size")) {
            entry.numberKey = static_cast<double>(record->size);
        } else if (m_sortKey == QStringLiteral("progress")) {
            entry.numberKey = record->size > 0 ? static_cast<double>(record->received) / record->size : 0.0;
        } else if (m_sortKey == QStringLiteral("speed")) {
            entry.numberKey = record->speed;
        } else if (m_sortKey == QStringLiteral("position")) {
            entry.numberKey = static_cast<double>(record->position);
        } else {
            entry.numberKey = static_cast<double>(record->addedAt);
        }
        entries.append(entry);
    }

    const bool desc = m_sortDescending;
    std::stable_sort(entries.begin(), entries.end(), [&](const VisibleEntry &a, const VisibleEntry &b) {
        if (stringSort) {
            const int cmp = a.textKey.compare(b.textKey, Qt::CaseInsensitive);
            if (cmp != 0)
                return desc ? cmp > 0 : cmp < 0;
        } else if (a.numberKey != b.numberKey) {
            return desc ? a.numberKey > b.numberKey : a.numberKey < b.numberKey;
        }
        return a.order < b.order;
    });
    QList<QString> next;
    next.reserve(entries.size());
    for (const VisibleEntry &entry : entries)
        next.append(entry.id);

    if (next == m_visible)
        return;

    QSet<QString> oldSet;
    oldSet.reserve(m_visible.size());
    for (const QString &id : m_visible)
        oldSet.insert(id);
    QSet<QString> newSet;
    newSet.reserve(next.size());
    for (const QString &id : next)
        newSet.insert(id);

    // If shared rows keep their relative order, update incrementally so views
    // keep their delegates and scroll position instead of resetting.
    QList<QString> oldKept;
    for (const QString &id : m_visible)
        if (newSet.contains(id))
            oldKept.append(id);
    QList<QString> newKept;
    for (const QString &id : next)
        if (oldSet.contains(id))
            newKept.append(id);

    if (oldKept != newKept) {
        beginResetModel();
        m_visible = std::move(next);
        rebuildVisibleIndex();
        endResetModel();
    } else {
        for (int i = m_visible.size() - 1; i >= 0;) {
            if (newSet.contains(m_visible.at(i))) {
                --i;
                continue;
            }
            int start = i;
            while (start > 0 && !newSet.contains(m_visible.at(start - 1)))
                --start;
            beginRemoveRows({}, start, i);
            for (int k = i; k >= start; --k)
                m_visible.removeAt(k);
            endRemoveRows();
            i = start - 1;
        }
        int cursor = 0;
        int newPos = 0;
        while (newPos < next.size()) {
            if (cursor < m_visible.size() && m_visible.at(cursor) == next.at(newPos)) {
                ++cursor;
                ++newPos;
                continue;
            }
            const int start = newPos;
            while (newPos < next.size()
                   && !(cursor < m_visible.size() && m_visible.at(cursor) == next.at(newPos)))
                ++newPos;
            beginInsertRows({}, cursor, cursor + (newPos - start) - 1);
            for (int k = 0; k < newPos - start; ++k)
                m_visible.insert(cursor + k, next.at(start + k));
            endInsertRows();
            cursor += newPos - start;
        }
        rebuildVisibleIndex();
    }
}

void Backend::rebuildVisibleIndex() {
    m_visibleIndex.clear();
    m_visibleIndex.reserve(m_visible.size());
    for (int i = 0; i < m_visible.size(); ++i)
        m_visibleIndex.insert(m_visible.at(i), i);
}

void Backend::emitRow(const QString &id, const QVector<int> &roles) {
    if (roles.contains(StatusRole) || roles.contains(CategoryRole) || roles.contains(ArchivedRole)
        || roles.contains(FinishedRole))
        m_countsCache.valid = false;
    if (roles.contains(StatusRole) || roles.contains(SpeedRole))
        m_speedCacheValid = false;
    const int row = m_visibleIndex.value(id, -1);
    if (row < 0)
        return;
    emit dataChanged(index(row), index(row), roles);
}

void Backend::beginDbTransaction() {
    if (m_dbTxDepth++ > 0)
        return;
    m_dbTxActive = m_db.isOpen() && m_db.transaction();
}

void Backend::endDbTransaction() {
    if (m_dbTxDepth <= 0)
        return;
    if (--m_dbTxDepth > 0)
        return;
    if (m_dbTxActive) {
        if (!m_db.commit())
            m_db.rollback();
        m_dbTxActive = false;
    }
}

void Backend::beginBatch() {
    if (m_batchDepth++ > 0)
        return;
    m_batchChanged = false;
    m_batchPump = false;
    m_batchSelected.clear();
    beginDbTransaction();
}

void Backend::endBatch() {
    if (m_batchDepth <= 0)
        return;
    if (--m_batchDepth > 0)
        return;
    endDbTransaction();
    if (!m_batchChanged)
        return;
    refreshVisible();
    emit countsChanged();
    if (!m_batchSelected.isEmpty() && m_selected != m_batchSelected) {
        m_selected = m_batchSelected;
        emit selectionChanged();
        updateDetail();
    }
    if (m_batchPump)
        pumpQueue();
}

void Backend::ensureCountsCache() const {
    if (m_countsCache.valid)
        return;
    CountsCache cache;
    cache.valid = true;
    qint64 totalCompletedBytes = 0;
    int archived = 0;
    QHash<QString, QVariantMap> hosts;
    for (const Record &record : m_records) {
        if (record.archived) {
            ++archived;
            continue;
        }
        ++cache.total;
        const QString &status = record.status;
        if (status == QStringLiteral("downloading") || status == QStringLiteral("probing")
            || status == QStringLiteral("seeding")) {
            ++cache.active;
        } else if (status == QStringLiteral("queued")) {
            ++cache.queued;
        } else if (status == QStringLiteral("completed")) {
            ++cache.completed;
            const qint64 bytes = qMax<qint64>(0, record.size > 0 ? record.size : record.received);
            totalCompletedBytes += bytes;
            const QString host = hostOf(record.finalUrl.isEmpty() ? record.url : record.finalUrl);
            if (!host.isEmpty()) {
                QVariantMap entry = hosts.value(host);
                entry.insert(QStringLiteral("host"), host);
                entry.insert(QStringLiteral("count"), entry.value(QStringLiteral("count"), 0).toInt() + 1);
                entry.insert(QStringLiteral("bytes"), entry.value(QStringLiteral("bytes"), 0).toLongLong() + bytes);
                hosts.insert(host, entry);
            }
        } else if (status == QStringLiteral("failed")) {
            ++cache.failed;
        } else if (status == QStringLiteral("paused")) {
            ++cache.paused;
        }
        const QString category = record.category.isEmpty() ? QStringLiteral("Other") : record.category;
        cache.categoryCounts.insert(category, cache.categoryCounts.value(category, 0).toInt() + 1);
    }
    QVariantList topHosts;
    for (const QVariantMap &entry : hosts)
        topHosts << entry;
    std::sort(topHosts.begin(), topHosts.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("bytes")).toLongLong()
               > b.toMap().value(QStringLiteral("bytes")).toLongLong();
    });
    if (topHosts.size() > 5)
        topHosts = topHosts.mid(0, 5);
    cache.stats.insert(QStringLiteral("total"), m_records.size());
    cache.stats.insert(QStringLiteral("completed"), cache.completed);
    cache.stats.insert(QStringLiteral("archived"), archived);
    cache.stats.insert(QStringLiteral("active"), cache.active);
    cache.stats.insert(QStringLiteral("failed"), cache.failed);
    cache.stats.insert(QStringLiteral("queued"), cache.queued);
    cache.stats.insert(QStringLiteral("totalBytes"), totalCompletedBytes);
    cache.stats.insert(QStringLiteral("topHosts"), topHosts);
    m_countsCache = std::move(cache);
}

int Backend::totalCount() const {
    ensureCountsCache();
    return m_countsCache.total;
}

int Backend::activeCount() const {
    ensureCountsCache();
    return m_countsCache.active;
}

int Backend::queuedCount() const {
    ensureCountsCache();
    return m_countsCache.queued;
}

int Backend::completedCount() const {
    ensureCountsCache();
    return m_countsCache.completed;
}

int Backend::failedCount() const {
    ensureCountsCache();
    return m_countsCache.failed;
}

int Backend::pausedCount() const {
    ensureCountsCache();
    return m_countsCache.paused;
}

QVariantMap Backend::stats() const {
    ensureCountsCache();
    return m_countsCache.stats;
}

bool Backend::caronaMode() const {
    return m_settings.value(QStringLiteral("caronaMode"), false).toBool();
}

bool Backend::reducedMotion() const {
    return m_settings.value(QStringLiteral("reducedMotion"), false).toBool();
}

QVariantMap Backend::categoryCounts() const {
    ensureCountsCache();
    return m_countsCache.categoryCounts;
}

QString Backend::themeMode() const {
    const QString mode = m_settings.value(QStringLiteral("themeMode"), QStringLiteral("cascade")).toString();
    return mode == QStringLiteral("omarchy") ? QStringLiteral("omarchy") : QStringLiteral("cascade");
}

void Backend::setThemeMode(const QString &mode) {
    const QString norm = mode == QStringLiteral("omarchy") ? QStringLiteral("omarchy") : QStringLiteral("cascade");
    if (themeMode() == norm)
        return;
    setSetting(QStringLiteral("themeMode"), norm);
}

qint64 Backend::totalSpeed() const {
    if (!m_speedCacheValid) {
        double total = 0;
        for (const Record &record : m_records)
            if (record.status == QStringLiteral("downloading"))
                total += record.speed;
        m_totalSpeedCache = static_cast<qint64>(total);
        m_speedCacheValid = true;
    }
    return m_totalSpeedCache;
}

bool Backend::isActive(const Record &record) const {
    return record.status == QStringLiteral("downloading") || record.status == QStringLiteral("probing")
           || record.status == QStringLiteral("seeding");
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
    if (m_syncedSelected != m_selected) {
        m_syncedSelected = m_selected;
        const QString id = m_selected;
        if (m_engine) {
            QMetaObject::invokeMethod(m_engine, [engine = m_engine, id] {
                engine->setSelectedId(id);
            }, Qt::QueuedConnection);
        }
        if (m_torrentEngine) {
            QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, id] {
                engine->setSelectedId(id);
            }, Qt::QueuedConnection);
        }
    }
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
    detail.insert(QStringLiteral("priority"), record->priority);
    detail.insert(QStringLiteral("packageId"), record->packageId);
    detail.insert(QStringLiteral("packageName"), record->packageName);
    detail.insert(QStringLiteral("checksumAlgo"), record->checksumAlgo);
    detail.insert(QStringLiteral("checksumExpected"), record->checksumExpected);
    detail.insert(QStringLiteral("checksumActual"), record->checksumActual);
    detail.insert(QStringLiteral("checksumStatus"), record->checksumStatus);
    detail.insert(QStringLiteral("archived"), record->archived);
    detail.insert(QStringLiteral("extracted"), record->extracted);
    detail.insert(QStringLiteral("extractAfter"), record->extractAfter);
    detail.insert(QStringLiteral("errorCode"), record->errorCode);
    detail.insert(QStringLiteral("mirrors"), record->mirrors);
    detail.insert(QStringLiteral("playlist"), record->playlist);
    detail.insert(QStringLiteral("subtitles"), record->subtitles);
    const bool removing = m_removingIds.contains(record->id);
    detail.insert(QStringLiteral("removing"), removing);
    detail.insert(QStringLiteral("torrentPrevStatus"), record->torrentPrevStatus);
    detail.insert(QStringLiteral("torrentPayloadComplete"), record->torrentPayloadComplete);
    detail.insert(QStringLiteral("torrentMetadataAvailable"), !record->torrentFiles.isEmpty());
    detail.insert(QStringLiteral("torrentInfoHash"), record->torrentInfoHash);
    detail.insert(QStringLiteral("torrentUploadRate"), record->torrentUploadRate);
    detail.insert(QStringLiteral("torrentRatio"), record->torrentRatio);
    detail.insert(QStringLiteral("torrentPeers"), record->torrentPeers);
    detail.insert(QStringLiteral("torrentSeeds"), record->torrentSeeds);
    detail.insert(QStringLiteral("torrentUploaded"), record->torrentUploaded);
    detail.insert(QStringLiteral("torrentDownloaded"), record->torrentDownloaded);
    detail.insert(QStringLiteral("torrentSeedSeconds"), record->torrentSeedSeconds);
    detail.insert(QStringLiteral("torrentTracker"), record->torrentTracker);
    detail.insert(QStringLiteral("torrentTrackerCount"), record->torrentTrackerCount);
    detail.insert(QStringLiteral("torrentFilesSelectable"),
                  record->kind == QStringLiteral("torrent") && !record->torrentFiles.isEmpty()
                      && !record->torrentPayloadComplete && !removing
                      && (record->status == QStringLiteral("downloading")
                          || record->status == QStringLiteral("paused")
                          || record->status == QStringLiteral("failed")));
    const QVariantList progressList = m_torrentFileProgress.value(record->id);
    if (m_torrentFilesCacheId != record->id
        || m_torrentFilesCacheVersion != record->torrentFilesVersion
        || m_torrentFilesCacheCompleted != record->torrentPayloadComplete
        || m_torrentFilesCache.size() != record->torrentFiles.size()) {
        QVariantList torrentFiles;
        torrentFiles.reserve(record->torrentFiles.size());
        for (int i = 0; i < record->torrentFiles.size(); ++i) {
            QVariantMap entry = record->torrentFiles.at(i).toObject().toVariantMap();
            const QVariant selectedValue = entry.value(QStringLiteral("selected"));
            const bool selected = selectedValue.isValid() ? selectedValue.toBool() : true;
            entry.insert(QStringLiteral("index"), i);
            entry.insert(QStringLiteral("progress"),
                         i < progressList.size()
                             ? progressList.at(i).toDouble()
                             : (record->torrentPayloadComplete && selected ? 1.0 : 0.0));
            torrentFiles.append(entry);
        }
        m_torrentFilesCacheId = record->id;
        m_torrentFilesCacheVersion = record->torrentFilesVersion;
        m_torrentFilesCacheCompleted = record->torrentPayloadComplete;
        m_torrentFilesCache = std::move(torrentFiles);
    }
    detail.insert(QStringLiteral("torrentFiles"), m_torrentFilesCache);
    detail.insert(QStringLiteral("torrentFilesVersion"), static_cast<qint64>(record->torrentFilesVersion));
    if (progressList.size() == record->torrentFiles.size()) {
        detail.insert(QStringLiteral("torrentFileProgress"), progressList);
    } else if (record->torrentPayloadComplete && !record->torrentFiles.isEmpty()) {
        QVariantList completedProgress;
        completedProgress.reserve(record->torrentFiles.size());
        for (int i = 0; i < record->torrentFiles.size(); ++i) {
            const bool selected = record->torrentFiles.at(i).toObject()
                                      .value(QStringLiteral("selected")).toBool(true);
            completedProgress.append(selected ? 1.0 : 0.0);
        }
        detail.insert(QStringLiteral("torrentFileProgress"), completedProgress);
    }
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


namespace {
bool safeTorrentComponent(const QString &part) {
    return !part.isEmpty() && part != QStringLiteral(".") && part != QStringLiteral("..")
           && !part.contains(QLatin1Char('/')) && !part.contains(QLatin1Char('\\'))
           && !part.contains(QChar(0));
}

QString normalizeTorrentSaveDir(const QString &raw) {
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty())
        return {};
    const QStringList rawParts = trimmed.split(QLatin1Char('/'), Qt::KeepEmptyParts);
    if (rawParts.contains(QStringLiteral("..")))
        return {};
    const QString cleaned = QDir::cleanPath(trimmed);
    if (cleaned.isEmpty() || cleaned == QStringLiteral("."))
        return {};
    return QDir(cleaned).absolutePath();
}

bool hasSymlinkBelow(const QString &base, const QString &relative, QSet<QString> *checkedDirs = nullptr) {
    if (!checkedDirs || !checkedDirs->contains(base)) {
        if (QFileInfo(base).isSymLink())
            return true;
        if (checkedDirs)
            checkedDirs->insert(base);
    }
    const QStringList parts = relative.split(QLatin1Char('/'), Qt::KeepEmptyParts);
    QString current = base;
    for (int i = 0; i < parts.size(); ++i) {
        const QString &part = parts.at(i);
        if (!safeTorrentComponent(part))
            return true;
        current = QDir(current).filePath(part);
        const bool isLast = (i == parts.size() - 1);
        if (!isLast && checkedDirs && checkedDirs->contains(current))
            continue;
        const QFileInfo info(current);
        if (info.isSymLink())
            return true;
        if (!info.exists() && !info.isSymLink())
            return false;
        if (!isLast && checkedDirs)
            checkedDirs->insert(current);
    }
    return false;
}

bool writePrivateFile0600(const QString &path, const QByteArray &data) {
    const QFileInfo info(path);
    const QString dirPath = info.absolutePath();
    if (!QDir().mkpath(dirPath))
        return false;
    QFile::setPermissions(dirPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                       | QFileDevice::ExeOwner);
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    if (file.write(data) != data.size())
        return false;
    if (!file.commit())
        return false;
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

QStringList splitHeaderParams(const QString &header) {
    QStringList out;
    QString current;
    bool quoted = false;
    bool escaped = false;
    for (const QChar ch : header) {
        if (escaped) {
            current.append(ch);
            escaped = false;
            continue;
        }
        if (ch == QLatin1Char('\\') && quoted) {
            escaped = true;
            current.append(ch);
            continue;
        }
        if (ch == QLatin1Char('"')) {
            quoted = !quoted;
            current.append(ch);
            continue;
        }
        if (ch == QLatin1Char(';') && !quoted) {
            out << current;
            current.clear();
            continue;
        }
        current.append(ch);
    }
    out << current;
    return out;
}

QString unquoteParam(QString value) {
    value = value.trimmed();
    if (value.size() >= 2 && value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"'))) {
        value = value.mid(1, value.size() - 2);
        value.replace(QStringLiteral("\\\""), QStringLiteral("\""));
        value.replace(QStringLiteral("\\\\"), QStringLiteral("\\"));
    }
    return value;
}

QString decodeRfc5987(const QByteArray &raw) {
    QByteArray value = raw.trimmed();
    if (value.size() >= 2 && value.startsWith('"') && value.endsWith('"'))
        value = value.mid(1, value.size() - 2);
    QByteArray charset = "utf-8";
    QByteArray encoded = value;
    const int firstQuote = value.indexOf('\'');
    if (firstQuote >= 0) {
        const int secondQuote = value.indexOf('\'', firstQuote + 1);
        if (secondQuote > firstQuote) {
            charset = value.left(firstQuote).toLower();
            encoded = value.mid(secondQuote + 1);
        }
    }
    const QByteArray decoded = QByteArray::fromPercentEncoding(encoded);
    if (charset == "iso-8859-1" || charset == "latin1")
        return QString::fromLatin1(decoded);
    return QString::fromUtf8(decoded);
}

QString contentDispositionFileName(const QByteArray &header) {
    const QString text = QString::fromUtf8(header);
    if (text.trimmed().isEmpty())
        return {};
    QString plain;
    QString extended;
    const QStringList parts = splitHeaderParams(text);
    for (const QString &part : parts) {
        const int equals = part.indexOf(QLatin1Char('='));
        if (equals <= 0)
            continue;
        const QString name = part.left(equals).trimmed().toLower();
        const QString rawValue = part.mid(equals + 1);
        if (name == QStringLiteral("filename*"))
            extended = decodeRfc5987(rawValue.trimmed().toUtf8());
        else if (name == QStringLiteral("filename"))
            plain = unquoteParam(rawValue);
    }
    const QString chosen = !extended.isEmpty() ? extended : plain;
    return cleanFileName(chosen).trimmed();
}

qint64 contentRangeTotal(const QByteArray &header) {
    const QString text = QString::fromLatin1(header).trimmed();
    const int slash = text.lastIndexOf(QLatin1Char('/'));
    if (slash < 0)
        return -1;
    bool ok = false;
    const qint64 total = text.mid(slash + 1).trimmed().toLongLong(&ok);
    return ok && total >= 0 ? total : -1;
}

QString fallbackUrlFileName(const QString &url) {
    QString name = cleanFileName(QUrl(url).fileName()).trimmed();
    if (name.isEmpty())
        name = cleanFileName(QUrl(url).host()).trimmed();
    if (name.isEmpty())
        name = QStringLiteral("download");
    return name;
}
} // namespace

bool Backend::torrentsAvailable() const {
    return TorrentEngine::available();
}

QString Backend::torrentErrorMessage(const QString &code, const QString &fallback) const {
    if (code == QStringLiteral("unsupported"))
        return tr("Torrent support isn't available in this build.");
    if (code == QStringLiteral("invalid_link"))
        return tr("That is not a downloadable link.");
    if (code == QStringLiteral("invalid_magnet"))
        return tr("Invalid torrent link.");
    if (code == QStringLiteral("unreadable_torrent"))
        return tr("Could not read this torrent file. Try another file.");
    if (code == QStringLiteral("torrent_too_large"))
        return tr("The torrent is too large. The limit is 10 MiB.");
    if (code == QStringLiteral("too_many_files"))
        return tr("The torrent has too many files.");
    if (code == QStringLiteral("invalid_torrent_path"))
        return tr("The torrent contains an unsafe file path.");
    if (code == QStringLiteral("path_conflict"))
        return fallback.isEmpty() ? tr("A file or folder with this name already exists.") : fallback;
    if (code == QStringLiteral("duplicate_torrent"))
        return tr("This torrent is already in your list.");
    if (code == QStringLiteral("metadata_timeout"))
        return tr("No peers sent the torrent metadata. Try again later.");
    if (code == QStringLiteral("metadata_missing"))
        return tr("Could not restore this torrent. Try again.");
    if (code == QStringLiteral("torrent_error"))
        return fallback.isEmpty() ? tr("The torrent stopped with an error. Try again.") : fallback;
    if (code == QStringLiteral("file_error"))
        return fallback.isEmpty() ? tr("Could not write the torrent files.") : fallback;
    return fallback.isEmpty() ? tr("The torrent could not be added.") : fallback;
}

bool Backend::validateTorrentSaveDir(const QString &saveDir) const {
    const QString normalized = normalizeTorrentSaveDir(saveDir);
    if (normalized.isEmpty())
        return false;
    const QFileInfo info(normalized);
    if (info.isSymLink())
        return false;
    if (info.exists() && !info.isDir())
        return false;
    return true;
}

bool Backend::validateTorrentManifestPaths(const QString &saveDir, const QJsonArray &files) const {
    const QString cleanSave = normalizeTorrentSaveDir(saveDir);
    if (cleanSave.isEmpty() || QFileInfo(cleanSave).isSymLink())
        return false;
    QSet<QString> checkedDirs;
    checkedDirs.insert(cleanSave);
    for (const QJsonValue &value : files) {
        const QString rel = value.toObject().value(QStringLiteral("path")).toString();
        if (rel.isEmpty())
            return false;
        const QStringList parts = rel.split(QLatin1Char('/'), Qt::KeepEmptyParts);
        if (parts.isEmpty())
            return false;
        for (const QString &part : parts) {
            if (!safeTorrentComponent(part))
                return false;
        }
        const QString target = QDir::cleanPath(QDir(cleanSave).filePath(rel));
        if (!target.startsWith(cleanSave + QLatin1Char('/')))
            return false;
        if (hasSymlinkBelow(cleanSave, rel, &checkedDirs))
            return false;
    }
    return true;
}

bool Backend::torrentRootCollides(const QString &saveDir, const QString &rootName,
                                  const QJsonArray &files) const {
    if (!safeTorrentComponent(rootName))
        return true;
    const QString rootPath = QDir(saveDir).filePath(rootName);
    const QFileInfo rootInfo(rootPath);
    if (rootInfo.exists() || rootInfo.isSymLink())
        return true;
    for (const QJsonValue &value : files) {
        const QString rel = value.toObject().value(QStringLiteral("path")).toString();
        const QString target = QDir(saveDir).filePath(rel);
        const QFileInfo info(target);
        if (info.exists() || info.isSymLink())
            return true;
    }
    return false;
}

bool Backend::hashMatchesRecord(const Record &existing, const QString &hashV1, const QString &hashV2,
                                const QString &primary) const {
    const auto eq = [](const QString &a, const QString &b) {
        return !a.isEmpty() && !b.isEmpty() && a.compare(b, Qt::CaseInsensitive) == 0;
    };
    const QStringList incoming{primary, hashV1, hashV2};
    const QStringList stored{existing.torrentInfoHash, existing.torrentHashV1, existing.torrentHashV2};
    for (const QString &a : incoming)
        for (const QString &b : stored)
            if (eq(a, b))
                return true;
    return false;
}

bool Backend::canOverwriteTorrentRoot(const QString &saveDir, const QString &rootName,
                                      const QJsonArray &files, const QString &ignoreId) const {
    if (!safeTorrentComponent(rootName))
        return false;
    const QString rootPath = QDir(saveDir).filePath(rootName);
    const QFileInfo rootInfo(rootPath);
    if (rootInfo.isSymLink())
        return false;
    if (!rootInfo.exists())
        return true;
    if (rootInfo.isFile()) {
        if (files.size() != 1
            || files.at(0).toObject().value(QStringLiteral("path")).toString() != rootName)
            return false;
        const QString cleanRoot = QDir::cleanPath(rootPath);
        for (const Record &other : m_records) {
            if (other.id == ignoreId)
                continue;
            if (other.kind == QStringLiteral("torrent")) {
                for (const QJsonValue &value : other.torrentFiles) {
                    const QString rel = value.toObject().value(QStringLiteral("path")).toString();
                    if (QDir::cleanPath(QDir(other.saveDir).filePath(rel)) == cleanRoot)
                        return false;
                }
            } else if (QDir::cleanPath(QDir(other.saveDir).filePath(other.fileName)) == cleanRoot) {
                return false;
            }
        }
        return true;
    }
    if (!rootInfo.isDir())
        return false;
    QSet<QString> manifestPaths;
    QSet<QString> directoryPrefixes;
    for (const QJsonValue &value : files) {
        const QString rel = value.toObject().value(QStringLiteral("path")).toString();
        if (!rel.startsWith(rootName + QLatin1Char('/')))
            return false;
        const QStringList parts = rel.split(QLatin1Char('/'), Qt::KeepEmptyParts);
        if (parts.size() < 2)
            return false;
        for (const QString &part : parts) {
            if (!safeTorrentComponent(part))
                return false;
        }
        manifestPaths.insert(rel);
        QString prefix;
        for (int p = 0; p < parts.size() - 1; ++p) {
            if (p == 0)
                prefix = parts.at(0);
            else
                prefix += QLatin1Char('/') + parts.at(p);
            directoryPrefixes.insert(prefix);
        }
    }
    QDirIterator it(rootPath, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo info = it.fileInfo();
        if (info.isSymLink())
            return false;
        const QString rel = QDir::cleanPath(QDir(saveDir).relativeFilePath(it.filePath()));
        if (info.isDir()) {
            if (!directoryPrefixes.contains(rel))
                return false;
        } else if (!manifestPaths.contains(rel)) {
            return false;
        }
    }
    const QString cleanRoot = QDir::cleanPath(rootPath);
    for (const Record &other : m_records) {
        if (other.id == ignoreId)
            continue;
        if (other.kind == QStringLiteral("torrent")) {
            for (const QJsonValue &value : other.torrentFiles) {
                const QString rel = value.toObject().value(QStringLiteral("path")).toString();
                const QString target = QDir::cleanPath(QDir(other.saveDir).filePath(rel));
                if (target == cleanRoot || target.startsWith(cleanRoot + QLatin1Char('/')))
                    return false;
            }
        } else {
            const QString target = QDir::cleanPath(QDir(other.saveDir).filePath(other.fileName));
            if (target == cleanRoot || target.startsWith(cleanRoot + QLatin1Char('/')))
                return false;
        }
    }
    return true;
}

QJsonArray Backend::rewriteTorrentRoot(const QJsonArray &files, const QString &oldRoot,
                                       const QString &newRoot) const {
    QJsonArray out;
    for (const QJsonValue &value : files) {
        QJsonObject entry = value.toObject();
        QString path = entry.value(QStringLiteral("path")).toString();
        if (path == oldRoot)
            path = newRoot;
        else if (path.startsWith(oldRoot + QLatin1Char('/')))
            path = newRoot + path.mid(oldRoot.size());
        entry.insert(QStringLiteral("path"), path);
        out.append(entry);
    }
    return out;
}

QString Backend::uniqueTorrentRoot(const QString &saveDir, const QString &rootName,
                                   const QJsonArray &files) const {
    Q_UNUSED(files);
    const QString base = safeTorrentComponent(rootName) ? rootName : QStringLiteral("torrent");
    for (int i = 0; i < 10000; ++i) {
        const QString candidate = i == 0 ? base : QStringLiteral("%1 (%2)").arg(base).arg(i);
        if (!safeTorrentComponent(candidate))
            continue;
        const QString rootPath = QDir(saveDir).filePath(candidate);
        const QFileInfo rootInfo(rootPath);
        if (rootInfo.exists() || rootInfo.isSymLink())
            continue;
        // On POSIX filesystems no entry can exist beneath a non-existent root.
        return candidate;
    }
    return base;
}

void Backend::removeTorrentManifestFiles(const QString &saveDir, const QJsonArray &files,
                                         bool pruneDirectories) const {
    const QString cleanSave = normalizeTorrentSaveDir(saveDir);
    if (cleanSave.isEmpty())
        return;
    const QFileInfo saveInfo(cleanSave);
    if (saveInfo.isSymLink() || (saveInfo.exists() && !saveInfo.isDir()))
        return;
    QSet<QString> checkedDirs;
    checkedDirs.insert(cleanSave);
    for (const QJsonValue &value : files) {
        const QString rel = value.toObject().value(QStringLiteral("path")).toString();
        if (rel.isEmpty())
            continue;
        const QStringList parts = rel.split(QLatin1Char('/'), Qt::KeepEmptyParts);
        bool safe = !parts.isEmpty();
        for (const QString &part : parts) {
            if (!safeTorrentComponent(part)) {
                safe = false;
                break;
            }
        }
        if (!safe || hasSymlinkBelow(cleanSave, rel, &checkedDirs))
            continue;
        const QString target = QDir::cleanPath(QDir(cleanSave).filePath(rel));
        if (!target.startsWith(cleanSave + QLatin1Char('/')))
            continue;
        const QFileInfo info(target);
        if (info.exists() && info.isFile() && !info.isSymLink())
            QFile::remove(target);
        if (!pruneDirectories)
            continue;
        QString dir = QFileInfo(target).absolutePath();
        dir = QDir::cleanPath(dir);
        while (dir.startsWith(cleanSave + QLatin1Char('/')) && dir != cleanSave) {
            if (QFileInfo(dir).isSymLink())
                break;
            if (!QDir().rmdir(dir))
                break;
            dir = QDir::cleanPath(QFileInfo(dir).absolutePath());
        }
    }
}

void Backend::removeTorrentPrivateFiles(const QString &id, const QString &torrentPath) const {
    const QString privateDir = QDir::cleanPath(TorrentEngine::privateDirectory());
    if (!torrentPath.isEmpty()) {
        const QString clean = QDir::cleanPath(torrentPath);
        const QFileInfo info(clean);
        if (clean.startsWith(privateDir + QLatin1Char('/')) && !info.isSymLink())
            QFile::remove(clean);
    }
    QFile::remove(privateDir + QLatin1Char('/') + id + QStringLiteral(".torrent"));
    QFile::remove(privateDir + QLatin1Char('/') + id + QStringLiteral(".fastresume"));
}

void Backend::persistTorrentRecord(Record &record, bool force) {
    if (record.kind != QStringLiteral("torrent"))
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!force && record.torrentLastSave > 0 && now - record.torrentLastSave < 1500)
        return;
    record.torrentLastSave = now;
    if (record.id.startsWith(QStringLiteral("demo-")))
        return;
    if (force)
        saveRecord(record, false);
    else
        saveTorrentCheckpoint(record);
}

QVariantMap Backend::torrentProxyConfig() const {
    const QString mode = m_settings.value(QStringLiteral("proxyMode"), QStringLiteral("system")).toString();
    QVariantMap out{{QStringLiteral("type"), QStringLiteral("none")}};
    if (mode == QStringLiteral("none"))
        return out;
    if (mode == QStringLiteral("custom")) {
        const QUrl parsed(m_settings.value(QStringLiteral("proxyUrl")).toString().trimmed());
        if (!parsed.isValid() || parsed.host().isEmpty())
            return out;
        const QString scheme = parsed.scheme().toLower();
        const bool socks = scheme.startsWith(QStringLiteral("socks"));
        out.insert(QStringLiteral("type"), socks ? QStringLiteral("socks5") : QStringLiteral("http"));
        out.insert(QStringLiteral("host"), parsed.host());
        out.insert(QStringLiteral("port"), parsed.port(socks ? 1080 : 8080));
        if (!parsed.userName().isEmpty()) {
            out.insert(QStringLiteral("username"), parsed.userName());
            out.insert(QStringLiteral("password"), parsed.password());
        }
        return out;
    }
    if (mode == QStringLiteral("system")) {
        try {
            const QList<QNetworkProxy> proxies = QNetworkProxyFactory::systemProxyForQuery(
                QNetworkProxyQuery(QUrl(QStringLiteral("https://example.com"))));
            if (!proxies.isEmpty()) {
                const QNetworkProxy &proxy = proxies.first();
                if (proxy.type() == QNetworkProxy::HttpProxy || proxy.type() == QNetworkProxy::Socks5Proxy) {
                    out.insert(QStringLiteral("type"),
                               proxy.type() == QNetworkProxy::Socks5Proxy ? QStringLiteral("socks5")
                                                                          : QStringLiteral("http"));
                    out.insert(QStringLiteral("host"), proxy.hostName());
                    out.insert(QStringLiteral("port"), proxy.port());
                    if (!proxy.user().isEmpty()) {
                        out.insert(QStringLiteral("username"), proxy.user());
                        out.insert(QStringLiteral("password"), proxy.password());
                    }
                }
            }
        } catch (...) {
        }
    }
    return out;
}

void Backend::configureTorrentEngine() {
    if (!m_torrentEngine)
        return;
    QString mode = m_settings.value(QStringLiteral("torrentSeedMode"), QStringLiteral("off")).toString();
    if (mode != QStringLiteral("ratio") && mode != QStringLiteral("time") && mode != QStringLiteral("manual"))
        mode = QStringLiteral("off");
    qint64 downloadLimit = m_settings.value(QStringLiteral("globalSpeedLimit"), 0).toLongLong();
    if (m_settings.value(QStringLiteral("caronaMode"), false).toBool())
        downloadLimit = m_settings.value(QStringLiteral("caronaLimit"), 200 * 1024).toLongLong();
    QVariantMap config;
    config.insert(QStringLiteral("listenPort"), m_settings.value(QStringLiteral("torrentListenPort"), 0).toInt());
    config.insert(QStringLiteral("dht"), m_settings.value(QStringLiteral("torrentDht"), true).toBool());
    config.insert(QStringLiteral("pex"), m_settings.value(QStringLiteral("torrentPeX"), true).toBool());
    config.insert(QStringLiteral("lsd"), m_settings.value(QStringLiteral("torrentLsd"), false).toBool());
    config.insert(QStringLiteral("upnp"), m_settings.value(QStringLiteral("torrentUpnp"), false).toBool());
    config.insert(QStringLiteral("natpmp"), m_settings.value(QStringLiteral("torrentNatPmp"), false).toBool());
    config.insert(QStringLiteral("uploadLimit"), m_settings.value(QStringLiteral("torrentUploadLimit"), 0).toLongLong());
    config.insert(QStringLiteral("downloadLimit"), qMax<qint64>(0, downloadLimit));
    config.insert(QStringLiteral("seedMode"), mode);
    config.insert(QStringLiteral("seedRatio"), m_settings.value(QStringLiteral("torrentSeedRatio"), 1.0).toDouble());
    config.insert(QStringLiteral("seedMinutes"), m_settings.value(QStringLiteral("torrentSeedMinutes"), 60).toInt());
    config.insert(QStringLiteral("proxy"), torrentProxyConfig());
    QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, config] { engine->configure(config); },
                              Qt::QueuedConnection);
}

QVariantMap Backend::addDownloadChecked(const QVariantMap &fields) {
    const QString url = fields.value(QStringLiteral("url")).toString().trimmed();
    const QString torrentFileField = fields.value(QStringLiteral("torrentFile")).toString().trimmed();
    QString localTorrent = torrentFileField;
    if (!localTorrent.isEmpty()) {
        if (!torrentsAvailable()) {
            return QVariantMap{{QStringLiteral("id"), QString()},
                               {QStringLiteral("errorCode"), QStringLiteral("unsupported")},
                               {QStringLiteral("errorMessage"), torrentErrorMessage(QStringLiteral("unsupported"))}};
        }
        return addTorrentDownloadChecked(fields);
    }
    static const QRegularExpression torrentPath(QStringLiteral("\\.torrent$"), QRegularExpression::CaseInsensitiveOption);
    if (url.startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive)) {
        if (!torrentsAvailable()) {
            return QVariantMap{{QStringLiteral("id"), QString()},
                               {QStringLiteral("errorCode"), QStringLiteral("unsupported")},
                               {QStringLiteral("errorMessage"), torrentErrorMessage(QStringLiteral("unsupported"))}};
        }
        return addTorrentDownloadChecked(fields);
    }
    if (fields.value(QStringLiteral("kind")).toString() == QStringLiteral("torrent")) {
        if (!torrentsAvailable()) {
            return QVariantMap{{QStringLiteral("id"), QString()},
                               {QStringLiteral("errorCode"), QStringLiteral("unsupported")},
                               {QStringLiteral("errorMessage"), torrentErrorMessage(QStringLiteral("unsupported"))}};
        }
        QVariantMap adjusted = fields;
        if (adjusted.value(QStringLiteral("torrentFile")).toString().trimmed().isEmpty())
            adjusted.insert(QStringLiteral("torrentFile"), url);
        return addTorrentDownloadChecked(adjusted);
    }
    if (torrentPath.match(url).hasMatch() && !url.contains(QStringLiteral("://"))) {
        if (!torrentsAvailable()) {
            return QVariantMap{{QStringLiteral("id"), QString()},
                               {QStringLiteral("errorCode"), QStringLiteral("unsupported")},
                               {QStringLiteral("errorMessage"), torrentErrorMessage(QStringLiteral("unsupported"))}};
        }
        QVariantMap adjusted = fields;
        adjusted.insert(QStringLiteral("torrentFile"), url);
        adjusted.insert(QStringLiteral("url"), QUrl::fromLocalFile(QFileInfo(url).absoluteFilePath()).toString());
        return addTorrentDownloadChecked(adjusted);
    }
    const QUrl parsed(url);
    const QString scheme = parsed.scheme().toLower();
    if (parsed.isValid() && scheme == QStringLiteral("file")) {
        const QString local = parsed.toLocalFile();
        if (torrentPath.match(local).hasMatch()) {
            if (!torrentsAvailable()) {
                return QVariantMap{{QStringLiteral("id"), QString()},
                                   {QStringLiteral("errorCode"), QStringLiteral("unsupported")},
                                   {QStringLiteral("errorMessage"), torrentErrorMessage(QStringLiteral("unsupported"))}};
            }
            QVariantMap adjusted = fields;
            adjusted.insert(QStringLiteral("torrentFile"), local);
            adjusted.insert(QStringLiteral("url"), parsed.toString());
            return addTorrentDownloadChecked(adjusted);
        }
    }
    if (!parsed.isValid() || parsed.scheme().isEmpty()
        || !(scheme == QStringLiteral("http") || scheme == QStringLiteral("https")
             || scheme == QStringLiteral("ftp") || scheme == QStringLiteral("ftps"))) {
        return QVariantMap{{QStringLiteral("id"), QString()},
                           {QStringLiteral("errorCode"), QStringLiteral("invalid_link")},
                           {QStringLiteral("errorMessage"), tr("That is not a downloadable link.")}};
    }
    const QString id = addHttpDownload(fields);
    return QVariantMap{{QStringLiteral("id"), id},
                       {QStringLiteral("errorCode"), QString()},
                       {QStringLiteral("errorMessage"), QString()}};
}

QString Backend::addDownload(const QVariantMap &fields) {
    const QVariantMap result = addDownloadChecked(fields);
    const QString id = result.value(QStringLiteral("id")).toString();
    if (id.isEmpty()) {
        const QString message = result.value(QStringLiteral("errorMessage")).toString();
        if (!message.isEmpty())
            notify(message, QStringLiteral("error"));
    }
    return id;
}

QVariantMap Backend::checkTorrentFile(const QString &path) {
    if (!torrentsAvailable()) {
        return QVariantMap{{QStringLiteral("ok"), false},
                           {QStringLiteral("errorCode"), QStringLiteral("unsupported")},
                           {QStringLiteral("errorMessage"), torrentErrorMessage(QStringLiteral("unsupported"))}};
    }
    const QVariantMap inspected = TorrentEngine::inspectTorrentFile(path);
    if (!inspected.value(QStringLiteral("ok")).toBool()) {
        const QString code = inspected.value(QStringLiteral("errorCode")).toString();
        return QVariantMap{{QStringLiteral("ok"), false},
                           {QStringLiteral("errorCode"), code},
                           {QStringLiteral("errorMessage"), torrentErrorMessage(code)}};
    }
    const QString hash = inspected.value(QStringLiteral("infoHash")).toString();
    const QString hashV1 = inspected.value(QStringLiteral("hashV1")).toString();
    const QString hashV2 = inspected.value(QStringLiteral("hashV2")).toString();
    for (const QString &existingId : m_order) {
        const Record *existing = record(existingId);
        if (existing && !existing->archived && existing->kind == QStringLiteral("torrent")
            && hashMatchesRecord(*existing, hashV1, hashV2, hash)) {
            return QVariantMap{{QStringLiteral("ok"), false},
                               {QStringLiteral("errorCode"), QStringLiteral("duplicate_torrent")},
                               {QStringLiteral("errorMessage"),
                                torrentErrorMessage(QStringLiteral("duplicate_torrent"))}};
        }
    }
    QVariantMap out{{QStringLiteral("ok"), true},
                    {QStringLiteral("fileName"), inspected.value(QStringLiteral("rootName")).toString()},
                    {QStringLiteral("infoHash"), hash},
                    {QStringLiteral("hashV1"), hashV1},
                    {QStringLiteral("hashV2"), hashV2},
                    {QStringLiteral("size"), inspected.value(QStringLiteral("size"))},
                    {QStringLiteral("fileCount"), inspected.value(QStringLiteral("fileCount"))}};
    return out;
}

void Backend::chooseTorrentFile() {
    if (!torrentsAvailable())
        return;
    m_picker.chooseTorrentFile();
}

QVariantMap Backend::addTorrentDownloadChecked(const QVariantMap &fields) {
    auto fail = [this](const QString &code, const QString &message = {}) {
        return QVariantMap{{QStringLiteral("id"), QString()},
                           {QStringLiteral("errorCode"), code},
                           {QStringLiteral("errorMessage"),
                            message.isEmpty() ? torrentErrorMessage(code) : message}};
    };
    if (!torrentsAvailable())
        return fail(QStringLiteral("unsupported"));

    QString url = fields.value(QStringLiteral("url")).toString().trimmed();
    QString filePath = fields.value(QStringLiteral("torrentFile")).toString().trimmed();
    if (filePath.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive)) {
        const QString localPath = QUrl(filePath).toLocalFile();
        if (!localPath.isEmpty())
            filePath = localPath;
    }
    bool isMagnet = false;
    if (filePath.isEmpty()) {
        if (url.startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive)) {
            isMagnet = true;
        } else if (url.contains(QStringLiteral("://"))) {
            const QUrl parsed(url);
            if (parsed.isLocalFile()) {
                const QString local = parsed.toLocalFile();
                if (local.endsWith(QStringLiteral(".torrent"), Qt::CaseInsensitive))
                    filePath = local;
            }
        } else if (url.endsWith(QStringLiteral(".torrent"), Qt::CaseInsensitive)) {
            filePath = url;
        }
    }
    if (!isMagnet && filePath.isEmpty())
        return fail(QStringLiteral("unsupported"), tr("That is not a downloadable link."));

    QString infoHash;
    QString hashV1;
    QString hashV2;
    QString rootName;
    QJsonArray files;
    qint64 totalSize = -1;
    QString absoluteTorrent;
    if (isMagnet) {
        const QVariantMap magnetInfo = TorrentEngine::inspectMagnet(url);
        if (!magnetInfo.value(QStringLiteral("ok")).toBool())
            return fail(magnetInfo.value(QStringLiteral("errorCode")).toString());
        infoHash = magnetInfo.value(QStringLiteral("infoHash")).toString();
        hashV1 = magnetInfo.value(QStringLiteral("hashV1")).toString();
        hashV2 = magnetInfo.value(QStringLiteral("hashV2")).toString();
        rootName = magnetInfo.value(QStringLiteral("rootName")).toString();
        if (!safeTorrentComponent(rootName))
            rootName = QStringLiteral("Torrent ") + infoHash.left(8);
    } else {
        absoluteTorrent = QFileInfo(filePath).absoluteFilePath();
        const QVariantMap inspected = TorrentEngine::inspectTorrentFile(absoluteTorrent);
        if (!inspected.value(QStringLiteral("ok")).toBool())
            return fail(inspected.value(QStringLiteral("errorCode")).toString());
        infoHash = inspected.value(QStringLiteral("infoHash")).toString();
        hashV1 = inspected.value(QStringLiteral("hashV1")).toString();
        hashV2 = inspected.value(QStringLiteral("hashV2")).toString();
        rootName = inspected.value(QStringLiteral("rootName")).toString();
        files = QJsonArray::fromVariantList(inspected.value(QStringLiteral("files")).toList());
        totalSize = static_cast<qint64>(inspected.value(QStringLiteral("size")).toDouble());
        url = QUrl::fromLocalFile(absoluteTorrent).toString();
    }

    for (const QString &existingId : m_order) {
        const Record *existing = record(existingId);
        if (existing && !existing->archived && existing->kind == QStringLiteral("torrent")
            && hashMatchesRecord(*existing, hashV1, hashV2, infoHash)) {
            selectDownload(existing->id);
            return fail(QStringLiteral("duplicate_torrent"));
        }
    }

    const QString category = QStringLiteral("Torrents");
    QString saveDir = fields.value(QStringLiteral("saveDir")).toString();
    const QString baseDownloadDir = m_settings.value(QStringLiteral("downloadDir")).toString();
    if (saveDir.isEmpty() || QDir::cleanPath(saveDir) == QDir::cleanPath(baseDownloadDir))
        saveDir = folderFor(category);
    saveDir = normalizeTorrentSaveDir(saveDir);
    if (saveDir.isEmpty() || !validateTorrentSaveDir(saveDir))
        return fail(QStringLiteral("invalid_torrent_path"));
    const QString source = fields.value(QStringLiteral("source")).toString();
    if (!isMagnet) {
        if (!validateTorrentManifestPaths(saveDir, files))
            return fail(QStringLiteral("invalid_torrent_path"));
        QString resolution = fields.value(QStringLiteral("duplicateResolution")).toString();
        QString customRoot = cleanFileName(fields.value(QStringLiteral("duplicateCustomRoot")).toString()).trimmed();
        QString mode = !resolution.isEmpty()
                           ? resolution
                           : m_settings.value(QStringLiteral("duplicateAction"), QStringLiteral("ask")).toString();
        if (torrentRootCollides(saveDir, rootName, files)) {
            if (mode == QStringLiteral("ask")) {
                if (source == QStringLiteral("cli") || source == QStringLiteral("import")
                    || source == QStringLiteral("batch") || source == QStringLiteral("metalink")) {
                    return fail(QStringLiteral("path_conflict"));
                }
                {
                    QVariantMap pending = fields;
                    pending.insert(QStringLiteral("url"), url);
                    pending.insert(QStringLiteral("torrentFile"), absoluteTorrent);
                    pending.insert(QStringLiteral("saveDir"), saveDir);
                    QVariantMap info;
                    info.insert(QStringLiteral("torrent"), true);
                    info.insert(QStringLiteral("fileName"), rootName);
                    info.insert(QStringLiteral("existingPath"), QDir(saveDir).filePath(rootName));
                    info.insert(QStringLiteral("existingStatus"), QString());
                    info.insert(QStringLiteral("existingSize"), 0.0);
                    info.insert(QStringLiteral("inList"), false);
                    info.insert(QStringLiteral("onDisk"), true);
                    info.insert(QStringLiteral("canOverwrite"),
                                canOverwriteTorrentRoot(saveDir, rootName, files));
                    info.insert(QStringLiteral("suggestedName"),
                                uniqueTorrentRoot(saveDir, rootName, files));
                    m_pendingDuplicateFields = pending;
                    m_pendingDuplicateInfo = info;
                    emit duplicateDetected(info);
                    return QVariantMap{{QStringLiteral("id"), QString()},
                                       {QStringLiteral("errorCode"), QString()},
                                       {QStringLiteral("errorMessage"), QString()}};
                }
            }
            if (mode == QStringLiteral("skip") || mode == QStringLiteral("ignore")) {
                return fail(QStringLiteral("path_conflict"), tr("Skipped this torrent."));
            }
            if (mode == QStringLiteral("rename_custom") || !customRoot.isEmpty()) {
                if (!safeTorrentComponent(customRoot))
                    return fail(QStringLiteral("invalid_torrent_path"));
                const QJsonArray rewritten = rewriteTorrentRoot(files, rootName, customRoot);
                if (torrentRootCollides(saveDir, customRoot, rewritten))
                    return fail(QStringLiteral("path_conflict"));
                files = rewritten;
                rootName = customRoot;
            } else if (mode == QStringLiteral("rename")) {
                const QString newRoot = uniqueTorrentRoot(saveDir, rootName, files);
                files = rewriteTorrentRoot(files, rootName, newRoot);
                rootName = newRoot;
            } else if (mode == QStringLiteral("overwrite")) {
                if (!canOverwriteTorrentRoot(saveDir, rootName, files))
                    return fail(QStringLiteral("path_conflict"),
                                tr("That folder has other files. Choose another name or folder."));
                removeTorrentManifestFiles(saveDir, files, false);
            } else {
                return fail(QStringLiteral("path_conflict"));
            }
        }
    }
    if (!QDir().mkpath(saveDir))
        return fail(QStringLiteral("invalid_torrent_path"));
    if (!isMagnet && !validateTorrentManifestPaths(saveDir, files))
        return fail(QStringLiteral("invalid_torrent_path"));

    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    Record record;
    record.id = id;
    record.url = url;
    record.kind = QStringLiteral("torrent");
    record.category = category;
    record.saveDir = saveDir;
    record.torrentInfoHash = infoHash;
    record.torrentHashV1 = hashV1;
    record.torrentHashV2 = hashV2;
    const bool startNow = fields.value(QStringLiteral("start"), true).toBool();
    record.status = startNow ? QStringLiteral("queued") : QStringLiteral("paused");
    record.torrentPrevStatus = QStringLiteral("downloading");
    record.addedAt = QDateTime::currentMSecsSinceEpoch();
    record.position = m_nextPosition++;
    record.connections = 1;
    record.speedLimit = qMax<qint64>(0, fields.value(QStringLiteral("speedLimit"), 0).toLongLong());
    record.priority = qBound(0, fields.value(QStringLiteral("priority"), 1).toInt(), 2);
    if (isMagnet) {
        record.fileName = rootName;
        record.size = -1;
    } else {
        QByteArray torrentBytes;
        QFile torrentFile(absoluteTorrent);
        if (!torrentFile.open(QIODevice::ReadOnly) || torrentFile.size() > 10 * 1024 * 1024)
            return fail(QStringLiteral("unreadable_torrent"));
        torrentBytes = torrentFile.readAll();
        const QString privatePath = TorrentEngine::privateDirectory() + QLatin1Char('/') + id
                                    + QStringLiteral(".torrent");
        if (!writePrivateFile0600(privatePath, torrentBytes))
            return fail(QStringLiteral("unreadable_torrent"));
        record.fileName = rootName;
        record.torrentPath = privatePath;
        record.torrentFiles = files;
        ++record.torrentFilesVersion;
        record.size = totalSize;
        record.received = 0;
    }
    m_records.insert(record.id, record);
    m_order.prepend(record.id);
    m_torrentSources.insert(record.id, source);
    saveRecord(record, true);
    if (m_batchDepth > 0) {
        m_batchChanged = true;
        m_batchSelected = record.id;
        if (startNow)
            m_batchPump = true;
        return QVariantMap{{QStringLiteral("id"), id},
                           {QStringLiteral("errorCode"), QString()},
                           {QStringLiteral("errorMessage"), QString()}};
    }
    refreshVisible();
    emit countsChanged();
    m_selected = record.id;
    emit selectionChanged();
    updateDetail();
    if (source != QStringLiteral("batch"))
        notify(tr("Added %1").arg(record.fileName), QStringLiteral("info"));
    if (startNow)
        pumpQueue();
    return QVariantMap{{QStringLiteral("id"), id},
                       {QStringLiteral("errorCode"), QString()},
                       {QStringLiteral("errorMessage"), QString()}};
}

QString Backend::kindForDownload(const QString &id) const {
    const Record *record = this->record(id);
    return record ? record->kind : QString();
}

bool Backend::setTorrentFileSelection(const QString &id, const QVariantList &selectedIndices) {
    Record *record = this->record(id);
    if (!record || record->kind != QStringLiteral("torrent"))
        return false;
    const bool removing = m_removingIds.contains(id);
    const bool selectable = !record->torrentFiles.isEmpty() && !record->torrentPayloadComplete && !removing
                            && (record->status == QStringLiteral("downloading")
                                || record->status == QStringLiteral("paused")
                                || record->status == QStringLiteral("failed"));
    if (!selectable)
        return false;
    QSet<int> selected;
    for (const QVariant &value : selectedIndices) {
        const int index = value.toInt();
        if (index >= 0 && index < record->torrentFiles.size())
            selected.insert(index);
    }
    if (selected.isEmpty())
        return false;
    QJsonArray updated;
    qint64 selectedSize = 0;
    for (int i = 0; i < record->torrentFiles.size(); ++i) {
        QJsonObject entry = record->torrentFiles.at(i).toObject();
        const bool on = selected.contains(i);
        entry.insert(QStringLiteral("selected"), on);
        if (on)
            selectedSize += static_cast<qint64>(entry.value(QStringLiteral("size")).toDouble());
        updated.append(entry);
    }
    record->torrentFiles = updated;
    ++record->torrentFilesVersion;
    record->size = selectedSize;
    persistTorrentRecord(*record, true);
    if (m_torrentEngine) {
        QList<int> ordered = selected.values();
        std::sort(ordered.begin(), ordered.end());
        QVariantList sorted;
        for (int index : ordered)
            sorted.append(index);
        QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, id, sorted] {
            engine->setFileSelection(id, sorted);
        }, Qt::QueuedConnection);
    }
    emitRow(id, {SizeRole, ProgressRole, TorrentFilesRole});
    if (id == m_selected)
        updateDetail();
    return true;
}

void Backend::stopSeeding(const QString &id) {
    Record *record = this->record(id);
    if (!record || record->kind != QStringLiteral("torrent") || m_removingIds.contains(id))
        return;
    if (record->status != QStringLiteral("seeding"))
        return;
    if (m_torrentEngine) {
        QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, id] {
            engine->stopSeeding(id);
        }, Qt::QueuedConnection);
    }
}

void Backend::confirmTorrentRemoval(const QString &id, bool removeFiles) {
    Record *record = this->record(id);
    if (!record) {
        m_removingIds.remove(id);
        m_removingDeleteFiles.remove(id);
        return;
    }
    if (removeFiles && !validateTorrentSaveDir(record->saveDir)) {
        m_removingIds.remove(id);
        m_removingDeleteFiles.remove(id);
        notify(torrentErrorMessage(QStringLiteral("invalid_torrent_path")), QStringLiteral("error"));
        emitRow(id, {RemovingRole});
        if (id == m_selected)
            updateDetail();
        return;
    }
    if (removeFiles)
        removeTorrentManifestFiles(record->saveDir, record->torrentFiles, true);
    removeTorrentPrivateFiles(record->id, record->torrentPath);
    const QString removed = record->id;
    m_records.remove(removed);
    m_order.removeOne(removed);
    m_schedulePaused.remove(removed);
    m_queuePausedIds.remove(removed);
    m_verifyingIds.remove(removed);
    m_liveSegments.remove(removed);
    m_torrentFileProgress.remove(removed);
    m_torrentSources.remove(removed);
    m_removingIds.remove(removed);
    m_removingDeleteFiles.remove(removed);
    deleteRecord(removed);
    if (m_selected == removed) {
        m_selected.clear();
        m_liveSegments.clear();
        m_liveSegmentsDirty = false;
        emit selectionChanged();
        updateDetail();
    }
    refreshVisible();
    emit countsChanged();
    updateSleepInhibitor();
    pumpQueue();
}

bool Backend::torrentStartPathsValid(const Record &record) const {
    if (!record.fileName.isEmpty() && !safeTorrentComponent(record.fileName))
        return false;
    return validateTorrentSaveDir(record.saveDir)
           && validateTorrentManifestPaths(record.saveDir, record.torrentFiles);
}

bool Backend::ensureTorrentStartPaths(Record &record) {
    if (torrentStartPathsValid(record)) {
        record.saveDir = normalizeTorrentSaveDir(record.saveDir);
        return true;
    }
    record.status = QStringLiteral("failed");
    record.errorCode = QStringLiteral("invalid_torrent_path");
    record.error = torrentErrorMessage(record.errorCode);
    record.speed = 0;
    record.activeConnections = 0;
    persistTorrentRecord(record, true);
    refreshVisible();
    emitRow(record.id, {StatusRole, ErrorRole, SpeedRole, PausedRole});
    emit countsChanged();
    notify(record.error, QStringLiteral("error"));
    if (record.id == m_selected)
        updateDetail();
    updateSleepInhibitor();
    QTimer::singleShot(0, this, [this] { pumpQueue(); });
    return false;
}

void Backend::dispatchTorrentStart(Record &record) {
    if (!m_torrentEngine || record.kind != QStringLiteral("torrent"))
        return;
    if (!ensureTorrentStartPaths(record))
        return;
    TorrentTask task;
    task.id = record.id;
    if (record.url.startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive))
        task.magnetUri = record.url;
    task.torrentPath = record.torrentPath;
    task.saveDir = record.saveDir;
    task.rootName = record.fileName;
    task.files = record.torrentFiles;
    task.infoHash = record.torrentInfoHash;
    task.uploaded = record.torrentUploaded;
    task.downloaded = record.torrentDownloaded;
    task.seedSeconds = record.torrentSeedSeconds;
    task.speedLimit = record.speedLimit;
    task.startPaused = false;
    task.privateTorrentPath = TorrentEngine::privateDirectory() + QLatin1Char('/') + record.id
                              + QStringLiteral(".torrent");
    task.privateResumePath = TorrentEngine::privateDirectory() + QLatin1Char('/') + record.id
                             + QStringLiteral(".fastresume");
    QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, task] { engine->addTorrent(task); },
                              Qt::QueuedConnection);
}

void Backend::dispatchTorrentRestore(const QString &id) {
    Record *record = this->record(id);
    if (!record || record->kind != QStringLiteral("torrent") || !m_torrentEngine)
        return;
    if (record->torrentPath.isEmpty() && !record->url.startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive)) {
        record->status = QStringLiteral("failed");
        record->errorCode = QStringLiteral("metadata_missing");
        record->error = torrentErrorMessage(QStringLiteral("metadata_missing"));
        persistTorrentRecord(*record, true);
        refreshVisible();
        emitRow(id, {StatusRole, ErrorRole});
        emit countsChanged();
        if (id == m_selected)
            updateDetail();
        return;
    }
    dispatchTorrentStart(*record);
}

void Backend::discardTorrentAndRestart(const QString &id) {
    Record *record = this->record(id);
    if (!record || record->kind != QStringLiteral("torrent"))
        return;
    if (m_removingIds.contains(id))
        return;
    if (!m_torrentEngine) {
        removeTorrentManifestFiles(record->saveDir, record->torrentFiles, false);
        QFile::remove(TorrentEngine::privateDirectory() + QLatin1Char('/') + id
                      + QStringLiteral(".fastresume"));
        record->received = 0;
        record->torrentUploaded = 0;
        record->torrentDownloaded = 0;
        record->torrentSeedSeconds = 0;
        record->torrentRatio = 0;
        record->torrentUploadRate = 0;
        record->torrentPayloadComplete = false;
        record->torrentPrevStatus = QStringLiteral("downloading");
        record->speed = 0;
        record->finishedAt = 0;
        record->archived = false;
        record->retryCount = 0;
        record->error.clear();
        record->errorCode.clear();
        m_torrentFileProgress.remove(id);
        record->status = QStringLiteral("queued");
        persistTorrentRecord(*record, true);
        refreshVisible();
        emitRow(id, {StatusRole, ErrorRole, ReceivedRole, SizeRole, ProgressRole, SpeedRole,
                     ArchivedRole, TorrentUploadRateRole, TorrentRatioRole, TorrentUploadedRole,
                     TorrentDownloadedRole, TorrentSeedSecondsRole, TorrentPayloadCompleteRole,
                     TorrentFilesRole});
        emit countsChanged();
        if (id == m_selected)
            updateDetail();
        pumpQueue();
        return;
    }
    m_removingIds.insert(id);
    m_removingDeleteFiles.insert(id, false);
    emitRow(id, {RemovingRole});
    if (id == m_selected)
        updateDetail();
    QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, id] {
        engine->discardTorrent(id);
    }, Qt::QueuedConnection);
}

bool Backend::applyTorrentCollisionResolution(const QString &id, const QString &action,
                                              const QString &customName) {
    Record *record = this->record(id);
    if (!record || record->kind != QStringLiteral("torrent"))
        return false;
    if (!ensureTorrentStartPaths(*record))
        return false;
    const QString rootName = record->fileName;
    if (action == QStringLiteral("overwrite")) {
        if (!canOverwriteTorrentRoot(record->saveDir, rootName, record->torrentFiles, id)) {
            notify(tr("That folder has other files. Choose another name or folder."), QStringLiteral("error"));
            return false;
        }
        removeTorrentManifestFiles(record->saveDir, record->torrentFiles, false);
    } else {
        QString newRoot = cleanFileName(customName).trimmed();
        if (newRoot.isEmpty())
            newRoot = uniqueTorrentRoot(record->saveDir, rootName, record->torrentFiles);
        if (!safeTorrentComponent(newRoot)) {
            notify(torrentErrorMessage(QStringLiteral("invalid_torrent_path")), QStringLiteral("error"));
            return false;
        }
        const QJsonArray rewritten = rewriteTorrentRoot(record->torrentFiles, rootName, newRoot);
        if (torrentRootCollides(record->saveDir, newRoot, rewritten)) {
            notify(torrentErrorMessage(QStringLiteral("path_conflict")), QStringLiteral("error"));
            return false;
        }
        record->torrentFiles = rewritten;
        ++record->torrentFilesVersion;
        record->fileName = newRoot;
    }
    if (!torrentStartPathsValid(*record)) {
        notify(torrentErrorMessage(QStringLiteral("invalid_torrent_path")), QStringLiteral("error"));
        return false;
    }
    record->size = 0;
    for (const QJsonValue &value : record->torrentFiles) {
        if (value.toObject().value(QStringLiteral("selected")).toBool(true))
            record->size += static_cast<qint64>(value.toObject().value(QStringLiteral("size")).toDouble());
    }
    const bool startNow = (record->status == QStringLiteral("probing")
                           || record->status == QStringLiteral("downloading"))
                          && !m_scheduleBlocked && !m_queuePaused;
    if (!startNow && record->status != QStringLiteral("paused")) {
        record->status = QStringLiteral("paused");
        record->torrentPrevStatus = QStringLiteral("downloading");
    }
    record->error.clear();
    record->errorCode.clear();
    persistTorrentRecord(*record, true);
    refreshVisible();
    emitRow(id, {FileNameRole, SizeRole, StatusRole, PausedRole, TorrentFilesRole});
    emit countsChanged();
    if (id == m_selected)
        updateDetail();
    if (m_torrentEngine) {
        const QJsonArray finalFiles = record->torrentFiles;
        QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, id, finalFiles, startNow] {
            engine->confirmTorrent(id, finalFiles, startNow);
        }, Qt::QueuedConnection);
    }
    return true;
}

void Backend::handleTorrentMetadata(const QString &id, const QString &infoHash, const QString &hashV1,
                                    const QString &hashV2, const QString &rootName,
                                    const QJsonArray &files, qint64 totalSize, const QString &torrentPath) {
    Record *record = this->record(id);
    if (!record || record->kind != QStringLiteral("torrent"))
        return;
    if (!validateTorrentSaveDir(record->saveDir)
        || !validateTorrentManifestPaths(record->saveDir, files)) {
        record->status = QStringLiteral("failed");
        record->errorCode = QStringLiteral("invalid_torrent_path");
        record->error = torrentErrorMessage(record->errorCode);
        persistTorrentRecord(*record, true);
        refreshVisible();
        emitRow(id, {StatusRole, ErrorRole});
        emit countsChanged();
        if (id == m_selected)
            updateDetail();
        notify(record->error, QStringLiteral("error"));
        updateSleepInhibitor();
        pumpQueue();
        if (m_torrentEngine) {
            QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, id] {
                engine->removeTorrent(id);
            }, Qt::QueuedConnection);
        }
        return;
    }
    for (const QString &existingId : m_order) {
        if (existingId == id)
            continue;
        const Record *existing = this->record(existingId);
        if (existing && !existing->archived && existing->kind == QStringLiteral("torrent")
            && hashMatchesRecord(*existing, hashV1, hashV2, infoHash)) {
            selectDownload(existing->id);
            notify(torrentErrorMessage(QStringLiteral("duplicate_torrent")), QStringLiteral("error"));
            removeDownload(id, false);
            return;
        }
    }
    if (!torrentPath.isEmpty())
        record->torrentPath = torrentPath;
    record->torrentInfoHash = infoHash;
    record->torrentHashV1 = hashV1;
    record->torrentHashV2 = hashV2;
    record->fileName = rootName;
    record->torrentFiles = files;
    ++record->torrentFilesVersion;
    record->size = totalSize;
    record->received = 0;
    record->category = QStringLiteral("Torrents");
    m_torrentFileProgress.insert(id, QVariantList());
    QString mode = m_settings.value(QStringLiteral("duplicateAction"), QStringLiteral("ask")).toString();
    if (torrentRootCollides(record->saveDir, rootName, files)) {
        if (mode == QStringLiteral("ask")) {
            const QString source = m_torrentSources.value(id);
            if (source == QStringLiteral("cli") || source == QStringLiteral("batch")
                || source == QStringLiteral("import") || source == QStringLiteral("metalink")) {
                record->status = QStringLiteral("failed");
                record->errorCode = QStringLiteral("path_conflict");
                record->error = torrentErrorMessage(record->errorCode);
                persistTorrentRecord(*record, true);
                refreshVisible();
                emitRow(id, {StatusRole, ErrorRole});
                emit countsChanged();
                if (id == m_selected)
                    updateDetail();
                notify(record->error, QStringLiteral("error"));
                updateSleepInhibitor();
                pumpQueue();
                if (m_torrentEngine) {
                    QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, id] {
                        engine->removeTorrent(id);
                    }, Qt::QueuedConnection);
                }
                return;
            }
            record->errorCode = QStringLiteral("path_conflict");
            QVariantMap pending;
            pending.insert(QStringLiteral("_pendingTorrentMagnet"), id);
            QVariantMap info;
            info.insert(QStringLiteral("torrent"), true);
            info.insert(QStringLiteral("fileName"), rootName);
            info.insert(QStringLiteral("existingPath"), QDir(record->saveDir).filePath(rootName));
            info.insert(QStringLiteral("existingStatus"), record->status);
            info.insert(QStringLiteral("existingSize"), 0.0);
            info.insert(QStringLiteral("inList"), true);
            info.insert(QStringLiteral("onDisk"), true);
            info.insert(QStringLiteral("canOverwrite"),
                        canOverwriteTorrentRoot(record->saveDir, rootName, files, id));
            info.insert(QStringLiteral("suggestedName"),
                        uniqueTorrentRoot(record->saveDir, rootName, files));
            m_pendingDuplicateFields = pending;
            m_pendingDuplicateInfo = info;
            persistTorrentRecord(*record, true);
            emitRow(id, {FileNameRole, SizeRole, TorrentFilesRole, TorrentInfoHashRole,
                         TorrentMetadataRole});
            refreshVisible();
            if (id == m_selected)
                updateDetail();
            emit duplicateDetected(info);
            return;
        }
        if (mode == QStringLiteral("skip") || mode == QStringLiteral("ignore")) {
            notify(tr("Skipped this torrent."), QStringLiteral("info"));
            removeDownload(id, false);
            return;
        }
        if (mode == QStringLiteral("rename")) {
            const QString newRoot = uniqueTorrentRoot(record->saveDir, rootName, files);
            record->torrentFiles = rewriteTorrentRoot(files, rootName, newRoot);
            ++record->torrentFilesVersion;
            record->fileName = newRoot;
        } else if (mode == QStringLiteral("overwrite")) {
            if (!canOverwriteTorrentRoot(record->saveDir, rootName, files, id)) {
                record->status = QStringLiteral("failed");
                record->errorCode = QStringLiteral("path_conflict");
                record->error = tr("That folder has other files. Choose another name or folder.");
                persistTorrentRecord(*record, true);
                refreshVisible();
                emitRow(id, {StatusRole, ErrorRole});
                emit countsChanged();
                if (id == m_selected)
                    updateDetail();
                notify(record->error, QStringLiteral("error"));
                updateSleepInhibitor();
                pumpQueue();
                if (m_torrentEngine) {
                    QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, id] {
                        engine->removeTorrent(id);
                    }, Qt::QueuedConnection);
                }
                return;
            }
            removeTorrentManifestFiles(record->saveDir, files, false);
        }
    }
    const bool startNow = (record->status == QStringLiteral("probing")
                           || record->status == QStringLiteral("downloading"))
                          && !m_scheduleBlocked && !m_queuePaused;
    if (!startNow && record->status != QStringLiteral("paused")) {
        record->status = QStringLiteral("paused");
        record->torrentPrevStatus = QStringLiteral("downloading");
    }
    persistTorrentRecord(*record, true);
    refreshVisible();
    emitRow(id, {FileNameRole, SizeRole, StatusRole, PausedRole, TorrentFilesRole,
                 TorrentInfoHashRole, TorrentMetadataRole});
    emit countsChanged();
    if (id == m_selected)
        updateDetail();
    if (m_torrentEngine) {
        const QJsonArray finalFiles = record->torrentFiles;
        QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, id, finalFiles, startNow] {
            engine->confirmTorrent(id, finalFiles, startNow);
        }, Qt::QueuedConnection);
    }
}

QString Backend::addHttpDownload(const QVariantMap &fields) {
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
    if (resolution.isEmpty() && source != QStringLiteral("batch") && source != QStringLiteral("metalink")
        && source != QStringLiteral("import") && duplicateMode == QStringLiteral("ask")) {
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
    const QString lowerPath = parsed.path().toLower();
    if (record.kind == QStringLiteral("http")
        && (lowerPath.endsWith(QStringLiteral(".meta4")) || lowerPath.endsWith(QStringLiteral(".metalink"))))
        record.kind = QStringLiteral("metalink");
    record.status = QStringLiteral("queued");
    const QVariant rawSize = fields.contains(QStringLiteral("size"))
                                 ? fields.value(QStringLiteral("size"))
                                 : fields.value(QStringLiteral("fileSize"), -1);
    record.size = rawSize.toLongLong();
    const QVariantMap rule = siteRuleFor(url);
    const int defaultConnections = rule.contains(QStringLiteral("connections"))
                                       ? rule.value(QStringLiteral("connections")).toInt()
                                       : m_settings.value(QStringLiteral("connections")).toInt();
    record.connections = qBound(1, fields.value(QStringLiteral("connections"), defaultConnections).toInt(), 16);
    const qint64 defaultLimit = rule.contains(QStringLiteral("speedLimit"))
                                    ? rule.value(QStringLiteral("speedLimit")).toLongLong()
                                    : 0;
    record.speedLimit = qMax<qint64>(0, fields.value(QStringLiteral("speedLimit"), defaultLimit).toLongLong());
    record.priority = qBound(0, fields.value(QStringLiteral("priority"), 1).toInt(), 2);
    record.addedAt = QDateTime::currentMSecsSinceEpoch();
    record.position = m_nextPosition++;
    record.referrer = fields.value(QStringLiteral("referrer")).toString();
    record.userAgent = fields.value(QStringLiteral("userAgent")).toString();
    record.cookies = fields.value(QStringLiteral("cookies")).toString();
    record.finalUrlCookies = fields.value(QStringLiteral("finalUrlCookies")).toString();
    const QVariantMap headers = fields.value(QStringLiteral("headers")).toMap();
    for (auto it = headers.begin(); it != headers.end(); ++it) {
        const QString value = it.value().toString();
        if (value.contains('\n') || value.contains('\r'))
            continue;
        record.headers << QStringLiteral("%1: %2").arg(it.key(), value);
    }
    const QString authUser = fields.value(QStringLiteral("username")).toString();
    const QString authPassword = fields.value(QStringLiteral("password")).toString();
    if (!authUser.isEmpty() && !headerPresent(record.headers, QStringLiteral("Authorization")))
        record.headers << QStringLiteral("Authorization: Basic %1").arg(base64Auth(authUser, authPassword));
    record.videoFormat = fields.value(QStringLiteral("formatId")).toString();
    record.videoTitle = fields.value(QStringLiteral("title")).toString();
    record.audioOnly = fields.value(QStringLiteral("audioOnly")).toBool();
    record.subtitles = fields.value(QStringLiteral("subtitles")).toString();
    record.audioTrack = fields.value(QStringLiteral("audioTrack")).toString();
    record.playlist = fields.value(QStringLiteral("playlist")).toBool();
    record.playlistNewOnly = fields.value(QStringLiteral("playlistNewOnly")).toBool();
    record.playlistItems = fields.value(QStringLiteral("playlistItems")).toString();
    record.pageUrl = fields.value(QStringLiteral("pageUrl")).toString();
    record.incognito = fields.value(QStringLiteral("incognito")).toBool();
    record.extractAfter = fields.value(QStringLiteral("extractAfter")).toBool();
    record.archiveId = fields.value(QStringLiteral("archiveId")).toString();
    record.packageName = fields.value(QStringLiteral("packageName")).toString().trimmed();
    record.packageId = fields.value(QStringLiteral("packageId")).toString().trimmed();
    if (!record.packageName.isEmpty() && record.packageId.isEmpty())
        record.packageId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QVariant rawMirrors = fields.value(QStringLiteral("mirrors"));
    QStringList mirrors;
    if (rawMirrors.metaType().id() == QMetaType::QStringList)
        mirrors = rawMirrors.toStringList();
    else if (rawMirrors.metaType().id() == QMetaType::QVariantList) {
        for (const QVariant &v : rawMirrors.toList())
            mirrors << v.toString();
    } else if (rawMirrors.metaType().id() == QMetaType::QString) {
        mirrors = rawMirrors.toString().split(QRegularExpression(QStringLiteral("[\\s,]+")), Qt::SkipEmptyParts);
    }
    for (const QString &mirror : mirrors) {
        const QUrl parsedMirror(mirror.trimmed());
        if (!parsedMirror.isValid() || parsedMirror.scheme().isEmpty())
            continue;
        if (parsedMirror.scheme() != QStringLiteral("http") && parsedMirror.scheme() != QStringLiteral("https")
            && parsedMirror.scheme() != QStringLiteral("ftp"))
            continue;
        const QString normalized = parsedMirror.toString();
        if (normalized != url && !record.mirrors.contains(normalized))
            record.mirrors << normalized;
    }
    const ChecksumSpec checksum = parseChecksumSpec(fields.value(QStringLiteral("checksum")).toString());
    if (checksum.valid()) {
        record.checksumAlgo = checksum.algorithm;
        record.checksumExpected = checksum.expected;
        record.checksumStatus = QStringLiteral("pending");
    }
    if (!resolution.isEmpty())
        record.duplicateAction = resolution;
    if (!fields.value(QStringLiteral("start"), true).toBool())
        record.status = QStringLiteral("paused");

    m_records.insert(record.id, record);
    m_order.prepend(record.id);
    saveRecord(record, true);
    const bool shouldStart = fields.value(QStringLiteral("start"), true).toBool();
    if (m_batchDepth > 0) {
        m_batchChanged = true;
        m_batchSelected = record.id;
        if (shouldStart)
            m_batchPump = true;
        return record.id;
    }
    refreshVisible();
    emit countsChanged();
    m_selected = record.id;
    emit selectionChanged();
    updateDetail();
    if (source != QStringLiteral("batch"))
        notify(tr("Added %1").arg(record.fileName), QStringLiteral("info"));
    if (shouldStart)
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
    const QString id = addDownload(merged);
    QTimer::singleShot(0, this, [this] { showNextPendingDownload(); });
    return id;
}

void Backend::dismissPendingDownload() {
    m_pendingDownload.clear();
    QTimer::singleShot(0, this, [this] { showNextPendingDownload(); });
}

void Backend::activatePendingDownload(const QVariantMap &payload) {
    m_pendingDownload = payload;
}

void Backend::showDownloadPopup(const QVariantMap &payload) {
    if (!m_pendingDownload.isEmpty()) {
        m_pendingPopupQueue.append(payload);
        return;
    }
    m_pendingDownload = payload;
    emit downloadRequested(payload);
}

void Backend::showNextPendingDownload() {
    if (!m_pendingDownload.isEmpty() || m_pendingPopupQueue.isEmpty())
        return;
    const QVariantMap next = m_pendingPopupQueue.takeFirst();
    m_pendingDownload = next;
    emit downloadRequested(next);
}

bool Backend::resolveLinkForPopup(const QString &input, const QVariantMap &meta, const QString &source,
                                  std::function<void(const QVariantMap &)> onPayload,
                                  QString *errorCode, QString *errorMessage) {
    const auto fail = [&](const QString &code, const QString &message = {}) {
        if (errorCode)
            *errorCode = code;
        if (errorMessage)
            *errorMessage = message.isEmpty() ? torrentErrorMessage(code) : message;
        return false;
    };
    const QString trimmed = input.trimmed();
    if (trimmed.isEmpty())
        return fail(QStringLiteral("invalid_link"));
    QVariantMap payloadBase;
    payloadBase.insert(QStringLiteral("pageUrl"), meta.value(QStringLiteral("pageUrl")).toString());
    payloadBase.insert(QStringLiteral("referrer"), meta.value(QStringLiteral("referrer")).toString());
    payloadBase.insert(QStringLiteral("cookies"), meta.value(QStringLiteral("cookies")).toString());
    payloadBase.insert(QStringLiteral("finalUrlCookies"),
                       meta.value(QStringLiteral("finalUrlCookies")).toString());
    payloadBase.insert(QStringLiteral("userAgent"), meta.value(QStringLiteral("userAgent")).toString());
    payloadBase.insert(QStringLiteral("incognito"), meta.value(QStringLiteral("incognito")).toBool());
    payloadBase.insert(QStringLiteral("headers"), meta.value(QStringLiteral("headers")).toMap());
    payloadBase.insert(QStringLiteral("source"), source);
    const auto basePayload = [payloadBase]() { return payloadBase; };

    const auto queueTorrent = [&](const QString &kindUrl, const QString &fileName, const QString &absoluteTorrent,
                                  const QString &infoHash, const QString &hashV1, const QString &hashV2,
                                  qint64 size, int fileCount, bool isMagnet) {
        if (!torrentsAvailable())
            return fail(QStringLiteral("unsupported"));
        for (const QString &existingId : m_order) {
            const Record *existing = record(existingId);
            if (existing && !existing->archived && existing->kind == QStringLiteral("torrent")
                && hashMatchesRecord(*existing, hashV1, hashV2, infoHash)) {
                return fail(QStringLiteral("duplicate_torrent"));
            }
        }
        QVariantMap payload = basePayload();
        payload.insert(QStringLiteral("kind"), QStringLiteral("torrent"));
        payload.insert(QStringLiteral("url"), kindUrl);
        payload.insert(QStringLiteral("fileName"), fileName);
        payload.insert(QStringLiteral("infoHash"), infoHash);
        if (isMagnet) {
            payload.insert(QStringLiteral("magnet"), kindUrl);
            payload.insert(QStringLiteral("fileSize"), -1);
            payload.insert(QStringLiteral("size"), -1);
        } else {
            payload.insert(QStringLiteral("torrentFile"), absoluteTorrent);
            payload.insert(QStringLiteral("fileSize"), size);
            payload.insert(QStringLiteral("size"), size);
            payload.insert(QStringLiteral("fileCount"), fileCount);
        }
        onPayload(payload);
        return true;
    };

    if (trimmed.startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive)) {
        if (!torrentsAvailable())
            return fail(QStringLiteral("unsupported"));
        const QVariantMap inspected = TorrentEngine::inspectMagnet(trimmed);
        if (!inspected.value(QStringLiteral("ok")).toBool())
            return fail(inspected.value(QStringLiteral("errorCode")).toString());
        const QString hash = inspected.value(QStringLiteral("infoHash")).toString();
        const QString hashV1 = inspected.value(QStringLiteral("hashV1")).toString();
        const QString hashV2 = inspected.value(QStringLiteral("hashV2")).toString();
        QString rootName = inspected.value(QStringLiteral("rootName")).toString();
        if (!safeTorrentComponent(rootName))
            rootName = QStringLiteral("Torrent ") + hash.left(8);
        return queueTorrent(trimmed, rootName, {}, hash, hashV1, hashV2, -1, 0, true);
    }

    const QUrl parsed(trimmed);
    const QString scheme = parsed.scheme().toLower();
    if (scheme == QStringLiteral("file") || scheme.isEmpty()) {
        const QString localPath = scheme == QStringLiteral("file") ? parsed.toLocalFile() : trimmed;
        if (!localPath.endsWith(QStringLiteral(".torrent"), Qt::CaseInsensitive))
            return fail(QStringLiteral("invalid_link"));
        if (!torrentsAvailable())
            return fail(QStringLiteral("unsupported"));
        const QString absoluteTorrent = QFileInfo(localPath).absoluteFilePath();
        const QVariantMap inspected = TorrentEngine::inspectTorrentFile(absoluteTorrent);
        if (!inspected.value(QStringLiteral("ok")).toBool())
            return fail(inspected.value(QStringLiteral("errorCode")).toString());
        const QString hash = inspected.value(QStringLiteral("infoHash")).toString();
        const QString hashV1 = inspected.value(QStringLiteral("hashV1")).toString();
        const QString hashV2 = inspected.value(QStringLiteral("hashV2")).toString();
        QString rootName = inspected.value(QStringLiteral("rootName")).toString();
        if (!safeTorrentComponent(rootName))
            rootName = QStringLiteral("Torrent ") + hash.left(8);
        const qint64 size = static_cast<qint64>(inspected.value(QStringLiteral("size")).toDouble());
        const int fileCount = inspected.value(QStringLiteral("fileCount")).toInt();
        return queueTorrent(QUrl::fromLocalFile(absoluteTorrent).toString(), rootName, absoluteTorrent, hash,
                            hashV1, hashV2, size, fileCount, false);
    }

    if (scheme != QStringLiteral("http") && scheme != QStringLiteral("https")
        && scheme != QStringLiteral("ftp") && scheme != QStringLiteral("ftps")) {
        return fail(QStringLiteral("invalid_link"));
    }
    if (!parsed.isValid() || parsed.host().isEmpty())
        return fail(QStringLiteral("invalid_link"));
    if (!m_net) {
        QVariantMap payload = basePayload();
        payload.insert(QStringLiteral("kind"), QStringLiteral("http"));
        payload.insert(QStringLiteral("url"), trimmed);
        const QString fileName = fallbackUrlFileName(trimmed);
        payload.insert(QStringLiteral("filename"), fileName);
        payload.insert(QStringLiteral("fileName"), fileName);
        payload.insert(QStringLiteral("fileSize"), -1);
        payload.insert(QStringLiteral("size"), -1);
        payload.insert(QStringLiteral("mime"), QString());
        onPayload(payload);
        return true;
    }

    QNetworkRequest request(parsed);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    QString userAgent = meta.value(QStringLiteral("userAgent")).toString().trimmed();
    if (userAgent.isEmpty()) {
        const QString version = QCoreApplication::applicationVersion();
        userAgent = version.isEmpty() ? QStringLiteral("Cascade") : QStringLiteral("Cascade/") + version;
    }
    request.setHeader(QNetworkRequest::UserAgentHeader, userAgent);
    const QString referrer = meta.value(QStringLiteral("referrer")).toString().trimmed();
    if (!referrer.isEmpty())
        request.setRawHeader("Referer", referrer.toUtf8());
    request.setTransferTimeout(4000);
    QNetworkReply *reply = m_net->head(request);
    auto *timer = new QTimer(reply);
    timer->setSingleShot(true);
    timer->setInterval(4500);
    connect(timer, &QTimer::timeout, reply, [reply] {
        if (reply->isRunning())
            reply->abort();
    });
    timer->start();
    connect(reply, &QNetworkReply::finished, this,
            [reply, trimmed, basePayload, onPayload] {
                const QString finalUrl = reply->url().toString();
                const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                const bool good = reply->error() == QNetworkReply::NoError
                                  && (status == 0 || (status >= 200 && status < 400));
                QString finalName;
                qint64 size = -1;
                QString mime;
                if (good) {
                    const QString resolvedUrl = finalUrl.isEmpty() ? trimmed : finalUrl;
                    finalName = contentDispositionFileName(reply->rawHeader("Content-Disposition"));
                    if (finalName.isEmpty())
                        finalName = fallbackUrlFileName(resolvedUrl);
                    const QVariant lengthHeader = reply->header(QNetworkRequest::ContentLengthHeader);
                    if (lengthHeader.isValid()) {
                        bool ok = false;
                        const qint64 value = lengthHeader.toLongLong(&ok);
                        if (ok && value >= 0)
                            size = value;
                    }
                    if (size < 0)
                        size = contentRangeTotal(reply->rawHeader("Content-Range"));
                    QString contentType = QString::fromLatin1(reply->rawHeader("Content-Type")).trimmed();
                    if (contentType.isEmpty())
                        contentType = reply->header(QNetworkRequest::ContentTypeHeader).toString().trimmed();
                    const int semi = contentType.indexOf(QLatin1Char(';'));
                    if (semi >= 0)
                        contentType = contentType.left(semi).trimmed();
                    mime = contentType;
                } else {
                    finalName = fallbackUrlFileName(trimmed);
                }
                if (finalName.isEmpty())
                    finalName = fallbackUrlFileName(trimmed);
                QVariantMap payload = basePayload();
                payload.insert(QStringLiteral("kind"), QStringLiteral("http"));
                payload.insert(QStringLiteral("url"), trimmed);
                if (!finalUrl.isEmpty() && finalUrl != trimmed)
                    payload.insert(QStringLiteral("finalUrl"), finalUrl);
                payload.insert(QStringLiteral("filename"), finalName);
                payload.insert(QStringLiteral("fileName"), finalName);
                payload.insert(QStringLiteral("fileSize"), size);
                payload.insert(QStringLiteral("size"), size);
                payload.insert(QStringLiteral("mime"), mime);
                reply->deleteLater();
                onPayload(payload);
            });
    return true;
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

    if (info.value(QStringLiteral("torrent")).toBool()) {
        if (fields.contains(QStringLiteral("_pendingTorrentMagnet"))) {
            const QString magnetId = fields.value(QStringLiteral("_pendingTorrentMagnet")).toString();
            if (action == QStringLiteral("skip") || action == QStringLiteral("ignore") || action.isEmpty()) {
                notify(tr("Skipped this torrent."), QStringLiteral("info"));
                if (this->record(magnetId))
                    removeDownload(magnetId, false);
                return {};
            }
            if (action == QStringLiteral("overwrite") || action == QStringLiteral("rename")) {
                const bool ok = applyTorrentCollisionResolution(
                    magnetId, action, action == QStringLiteral("rename") ? customName : QString());
                Record *retryRecord = this->record(magnetId);
                if (!ok && retryRecord && retryRecord->status != QStringLiteral("failed")) {
                    m_pendingDuplicateFields = fields;
                    m_pendingDuplicateInfo = info;
                    emit duplicateDetected(info);
                }
                return ok ? magnetId : QString();
            }
            return {};
        }
        if (action == QStringLiteral("skip") || action == QStringLiteral("ignore") || action.isEmpty())
            return {};
        if (action == QStringLiteral("overwrite")) {
            fields.insert(QStringLiteral("duplicateResolution"), QStringLiteral("overwrite"));
            const QVariantMap result = addDownloadChecked(fields);
            if (result.value(QStringLiteral("id")).toString().isEmpty()
                && !result.value(QStringLiteral("errorMessage")).toString().isEmpty()) {
                notify(result.value(QStringLiteral("errorMessage")).toString(), QStringLiteral("error"));
                m_pendingDuplicateFields = fields;
                m_pendingDuplicateFields.remove(QStringLiteral("duplicateResolution"));
                m_pendingDuplicateInfo = info;
                emit duplicateDetected(info);
            }
            return result.value(QStringLiteral("id")).toString();
        }
        if (action == QStringLiteral("rename")) {
            QString chosen = cleanFileName(customName).trimmed();
            if (chosen.isEmpty())
                chosen = info.value(QStringLiteral("suggestedName")).toString();
            fields.insert(QStringLiteral("duplicateResolution"), QStringLiteral("rename_custom"));
            fields.insert(QStringLiteral("duplicateCustomRoot"), chosen);
            const QVariantMap result = addDownloadChecked(fields);
            if (result.value(QStringLiteral("id")).toString().isEmpty()
                && !result.value(QStringLiteral("errorMessage")).toString().isEmpty()) {
                notify(result.value(QStringLiteral("errorMessage")).toString(), QStringLiteral("error"));
                fields.remove(QStringLiteral("duplicateResolution"));
                fields.remove(QStringLiteral("duplicateCustomRoot"));
                m_pendingDuplicateFields = fields;
                m_pendingDuplicateInfo = info;
                emit duplicateDetected(info);
            }
            return result.value(QStringLiteral("id")).toString();
        }
        return {};
    }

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

int Backend::addBatchText(const QString &text, const QString &saveDir, bool start, int connections) {
    const QStringList tokens = text.split(QRegularExpression(QStringLiteral("[\\s]+")), Qt::SkipEmptyParts);
    int count = 0;
    const QString packageId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString packageName = tr("Batch %1").arg(QDateTime::currentDateTime().toString(QStringLiteral("dd/MM HH:mm")));
    beginBatch();
    for (const QString &token : tokens) {
        for (const QString &expanded : expandPattern(token)) {
            if (count >= 500)
                break;
            QVariantMap fields;
            fields.insert(QStringLiteral("url"), expanded);
            fields.insert(QStringLiteral("saveDir"), saveDir);
            fields.insert(QStringLiteral("source"), QStringLiteral("batch"));
            fields.insert(QStringLiteral("packageId"), packageId);
            fields.insert(QStringLiteral("packageName"), packageName);
            fields.insert(QStringLiteral("start"), start);
            if (connections > 0)
                fields.insert(QStringLiteral("connections"), connections);
            if (!addDownload(fields).isEmpty())
                ++count;
        }
    }
    endBatch();
    if (count > 0)
        notify(tr("Queued %n link(s)", "", count), QStringLiteral("success"));
    return count;
}

int Backend::addBatchItems(const QVariantList &items) {
    int count = 0;
    QString sharedPackageId;
    beginBatch();
    for (const QVariant &value : items) {
        const QVariantMap item = value.toMap();
        QVariantMap fields = item;
        if (!fields.contains(QStringLiteral("fileName")) && fields.contains(QStringLiteral("filename")))
            fields.insert(QStringLiteral("fileName"), fields.value(QStringLiteral("filename")));
        fields.remove(QStringLiteral("text"));
        fields.remove(QStringLiteral("kind"));
        fields.insert(QStringLiteral("source"), QStringLiteral("batch"));
        if (!fields.value(QStringLiteral("packageName")).toString().trimmed().isEmpty()) {
            if (sharedPackageId.isEmpty())
                sharedPackageId = QUuid::createUuid().toString(QUuid::WithoutBraces);
            if (fields.value(QStringLiteral("packageId")).toString().trimmed().isEmpty())
                fields.insert(QStringLiteral("packageId"), sharedPackageId);
        }
        if (!addDownload(fields).isEmpty())
            ++count;
    }
    endBatch();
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
    for (const QString &key : {QStringLiteral("subtitles"), QStringLiteral("audioTrack"),
                               QStringLiteral("playlist"), QStringLiteral("playlistNewOnly"),
                               QStringLiteral("playlistItems"), QStringLiteral("packageName"),
                               QStringLiteral("priority"), QStringLiteral("extractAfter"),
                               QStringLiteral("checksum"), QStringLiteral("pageUrl"),
                               QStringLiteral("incognito"), QStringLiteral("mirrors")}) {
        if (fields.contains(key))
            download.insert(key, fields.value(key));
    }
    if (fields.value(QStringLiteral("playlist")).toBool() && title.isEmpty() == false
        && download.value(QStringLiteral("packageName")).toString().isEmpty())
        download.insert(QStringLiteral("packageName"), cleanFileName(title));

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
    pauseDownloadImpl(id, false);
}

void Backend::pauseDownloadImpl(const QString &id, bool deferred) {
    Record *record = this->record(id);
    if (!record || m_removingIds.contains(id))
        return;
    if (record->status == QStringLiteral("queued")) {
        if (record->kind == QStringLiteral("torrent"))
            record->torrentPrevStatus = QStringLiteral("downloading");
        record->status = QStringLiteral("paused");
        if (record->kind == QStringLiteral("torrent"))
            persistTorrentRecord(*record, true);
        else
            saveRecord(*record, false);
        if (!deferred)
            refreshVisible();
        emitRow(id, {StatusRole, PausedRole});
        if (!deferred)
            emit countsChanged();
        return;
    }
    if (isActive(*record) || record->status == QStringLiteral("paused")) {
        if (record->kind == QStringLiteral("torrent")) {
            if (record->status == QStringLiteral("seeding"))
                record->torrentPrevStatus = QStringLiteral("seeding");
            else if (record->status == QStringLiteral("downloading") || record->status == QStringLiteral("probing"))
                record->torrentPrevStatus = QStringLiteral("downloading");
            if (m_torrentEngine && record->status != QStringLiteral("paused")) {
                QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, id] {
                    engine->pauseTorrent(id);
                }, Qt::QueuedConnection);
            }
        } else if (m_engine) {
            QMetaObject::invokeMethod(m_engine, [engine = m_engine, id] { engine->pause(id); }, Qt::QueuedConnection);
        }
        record->status = QStringLiteral("paused");
        record->speed = 0;
        record->activeConnections = 0;
        if (record->kind == QStringLiteral("torrent")) {
            record->torrentUploadRate = 0;
            persistTorrentRecord(*record, true);
        } else {
            saveRecord(*record, false);
        }
        if (!deferred)
            refreshVisible();
        emitRow(id, {StatusRole, SpeedRole, PausedRole, ActiveConnectionsRole, TorrentUploadRateRole});
        if (!deferred) {
            emit countsChanged();
            emit speedChanged();
            if (id == m_selected)
                updateDetail();
            updateSleepInhibitor();
            pumpQueue();
        }
    }
}

void Backend::resumeDownload(const QString &id) {
    resumeDownloadImpl(id, false);
}

void Backend::resumeDownloadImpl(const QString &id, bool deferred) {
    Record *record = this->record(id);
    if (!record || m_removingIds.contains(id))
        return;
    if (record->status == QStringLiteral("completed")) {
        if (!deferred)
            openFile(id);
        return;
    }
    if (record->status == QStringLiteral("downloading") || record->status == QStringLiteral("probing")
        || record->status == QStringLiteral("seeding"))
        return;
    if (record->kind == QStringLiteral("torrent")) {
        if (record->errorCode == QStringLiteral("path_conflict")
            && !record->torrentFiles.isEmpty()) {
            const QString mode = m_settings.value(QStringLiteral("duplicateAction"), QStringLiteral("ask")).toString();
            if (torrentRootCollides(record->saveDir, record->fileName, record->torrentFiles)) {
                if (mode == QStringLiteral("overwrite")) {
                    if (!canOverwriteTorrentRoot(record->saveDir, record->fileName,
                                                 record->torrentFiles, record->id)) {
                        const QString message = tr("That folder has other files. Choose another name or folder.");
                        record->error = message;
                        record->errorCode = QStringLiteral("path_conflict");
                        persistTorrentRecord(*record, true);
                        emitRow(id, {ErrorRole});
                        if (id == m_selected)
                            updateDetail();
                        notify(message, QStringLiteral("error"));
                        return;
                    }
                    removeTorrentManifestFiles(record->saveDir, record->torrentFiles, false);
                } else if (mode == QStringLiteral("rename")) {
                    const QString newRoot = uniqueTorrentRoot(record->saveDir, record->fileName, record->torrentFiles);
                    if (newRoot != record->fileName) {
                        record->torrentFiles = rewriteTorrentRoot(record->torrentFiles, record->fileName, newRoot);
                        ++record->torrentFilesVersion;
                        record->fileName = newRoot;
                        qint64 selectedSize = 0;
                        for (const QJsonValue &value : record->torrentFiles) {
                            const QJsonObject entry = value.toObject();
                            if (entry.value(QStringLiteral("selected")).toBool(true))
                                selectedSize += static_cast<qint64>(entry.value(QStringLiteral("size")).toDouble());
                        }
                        record->size = selectedSize;
                        refreshVisible();
                        emitRow(id, {FileNameRole, SizeRole, TorrentFilesRole});
                        if (id == m_selected)
                            updateDetail();
                    }
                } else {
                    const QString message = torrentErrorMessage(QStringLiteral("path_conflict"));
                    record->error = message;
                    record->errorCode = QStringLiteral("path_conflict");
                    persistTorrentRecord(*record, true);
                    emitRow(id, {ErrorRole});
                    if (id == m_selected)
                        updateDetail();
                    notify(message, QStringLiteral("error"));
                    return;
                }
            }
        }
        record->error.clear();
        record->errorCode.clear();
        record->retryCount = 0;
        if (record->torrentPrevStatus == QStringLiteral("seeding")
            || (record->status == QStringLiteral("paused") && record->torrentPayloadComplete)) {
            if (m_scheduleBlocked || m_queuePaused) {
                if (m_scheduleBlocked)
                    m_schedulePaused.insert(id);
                if (m_queuePaused)
                    m_queuePausedIds.insert(id);
                record->status = QStringLiteral("paused");
                record->torrentPrevStatus = QStringLiteral("seeding");
                persistTorrentRecord(*record, true);
                if (!deferred) {
                    refreshVisible();
                    emitRow(id, {StatusRole, ErrorRole, PausedRole});
                    emit countsChanged();
                    if (id == m_selected)
                        updateDetail();
                    updateSleepInhibitor();
                }
                return;
            }
            record->status = QStringLiteral("seeding");
            record->torrentPrevStatus.clear();
            persistTorrentRecord(*record, true);
            if (m_torrentEngine)
                dispatchTorrentStart(*record);
            if (!deferred)
                refreshVisible();
            emitRow(id, {StatusRole, ErrorRole, PausedRole});
            if (!deferred) {
                emit countsChanged();
                if (id == m_selected)
                    updateDetail();
                updateSleepInhibitor();
            }
            return;
        }
        record->status = QStringLiteral("queued");
        record->torrentPrevStatus = QStringLiteral("downloading");
        persistTorrentRecord(*record, true);
        if (!deferred)
            refreshVisible();
        emitRow(id, {StatusRole, ErrorRole, PausedRole});
        if (!deferred) {
            emit countsChanged();
            if (id == m_selected)
                updateDetail();
            pumpQueue();
        }
        return;
    }
    if (!record->resumable && !record->partPath.isEmpty()) {
        QFile::remove(record->partPath);
        record->segments = QJsonArray();
        record->received = 0;
    }
    record->status = QStringLiteral("queued");
    record->error.clear();
    record->errorCode.clear();
    record->retryCount = 0;
    saveRecord(*record, false);
    if (!deferred)
        refreshVisible();
    emitRow(id, {StatusRole, ErrorRole, PausedRole});
    if (!deferred) {
        emit countsChanged();
        pumpQueue();
    }
}

void Backend::toggleDownload(const QString &id) {
    const Record *record = this->record(id);
    if (!record || m_removingIds.contains(id))
        return;
    if (record->status == QStringLiteral("downloading") || record->status == QStringLiteral("probing")
        || record->status == QStringLiteral("seeding") || record->status == QStringLiteral("queued"))
        pauseDownload(id);
    else
        resumeDownload(id);
}

void Backend::removeDownload(const QString &id, bool removeFile) {
    Record *record = this->record(id);
    if (!record)
        return;
    if (record->kind == QStringLiteral("torrent")) {
        if (m_removingIds.contains(id))
            return;
        if (!TorrentEngine::available() || !m_torrentEngine) {
            confirmTorrentRemoval(id, removeFile);
            return;
        }
        m_removingIds.insert(id);
        m_removingDeleteFiles.insert(id, removeFile);
        emitRow(id, {RemovingRole});
        if (id == m_selected)
            updateDetail();
        QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, id] {
            engine->removeTorrent(id);
        }, Qt::QueuedConnection);
        return;
    }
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
    m_queuePausedIds.remove(removed);
    m_verifyingIds.remove(removed);
    m_liveSegments.remove(removed);
    deleteRecord(removed);
    if (m_selected == removed) {
        m_selected.clear();
        m_liveSegments.clear();
        m_liveSegmentsDirty = false;
        emit selectionChanged();
        updateDetail();
    }
    refreshVisible();
    emit countsChanged();
    updateSleepInhibitor();
    pumpQueue();
}

void Backend::restartDownload(const QString &id) {
    Record *record = this->record(id);
    if (!record || m_removingIds.contains(id))
        return;
    if (record->kind == QStringLiteral("torrent")) {
        discardTorrentAndRestart(id);
        return;
    }
    if (m_engine)
        QMetaObject::invokeMethod(m_engine, [engine = m_engine, id] { engine->cancel(id, false); }, Qt::QueuedConnection);
    if (!record->partPath.isEmpty())
        QFile::remove(record->partPath);
    record->segments = QJsonArray();
    record->received = 0;
    record->size = -1;
    record->error.clear();
    record->errorCode.clear();
    record->retryCount = 0;
    record->checksumActual.clear();
    if (!record->checksumExpected.isEmpty())
        record->checksumStatus = QStringLiteral("pending");
    record->speed = 0;
    record->status = QStringLiteral("queued");
    record->finishedAt = 0;
    record->extracted = false;
    record->archived = false;
    saveRecord(*record, false);
    refreshVisible();
    emitRow(id, {StatusRole, ErrorRole, ReceivedRole, ProgressRole, SpeedRole, FinishedRole,
                 ChecksumStatusRole, ArchivedRole, ExtractedRole});
    emit countsChanged();
    if (id == m_selected)
        updateDetail();
    pumpQueue();
}

void Backend::setDownloadConnections(const QString &id, int connections) {
    Record *record = this->record(id);
    if (!record || m_removingIds.contains(id))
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
    if (!record || m_removingIds.contains(id))
        return;
    const qint64 clamped = qMax<qint64>(0, bytesPerSecond);
    if (record->speedLimit == clamped)
        return;
    record->speedLimit = clamped;
    if (record->kind == QStringLiteral("torrent"))
        persistTorrentRecord(*record, true);
    else
        saveRecord(*record, false);
    if (id == m_selected)
        updateDetail();
    if (record->kind == QStringLiteral("torrent")) {
        if (m_torrentEngine) {
            QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, id, clamped] {
                engine->setSpeedLimit(id, clamped);
            }, Qt::QueuedConnection);
        }
    } else if (m_engine) {
        QMetaObject::invokeMethod(m_engine, [engine = m_engine, id, clamped] {
            engine->setSpeedLimit(id, clamped);
        }, Qt::QueuedConnection);
    }
}

QString Backend::hostForRule(const QString &url) const {
    return QUrl(url.trimmed()).host().toLower();
}

QVariantMap Backend::siteRuleFor(const QString &url) const {
    const QString host = hostForRule(url);
    if (host.isEmpty())
        return {};
    const QString rules = m_settings.value(QStringLiteral("siteRules")).toString();
    if (!m_siteRulesCacheReady || m_siteRulesSource != rules) {
        m_siteRulesSource = rules;
        m_siteRulesCache.clear();
        m_siteRulesCacheReady = true;
        if (!rules.trimmed().isEmpty()) {
            const QRegularExpression splitter(QStringLiteral("[\\s,;|]+"));
            for (const QString &rawLine : rules.split('\n')) {
                QString line = rawLine.trimmed();
                if (line.isEmpty() || line.startsWith('#'))
                    continue;
                const int comment = line.indexOf('#');
                if (comment >= 0)
                    line = line.left(comment).trimmed();
                if (line.isEmpty())
                    continue;
                const QStringList tokens = line.split(splitter, Qt::SkipEmptyParts);
                if (tokens.isEmpty())
                    continue;
                SiteRule entry;
                entry.host = tokens.first().toLower();
                if (entry.host.startsWith(QStringLiteral("*.")))
                    entry.host.remove(0, 2);
                int positional = 0;
                for (int i = 1; i < tokens.size(); ++i) {
                    const QString token = tokens.at(i);
                    if (token.contains('=')) {
                        const QString key = token.section('=', 0, 0).trimmed().toLower();
                        const QString value = token.section('=', 1).trimmed();
                        if (key == QStringLiteral("connections") || key == QStringLiteral("conns"))
                            entry.values.insert(QStringLiteral("connections"), qBound(1, value.toInt(), 16));
                        else if (key == QStringLiteral("speed") || key == QStringLiteral("limit")
                                 || key == QStringLiteral("speedlimit"))
                            entry.values.insert(QStringLiteral("speedLimit"), qMax<qint64>(0, value.toLongLong()) * 1024);
                        else if (key == QStringLiteral("max") || key == QStringLiteral("maxconcurrent"))
                            entry.values.insert(QStringLiteral("maxConcurrent"), qMax(1, value.toInt()));
                    } else {
                        const int value = token.toInt();
                        if (value <= 0)
                            continue;
                        if (positional == 0)
                            entry.values.insert(QStringLiteral("connections"), qBound(1, value, 16));
                        else if (positional == 1)
                            entry.values.insert(QStringLiteral("speedLimit"), qMax<qint64>(0, value) * 1024);
                        else if (positional == 2)
                            entry.values.insert(QStringLiteral("maxConcurrent"), qMax(1, value));
                        ++positional;
                    }
                }
                m_siteRulesCache.append(entry);
            }
        }
    }
    if (m_siteRulesCache.isEmpty())
        return {};
    for (const SiteRule &rule : m_siteRulesCache) {
        if (host == rule.host || host.endsWith(QStringLiteral(".") + rule.host))
            return rule.values;
    }
    return {};
}

void Backend::applyNetworkProxy() {
    if (!m_net)
        return;
    const QString mode = m_settings.value(QStringLiteral("proxyMode"), QStringLiteral("system")).toString();
    QNetworkProxy proxy;
    if (mode == QStringLiteral("none")) {
        proxy.setType(QNetworkProxy::NoProxy);
    } else if (mode == QStringLiteral("custom")) {
        const QUrl parsed(m_settings.value(QStringLiteral("proxyUrl")).toString().trimmed());
        if (parsed.isValid() && !parsed.host().isEmpty()) {
            const QString scheme = parsed.scheme().toLower();
            proxy.setType(scheme.startsWith(QStringLiteral("socks"))
                              ? QNetworkProxy::Socks5Proxy
                              : QNetworkProxy::HttpProxy);
            proxy.setHostName(parsed.host());
            proxy.setPort(parsed.port(scheme.startsWith(QStringLiteral("socks")) ? 1080 : 8080));
            if (!parsed.userName().isEmpty())
                proxy.setUser(parsed.userName());
            if (!parsed.password().isEmpty())
                proxy.setPassword(parsed.password());
        } else {
            proxy.setType(QNetworkProxy::DefaultProxy);
        }
    } else {
        proxy.setType(QNetworkProxy::DefaultProxy);
    }
    m_net->setProxy(proxy);
    if (m_torrentEngine) {
        const QVariantMap torrentProxy = torrentProxyConfig();
        QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, torrentProxy] {
            engine->setProxy(torrentProxy);
        }, Qt::QueuedConnection);
    }
}

void Backend::applyEffectiveLimit() {
    if (!m_engine)
        return;
    qint64 limit = m_settings.value(QStringLiteral("globalSpeedLimit"), 0).toLongLong();
    if (m_settings.value(QStringLiteral("caronaMode"), false).toBool())
        limit = m_settings.value(QStringLiteral("caronaLimit"), 200 * 1024).toLongLong();
    QMetaObject::invokeMethod(m_engine, [engine = m_engine, limit] { engine->setGlobalSpeedLimit(limit); },
                              Qt::QueuedConnection);
    if (m_torrentEngine) {
        QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, limit] {
            engine->setGlobalDownloadLimit(limit);
        }, Qt::QueuedConnection);
    }
}

void Backend::updateSleepInhibitor() {
    const bool want = m_settings.value(QStringLiteral("inhibitSleep"), true).toBool() && activeCount() > 0;
    if (!want) {
        if (m_inhibitRequested && !m_inhibitPending) {
            m_inhibitFd = QDBusUnixFileDescriptor();
            m_inhibitRequested = false;
        }
        return;
    }
    if (m_inhibitRequested || m_inhibitPending)
        return;
    if (!QDBusConnection::systemBus().isConnected())
        return;
    m_inhibitRequested = true;
    m_inhibitPending = true;
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.login1"), QStringLiteral("/org/freedesktop/login1"),
        QStringLiteral("org.freedesktop.login1.Manager"), QStringLiteral("Inhibit"));
    msg << QStringLiteral("sleep:idle") << QStringLiteral("Cascade")
        << tr("Active downloads") << QStringLiteral("block");
    QDBusPendingCall call = QDBusConnection::systemBus().asyncCall(msg, 1500);
    auto *watcher = new QDBusPendingCallWatcher(call, this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        const QDBusMessage reply = watcher->reply();
        watcher->deleteLater();
        m_inhibitPending = false;
        if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
            m_inhibitFd = qvariant_cast<QDBusUnixFileDescriptor>(reply.arguments().constFirst());
            m_inhibitRequested = m_inhibitFd.isValid();
        } else {
            m_inhibitRequested = false;
        }
        const bool stillWanted = m_settings.value(QStringLiteral("inhibitSleep"), true).toBool()
                                 && activeCount() > 0;
        if (!stillWanted && m_inhibitRequested) {
            m_inhibitFd = QDBusUnixFileDescriptor();
            m_inhibitRequested = false;
        }
    });
}

void Backend::runPostActions() {
    const QString action = m_settings.value(QStringLiteral("postAction"), QStringLiteral("none")).toString();
    if (action.isEmpty() || action == QStringLiteral("none") || !m_postActionArmed)
        return;
    if (m_postActionRunning || activeCount() > 0 || queuedCount() > 0
        || pausedCount() > 0 || failedCount() > 0
        || !m_verifyingIds.isEmpty() || !m_extractingIds.isEmpty())
        return;
    m_postActionRunning = true;
    m_postActionArmed = false;
    if (action == QStringLiteral("suspend") || action == QStringLiteral("poweroff")) {
        if (QDBusConnection::systemBus().isConnected()) {
            QDBusMessage msg = QDBusMessage::createMethodCall(
                QStringLiteral("org.freedesktop.login1"), QStringLiteral("/org/freedesktop/login1"),
                QStringLiteral("org.freedesktop.login1.Manager"),
                action == QStringLiteral("suspend") ? QStringLiteral("Suspend") : QStringLiteral("PowerOff"));
            msg << false;
            QDBusConnection::systemBus().asyncCall(msg);
            notify(action == QStringLiteral("suspend") ? tr("Suspending the system…")
                                                       : tr("Powering off the system…"),
                   QStringLiteral("info"));
        } else {
            notify(tr("Power management is not available."), QStringLiteral("error"));
        }
        m_postActionRunning = false;
        return;
    }
    if (action == QStringLiteral("command")) {
        const QString command = m_settings.value(QStringLiteral("postCommand")).toString().trimmed();
        if (command.isEmpty()) {
            m_postActionRunning = false;
            return;
        }
        const QStringList parts = QProcess::splitCommand(command);
        if (parts.isEmpty()) {
            m_postActionRunning = false;
            return;
        }
        auto *process = new QProcess(this);
        connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
                [this, process](int code, QProcess::ExitStatus status) {
                    if (code != 0 || status != QProcess::NormalExit)
                        notify(tr("Post-download command failed (exit %1).").arg(code), QStringLiteral("error"));
                    process->deleteLater();
                    m_postActionRunning = false;
                    runPostActions();
                });
        connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError) {
            notify(tr("Post-download command could not start."), QStringLiteral("error"));
            process->deleteLater();
            m_postActionRunning = false;
            runPostActions();
        });
        process->setProgram(parts.first());
        process->setArguments(parts.mid(1));
        process->start();
        return;
    }
    m_postActionRunning = false;
}

void Backend::verifyFileAsync(const QString &id, const QString &path, const QString &algo, const QString &expected) {
    Record *record = this->record(id);
    if (!record)
        return;
    if (algo.isEmpty() || expected.isEmpty()) {
        notify(tr("No checksum was provided for this download."), QStringLiteral("info"));
        return;
    }
    if (m_verifyingIds.contains(id))
        return;
    m_verifyingIds.insert(id);
    record->checksumStatus = QStringLiteral("pending");
    record->checksumActual.clear();
    saveRecord(*record, false);
    emitRow(id, {ChecksumStatusRole});
    if (id == m_selected)
        updateDetail();
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, id, expected, path, algo] {
        const QString actual = watcher->result();
        watcher->deleteLater();
        m_verifyingIds.remove(id);
        Record *rec = this->record(id);
        if (!rec) {
            runPostActions();
            return;
        }
        const QString currentPath = QDir(rec->saveDir).filePath(rec->fileName);
        if (rec->status != QStringLiteral("completed")
            || rec->checksumExpected.compare(expected, Qt::CaseInsensitive) != 0
            || currentPath != path) {
            runPostActions();
            return;
        }
        rec->checksumActual = actual;
        if (actual.isEmpty())
            rec->checksumStatus = QStringLiteral("error");
        else
            rec->checksumStatus = actual.compare(expected, Qt::CaseInsensitive) == 0
                                      ? QStringLiteral("ok")
                                      : QStringLiteral("mismatch");
        saveRecord(*rec, false);
        emitRow(id, {ChecksumStatusRole});
        if (id == m_selected)
            updateDetail();
        if (rec->checksumStatus == QStringLiteral("ok")) {
            notify(tr("Checksum verified for %1").arg(rec->fileName), QStringLiteral("success"));
            const bool shouldExtract = rec->extractAfter
                || (m_settings.value(QStringLiteral("extractAfterDownload"), false).toBool()
                    && Extractor::isSupportedArchive(path));
            if (shouldExtract && Extractor::isSupportedArchive(path))
                extractDownload(id);
        } else if (rec->checksumStatus == QStringLiteral("mismatch")) {
            notify(tr("Checksum mismatch for %1").arg(rec->fileName), QStringLiteral("error"));
            m_postActionArmed = false;
        } else {
            notify(tr("Could not verify the checksum of %1").arg(rec->fileName), QStringLiteral("error"));
            m_postActionArmed = false;
        }
        runPostActions();
        Q_UNUSED(algo);
    });
    watcher->setFuture(QtConcurrent::run(computeFileChecksum, algo, path));
}

void Backend::scheduleRetry(const QString &id, const QString &errorCode) {
    if (!m_settings.value(QStringLiteral("autoRetry"), true).toBool())
        return;
    static const QSet<QString> transient{QStringLiteral("network"), QStringLiteral("server_busy"),
                                         QStringLiteral("rate_limited"), QStringLiteral("timeout")};
    if (!transient.contains(errorCode))
        return;
    Record *record = this->record(id);
    if (!record || record->status != QStringLiteral("failed"))
        return;
    if (record->retryCount >= 3)
        return;
    ++record->retryCount;
    saveRecord(*record, false);
    const int baseMs = errorCode == QStringLiteral("rate_limited") ? 10000 : 4000;
    const int delay = qMin(60000, baseMs * record->retryCount);
    QTimer::singleShot(delay, this, [this, id, errorCode] {
        if (!m_settings.value(QStringLiteral("autoRetry"), true).toBool())
            return;
        Record *rec = this->record(id);
        if (!rec || rec->status != QStringLiteral("failed"))
            return;
        if (!rec->errorCode.isEmpty() && rec->errorCode != errorCode)
            return;
        rec->status = QStringLiteral("queued");
        rec->error.clear();
        rec->errorCode.clear();
        saveRecord(*rec, false);
        refreshVisible();
        emitRow(id, {StatusRole, ErrorRole, PausedRole});
        emit countsChanged();
        if (id == m_selected)
            updateDetail();
        pumpQueue();
    });
}

bool Backend::extractArchive(const QString &archivePath, const QString &destination, QString *error) {
    return Extractor::extractToDirectory(archivePath, destination, {}, error);
}

void Backend::extractDownload(const QString &id) {
    Record *record = this->record(id);
    if (!record) {
        notify(tr("Download not found."), QStringLiteral("error"));
        return;
    }
    if (m_removingIds.contains(id))
        return;
    const QString archivePath = QDir(record->saveDir).filePath(record->fileName);
    if (record->status != QStringLiteral("completed") || !QFileInfo::exists(archivePath)) {
        notify(tr("The downloaded file is not available."), QStringLiteral("error"));
        return;
    }
    if (!Extractor::isSupportedArchive(archivePath)) {
        notify(tr("This file type cannot be extracted."), QStringLiteral("info"));
        return;
    }
    if (m_extractingIds.contains(id)) {
        notify(tr("Already extracting %1…").arg(record->fileName), QStringLiteral("info"));
        return;
    }
    QString base = QFileInfo(archivePath).fileName();
    static const QStringList suffixes{QStringLiteral("tar.gz"), QStringLiteral("tar.xz"), QStringLiteral("tar.bz2"),
                                      QStringLiteral("tar.zst"), QStringLiteral("tgz"), QStringLiteral("tbz2"),
                                      QStringLiteral("txz"), QStringLiteral("zip"), QStringLiteral("7z"),
                                      QStringLiteral("rar"), QStringLiteral("tar"), QStringLiteral("gz"),
                                      QStringLiteral("xz"), QStringLiteral("bz2"), QStringLiteral("zst")};
    for (const QString &suffix : suffixes) {
        if (base.endsWith(QStringLiteral(".") + suffix, Qt::CaseInsensitive)) {
            base.chop(suffix.size() + 1);
            break;
        }
    }
    if (base.isEmpty())
        base = QStringLiteral("extracted");
    QString destination = QDir(record->saveDir).filePath(base);
    int n = 2;
    while (QFileInfo::exists(destination)) {
        destination = QDir(record->saveDir).filePath(QStringLiteral("%1 (%2)").arg(base).arg(n++));
    }
    notify(tr("Extracting %1…").arg(record->fileName), QStringLiteral("info"));
    m_extractingIds.insert(id);
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, id, archivePath, destination] {
        const QString error = watcher->result();
        watcher->deleteLater();
        m_extractingIds.remove(id);
        Record *rec = this->record(id);
        if (rec && rec->status == QStringLiteral("completed")
            && QDir(rec->saveDir).filePath(rec->fileName) == archivePath) {
            if (error.isEmpty()) {
                rec->extracted = true;
                saveRecord(*rec, false);
                emitRow(id, {ExtractedRole});
                if (id == m_selected)
                    updateDetail();
                notify(tr("Extracted to %1").arg(destination), QStringLiteral("success"));
            } else {
                notify(tr("Could not extract: %1").arg(error), QStringLiteral("error"));
            }
        }
        runPostActions();
    });
    watcher->setFuture(QtConcurrent::run([archivePath, destination]() -> QString {
        QString error;
        if (!Extractor::extractToDirectory(archivePath, destination, {}, &error))
            return error.isEmpty() ? QStringLiteral("Extraction failed.") : error;
        return {};
    }));
}

void Backend::verifyDownload(const QString &id) {
    const Record *record = this->record(id);
    if (!record || m_removingIds.contains(id))
        return;
    if (record->status != QStringLiteral("completed")) {
        notify(tr("Wait until the download finishes to verify its checksum."), QStringLiteral("info"));
        return;
    }
    const QString path = QDir(record->saveDir).filePath(record->fileName);
    if (!QFileInfo::exists(path)) {
        notify(tr("The file is no longer there."), QStringLiteral("error"));
        return;
    }
    if (record->checksumExpected.isEmpty() || record->checksumAlgo.isEmpty()) {
        notify(tr("No checksum was provided for this download."), QStringLiteral("info"));
        return;
    }
    const QString idCopy = id;
    const QString algo = record->checksumAlgo;
    const QString expected = record->checksumExpected;
    verifyFileAsync(idCopy, path, algo, expected);
}

void Backend::refreshDownloadUrl(const QString &id, const QString &url, const QString &cookies) {
    Record *record = this->record(id);
    if (!record || m_removingIds.contains(id))
        return;
    const QUrl parsed(url.trimmed());
    if (!parsed.isValid() || parsed.scheme().isEmpty()
        || !(parsed.scheme() == QStringLiteral("http") || parsed.scheme() == QStringLiteral("https")
             || parsed.scheme() == QStringLiteral("ftp") || parsed.scheme() == QStringLiteral("ftps"))) {
        notify(tr("That is not a downloadable link."), QStringLiteral("error"));
        return;
    }
    if (!cookies.trimmed().isEmpty())
        record->cookies = cookies.trimmed();
    record->url = parsed.toString();
    record->finalUrl.clear();
    record->error.clear();
    record->errorCode.clear();
    record->retryCount = 0;
    record->status = QStringLiteral("queued");
    saveRecord(*record, false);
    refreshVisible();
    emitRow(id, {StatusRole, ErrorRole, UrlRole, PausedRole});
    emit countsChanged();
    if (id == m_selected)
        updateDetail();
    notify(tr("Link updated; resuming %1").arg(record->fileName), QStringLiteral("info"));
    pumpQueue();
}

void Backend::refreshCookies(const QString &id, const QString &cookies, const QString &finalUrlCookies) {
    Record *record = this->record(id);
    if (!record || m_removingIds.contains(id))
        return;
    if (!cookies.trimmed().isEmpty())
        record->cookies = cookies.trimmed();
    if (!finalUrlCookies.trimmed().isEmpty())
        record->finalUrlCookies = finalUrlCookies.trimmed();
    if (record->status == QStringLiteral("failed")
        && (record->errorCode == QStringLiteral("auth_expired") || record->errorCode.isEmpty())) {
        record->status = QStringLiteral("queued");
        record->error.clear();
        record->errorCode.clear();
        record->retryCount = 0;
        saveRecord(*record, false);
        refreshVisible();
        emitRow(id, {StatusRole, ErrorRole, PausedRole});
        emit countsChanged();
        if (id == m_selected)
            updateDetail();
        pumpQueue();
    } else {
        saveRecord(*record, false);
    }
}

void Backend::redownloadDownload(const QString &id) {
    Record *record = this->record(id);
    if (!record || m_removingIds.contains(id))
        return;
    if (isActive(*record))
        return;
    record->status = QStringLiteral("queued");
    record->received = 0;
    record->size = -1;
    record->segments = QJsonArray();
    record->partPath.clear();
    record->finishedAt = 0;
    record->error.clear();
    record->errorCode.clear();
    record->speed = 0;
    record->activeConnections = 0;
    record->extracted = false;
    record->archived = false;
    record->retryCount = 0;
    if (!record->checksumExpected.isEmpty())
        record->checksumStatus = QStringLiteral("pending");
    record->checksumActual.clear();
    saveRecord(*record, false);
    refreshVisible();
    emitRow(id, {StatusRole, ErrorRole, ReceivedRole, ProgressRole, SpeedRole, FinishedRole,
                 ChecksumStatusRole, ArchivedRole, ExtractedRole, PausedRole});
    emit countsChanged();
    if (id == m_selected)
        updateDetail();
    pumpQueue();
}

void Backend::setDownloadExtractAfter(const QString &id, bool enabled) {
    Record *record = this->record(id);
    if (!record || m_removingIds.contains(id) || record->extractAfter == enabled)
        return;
    record->extractAfter = enabled;
    saveRecord(*record, false);
    if (id == m_selected)
        updateDetail();
}

void Backend::setDownloadPriority(const QString &id, int priority) {
    Record *record = this->record(id);
    if (!record || m_removingIds.contains(id))
        return;
    const int clamped = qBound(0, priority, 2);
    if (record->priority == clamped)
        return;
    record->priority = clamped;
    saveRecord(*record, false);
    emitRow(id, {PriorityRole});
    if (id == m_selected)
        updateDetail();
    pumpQueue();
}

void Backend::moveDownload(const QString &id, int delta) {
    Record *record = this->record(id);
    if (!record || m_removingIds.contains(id) || delta == 0)
        return;
    QList<QString> ids;
    ids.reserve(m_order.size());
    for (const QString &entry : m_order)
        if (this->record(entry))
            ids << entry;
    // Reorder in the same top-to-bottom order the list uses (newest/largest
    // position first) so Move up/down is never inverted relative to the view.
    std::stable_sort(ids.begin(), ids.end(), [this](const QString &a, const QString &b) {
        const Record *ra = this->record(a);
        const Record *rb = this->record(b);
        if (!ra || !rb)
            return false;
        if (ra->position != rb->position)
            return ra->position > rb->position;
        return ra->addedAt > rb->addedAt;
    });
    const int from = ids.indexOf(id);
    if (from < 0)
        return;
    const int to = qBound(0, from + delta, ids.size() - 1);
    if (to == from)
        return;
    ids.move(from, to);
    beginDbTransaction();
    for (int i = 0; i < ids.size(); ++i) {
        Record *rec = this->record(ids.at(i));
        const int position = ids.size() - 1 - i;
        if (!rec || rec->position == position)
            continue;
        rec->position = position;
        saveRecord(*rec, false);
    }
    m_nextPosition = qMax(m_nextPosition, ids.size());
    endDbTransaction();
    // Show the updated list order immediately (top item has largest position).
    m_sortKey = QStringLiteral("position");
    m_sortDescending = true;
    refreshVisible();
    emit filterChanged();
    pumpQueue();
    if (id == m_selected)
        updateDetail();
}

void Backend::pauseQueue() {
    if (m_queuePaused)
        return;
    m_queuePaused = true;
    const QList<QString> ids = m_order;
    beginDbTransaction();
    for (const QString &id : ids) {
        Record *rec = this->record(id);
        if (!rec || rec->archived)
            continue;
        if (isActive(*rec) || rec->status == QStringLiteral("queued")) {
            if (rec->kind == QStringLiteral("torrent")) {
                rec->torrentPrevStatus = rec->status == QStringLiteral("seeding")
                                             ? QStringLiteral("seeding")
                                             : QStringLiteral("downloading");
                if (rec->status != QStringLiteral("queued") && m_torrentEngine) {
                    QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, id] {
                        engine->pauseTorrent(id);
                    }, Qt::QueuedConnection);
                }
            } else if (isActive(*rec) && m_engine) {
                QMetaObject::invokeMethod(m_engine, [engine = m_engine, id] { engine->pause(id); },
                                          Qt::QueuedConnection);
            }
            rec->status = QStringLiteral("paused");
            rec->speed = 0;
            rec->activeConnections = 0;
            if (rec->kind == QStringLiteral("torrent")) {
                rec->torrentUploadRate = 0;
                persistTorrentRecord(*rec, true);
            } else {
                saveRecord(*rec, false);
            }
            m_queuePausedIds.insert(id);
            emitRow(id, {StatusRole, SpeedRole, PausedRole, ActiveConnectionsRole, TorrentUploadRateRole});
        }
    }
    endDbTransaction();
    refreshVisible();
    emit countsChanged();
    emit queueChanged();
    updateSleepInhibitor();
    if (m_selected.isEmpty() == false)
        updateDetail();
}

void Backend::resumeQueue() {
    if (!m_queuePaused)
        return;
    m_queuePaused = false;
    const QList<QString> ids = m_queuePausedIds.values();
    m_queuePausedIds.clear();
    QList<QString> restoreSeeding;
    beginDbTransaction();
    for (const QString &id : ids) {
        Record *rec = this->record(id);
        if (rec && rec->status == QStringLiteral("paused")) {
            rec->error.clear();
            if (rec->kind == QStringLiteral("torrent")
                && rec->torrentPrevStatus == QStringLiteral("seeding")) {
                if (m_scheduleBlocked || m_queuePaused) {
                    if (m_scheduleBlocked)
                        m_schedulePaused.insert(id);
                    if (m_queuePaused)
                        m_queuePausedIds.insert(id);
                    continue;
                }
                rec->status = QStringLiteral("seeding");
                rec->torrentPrevStatus.clear();
                persistTorrentRecord(*rec, true);
                emitRow(id, {StatusRole, ErrorRole, PausedRole});
                restoreSeeding << id;
            } else {
                if (rec->kind == QStringLiteral("torrent"))
                    rec->torrentPrevStatus = QStringLiteral("downloading");
                rec->status = QStringLiteral("queued");
                if (rec->kind == QStringLiteral("torrent"))
                    persistTorrentRecord(*rec, true);
                else
                    saveRecord(*rec, false);
                emitRow(id, {StatusRole, ErrorRole, PausedRole});
            }
        }
    }
    endDbTransaction();
    refreshVisible();
    emit countsChanged();
    emit queueChanged();
    for (const QString &id : restoreSeeding) {
        Record *rec = this->record(id);
        if (rec && m_torrentEngine)
            dispatchTorrentStart(*rec);
    }
    if (!m_selected.isEmpty())
        updateDetail();
    pumpQueue();
}

void Backend::setSort(const QString &key, bool descending) {
    static const QStringList valid{QStringLiteral("added"), QStringLiteral("name"), QStringLiteral("size"),
                                   QStringLiteral("status"), QStringLiteral("host"), QStringLiteral("category"),
                                   QStringLiteral("progress"), QStringLiteral("speed"), QStringLiteral("position")};
    const QString nextKey = valid.contains(key) ? key : QStringLiteral("added");
    if (m_sortKey == nextKey && m_sortDescending == descending)
        return;
    m_sortKey = nextKey;
    m_sortDescending = descending;
    refreshVisible();
    emit filterChanged();
}

QString Backend::exportQueue(const QString &pathArg) {
    QString path = pathArg;
    if (path == QStringLiteral("-"))
        return {};
    if (path.isEmpty()) {
        path = QFileDialog::getSaveFileName(nullptr, tr("Export download queue"),
                                            QDir(downloadDir()).filePath(QStringLiteral("cascade-queue.json")),
                                            tr("Cascade queue (*.json)"));
        if (path.isEmpty())
            return {};
    }
    QVariantList items;
    for (const QString &id : m_order) {
        const Record *r = this->record(id);
        if (!r || r->archived)
            continue;
        QVariantMap item;
        item.insert(QStringLiteral("url"), r->url);
        if (!r->finalUrl.isEmpty())
            item.insert(QStringLiteral("finalUrl"), r->finalUrl);
        item.insert(QStringLiteral("fileName"), r->fileName);
        item.insert(QStringLiteral("saveDir"), r->saveDir);
        item.insert(QStringLiteral("category"), r->category);
        item.insert(QStringLiteral("kind"), r->kind);
        item.insert(QStringLiteral("connections"), r->connections);
        item.insert(QStringLiteral("speedLimit"), static_cast<double>(r->speedLimit));
        item.insert(QStringLiteral("priority"), r->priority);
        item.insert(QStringLiteral("packageName"), r->packageName);
        item.insert(QStringLiteral("mirrors"), QJsonArray::fromStringList(r->mirrors));
        if (!r->checksumAlgo.isEmpty())
            item.insert(QStringLiteral("checksum"), r->checksumAlgo + QStringLiteral(":") + r->checksumExpected);
        item.insert(QStringLiteral("audioOnly"), r->audioOnly);
        item.insert(QStringLiteral("formatId"), r->videoFormat);
        item.insert(QStringLiteral("subtitles"), r->subtitles);
        item.insert(QStringLiteral("playlist"), r->playlist);
        item.insert(QStringLiteral("playlistNewOnly"), r->playlistNewOnly);
        item.insert(QStringLiteral("playlistItems"), r->playlistItems);
        item.insert(QStringLiteral("extractAfter"), r->extractAfter);
        if (!r->archiveId.isEmpty())
            item.insert(QStringLiteral("archiveId"), r->archiveId);
        items << item;
    }
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("cascade-queue"));
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("exportedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    root.insert(QStringLiteral("items"), QJsonArray::fromVariantList(items));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        notify(tr("Could not export the queue."), QStringLiteral("error"));
        return {};
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        notify(tr("Could not write the queue file."), QStringLiteral("error"));
        return {};
    }
    notify(tr("Queue exported to %1").arg(path), QStringLiteral("success"));
    return path;
}

int Backend::importQueue(const QString &pathArg) {
    QString path = pathArg;
    if (path.isEmpty()) {
        path = QFileDialog::getOpenFileName(nullptr, tr("Import download queue"),
                                            downloadDir(), tr("Cascade queue (*.json)"));
        if (path.isEmpty())
            return 0;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        notify(tr("Could not open the queue file."), QStringLiteral("error"));
        return 0;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        notify(tr("That is not a valid Cascade queue file."), QStringLiteral("error"));
        return 0;
    }
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("format")).toString() != QStringLiteral("cascade-queue")) {
        notify(tr("That is not a valid Cascade queue file."), QStringLiteral("error"));
        return 0;
    }
    int count = 0;
    beginBatch();
    for (const QJsonValue &value : root.value(QStringLiteral("items")).toArray()) {
        const QVariantMap item = value.toObject().toVariantMap();
        if (item.value(QStringLiteral("url")).toString().trimmed().isEmpty())
            continue;
        QVariantMap fields = item;
        fields.insert(QStringLiteral("source"), QStringLiteral("import"));
        if (fields.contains(QStringLiteral("videoFormat")) && !fields.contains(QStringLiteral("formatId")))
            fields.insert(QStringLiteral("formatId"), fields.value(QStringLiteral("videoFormat")));
        fields.remove(QStringLiteral("videoFormat"));
        fields.remove(QStringLiteral("cookies"));
        fields.remove(QStringLiteral("headers"));
        fields.remove(QStringLiteral("finalUrlCookies"));
        if (!addDownload(fields).isEmpty())
            ++count;
    }
    endBatch();
    if (count > 0)
        notify(tr("Imported %n download(s)", "", count), QStringLiteral("success"));
    return count;
}

void Backend::purgeHistory() {
    const QList<QString> ids = m_order;
    beginDbTransaction();
    for (const QString &id : ids) {
        Record *rec = this->record(id);
        if (rec && rec->archived) {
            const QString removed = rec->id;
            if (rec->kind == QStringLiteral("torrent"))
                removeTorrentPrivateFiles(removed, rec->torrentPath);
            m_torrentSources.remove(removed);
            m_torrentFileProgress.remove(removed);
            m_removingIds.remove(removed);
            m_removingDeleteFiles.remove(removed);
            m_records.remove(removed);
            m_order.removeOne(removed);
            deleteRecord(removed);
            if (m_selected == removed) {
                m_selected.clear();
                emit selectionChanged();
                updateDetail();
            }
        }
    }
    endDbTransaction();
    refreshVisible();
    emit countsChanged();
}

void Backend::setCaronaMode(bool enabled) {
    setSetting(QStringLiteral("caronaMode"), enabled);
    notify(enabled ? tr("Lane mode enabled") : tr("Lane mode disabled"), QStringLiteral("info"));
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
    QString target = record->saveDir;
    if (record->kind == QStringLiteral("torrent") && !record->fileName.isEmpty()) {
        const QString root = QDir(record->saveDir).filePath(record->fileName);
        if (QFileInfo::exists(root))
            target = root;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(target));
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
    m_liveSegments.clear();
    m_liveSegmentsDirty = false;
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
    if (key == QStringLiteral("torrentListenPort")) {
        bool ok = false;
        const int port = value.toInt(&ok);
        if (!ok || !(port == 0 || (port >= 1024 && port <= 65535))) {
            const QString message = tr("Use a port between 1024 and 65535, or 0 for automatic.");
            emit settingsChanged();
            notify(message, QStringLiteral("error"));
            emit torrentPortChangeFailed(message);
            return;
        }
        if (port == m_settings.value(QStringLiteral("torrentListenPort"), 0).toInt()) {
            emit settingsChanged();
            return;
        }
        if (m_torrentEngine && torrentsAvailable()) {
            m_torrentPortRequest += 1;
            m_pendingListenPort = port;
            const int requestId = m_torrentPortRequest;
            QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, port, requestId] {
                engine->changeListenPort(port, requestId);
            }, Qt::QueuedConnection);
            return;
        }
        m_settings.insert(key, port);
        saveSettings();
        emit settingsChanged();
        return;
    }
    if (key == QStringLiteral("torrentSeedMode")) {
        const QString mode = value.toString();
        if (mode != QStringLiteral("off") && mode != QStringLiteral("ratio") && mode != QStringLiteral("time")
            && mode != QStringLiteral("manual")) {
            emit settingsChanged();
            return;
        }
    } else if (key == QStringLiteral("torrentSeedRatio")) {
        bool ok = false;
        const double ratio = value.toDouble(&ok);
        if (!ok || !std::isfinite(ratio) || ratio <= 0.0) {
            const QString message = tr("Enter a ratio greater than 0.");
            emit settingsChanged();
            notify(message, QStringLiteral("error"));
            return;
        }
        m_settings.insert(key, ratio);
        saveSettings();
        emit settingsChanged();
        if (m_torrentEngine) {
            const QString mode = m_settings.value(QStringLiteral("torrentSeedMode"), QStringLiteral("off")).toString();
            const double currentRatio = m_settings.value(QStringLiteral("torrentSeedRatio"), 1.0).toDouble();
            const int minutes = m_settings.value(QStringLiteral("torrentSeedMinutes"), 60).toInt();
            QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, mode, currentRatio, minutes] {
                engine->setSeedPolicy(mode, currentRatio, minutes);
            }, Qt::QueuedConnection);
        }
        return;
    } else if (key == QStringLiteral("torrentSeedMinutes")) {
        bool ok = false;
        const double minutesValue = value.toDouble(&ok);
        if (!ok || !std::isfinite(minutesValue) || minutesValue < 1.0
            || minutesValue != std::floor(minutesValue)) {
            const QString message = tr("Enter at least 1 minute.");
            emit settingsChanged();
            notify(message, QStringLiteral("error"));
            return;
        }
        m_settings.insert(key, static_cast<int>(minutesValue));
        saveSettings();
        emit settingsChanged();
        if (m_torrentEngine) {
            const QString mode = m_settings.value(QStringLiteral("torrentSeedMode"), QStringLiteral("off")).toString();
            const double ratio = m_settings.value(QStringLiteral("torrentSeedRatio"), 1.0).toDouble();
            const int minutes = m_settings.value(QStringLiteral("torrentSeedMinutes"), 60).toInt();
            QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, mode, ratio, minutes] {
                engine->setSeedPolicy(mode, ratio, minutes);
            }, Qt::QueuedConnection);
        }
        return;
    } else if (key == QStringLiteral("torrentUploadLimit")) {
        bool ok = false;
        const double limit = value.toDouble(&ok);
        if (!ok || !std::isfinite(limit) || limit < 0.0 || limit != std::floor(limit)) {
            const QString message = tr("Enter a limit of 0 or greater.");
            emit settingsChanged();
            notify(message, QStringLiteral("error"));
            return;
        }
        const qint64 bytes = static_cast<qint64>(limit);
        m_settings.insert(key, bytes);
        saveSettings();
        emit settingsChanged();
        if (m_torrentEngine) {
            QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, bytes] {
                engine->setUploadLimit(bytes);
            }, Qt::QueuedConnection);
        }
        return;
    }
    m_settings.insert(key, value);
    saveSettings();
    emit settingsChanged();
    if (key == QStringLiteral("globalSpeedLimit") || key == QStringLiteral("caronaMode")
        || key == QStringLiteral("caronaLimit")) {
        applyEffectiveLimit();
    } else if (key == QStringLiteral("maxConcurrent")) {
        pumpQueue();
    } else if (key == QStringLiteral("scheduleEnabled") || key == QStringLiteral("scheduleStart")
               || key == QStringLiteral("scheduleStop") || key == QStringLiteral("scheduleDays")
               || key == QStringLiteral("scheduleWindows")) {
        applySchedule();
    } else if (key == QStringLiteral("proxyMode") || key == QStringLiteral("proxyUrl")) {
        applyNetworkProxy();
    } else if (key == QStringLiteral("inhibitSleep")) {
        updateSleepInhibitor();
    } else if (key == QStringLiteral("torrentSeedMode") || key == QStringLiteral("torrentSeedRatio")
               || key == QStringLiteral("torrentSeedMinutes")) {
        QString mode = m_settings.value(QStringLiteral("torrentSeedMode"), QStringLiteral("off")).toString();
        if (mode != QStringLiteral("ratio") && mode != QStringLiteral("time") && mode != QStringLiteral("manual"))
            mode = QStringLiteral("off");
        const double ratio = qMax(0.001, m_settings.value(QStringLiteral("torrentSeedRatio"), 1.0).toDouble());
        const int minutes = qMax(1, m_settings.value(QStringLiteral("torrentSeedMinutes"), 60).toInt());
        if (m_torrentEngine) {
            QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, mode, ratio, minutes] {
                engine->setSeedPolicy(mode, ratio, minutes);
            }, Qt::QueuedConnection);
        }
    } else if (key == QStringLiteral("torrentDht") || key == QStringLiteral("torrentPeX")
               || key == QStringLiteral("torrentLsd") || key == QStringLiteral("torrentUpnp")
               || key == QStringLiteral("torrentNatPmp")) {
        if (m_torrentEngine) {
            const bool dht = m_settings.value(QStringLiteral("torrentDht"), true).toBool();
            const bool pex = m_settings.value(QStringLiteral("torrentPeX"), true).toBool();
            const bool lsd = m_settings.value(QStringLiteral("torrentLsd"), false).toBool();
            const bool upnp = m_settings.value(QStringLiteral("torrentUpnp"), false).toBool();
            const bool natpmp = m_settings.value(QStringLiteral("torrentNatPmp"), false).toBool();
            QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, dht, pex, lsd, upnp, natpmp] {
                engine->setNetworkFlags(dht, pex, lsd, upnp, natpmp);
            }, Qt::QueuedConnection);
        }
    } else if (key == QStringLiteral("torrentUploadLimit")) {
        if (m_torrentEngine) {
            const qint64 limit = qMax<qint64>(0, value.toLongLong());
            QMetaObject::invokeMethod(m_torrentEngine, [engine = m_torrentEngine, limit] {
                engine->setUploadLimit(limit);
            }, Qt::QueuedConnection);
        }
    }
}

void Backend::chooseFolder(const QString &current) {
    m_picker.chooseFolder(current);
}

void Backend::applySchedule() {
    const auto finish = [this](bool blocked, const QString &status) {
        const bool changed = m_scheduleBlocked != blocked || m_scheduleStatus != status;
        m_scheduleBlocked = blocked;
        m_scheduleStatus = status;
        if (changed)
            emit scheduleChanged();
    };
    const bool enabled = m_settings.value(QStringLiteral("scheduleEnabled")).toBool();
    if (!enabled) {
        finish(false, {});
        if (!m_schedulePaused.isEmpty()) {
            const QList<QString> ids = m_schedulePaused.values();
            m_schedulePaused.clear();
            bool changed = false;
            beginDbTransaction();
            for (const QString &id : ids) {
                Record *record = this->record(id);
                if (record && record->status == QStringLiteral("paused")) {
                    resumeDownloadImpl(id, true);
                    changed = true;
                }
            }
            endDbTransaction();
            if (changed) {
                refreshVisible();
                emit countsChanged();
                if (!m_selected.isEmpty())
                    updateDetail();
            }
        }
        pumpQueue();
        return;
    }
    const QString daysText = m_settings.value(QStringLiteral("scheduleDays"), QStringLiteral("1,2,3,4,5,6,7")).toString();
    QSet<int> days;
    for (const QString &part : daysText.split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts)) {
        const int day = part.toInt();
        if (day >= 1 && day <= 7)
            days.insert(day);
    }
    if (days.isEmpty()) {
        for (int d = 1; d <= 7; ++d)
            days.insert(d);
    }
    struct Window { QTime start; QTime stop; };
    QList<Window> windows;
    const QString windowsText = m_settings.value(QStringLiteral("scheduleWindows")).toString();
    const auto addWindow = [&](const QString &left, const QString &right) {
        const QTime start = QTime::fromString(left.trimmed(), QStringLiteral("HH:mm"));
        const QTime stop = QTime::fromString(right.trimmed(), QStringLiteral("HH:mm"));
        if (start.isValid() && stop.isValid() && start != stop)
            windows.append({start, stop});
    };
    for (const QString &entry : windowsText.split(QRegularExpression(QStringLiteral("[\\n;,]+")), Qt::SkipEmptyParts)) {
        const QStringList pair = entry.split('-');
        if (pair.size() == 2)
            addWindow(pair.at(0), pair.at(1));
    }
    if (windows.isEmpty()) {
        addWindow(m_settings.value(QStringLiteral("scheduleStart")).toString(),
                  m_settings.value(QStringLiteral("scheduleStop")).toString());
    }
    if (windows.isEmpty()) {
        finish(false, {});
        pumpQueue();
        return;
    }
    const QDate today = QDate::currentDate();
    const QTime now = QTime::currentTime();
    const int todayDay = today.dayOfWeek();
    bool inside = false;
    for (const Window &window : windows) {
        if (window.start < window.stop) {
            if (days.contains(todayDay) && now >= window.start && now < window.stop)
                inside = true;
        } else {
            // Overnight window: the after-midnight part belongs to the previous day.
            if (days.contains(todayDay) && now >= window.start)
                inside = true;
            if (days.contains(today.addDays(-1).dayOfWeek()) && now < window.stop)
                inside = true;
        }
    }
    if (!inside) {
        finish(true, tr("Paused by schedule · resumes %1").arg(windows.first().start.toString(QStringLiteral("HH:mm"))));
        const QList<QString> ids = m_order;
        bool changed = false;
        beginDbTransaction();
        for (const QString &id : ids) {
            Record *record = this->record(id);
            if (!record || record->archived)
                continue;
            if (isActive(*record) || record->status == QStringLiteral("queued")) {
                m_schedulePaused.insert(id);
                pauseDownloadImpl(id, true);
                changed = true;
            }
        }
        endDbTransaction();
        if (changed) {
            refreshVisible();
            emit countsChanged();
            updateSleepInhibitor();
            if (!m_selected.isEmpty())
                updateDetail();
        }
        return;
    }
    finish(false, {});
    if (!m_schedulePaused.isEmpty()) {
        const QList<QString> ids = m_schedulePaused.values();
        m_schedulePaused.clear();
        bool changed = false;
        beginDbTransaction();
        for (const QString &id : ids) {
            Record *record = this->record(id);
            if (record && record->status == QStringLiteral("paused")) {
                resumeDownloadImpl(id, true);
                changed = true;
            }
        }
        endDbTransaction();
        if (changed) {
            refreshVisible();
            emit countsChanged();
            if (!m_selected.isEmpty())
                updateDetail();
        }
    }
    pumpQueue();
}

void Backend::pumpQueue() {
    if (!m_engine || m_scheduleBlocked || m_queuePaused)
        return;
    const int maximum = qMax(1, m_settings.value(QStringLiteral("maxConcurrent"), 3).toInt());
    QHash<QString, int> activeHosts;
    for (const Record &rec : m_records) {
        if (rec.status == QStringLiteral("downloading") || rec.status == QStringLiteral("probing")) {
            const QString host = hostForRule(rec.url);
            activeHosts[host] = activeHosts.value(host) + 1;
        }
    }
    int activeSlots = 0;
    for (const Record &rec : m_records) {
        if (rec.status == QStringLiteral("downloading") || rec.status == QStringLiteral("probing"))
            ++activeSlots;
    }
    if (activeSlots >= maximum)
        return;
    QList<QString> queued;
    for (const QString &id : m_order) {
        const Record *record = this->record(id);
        if (record && !record->archived && record->status == QStringLiteral("queued"))
            queued << id;
    }
    std::stable_sort(queued.begin(), queued.end(), [this](const QString &a, const QString &b) {
        const Record *ra = this->record(a);
        const Record *rb = this->record(b);
        if (!ra || !rb)
            return false;
        if (ra->priority != rb->priority)
            return ra->priority > rb->priority;
        if (ra->position != rb->position)
            return ra->position > rb->position;
        return ra->addedAt > rb->addedAt;
    });
    for (const QString &id : queued) {
        if (activeSlots >= maximum)
            break;
        Record *record = this->record(id);
        if (!record || record->status != QStringLiteral("queued"))
            continue;
        const QVariantMap rule = siteRuleFor(record->url);
        const QString host = hostForRule(record->url);
        const int hostCap = rule.value(QStringLiteral("maxConcurrent"), 0).toInt();
        if (hostCap > 0 && activeHosts.value(host) >= hostCap)
            continue;
        startRecord(*record);
        if (record->status != QStringLiteral("downloading") && record->status != QStringLiteral("probing"))
            continue;
        activeHosts[host] = activeHosts.value(host) + 1;
        ++activeSlots;
    }
}

void Backend::startRecord(Record &record) {
    record.status = QStringLiteral("probing");
    record.error.clear();
    record.errorCode.clear();
    record.speed = 0;
    record.activeConnections = 0;
    saveRecord(record, false);
    refreshVisible();
    emitRow(record.id, {StatusRole, ErrorRole, SpeedRole});
    emit countsChanged();
    updateSleepInhibitor();

    if (record.kind == QStringLiteral("torrent")) {
        if (record.torrentPath.isEmpty() && !record.url.startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive)) {
            record.status = QStringLiteral("failed");
            record.errorCode = QStringLiteral("metadata_missing");
            record.error = torrentErrorMessage(record.errorCode);
            persistTorrentRecord(record, true);
            refreshVisible();
            emitRow(record.id, {StatusRole, ErrorRole, PausedRole});
            emit countsChanged();
            if (record.id == m_selected)
                updateDetail();
            updateSleepInhibitor();
            pumpQueue();
            return;
        }
        dispatchTorrentStart(record);
        return;
    }

    if (record.kind == QStringLiteral("metalink")) {
        const QString placeholderId = record.id;
        const QString saveDir = record.saveDir;
        const QString manifestUrl = record.url;
        const QString packageName = record.packageName.isEmpty()
                                        ? QFileInfo(QUrl(manifestUrl).path()).completeBaseName()
                                        : record.packageName;
        const QString userAgent = record.userAgent.isEmpty()
                                      ? m_settings.value(QStringLiteral("customUserAgent")).toString().trimmed()
                                      : record.userAgent;
        QNetworkRequest request{QUrl(manifestUrl)};
        if (!userAgent.isEmpty())
            request.setHeader(QNetworkRequest::UserAgentHeader, userAgent);
        request.setTransferTimeout(30000);
        QNetworkReply *reply = m_net->get(request);
        const CappedBodyPtr body = std::make_shared<CappedBody>();
        attachCappedBody(reply, this, body, kMetalinkLimit);
        connect(reply, &QNetworkReply::finished, this, [this, reply, body, placeholderId, saveDir, packageName] {
            reply->deleteLater();
            Record *rec = this->record(placeholderId);
            if (!rec || rec->status != QStringLiteral("probing"))
                return;
            finishCappedBody(reply, body, kMetalinkLimit);
            if (body->overflow) {
                rec->status = QStringLiteral("failed");
                rec->error = tr("The Metalink document is too large.");
                rec->errorCode = QStringLiteral("metadata_failed");
                saveRecord(*rec, false);
                refreshVisible();
                emitRow(placeholderId, {StatusRole, ErrorRole, PausedRole});
                emit countsChanged();
                if (placeholderId == m_selected)
                    updateDetail();
                updateSleepInhibitor();
                pumpQueue();
                return;
            }
            if (reply->error() != QNetworkReply::NoError) {
                rec->status = QStringLiteral("failed");
                rec->error = reply->errorString();
                rec->errorCode = QStringLiteral("metadata_failed");
                saveRecord(*rec, false);
                refreshVisible();
                emitRow(placeholderId, {StatusRole, ErrorRole, PausedRole});
                emit countsChanged();
                if (placeholderId == m_selected)
                    updateDetail();
                updateSleepInhibitor();
                pumpQueue();
                return;
            }
            QList<MetalinkEntry> entries;
            QString parseError;
            if (!Metalink::parse(body->data, &entries, &parseError)) {
                rec->status = QStringLiteral("failed");
                rec->error = parseError;
                rec->errorCode = QStringLiteral("metadata_failed");
                saveRecord(*rec, false);
                refreshVisible();
                emitRow(placeholderId, {StatusRole, ErrorRole, PausedRole});
                emit countsChanged();
                if (placeholderId == m_selected)
                    updateDetail();
                updateSleepInhibitor();
                pumpQueue();
                return;
            }
            removeDownload(placeholderId, false);
            const QString packageId = QUuid::createUuid().toString(QUuid::WithoutBraces);
            QStringList newIds;
            beginBatch();
            for (const MetalinkEntry &entry : entries) {
                if (entry.mirrors.isEmpty())
                    continue;
                QVariantMap fields;
                fields.insert(QStringLiteral("url"), entry.mirrors.first());
                fields.insert(QStringLiteral("fileName"), entry.fileName);
                fields.insert(QStringLiteral("saveDir"), saveDir);
                if (entry.size >= 0)
                    fields.insert(QStringLiteral("size"), entry.size);
                if (entry.mirrors.size() > 1)
                    fields.insert(QStringLiteral("mirrors"), entry.mirrors.mid(1));
                if (!entry.checksumExpected.isEmpty())
                    fields.insert(QStringLiteral("checksum"), entry.checksumAlgorithm + QStringLiteral(":")
                                                                + entry.checksumExpected);
                fields.insert(QStringLiteral("packageName"), packageName);
                fields.insert(QStringLiteral("packageId"), packageId);
                fields.insert(QStringLiteral("source"), QStringLiteral("metalink"));
                const QString newId = addDownload(fields);
                if (!newId.isEmpty())
                    newIds << newId;
            }
            m_batchSelected.clear();
            endBatch();
            if (!newIds.isEmpty()) {
                m_selected = newIds.first();
                emit selectionChanged();
                updateDetail();
                notify(tr("Queued %n file(s) from Metalink", "", newIds.size()), QStringLiteral("success"));
            } else {
                notify(tr("No usable files were found in the Metalink document."), QStringLiteral("error"));
            }
        });
        return;
    }

    if ((record.kind == QStringLiteral("video") || record.kind == QStringLiteral("audio")) && record.playlist) {
        const QString parentId = record.id;
        const QString sourceUrl = record.url;
        const QString pageUrl = record.pageUrl;
        const QString title = record.videoTitle.isEmpty() ? record.fileName : record.videoTitle;
        const QString cookies = record.cookies;
        const QString userAgent = record.userAgent;
        const QString saveDir = record.saveDir;
        const QString category = record.category;
        const QString kind = record.kind;
        const QString formatId = record.videoFormat;
        const QString subtitles = record.subtitles;
        const QString itemsSpec = record.playlistItems;
        const bool onlyNew = record.playlistNewOnly;
        const bool audioOnly = record.audioOnly;
        const bool extractAfter = record.extractAfter;
        const int priority = record.priority;
        const QString packageName = record.packageName.isEmpty() ? title : record.packageName;
        const QString audioFormat = m_settings.value(QStringLiteral("audioFormat"), QStringLiteral("mp3")).toString();
        const QString videoContainer = m_settings.value(QStringLiteral("videoContainer"), QStringLiteral("mp4")).toString();
        runVideoProbe(sourceUrl, cookies, userAgent, [this, parentId, sourceUrl, pageUrl, title, cookies,
                                                     userAgent, saveDir, category, kind, formatId, subtitles,
                                                     itemsSpec, onlyNew, audioOnly, extractAfter, priority,
                                                     packageName, audioFormat, videoContainer](const QJsonObject &result) {
            Record *rec = this->record(parentId);
            if (!rec || rec->status != QStringLiteral("probing"))
                return;
            if (!result.value(QStringLiteral("ok")).toBool(true)) {
                rec->status = QStringLiteral("failed");
                rec->error = result.value(QStringLiteral("error")).toObject()
                                 .value(QStringLiteral("message")).toString(tr("Could not read the playlist."));
                rec->errorCode = QStringLiteral("video_failed");
                saveRecord(*rec, false);
                refreshVisible();
                emitRow(parentId, {StatusRole, ErrorRole, PausedRole});
                emit countsChanged();
                if (parentId == m_selected)
                    updateDetail();
                updateSleepInhibitor();
                pumpQueue();
                return;
            }
            QSet<int> allowed;
            const bool hasItemFilter = !itemsSpec.trimmed().isEmpty();
            bool invalidFilter = false;
            const QStringList rangeTokens = itemsSpec.split(QRegularExpression(QStringLiteral("[\\s,]+")), Qt::SkipEmptyParts);
            for (const QString &token : rangeTokens) {
                const int dash = token.indexOf('-');
                bool fromOk = false;
                bool toOk = false;
                if (dash > 0) {
                    const int from = token.left(dash).toInt(&fromOk);
                    const int to = token.mid(dash + 1).toInt(&toOk);
                    if (fromOk && toOk && from > 0 && to >= from && to - from <= 5000) {
                        for (int i = from; i <= to; ++i)
                            allowed.insert(i);
                    } else {
                        invalidFilter = true;
                    }
                } else {
                    const int item = token.toInt(&fromOk);
                    if (fromOk && item > 0)
                        allowed.insert(item);
                    else
                        invalidFilter = true;
                }
            }
            if (hasItemFilter && (invalidFilter || allowed.isEmpty())) {
                rec->status = QStringLiteral("failed");
                rec->error = tr("The playlist item selection is not valid.");
                rec->errorCode = QStringLiteral("video_failed");
                saveRecord(*rec, false);
                refreshVisible();
                emitRow(parentId, {StatusRole, ErrorRole, PausedRole});
                emit countsChanged();
                if (parentId == m_selected)
                    updateDetail();
                updateSleepInhibitor();
                pumpQueue();
                return;
            }
            QSet<QString> archived;
            if (onlyNew) {
                QFile archive(QDir(saveDir).filePath(QStringLiteral(".cascade-archive.txt")));
                if (archive.open(QIODevice::ReadOnly | QIODevice::Text)) {
                    while (!archive.atEnd()) {
                        QString line = QString::fromUtf8(archive.readLine()).trimmed();
                        if (line.isEmpty())
                            continue;
                        line = line.section(QRegularExpression(QStringLiteral("\\s+")), -1);
                        if (!line.isEmpty())
                            archived.insert(line);
                    }
                }
            }
            const QJsonArray entries = result.value(QStringLiteral("playlist")).toArray();
            QVariantList children;
            const auto addChild = [&](int itemIndex, const QString &url, const QString &childTitle,
                                      const QString &childId) {
                if (url.trimmed().isEmpty())
                    return;
                if (!allowed.isEmpty() && !allowed.contains(itemIndex))
                    return;
                if (onlyNew && !childId.isEmpty() && archived.contains(childId))
                    return;
                QVariantMap fields;
                fields.insert(QStringLiteral("url"), url);
                fields.insert(QStringLiteral("pageUrl"), pageUrl.isEmpty() ? sourceUrl : pageUrl);
                fields.insert(QStringLiteral("title"), childTitle);
                fields.insert(QStringLiteral("cookies"), cookies);
                fields.insert(QStringLiteral("userAgent"), userAgent);
                fields.insert(QStringLiteral("saveDir"), saveDir);
                fields.insert(QStringLiteral("category"), category);
                fields.insert(QStringLiteral("kind"), kind);
                fields.insert(QStringLiteral("formatId"), formatId);
                fields.insert(QStringLiteral("audioOnly"), audioOnly);
                fields.insert(QStringLiteral("subtitles"), subtitles);
                fields.insert(QStringLiteral("extractAfter"), extractAfter);
                fields.insert(QStringLiteral("priority"), priority);
                fields.insert(QStringLiteral("connections"), 1);
                fields.insert(QStringLiteral("packageName"), packageName);
                fields.insert(QStringLiteral("packageId"), QUuid::createUuid().toString(QUuid::WithoutBraces));
                fields.insert(QStringLiteral("source"), QStringLiteral("batch"));
                if (onlyNew && !childId.isEmpty())
                    fields.insert(QStringLiteral("archiveId"), childId);
                const QString fileExt = audioOnly ? audioFormat : videoContainer;
                if (!childTitle.isEmpty())
                    fields.insert(QStringLiteral("fileName"), cleanFileName(childTitle) + QStringLiteral(".") + fileExt);
                children << fields;
            };
            if (!entries.isEmpty()) {
                int itemIndex = 0;
                for (const QJsonValue &value : entries) {
                    ++itemIndex;
                    const QJsonObject entry = value.toObject();
                    addChild(itemIndex, entry.value(QStringLiteral("url")).toString(),
                             entry.value(QStringLiteral("title")).toString(),
                             entry.value(QStringLiteral("id")).toString());
                }
            } else {
                QString singleUrl = result.value(QStringLiteral("url")).toString();
                if (singleUrl.isEmpty())
                    singleUrl = sourceUrl;
                addChild(1, singleUrl, result.value(QStringLiteral("title")).toString(title),
                         result.value(QStringLiteral("videoId")).toString());
            }
            // Avoid duplicate package ids: children share the album package.
            const QString sharedPackageId = QUuid::createUuid().toString(QUuid::WithoutBraces);
            for (QVariant &value : children) {
                QVariantMap child = value.toMap();
                child.insert(QStringLiteral("packageId"), sharedPackageId);
                value = child;
            }
            removeDownload(parentId, false);
            QStringList newIds;
            beginBatch();
            for (const QVariant &value : children) {
                const QString childId = addDownload(value.toMap());
                if (!childId.isEmpty())
                    newIds << childId;
            }
            m_batchSelected.clear();
            endBatch();
            if (!newIds.isEmpty()) {
                m_selected = newIds.first();
                emit selectionChanged();
                updateDetail();
                notify(tr("Queued %n item(s) from playlist", "", newIds.size()), QStringLiteral("success"));
            } else {
                notify(tr("No new items were found in that playlist."), QStringLiteral("info"));
            }
        }, true, false);
        return;
    }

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
                updateSleepInhibitor();
                pumpQueue();
                return;
            }
            rec->finalUrl = res.directUrl;
            if (!res.fileName.isEmpty() && QFileInfo(rec->fileName).suffix().isEmpty()) {
                rec->fileName = res.fileName;
                rec->category = categoryFor(rec->fileName, {});
                emitRow(id, {FileNameRole, CategoryRole});
                refreshVisible();
                emit countsChanged();
                if (id == m_selected)
                    updateDetail();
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
    spec.mirrors = record.mirrors;
    spec.subtitles = record.subtitles;
    spec.audioTrack = record.audioTrack;
    spec.playlist = record.playlist;
    spec.playlistNewOnly = record.playlistNewOnly;
    spec.playlistItems = record.playlistItems;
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
    object.insert(QStringLiteral("mirrors"), QJsonArray::fromStringList(record.mirrors));
    object.insert(QStringLiteral("subtitles"), record.subtitles);
    object.insert(QStringLiteral("audioTrack"), record.audioTrack);
    object.insert(QStringLiteral("playlist"), record.playlist);
    object.insert(QStringLiteral("playlistNewOnly"), record.playlistNewOnly);
    object.insert(QStringLiteral("playlistItems"), record.playlistItems);
    object.insert(QStringLiteral("extractAfter"), record.extractAfter);
    object.insert(QStringLiteral("pageUrl"), record.pageUrl);
    object.insert(QStringLiteral("incognito"), record.incognito);
    if (!record.archiveId.isEmpty())
        object.insert(QStringLiteral("archiveId"), record.archiveId);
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
    for (const QJsonValue &value : object.value(QStringLiteral("mirrors")).toArray())
        spec.mirrors << value.toString();
    spec.subtitles = object.value(QStringLiteral("subtitles")).toString();
    spec.audioTrack = object.value(QStringLiteral("audioTrack")).toString();
    spec.playlist = object.value(QStringLiteral("playlist")).toBool();
    spec.playlistNewOnly = object.value(QStringLiteral("playlistNewOnly")).toBool();
    spec.playlistItems = object.value(QStringLiteral("playlistItems")).toString();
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
    beginDbTransaction();
    for (const QString &id : ids) {
        Record *record = this->record(id);
        if (record && !record->archived && record->status == QStringLiteral("completed")) {
            record->archived = true;
            saveRecord(*record, false);
        }
    }
    endDbTransaction();
    refreshVisible();
    emit countsChanged();
    if (m_selected.isEmpty() == false)
        updateDetail();
}

void Backend::saveAll() {
    beginDbTransaction();
    for (const Record &record : m_records) {
        if (record.id.startsWith(QStringLiteral("demo-")))
            continue;
        if (record.status == QStringLiteral("downloading") || record.status == QStringLiteral("probing")
            || record.status == QStringLiteral("seeding") || record.status == QStringLiteral("paused")
            || record.status == QStringLiteral("queued"))
            saveRecord(record, false);
    }
    endDbTransaction();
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
    return m_visibleIndex.value(id, -1);
}

QString Backend::idAtRow(int row) const {
    return row >= 0 && row < m_visible.size() ? m_visible.at(row) : QString();
}

void Backend::pauseAll() {
    pauseQueue();
    const QList<QString> ids = m_order;
    for (const QString &id : ids) {
        const Record *record = this->record(id);
        if (record && !record->archived && isActive(*record))
            pauseDownload(id);
    }
}

void Backend::resumeAll() {
    resumeQueue();
    const QList<QString> ids = m_order;
    bool changed = false;
    beginDbTransaction();
    for (const QString &id : ids) {
        Record *record = this->record(id);
        if (record && !record->archived
            && (record->status == QStringLiteral("paused") || record->status == QStringLiteral("failed"))) {
            resumeDownloadImpl(id, true);
            changed = true;
        }
    }
    endDbTransaction();
    if (changed) {
        refreshVisible();
        emit countsChanged();
        if (!m_selected.isEmpty())
            updateDetail();
        pumpQueue();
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
    const QString userPath = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                             + QStringLiteral("/cascade/extension");
    if (QFileInfo::exists(userPath + QStringLiteral("/chromium")))
        return userPath;
    const QString systemPath = QStringLiteral("/usr/share/cascade/extension");
    if (QFileInfo::exists(systemPath + QStringLiteral("/chromium")))
        return systemPath;
    return userPath;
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

bool Backend::markBrowserSeen(const QString &browser, bool updateBrowser) {
    bool changed = false;
    if (!m_browserConnected) {
        m_browserConnected = true;
        changed = true;
    }
    if (updateBrowser && m_browserName != browser) {
        m_browserName = browser;
        changed = true;
    }
    m_lastHello = QDateTime::currentMSecsSinceEpoch();
    if (changed)
        emit browserChanged();
    return changed;
}

QString Backend::handleCommand(const QString &command, const QVariantMap &args) {
    QJsonObject out;
    out.insert(QStringLiteral("ok"), true);
    const QString cmd = command.trimmed().toLower();
    if (cmd == QStringLiteral("show") || cmd.isEmpty()) {
        emit showRequested();
    } else if (cmd == QStringLiteral("new-download") || cmd == QStringLiteral("--new-download")) {
        emit showRequested();
        emit newDownloadRequested();
    } else if (cmd == QStringLiteral("add")) {
        QStringList urls;
        const QVariant rawUrls = args.value(QStringLiteral("urls"));
        if (rawUrls.metaType().id() == QMetaType::QStringList)
            urls = rawUrls.toStringList();
        else if (rawUrls.metaType().id() == QMetaType::QVariantList) {
            for (const QVariant &v : rawUrls.toList())
                urls << v.toString();
        }
        if (args.contains(QStringLiteral("url")))
            urls << args.value(QStringLiteral("url")).toString();
        urls.removeAll(QString());
        if (urls.isEmpty()) {
            out.insert(QStringLiteral("ok"), false);
            out.insert(QStringLiteral("error"), tr("No links were provided."));
        } else {
            const bool paused = !args.value(QStringLiteral("start"), true).toBool()
                                || args.value(QStringLiteral("paused"), false).toBool();
            const QString dir = args.value(QStringLiteral("dir")).toString();
            int count = 0;
            QStringList ids;
            QJsonArray errors;
            for (const QString &url : urls) {
                QVariantMap fields;
                fields.insert(QStringLiteral("url"), url.trimmed());
                fields.insert(QStringLiteral("source"), QStringLiteral("cli"));
                fields.insert(QStringLiteral("start"), !paused);
                if (!dir.isEmpty())
                    fields.insert(QStringLiteral("saveDir"), dir);
                if (args.contains(QStringLiteral("connections")))
                    fields.insert(QStringLiteral("connections"), args.value(QStringLiteral("connections")));
                const QVariantMap result = addDownloadChecked(fields);
                const QString id = result.value(QStringLiteral("id")).toString();
                if (!id.isEmpty()) {
                    ++count;
                    ids << id;
                } else if (!result.value(QStringLiteral("errorCode")).toString().isEmpty()
                           || !result.value(QStringLiteral("errorMessage")).toString().isEmpty()) {
                    const QString code = result.value(QStringLiteral("errorCode")).toString();
                    QString message = result.value(QStringLiteral("errorMessage")).toString();
                    if (message.isEmpty() && !code.isEmpty())
                        message = torrentErrorMessage(code);
                    errors.append(QJsonObject{{QStringLiteral("input"), url.trimmed()},
                                              {QStringLiteral("code"), code},
                                              {QStringLiteral("message"), message}});
                }
            }
            out.insert(QStringLiteral("count"), count);
            out.insert(QStringLiteral("ids"), QJsonArray::fromStringList(ids));
            out.insert(QStringLiteral("errors"), errors);
            out.insert(QStringLiteral("ok"), count > 0);
            if (count == 0) {
                QString message = tr("No downloads were added.");
                if (!errors.isEmpty())
                    message = errors.first().toObject().value(QStringLiteral("message")).toString();
                out.insert(QStringLiteral("error"), message);
            }
            if (args.value(QStringLiteral("show"), false).toBool())
                emit showRequested();
        }
    } else if (cmd == QStringLiteral("batch")) {
        const bool paused = !args.value(QStringLiteral("start"), true).toBool()
                            || args.value(QStringLiteral("paused"), false).toBool();
        const int count = addBatchText(args.value(QStringLiteral("text")).toString(),
                                       args.value(QStringLiteral("dir")).toString(),
                                       !paused, args.value(QStringLiteral("connections"), 0).toInt());
        out.insert(QStringLiteral("count"), count);
        out.insert(QStringLiteral("ok"), count > 0);
        if (count == 0)
            out.insert(QStringLiteral("error"), tr("No links were provided."));
        if (args.value(QStringLiteral("show"), false).toBool())
            emit showRequested();
    } else if (cmd == QStringLiteral("open-links")) {
        QStringList urls;
        const QVariant rawUrls = args.value(QStringLiteral("urls"));
        if (rawUrls.metaType().id() == QMetaType::QStringList)
            urls = rawUrls.toStringList();
        else if (rawUrls.metaType().id() == QMetaType::QVariantList) {
            for (const QVariant &v : rawUrls.toList())
                urls << v.toString();
        }
        if (args.contains(QStringLiteral("url")))
            urls << args.value(QStringLiteral("url")).toString();
        QJsonArray errors;
        int count = 0;
        QString firstError;
        for (const QString &raw : urls) {
            const QString input = raw.trimmed();
            if (input.isEmpty())
                continue;
            QString code;
            QString message;
            const QVariantMap meta;
            const bool accepted = resolveLinkForPopup(
                input, meta, QStringLiteral("desktop"),
                [this](const QVariantMap &payload) { showDownloadPopup(payload); }, &code, &message);
            if (accepted) {
                ++count;
                continue;
            }
            if (message.isEmpty())
                message = torrentErrorMessage(code);
            if (firstError.isEmpty())
                firstError = message;
            errors.append(QJsonObject{{QStringLiteral("input"), input},
                                      {QStringLiteral("code"), code},
                                      {QStringLiteral("message"), message}});
            notify(message, QStringLiteral("error"));
            sendDesktopNotification(QStringLiteral("Cascade"), message);
        }
        out.insert(QStringLiteral("count"), count);
        if (!errors.isEmpty())
            out.insert(QStringLiteral("errors"), errors);
        if (count == 0) {
            out.insert(QStringLiteral("ok"), false);
            out.insert(QStringLiteral("error"),
                       firstError.isEmpty() ? tr("No links were provided.") : firstError);
        }
    } else if (cmd == QStringLiteral("pause-all") || cmd == QStringLiteral("--pause-all")) {
        pauseAll();
    } else if (cmd == QStringLiteral("resume-all") || cmd == QStringLiteral("--resume-all")) {
        resumeAll();
    } else if (cmd == QStringLiteral("open-folder") || cmd == QStringLiteral("--open-folder")) {
        openDownloadFolder();
    } else if (cmd == QStringLiteral("pause") || cmd == QStringLiteral("resume")
               || cmd == QStringLiteral("remove") || cmd == QStringLiteral("open")) {
        const QString id = args.value(QStringLiteral("id")).toString();
        const Record *rec = this->record(id);
        if (!rec) {
            out.insert(QStringLiteral("ok"), false);
            out.insert(QStringLiteral("error"), tr("Download not found."));
        } else if (cmd == QStringLiteral("pause")) {
            pauseDownload(id);
        } else if (cmd == QStringLiteral("resume")) {
            resumeDownload(id);
        } else if (cmd == QStringLiteral("remove")) {
            removeDownload(id, args.value(QStringLiteral("deleteFile"), false).toBool());
        } else {
            openFile(id);
        }
    } else if (cmd == QStringLiteral("status") || cmd == QStringLiteral("list")) {
        out.insert(QStringLiteral("app"), QJsonObject{{QStringLiteral("name"), QStringLiteral("Cascade")},
                                                      {QStringLiteral("version"), QCoreApplication::applicationVersion()}});
        out.insert(QStringLiteral("stats"), QJsonObject::fromVariantMap(stats()));
        out.insert(QStringLiteral("speed"), totalSpeed());
        out.insert(QStringLiteral("queuePaused"), m_queuePaused);
        out.insert(QStringLiteral("caronaMode"), caronaMode());
        out.insert(QStringLiteral("torrentsAvailable"), torrentsAvailable());
        QJsonArray items;
        for (const QString &id : m_order) {
            const Record *rec = this->record(id);
            if (!rec)
                continue;
            QJsonObject item;
            item.insert(QStringLiteral("id"), rec->id);
            item.insert(QStringLiteral("name"), rec->fileName);
            item.insert(QStringLiteral("url"), rec->url);
            item.insert(QStringLiteral("status"), rec->status);
            item.insert(QStringLiteral("size"), static_cast<double>(rec->size));
            item.insert(QStringLiteral("received"), static_cast<double>(rec->received));
            item.insert(QStringLiteral("speed"), rec->speed);
            item.insert(QStringLiteral("kind"), rec->kind);
            item.insert(QStringLiteral("category"), rec->category);
            item.insert(QStringLiteral("savePath"), QDir(rec->saveDir).filePath(rec->fileName));
            if (!rec->checksumStatus.isEmpty() && rec->checksumStatus != QStringLiteral("none"))
                item.insert(QStringLiteral("checksum"), rec->checksumStatus);
            if (!rec->error.isEmpty())
                item.insert(QStringLiteral("error"), rec->error);
            if (rec->kind == QStringLiteral("torrent")) {
                item.insert(QStringLiteral("infoHash"), rec->torrentInfoHash);
                item.insert(QStringLiteral("uploaded"), static_cast<double>(rec->torrentUploaded));
                item.insert(QStringLiteral("downloaded"), static_cast<double>(rec->torrentDownloaded));
                item.insert(QStringLiteral("ratio"), rec->torrentRatio);
                item.insert(QStringLiteral("uploadRate"), rec->torrentUploadRate);
                item.insert(QStringLiteral("peers"), rec->torrentPeers);
                item.insert(QStringLiteral("seeds"), rec->torrentSeeds);
                item.insert(QStringLiteral("seedSeconds"), static_cast<double>(rec->torrentSeedSeconds));
                item.insert(QStringLiteral("tracker"), rec->torrentTracker);
                item.insert(QStringLiteral("metadataAvailable"), !rec->torrentFiles.isEmpty());
                item.insert(QStringLiteral("payloadComplete"), rec->torrentPayloadComplete);
                item.insert(QStringLiteral("fileCount"), rec->torrentFiles.size());
            }
            items.append(item);
        }
        out.insert(QStringLiteral("items"), items);
    } else if (cmd == QStringLiteral("extract")) {
        const Record *rec = this->record(args.value(QStringLiteral("id")).toString());
        const QString path = rec ? QDir(rec->saveDir).filePath(rec->fileName) : QString();
        if (!rec || rec->status != QStringLiteral("completed") || !QFileInfo::exists(path)
            || !Extractor::isSupportedArchive(path)) {
            out.insert(QStringLiteral("ok"), false);
            out.insert(QStringLiteral("error"), tr("The downloaded file is not available."));
        } else {
            extractDownload(rec->id);
        }
    } else if (cmd == QStringLiteral("refresh-url")) {
        const Record *rec = this->record(args.value(QStringLiteral("id")).toString());
        const QUrl parsed(args.value(QStringLiteral("url")).toString().trimmed());
        if (!rec || !parsed.isValid() || parsed.scheme().isEmpty()
            || !(parsed.scheme() == QStringLiteral("http") || parsed.scheme() == QStringLiteral("https")
                 || parsed.scheme() == QStringLiteral("ftp") || parsed.scheme() == QStringLiteral("ftps"))) {
            out.insert(QStringLiteral("ok"), false);
            out.insert(QStringLiteral("error"), tr("That is not a downloadable link."));
        } else {
            refreshDownloadUrl(rec->id, args.value(QStringLiteral("url")).toString(),
                               args.value(QStringLiteral("cookies")).toString());
        }
    } else if (cmd == QStringLiteral("verify")) {
        const Record *rec = this->record(args.value(QStringLiteral("id")).toString());
        const QString path = rec ? QDir(rec->saveDir).filePath(rec->fileName) : QString();
        if (!rec || rec->status != QStringLiteral("completed") || !QFileInfo::exists(path)
            || rec->checksumExpected.isEmpty() || rec->checksumAlgo.isEmpty()) {
            out.insert(QStringLiteral("ok"), false);
            out.insert(QStringLiteral("error"), tr("No checksum was provided for this download."));
        } else {
            verifyDownload(rec->id);
        }
    } else if (cmd == QStringLiteral("noop") || cmd == QStringLiteral("ping")) {
        // Used by background launches to probe an existing instance without showing it.
    } else {
        out.insert(QStringLiteral("ok"), false);
        out.insert(QStringLiteral("error"), tr("Unknown command."));
    }
    if (!out.value(QStringLiteral("ok")).toBool() && !out.contains(QStringLiteral("error")))
        out.insert(QStringLiteral("error"), tr("Unknown command."));
    return QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact));
}

void Backend::handleIpc(const QJsonObject &message, IpcServer::Reply reply) {
    const QString type = message.value(QStringLiteral("type")).toString();
    QJsonObject answer;
    answer.insert(QStringLiteral("ok"), true);

    if (type == QStringLiteral("hello")) {
        const QString version = message.value(QStringLiteral("version")).toString();
        const QString installType = message.value(QStringLiteral("installType")).toString();
        const bool metaChanged = m_extensionVersion != version || m_extensionInstallType != installType;
        m_extensionVersion = version;
        m_extensionInstallType = installType;
        const bool changed = markBrowserSeen(message.value(QStringLiteral("browser")).toString(), true);
        if (metaChanged && !changed)
            emit browserChanged();
        answer.insert(QStringLiteral("app"),
                      QJsonObject{{QStringLiteral("name"), QStringLiteral("Cascade")},
                                  {QStringLiteral("version"), QCoreApplication::applicationVersion()}});
        answer.insert(QStringLiteral("protocol"), 1);
        QJsonArray capabilities{QStringLiteral("queue"), QStringLiteral("control"),
                                  QStringLiteral("resolveFolder"), QStringLiteral("diagnostics"),
                                  QStringLiteral("refreshCookies"), QStringLiteral("addLink")};
        if (torrentsAvailable())
            capabilities.append(QStringLiteral("torrents"));
        answer.insert(QStringLiteral("capabilities"), capabilities);
        answer.insert(QStringLiteral("torrentsAvailable"), torrentsAvailable());
        answer.insert(QStringLiteral("settings"), QJsonObject::fromVariantMap(captureSettings()));
        if (!m_themeTokens.isEmpty())
            answer.insert(QStringLiteral("theme"), QJsonObject::fromVariantMap(m_themeTokens));
        reply(answer);
        return;
    }
    if (type == QStringLiteral("status")) {
        markBrowserSeen();
        answer.insert(QStringLiteral("app"),
                      QJsonObject{{QStringLiteral("name"), QStringLiteral("Cascade")},
                                  {QStringLiteral("version"), QCoreApplication::applicationVersion()}});
        answer.insert(QStringLiteral("captureEnabled"),
                      captureSettings().value(QStringLiteral("captureEnabled")).toBool());
        QJsonArray capabilities{QStringLiteral("queue"), QStringLiteral("control"),
                                  QStringLiteral("resolveFolder"), QStringLiteral("diagnostics"),
                                  QStringLiteral("refreshCookies"), QStringLiteral("addLink")};
        if (torrentsAvailable())
            capabilities.append(QStringLiteral("torrents"));
        answer.insert(QStringLiteral("capabilities"), capabilities);
        answer.insert(QStringLiteral("torrentsAvailable"), torrentsAvailable());
        if (!m_themeTokens.isEmpty())
            answer.insert(QStringLiteral("theme"), QJsonObject::fromVariantMap(m_themeTokens));
        reply(answer);
        return;
    }
    if (type == QStringLiteral("queue")) {
        markBrowserSeen();
        QJsonObject queue;
        queue.insert(QStringLiteral("active"), activeCount());
        queue.insert(QStringLiteral("queued"), queuedCount());
        queue.insert(QStringLiteral("completed"), completedCount());
        queue.insert(QStringLiteral("failed"), failedCount());
        queue.insert(QStringLiteral("totalSpeed"), static_cast<double>(totalSpeed()));
        QList<QString> ordered;
        for (const QString &id : m_order) {
            const Record *rec = this->record(id);
            if (!rec || rec->archived)
                continue;
            if (rec->status == QStringLiteral("downloading") || rec->status == QStringLiteral("probing")
                || rec->status == QStringLiteral("queued") || rec->status == QStringLiteral("paused")
                || rec->status == QStringLiteral("failed"))
                ordered << id;
            if (ordered.size() >= 40)
                break;
        }
        std::stable_sort(ordered.begin(), ordered.end(), [this](const QString &a, const QString &b) {
            const Record *ra = this->record(a);
            const Record *rb = this->record(b);
            auto rank = [](const Record *r) {
                if (r->status == QStringLiteral("downloading") || r->status == QStringLiteral("probing"))
                    return 0;
                if (r->status == QStringLiteral("queued"))
                    return 1;
                if (r->status == QStringLiteral("paused"))
                    return 2;
                return 3;
            };
            if (!ra || !rb)
                return false;
            if (rank(ra) != rank(rb))
                return rank(ra) < rank(rb);
            if (ra->priority != rb->priority)
                return ra->priority > rb->priority;
            if (ra->position != rb->position)
                return ra->position > rb->position;
            return ra->addedAt > rb->addedAt;
        });
        QJsonArray items;
        for (const QString &id : ordered) {
            const Record *rec = this->record(id);
            if (!rec)
                continue;
            QJsonObject item;
            item.insert(QStringLiteral("id"), rec->id);
            item.insert(QStringLiteral("name"), rec->fileName.isEmpty() ? hostOf(rec->url) : rec->fileName);
            item.insert(QStringLiteral("status"), rec->status);
            item.insert(QStringLiteral("received"), static_cast<double>(rec->received));
            item.insert(QStringLiteral("size"), static_cast<double>(rec->size));
            item.insert(QStringLiteral("speed"), rec->speed);
            item.insert(QStringLiteral("kind"), rec->kind);
            if (!rec->error.isEmpty())
                item.insert(QStringLiteral("error"), rec->error);
            if (!rec->errorCode.isEmpty())
                item.insert(QStringLiteral("errorCode"), rec->errorCode);
            if (rec->errorCode == QStringLiteral("auth_expired")) {
                item.insert(QStringLiteral("url"), rec->url);
                if (!rec->finalUrl.isEmpty())
                    item.insert(QStringLiteral("finalUrl"), rec->finalUrl);
                if (!rec->pageUrl.isEmpty())
                    item.insert(QStringLiteral("pageUrl"), rec->pageUrl);
                item.insert(QStringLiteral("incognito"), rec->incognito);
            }
            items.append(item);
        }
        queue.insert(QStringLiteral("items"), items);
        answer.insert(QStringLiteral("queue"), queue);
        reply(answer);
        return;
    }
    if (type == QStringLiteral("control")) {
        markBrowserSeen();
        const QString action = message.value(QStringLiteral("action")).toString();
        const QString id = message.value(QStringLiteral("downloadId")).toString();
        const Record *rec = this->record(id);
        if (!rec) {
            answer.insert(QStringLiteral("ok"), false);
            answer.insert(QStringLiteral("error"),
                          QJsonObject{{QStringLiteral("code"), QStringLiteral("not_found")},
                                      {QStringLiteral("message"), QStringLiteral("Download not found")}});
            reply(answer);
            return;
        }
        if (action == QStringLiteral("pause"))
            pauseDownload(id);
        else if (action == QStringLiteral("resume"))
            resumeDownload(id);
        else if (action == QStringLiteral("remove"))
            removeDownload(id, false);
        else if (action == QStringLiteral("open"))
            openFile(id);
        else if (action == QStringLiteral("reveal"))
            revealFile(id);
        else {
            answer.insert(QStringLiteral("ok"), false);
            answer.insert(QStringLiteral("error"),
                          QJsonObject{{QStringLiteral("code"), QStringLiteral("bad_request")},
                                      {QStringLiteral("message"), QStringLiteral("Unknown control action")}});
        }
        reply(answer);
        return;
    }
    if (type == QStringLiteral("diagnostics")) {
        answer.insert(QStringLiteral("app"),
                      QJsonObject{{QStringLiteral("name"), QStringLiteral("Cascade")},
                                  {QStringLiteral("version"), QCoreApplication::applicationVersion()}});
        answer.insert(QStringLiteral("protocol"), 1);
        answer.insert(QStringLiteral("extensionVersion"), m_extensionVersion);
        answer.insert(QStringLiteral("browserHostInstalled"), browserHostInstalled());
        answer.insert(QStringLiteral("torrentsAvailable"), torrentsAvailable());
        answer.insert(QStringLiteral("browser"), m_browserName);
        answer.insert(QStringLiteral("browserConnected"), m_browserConnected);
        answer.insert(QStringLiteral("host"),
                      QJsonObject{{QStringLiteral("name"), QStringLiteral("cascade-native-host")},
                                  {QStringLiteral("version"), QCoreApplication::applicationVersion()}});
        reply(answer);
        return;
    }
    if (type == QStringLiteral("resolveFolder")) {
        markBrowserSeen();
        const QString url = message.value(QStringLiteral("url")).toString().trimmed();
        const QString cookies = message.value(QStringLiteral("cookies")).toString();
        const QUrl parsed(url);
        const bool supported = parsed.isValid()
            && (LinkResolver::isSupportedFolderUrl(url) || LinkResolver::extractTwitterStatus(url));
        if (!supported) {
            answer.insert(QStringLiteral("ok"), true);
            answer.insert(QStringLiteral("accepted"), false);
            answer.insert(QStringLiteral("message"), tr("This page is not a supported folder provider."));
            reply(answer);
            return;
        }
        if (m_grabActive) {
            answer.insert(QStringLiteral("ok"), true);
            answer.insert(QStringLiteral("accepted"), false);
            answer.insert(QStringLiteral("message"), tr("Another folder scan is already running."));
            reply(answer);
            return;
        }
        m_grabActive = true;
        m_grabFromBrowser = true;
        emit grabbingChanged();
        m_resolver->resolveFolder(url, cookies);
        answer.insert(QStringLiteral("accepted"), true);
        reply(answer);
        return;
    }
    if (type == QStringLiteral("refreshCookies")) {
        refreshCookies(message.value(QStringLiteral("downloadId")).toString(),
                       message.value(QStringLiteral("cookies")).toString(),
                       message.value(QStringLiteral("finalUrlCookies")).toString());
        answer.insert(QStringLiteral("accepted"), true);
        reply(answer);
        return;
    }
    if (type == QStringLiteral("addLink")) {
        const QString browser = message.value(QStringLiteral("browser")).toString();
        markBrowserSeen(browser, !browser.isEmpty());
        QVariantMap meta;
        meta.insert(QStringLiteral("pageUrl"), message.value(QStringLiteral("pageUrl")).toString());
        meta.insert(QStringLiteral("referrer"), message.value(QStringLiteral("referrer")).toString());
        meta.insert(QStringLiteral("cookies"), message.value(QStringLiteral("cookies")).toString());
        meta.insert(QStringLiteral("finalUrlCookies"),
                    message.value(QStringLiteral("finalUrlCookies")).toString());
        meta.insert(QStringLiteral("userAgent"), message.value(QStringLiteral("userAgent")).toString());
        meta.insert(QStringLiteral("incognito"), message.value(QStringLiteral("incognito")).toBool());
        const QJsonValue headerValue = message.value(QStringLiteral("headers"));
        if (headerValue.isObject())
            meta.insert(QStringLiteral("headers"), headerValue.toObject().toVariantMap());
        QString code;
        QString errorMessage;
        const QString url = message.value(QStringLiteral("url")).toString().trimmed();
        const bool queued = resolveLinkForPopup(
            url, meta, QStringLiteral("browser"),
            [this, reply](const QVariantMap &payload) {
                showDownloadPopup(payload);
                QJsonObject accepted;
                accepted.insert(QStringLiteral("ok"), true);
                accepted.insert(QStringLiteral("accepted"), true);
                accepted.insert(QStringLiteral("kind"), payload.value(QStringLiteral("kind")).toString());
                accepted.insert(QStringLiteral("fileName"), payload.value(QStringLiteral("fileName")).toString());
                accepted.insert(QStringLiteral("size"),
                                static_cast<double>(payload.value(QStringLiteral("size"), -1).toLongLong()));
                const QString mime = payload.value(QStringLiteral("mime")).toString();
                if (!mime.isEmpty())
                    accepted.insert(QStringLiteral("mime"), mime);
                reply(accepted);
            },
            &code, &errorMessage);
        if (!queued) {
            answer.insert(QStringLiteral("ok"), true);
            answer.insert(QStringLiteral("accepted"), false);
            answer.insert(QStringLiteral("error"),
                          QJsonObject{{QStringLiteral("code"), code},
                                      {QStringLiteral("message"), errorMessage}});
            reply(answer);
        }
        return;
    }
    if (type == QStringLiteral("download")) {
        const QString browser = message.value(QStringLiteral("browser")).toString();
        markBrowserSeen(browser, !browser.isEmpty());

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
        const QString inputUrl = payload.value(QStringLiteral("url")).toString().trimmed();
        if (inputUrl.startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive)
            || payload.value(QStringLiteral("kind")).toString() == QStringLiteral("torrent")) {
            if (!torrentsAvailable()) {
                answer.insert(QStringLiteral("accepted"), false);
                answer.insert(QStringLiteral("error"),
                              QJsonObject{{QStringLiteral("code"), QStringLiteral("unsupported")},
                                          {QStringLiteral("message"),
                                           torrentErrorMessage(QStringLiteral("unsupported"))}});
                reply(answer);
                return;
            }
            const QVariantMap inspected = TorrentEngine::inspectMagnet(inputUrl);
            if (!inspected.value(QStringLiteral("ok")).toBool()) {
                const QString code = inspected.value(QStringLiteral("errorCode")).toString();
                answer.insert(QStringLiteral("accepted"), false);
                answer.insert(QStringLiteral("error"),
                              QJsonObject{{QStringLiteral("code"), code},
                                          {QStringLiteral("message"), torrentErrorMessage(code)}});
                reply(answer);
                return;
            }
            const QString hash = inspected.value(QStringLiteral("infoHash")).toString();
            const QString hashV1 = inspected.value(QStringLiteral("hashV1")).toString();
            const QString hashV2 = inspected.value(QStringLiteral("hashV2")).toString();
            for (const QString &existingId : m_order) {
                const Record *existing = this->record(existingId);
                if (existing && !existing->archived && existing->kind == QStringLiteral("torrent")
                    && hashMatchesRecord(*existing, hashV1, hashV2, hash)) {
                    answer.insert(QStringLiteral("accepted"), false);
                    answer.insert(QStringLiteral("error"),
                                  QJsonObject{{QStringLiteral("code"), QStringLiteral("duplicate_torrent")},
                                              {QStringLiteral("message"),
                                               torrentErrorMessage(QStringLiteral("duplicate_torrent"))}});
                    reply(answer);
                    return;
                }
            }
            if (m_settings.value(QStringLiteral("askWhereToSave")).toBool()) {
                showDownloadPopup(payload);
                answer.insert(QStringLiteral("accepted"), true);
                reply(answer);
                return;
            }
            const QVariantMap result = addDownloadChecked(payload);
            const QString id = result.value(QStringLiteral("id")).toString();
            if (id.isEmpty()) {
                const QString code = result.value(QStringLiteral("errorCode")).toString();
                answer.insert(QStringLiteral("accepted"), false);
                answer.insert(QStringLiteral("error"),
                              QJsonObject{{QStringLiteral("code"), code},
                                          {QStringLiteral("message"),
                                           result.value(QStringLiteral("errorMessage")).toString().isEmpty()
                                               ? torrentErrorMessage(code)
                                               : result.value(QStringLiteral("errorMessage")).toString()}});
            } else {
                answer.insert(QStringLiteral("accepted"), true);
                answer.insert(QStringLiteral("downloadId"), id);
            }
            reply(answer);
            return;
        }
        QString downloadId;
        if (!m_settings.value(QStringLiteral("askWhereToSave")).toBool()) {
            downloadId = addDownload(payload);
        } else {
            showDownloadPopup(payload);
        }
        answer.insert(QStringLiteral("accepted"), true);
        if (!downloadId.isEmpty())
            answer.insert(QStringLiteral("downloadId"), downloadId);
        reply(answer);
        return;
    }
    if (type == QStringLiteral("batch")) {
        markBrowserSeen();
        const QVariantMap payload = message.toVariantMap();
        emit showRequested();
        emit batchRequested(payload);
        answer.insert(QStringLiteral("accepted"), true);
        answer.insert(QStringLiteral("count"), message.value(QStringLiteral("items")).toArray().size());
        reply(answer);
        return;
    }
    if (type == QStringLiteral("video")) {
        markBrowserSeen();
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
        if (page == QStringLiteral("browserIntegration") || page == QStringLiteral("settings"))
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
                            std::function<void(const QJsonObject &)> done, bool flatPlaylist, bool useCache) {
    const qint64 deadlineMs = QDateTime::currentMSecsSinceEpoch() + 55000;
    if (!useCache) {
        startVideoProbeProcess(url, cookies, userAgent, flatPlaylist, true, deadlineMs, std::move(done));
        return;
    }
    constexpr qint64 kProbeCacheTtlMs = 10 * 60 * 1000;
    constexpr int kProbeCacheMax = 64;
    const QString key = videoProbeKey(url, cookies, userAgent, flatPlaylist);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const auto cached = m_videoProbeCache.constFind(key);
    if (cached != m_videoProbeCache.constEnd()) {
        if (now - cached->at < kProbeCacheTtlMs) {
            done(cached->reply);
            return;
        }
        m_videoProbeCache.remove(key);
    }
    auto pending = m_videoProbeInFlight.find(key);
    if (pending != m_videoProbeInFlight.end()) {
        // Another menu/tab/dialog is already asking for this page: share its answer.
        pending->append(std::move(done));
        return;
    }
    m_videoProbeInFlight.insert(key, QList<std::function<void(const QJsonObject &)>>{done});
    auto complete = [this, key, kProbeCacheTtlMs, kProbeCacheMax](const QJsonObject &result) {
        const qint64 finishedAt = QDateTime::currentMSecsSinceEpoch();
        if (result.value(QStringLiteral("ok")).toBool(true)) {
            if (m_videoProbeCache.size() >= kProbeCacheMax) {
                qint64 oldestAt = 0;
                bool haveOldest = false;
                QString oldestKey;
                for (auto it = m_videoProbeCache.begin(); it != m_videoProbeCache.end();) {
                    if (finishedAt - it->at >= kProbeCacheTtlMs) {
                        it = m_videoProbeCache.erase(it);
                        continue;
                    }
                    if (!haveOldest || it->at < oldestAt) {
                        oldestAt = it->at;
                        oldestKey = it.key();
                        haveOldest = true;
                    }
                    ++it;
                }
                if (!oldestKey.isEmpty())
                    m_videoProbeCache.remove(oldestKey);
            }
            m_videoProbeCache.insert(key, {result, finishedAt});
        }
        const auto callbacks = m_videoProbeInFlight.take(key);
        for (const auto &callback : callbacks)
            callback(result);
    };
    startVideoProbeProcess(url, cookies, userAgent, flatPlaylist, true, deadlineMs, std::move(complete));
}

QString Backend::videoProbeKey(const QString &url, const QString &cookies, const QString &userAgent,
                               bool flatPlaylist) const {
    const QString proxyMode = m_settings.value(QStringLiteral("proxyMode"), QStringLiteral("system")).toString();
    const QString proxyUrl = m_settings.value(QStringLiteral("proxyUrl")).toString().trimmed();
    const QByteArray cookieHash = QCryptographicHash::hash(cookies.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QStringList{flatPlaylist ? QStringLiteral("playlist") : QStringLiteral("single"), url, userAgent, proxyMode,
                       proxyUrl, QString::fromLatin1(cookieHash)}
        .join(QLatin1Char('\n'));
}

void Backend::startVideoProbeProcess(const QString &url, const QString &cookies, const QString &userAgent,
                                     bool flatPlaylist, bool allowFastPath, qint64 deadlineMs,
                                     std::function<void(const QJsonObject &)> done) {
    const auto timeoutReply = [] {
        return QJsonObject{{QStringLiteral("ok"), false},
                           {QStringLiteral("error"),
                            QJsonObject{{QStringLiteral("code"), QStringLiteral("timeout")},
                                        {QStringLiteral("message"), tr("The video site took too long to answer.")}}}};
    };
    const QString tool = QStandardPaths::findExecutable(QStringLiteral("yt-dlp"));
    if (tool.isEmpty()) {
        done(QJsonObject{{QStringLiteral("ok"), false},
                         {QStringLiteral("error"),
                          QJsonObject{{QStringLiteral("code"), QStringLiteral("yt_dlp_missing")},
                                      {QStringLiteral("message"), tr("yt-dlp is not installed.")}}}});
        return;
    }
    if (deadlineMs <= QDateTime::currentMSecsSinceEpoch()) {
        done(timeoutReply());
        return;
    }
    auto *process = new QProcess(this);
    process->setProgram(tool);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    process->setProcessEnvironment(env);
    QStringList args{QStringLiteral("-J"), QStringLiteral("--no-warnings"), QStringLiteral("--skip-download")};
    if (flatPlaylist)
        args << QStringLiteral("--flat-playlist");
    else
        args << QStringLiteral("--no-playlist");
    const QString parsedHost = QUrl(url).host().toLower();
    const bool youtubeHost = parsedHost == QStringLiteral("youtu.be")
                             || parsedHost == QStringLiteral("youtube.com")
                             || parsedHost.endsWith(QStringLiteral(".youtube.com"))
                             || parsedHost == QStringLiteral("youtube-nocookie.com")
                             || parsedHost.endsWith(QStringLiteral(".youtube-nocookie.com"));
    // yt-dlp's default YouTube clients fetch several player configs and solve a JS challenge.
    // One client returns the same quality ladder faster: visionos when anonymous, tv_samsung
    // when signed-in cookies are present (visionos rejects account cookies). Fall back to the
    // defaults if the chosen client fails.
    const bool fastYouTube = allowFastPath && !flatPlaylist && youtubeHost;
    if (fastYouTube) {
        const QString client = cookies.isEmpty() ? QStringLiteral("visionos") : QStringLiteral("tv_samsung");
        args << QStringLiteral("--extractor-args") << (QStringLiteral("youtube:player_client=") + client);
    }
    const QString proxyMode = m_settings.value(QStringLiteral("proxyMode"), QStringLiteral("system")).toString();
    const QString proxyUrl = m_settings.value(QStringLiteral("proxyUrl")).toString().trimmed();
    if (proxyMode == QStringLiteral("none"))
        args << QStringLiteral("--proxy") << QStringLiteral("");
    else if (proxyMode == QStringLiteral("custom") && !proxyUrl.isEmpty())
        args << QStringLiteral("--proxy") << proxyUrl;
    if (!cookies.isEmpty()) {
        const QString host = parsedHost;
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
    auto fallback = [this, url, cookies, userAgent, flatPlaylist, deadlineMs, done, finished, fastYouTube](
                        const QJsonObject &failure) {
        if (*finished)
            return;
        *finished = true;
        if (fastYouTube) {
            startVideoProbeProcess(url, cookies, userAgent, flatPlaylist, false, deadlineMs, done);
            return;
        }
        done(failure);
    };
    auto *timer = new QTimer(process);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, process, [process, reply, timeoutReply] {
        process->kill();
        reply(timeoutReply());
    });
    connect(process, &QProcess::finished, process,
            [this, process, reply, fallback, fastYouTube](int code, QProcess::ExitStatus status) {
                const QByteArray out = process->readAllStandardOutput();
                const QByteArray err = process->readAllStandardError();
                if (code == 0 && status == QProcess::NormalExit && !out.trimmed().isEmpty()) {
                    QJsonObject parsed = parseVideoJson(out);
                    const bool thin = parsed.value(QStringLiteral("ok")).toBool(true)
                                      && parsed.value(QStringLiteral("formats")).toArray().size() <= 2;
                    if (!parsed.value(QStringLiteral("ok")).toBool(true) || (fastYouTube && thin))
                        fallback(parsed);
                    else
                        reply(parsed);
                } else {
                    QString message = QString::fromUtf8(err).trimmed();
                    if (message.isEmpty())
                        message = tr("The video could not be read (yt-dlp exit %1).").arg(code);
                    const QStringList lines = message.split('\n');
                    fallback(QJsonObject{{QStringLiteral("ok"), false},
                                         {QStringLiteral("error"),
                                          QJsonObject{{QStringLiteral("code"), QStringLiteral("video_failed")},
                                                      {QStringLiteral("message"), lines.last()}}}});
                }
                process->deleteLater();
            });
    connect(process, &QProcess::errorOccurred, process, [process, reply, fallback](QProcess::ProcessError error) {
        if (process->state() != QProcess::NotRunning)
            return;
        const QString message = error == QProcess::FailedToStart
                                    ? tr("yt-dlp could not be started.")
                                    : process->errorString();
        const QJsonObject failure{{QStringLiteral("ok"), false},
                                  {QStringLiteral("error"),
                                   QJsonObject{{QStringLiteral("code"), QStringLiteral("video_failed")},
                                               {QStringLiteral("message"), message}}}};
        if (error == QProcess::FailedToStart)
            reply(failure);
        else
            fallback(failure);
        process->deleteLater();
    });
    timer->start(static_cast<int>(qMax<qint64>(1, deadlineMs - QDateTime::currentMSecsSinceEpoch())));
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
    QString webpageUrl = root.value(QStringLiteral("webpage_url")).toString();
    if (webpageUrl.isEmpty())
        webpageUrl = root.value(QStringLiteral("original_url")).toString();
    if (!webpageUrl.isEmpty())
        answer.insert(QStringLiteral("url"), webpageUrl);
    // "id" is reserved for the request/reply envelope correlation id in the native host.
    if (!root.value(QStringLiteral("id")).toString().isEmpty())
        answer.insert(QStringLiteral("videoId"), root.value(QStringLiteral("id")).toString());
    answer.insert(QStringLiteral("formats"), QJsonArray::fromVariantList(formatsOut));
    QSet<QString> subtitleLangs;
    for (const QString &key : root.value(QStringLiteral("subtitles")).toObject().keys())
        subtitleLangs.insert(key);
    for (const QString &key : root.value(QStringLiteral("automatic_captions")).toObject().keys())
        subtitleLangs.insert(key);
    QStringList subtitleList = subtitleLangs.values();
    std::sort(subtitleList.begin(), subtitleList.end());
    if (subtitleList.size() > 40)
        subtitleList = subtitleList.mid(0, 40);
    answer.insert(QStringLiteral("subtitles"), QJsonArray::fromStringList(subtitleList));
    const int chapterCount = root.value(QStringLiteral("chapters")).toArray().size();
    if (chapterCount > 0)
        answer.insert(QStringLiteral("chapters"), chapterCount);
    const QJsonArray entries = root.value(QStringLiteral("entries")).toArray();
    if (!entries.isEmpty()) {
        QVariantList playlist;
        for (const QJsonValue &value : entries) {
            if (playlist.size() >= 200)
                break;
            const QJsonObject entry = value.toObject();
            QVariantMap item;
            item.insert(QStringLiteral("id"), entry.value(QStringLiteral("id")).toString());
            item.insert(QStringLiteral("title"), entry.value(QStringLiteral("title")).toString());
            item.insert(QStringLiteral("url"), entry.value(QStringLiteral("url")).toString());
            item.insert(QStringLiteral("duration"), entry.value(QStringLiteral("duration")).toDouble());
            playlist << item;
        }
        answer.insert(QStringLiteral("playlist"), QJsonArray::fromVariantList(playlist));
    }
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
    const CappedBodyPtr body = std::make_shared<CappedBody>();
    attachCappedBody(networkReply, this, body, kManifestLimit);
    connect(networkReply, &QNetworkReply::finished, this, [reply, networkReply, body, url] {
        finishCappedBody(networkReply, body, kManifestLimit);
        if (body->overflow) {
            reply(QJsonObject{{QStringLiteral("ok"), false},
                              {QStringLiteral("error"),
                               QJsonObject{{QStringLiteral("code"), QStringLiteral("stream_failed")},
                                           {QStringLiteral("message"), QStringLiteral("The manifest is too large.")}}}});
            networkReply->deleteLater();
            return;
        }
        const QByteArray data = body->data;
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
        const auto parseAttrs = [](const QString &attrs) {
            QHash<QString, QString> values;
            static const QRegularExpression attr(QStringLiteral("([A-Za-z0-9-]+)=\"([^\"]*)\"|([A-Za-z0-9-]+)=([^,]*)"));
            auto it = attr.globalMatch(attrs);
            while (it.hasNext()) {
                const auto match = it.next();
                const QString key = match.captured(1).isEmpty() ? match.captured(3) : match.captured(1);
                const QString value = match.captured(1).isEmpty() ? match.captured(4) : match.captured(2);
                values.insert(key.toUpper(), value.trimmed());
            }
            return values;
        };
        if (text.contains(QStringLiteral("#EXTM3U"))) {
            const QStringList lines = text.split('\n');
            int index = 0;
            for (int i = 0; i < lines.size(); ++i) {
                const QString line = lines.at(i).trimmed();
                if (line.startsWith(QStringLiteral("#EXT-X-MEDIA:"))) {
                    const QHash<QString, QString> values = parseAttrs(line.mid(13));
                    const QString type = values.value(QStringLiteral("TYPE")).toUpper();
                    const QString uri = values.value(QStringLiteral("URI"));
                    if (uri.isEmpty() || variants.size() >= 100)
                        continue;
                    if (type != QStringLiteral("AUDIO") && type != QStringLiteral("SUBTITLES")
                        && type != QStringLiteral("CLOSED-CAPTIONS"))
                        continue;
                    QVariantMap variant;
                    variant.insert(QStringLiteral("index"), index++);
                    variant.insert(QStringLiteral("url"), QUrl(url).resolved(QUrl(uri)).toString());
                    variant.insert(QStringLiteral("kind"),
                                   type == QStringLiteral("AUDIO") ? QStringLiteral("audio")
                                                                   : QStringLiteral("subtitles"));
                    if (!values.value(QStringLiteral("LANGUAGE")).isEmpty())
                        variant.insert(QStringLiteral("language"), values.value(QStringLiteral("LANGUAGE")));
                    if (!values.value(QStringLiteral("NAME")).isEmpty())
                        variant.insert(QStringLiteral("label"), values.value(QStringLiteral("NAME")));
                    if (!values.value(QStringLiteral("GROUP-ID")).isEmpty())
                        variant.insert(QStringLiteral("group"), values.value(QStringLiteral("GROUP-ID")));
                    variant.insert(QStringLiteral("default"), values.value(QStringLiteral("DEFAULT")).compare(
                        QStringLiteral("YES"), Qt::CaseInsensitive) == 0);
                    variants << variant;
                    continue;
                }
                if (!line.startsWith(QStringLiteral("#EXT-X-STREAM-INF:")))
                    continue;
                const QHash<QString, QString> values = parseAttrs(line.mid(18));
                QString uri;
                for (int j = i + 1; j < lines.size(); ++j) {
                    const QString candidate = lines.at(j).trimmed();
                    if (!candidate.isEmpty() && !candidate.startsWith('#')) {
                        uri = candidate;
                        break;
                    }
                }
                if (uri.isEmpty() || variants.size() >= 100)
                    continue;
                QVariantMap variant;
                variant.insert(QStringLiteral("index"), index++);
                variant.insert(QStringLiteral("kind"), QStringLiteral("video"));
                variant.insert(QStringLiteral("url"), QUrl(url).resolved(QUrl(uri)).toString());
                if (!values.value(QStringLiteral("BANDWIDTH")).isEmpty())
                    variant.insert(QStringLiteral("bandwidth"), values.value(QStringLiteral("BANDWIDTH")).toLongLong());
                const auto res = QRegularExpression(QStringLiteral("(\\d+)x(\\d+)"))
                                     .match(values.value(QStringLiteral("RESOLUTION")));
                if (res.hasMatch()) {
                    variant.insert(QStringLiteral("width"), res.captured(1).toInt());
                    variant.insert(QStringLiteral("height"), res.captured(2).toInt());
                }
                if (!values.value(QStringLiteral("NAME")).isEmpty())
                    variant.insert(QStringLiteral("label"), values.value(QStringLiteral("NAME")));
                if (!values.value(QStringLiteral("AUDIO")).isEmpty())
                    variant.insert(QStringLiteral("audioGroup"), values.value(QStringLiteral("AUDIO")));
                if (!values.value(QStringLiteral("SUBTITLES")).isEmpty())
                    variant.insert(QStringLiteral("subtitlesGroup"), values.value(QStringLiteral("SUBTITLES")));
                variants << variant;
            }
        } else if (text.contains(QStringLiteral("<MPD"))) {
            static const QRegularExpression adaptation(
                QStringLiteral("<AdaptationSet\\b([^>]*)>([\\s\\S]*?)</AdaptationSet>"));
            static const QRegularExpression representation(
                QStringLiteral("<Representation\\b([^>]*)>([\\s\\S]*?)</Representation>"));
            auto adaptIt = adaptation.globalMatch(text);
            int index = 0;
            auto addRepresentation = [&](const QHash<QString, QString> &values, const QString &body,
                                         const QHash<QString, QString> &setValues) {
                if (variants.size() >= 100)
                    return;
                const auto base = QRegularExpression(QStringLiteral("<BaseURL>([^<]+)</BaseURL>")).match(body);
                QVariantMap variant;
                variant.insert(QStringLiteral("index"), index++);
                if (base.hasMatch())
                    variant.insert(QStringLiteral("url"), QUrl(url).resolved(QUrl(base.captured(1).trimmed())).toString());
                else
                    variant.insert(QStringLiteral("url"), url);
                const QString mime = values.value(QStringLiteral("MIMETYPE"), setValues.value(QStringLiteral("MIMETYPE"))).toLower();
                const QString contentType = setValues.value(QStringLiteral("CONTENTTYPE")).toLower();
                const QString kind = contentType.contains(QStringLiteral("audio")) || mime.startsWith(QStringLiteral("audio/"))
                    ? QStringLiteral("audio")
                    : contentType.contains(QStringLiteral("text")) || mime.contains(QStringLiteral("ttml"))
                              || mime.contains(QStringLiteral("vtt"))
                          ? QStringLiteral("subtitles")
                          : QStringLiteral("video");
                variant.insert(QStringLiteral("kind"), kind);
                const QString lang = setValues.value(QStringLiteral("LANG"));
                if (!lang.isEmpty())
                    variant.insert(QStringLiteral("language"), lang);
                const QString label = setValues.value(QStringLiteral("LABEL"));
                if (!label.isEmpty())
                    variant.insert(QStringLiteral("label"), label);
                if (!values.value(QStringLiteral("BANDWIDTH")).isEmpty())
                    variant.insert(QStringLiteral("bandwidth"), values.value(QStringLiteral("BANDWIDTH")).toLongLong());
                if (!values.value(QStringLiteral("WIDTH")).isEmpty())
                    variant.insert(QStringLiteral("width"), values.value(QStringLiteral("WIDTH")).toInt());
                if (!values.value(QStringLiteral("HEIGHT")).isEmpty())
                    variant.insert(QStringLiteral("height"), values.value(QStringLiteral("HEIGHT")).toInt());
                variants << variant;
            };
            if (adaptIt.hasNext()) {
                while (adaptIt.hasNext()) {
                    const auto match = adaptIt.next();
                    const QHash<QString, QString> setValues = parseAttrs(match.captured(1));
                    auto repIt = representation.globalMatch(match.captured(2));
                    while (repIt.hasNext()) {
                        const auto rep = repIt.next();
                        addRepresentation(parseAttrs(rep.captured(1)), rep.captured(2), setValues);
                    }
                }
            } else {
                auto it = representation.globalMatch(text);
                while (it.hasNext()) {
                    const auto match = it.next();
                    addRepresentation(parseAttrs(match.captured(1)), match.captured(2), {});
                }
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
    const CappedBodyPtr body = std::make_shared<CappedBody>();
    attachCappedBody(reply, this, body, kGrabPageLimit);
    connect(reply, &QNetworkReply::finished, this, [this, reply, body, page] {
        reply->deleteLater();
        if (!m_grabActive)
            return;
        ++m_grabPages;
        finishCappedBody(reply, body, kGrabPageLimit);
        if (body->overflow) {
            m_grabActive = false;
            emit grabbingChanged();
            emit grabFailed(tr("A page is too large to scan."));
            return;
        }
        const QByteArray &data = body->data;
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
    const QString sharedPackageId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    for (const QVariant &entry : urls) {
        QVariantMap item = entry.toMap();
        if (item.value(QStringLiteral("url")).toString().trimmed().isEmpty())
            continue;
        if (item.value(QStringLiteral("packageName")).toString().trimmed().isEmpty() && !cleanPkg.isEmpty())
            item.insert(QStringLiteral("packageName"), cleanPkg);
        if (!item.value(QStringLiteral("packageName")).toString().trimmed().isEmpty()
            && item.value(QStringLiteral("packageId")).toString().trimmed().isEmpty())
            item.insert(QStringLiteral("packageId"), sharedPackageId);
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
    QStringList errors;
    for (const QVariant &value : urls) {
        const QString url = value.toString().trimmed();
        if (url.isEmpty())
            continue;
        QVariantMap fields;
        fields.insert(QStringLiteral("url"), url);
        fields.insert(QStringLiteral("source"), QStringLiteral("drop"));
        const QUrl parsed(url);
        if (parsed.isValid() && parsed.scheme().toLower() == QStringLiteral("file")) {
            const QString local = parsed.toLocalFile();
            if (local.endsWith(QStringLiteral(".torrent"), Qt::CaseInsensitive))
                fields.insert(QStringLiteral("torrentFile"), local);
        }
        const QVariantMap result = addDownloadChecked(fields);
        if (!result.value(QStringLiteral("id")).toString().isEmpty()) {
            ++count;
        } else if (!result.value(QStringLiteral("errorMessage")).toString().isEmpty()) {
            errors << result.value(QStringLiteral("errorMessage")).toString();
        }
    }
    if (count > 0)
        notify(tr("Queued %n link(s)", "", count), QStringLiteral("success"));
    if (!errors.isEmpty())
        notify(errors.first(), count > 0 ? QStringLiteral("info") : QStringLiteral("error"));
}
