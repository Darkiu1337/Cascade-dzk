#include "torrentengine.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QHostAddress>
#include <QTcpServer>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <functional>
#include <chrono>
#include <vector>

#ifdef CASCADE_HAVE_LIBTORRENT
#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/download_priority.hpp>
#include <libtorrent/error_code.hpp>
#include <libtorrent/hex.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/torrent_flags.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/read_resume_data.hpp>
#include <libtorrent/write_resume_data.hpp>
static void applyManifestToAtp(lt::add_torrent_params &atp, const lt::torrent_info &info, const QJsonArray &files);
static void applyProxyToPack(lt::settings_pack &pack, const QVariantMap &proxy);
#endif

namespace {

constexpr qint64 kTorrentFileLimit = 10 * 1024 * 1024;
constexpr int kMaxTorrentFiles = 20000;
constexpr qint64 kMetadataTimeoutMs = 45000;
constexpr qint64 kProgressMs = 400;
constexpr qint64 kStateSaveMs = 15000;

QString dataDirectory() {
    const QString overrideDir = qEnvironmentVariable("CASCADE_DATA_DIR");
    const QString base = overrideDir.isEmpty()
                             ? QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                                   + QStringLiteral("/cascade")
                             : overrideDir;
    return base + QStringLiteral("/torrents");
}

QVariantMap errorMap(const QString &code) {
    return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("errorCode"), code}};
}

#ifdef CASCADE_HAVE_LIBTORRENT

QString hashV1Hex(const lt::info_hash_t &hashes) {
    return hashes.has_v1() ? QString::fromLatin1(QByteArray(hashes.v1.data(), 20).toHex()) : QString();
}

QString hashV2Hex(const lt::info_hash_t &hashes) {
    return hashes.has_v2() ? QString::fromLatin1(QByteArray(hashes.v2.data(), 32).toHex()) : QString();
}

QString hashHex(const lt::info_hash_t &hashes) {
    if (hashes.has_v1())
        return hashV1Hex(hashes);
    if (hashes.has_v2())
        return hashV2Hex(hashes);
    return {};
}

QStringList hashKeyList(const lt::info_hash_t &hashes) {
    QStringList keys;
    if (hashes.has_v1())
        keys << hashV1Hex(hashes);
    if (hashes.has_v2())
        keys << hashV2Hex(hashes);
    return keys;
}

bool safeComponent(const QString &part) {
    return !part.isEmpty() && part != QStringLiteral(".") && part != QStringLiteral("..")
           && !part.contains(QLatin1Char('/')) && !part.contains(QLatin1Char('\\'))
           && !part.contains(QChar(0));
}

QString normalizeSaveDir(const QString &raw) {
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
    if ((!checkedDirs || !checkedDirs->contains(base))) {
        if (QFileInfo(base).isSymLink())
            return true;
        if (checkedDirs)
            checkedDirs->insert(base);
    }
    const QStringList parts = relative.split(QLatin1Char('/'), Qt::KeepEmptyParts);
    QString current = base;
    for (int i = 0; i < parts.size(); ++i) {
        const QString &part = parts.at(i);
        if (!safeComponent(part))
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

bool validTaskPaths(const TorrentTask &task, QString *normalizedSave = nullptr) {
    const QString cleanSave = normalizeSaveDir(task.saveDir);
    if (cleanSave.isEmpty())
        return false;
    const QFileInfo saveInfo(cleanSave);
    if (saveInfo.isSymLink())
        return false;
    if (saveInfo.exists() && !saveInfo.isDir())
        return false;
    if (!task.rootName.isEmpty() && !safeComponent(task.rootName))
        return false;
    if (normalizedSave)
        *normalizedSave = cleanSave;
    QSet<QString> checkedDirs;
    checkedDirs.insert(cleanSave);
    for (const QJsonValue &value : task.files) {
        const QString rel = value.toObject().value(QStringLiteral("path")).toString();
        if (rel.isEmpty())
            return false;
        const QStringList parts = rel.split(QLatin1Char('/'), Qt::KeepEmptyParts);
        for (const QString &part : parts) {
            if (!safeComponent(part))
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

bool validateRawTorrentPaths(const lt::torrent_info &info, QString *errorCode) {
    if (info.metadata_size() <= 0 || info.metadata_size() > kTorrentFileLimit) {
        if (errorCode)
            *errorCode = info.metadata_size() > kTorrentFileLimit ? QStringLiteral("torrent_too_large")
                                                                 : QStringLiteral("unreadable_torrent");
        return false;
    }
    const auto raw = info.metadata();
    lt::error_code ec;
    const lt::bdecode_node node = lt::bdecode(
        lt::span<char const>(raw.get(), info.metadata_size()), ec);
    if (ec || node.type() != lt::bdecode_node::dict_t) {
        if (errorCode)
            *errorCode = QStringLiteral("unreadable_torrent");
        return false;
    }
    const auto name = node.dict_find_string("name");
    if (!name || name.string_length() <= 0) {
        if (errorCode)
            *errorCode = QStringLiteral("invalid_torrent_path");
        return false;
    }
    const QString root = QString::fromUtf8(name.string_ptr(), static_cast<int>(name.string_length()));
    if (!safeComponent(root) || root.contains(QChar(0))) {
        if (errorCode)
            *errorCode = QStringLiteral("invalid_torrent_path");
        return false;
    }
    const auto files = node.dict_find_list("files");
    if (!files) {
        const auto tree = node.dict_find_dict("file tree");
        if (!tree)
            return true;
        QSet<QString> paths;
        QSet<QString> directoryPrefixes;
        int rawRealCount = 0;
        bool invalid = false;
        std::function<void(lt::bdecode_node const &, const QStringList &)> walk =
            [&](lt::bdecode_node const &dict, const QStringList &parts) {
                if (invalid || dict.type() != lt::bdecode_node::dict_t)
                    return;
                for (int i = 0; i < dict.dict_size() && !invalid; ++i) {
                    const auto pair = dict.dict_at(i);
                    const QString key = QString::fromUtf8(pair.first.data(),
                                                          static_cast<int>(pair.first.size()));
                    if (key.isEmpty()) {
                        const auto leaf = pair.second;
                        if (parts.isEmpty() || leaf.type() != lt::bdecode_node::dict_t) {
                            invalid = true;
                            return;
                        }
                        if (++rawRealCount > kMaxTorrentFiles) {
                            invalid = true;
                            return;
                        }
                        const auto attr = leaf.dict_find_string("attr");
                        if (attr && attr.string_length() > 0) {
                            const std::string attrStr(attr.string_ptr(),
                                                      static_cast<size_t>(attr.string_length()));
                            if (attrStr.find('p') != std::string::npos)
                                continue;
                            if (attrStr.find('l') != std::string::npos) {
                                invalid = true;
                                return;
                            }
                        }
                        if (leaf.dict_find("symlink path")) {
                            invalid = true;
                            return;
                        }
                        for (const QString &part : parts) {
                            if (!safeComponent(part)) {
                                invalid = true;
                                return;
                            }
                        }
                        QString prefix = root;
                        QString normalized;
                        for (int p = 0; p < parts.size(); ++p) {
                            prefix += QLatin1Char('/') + parts.at(p);
                            if (p < parts.size() - 1) {
                                if (paths.contains(prefix)) {
                                    invalid = true;
                                    return;
                                }
                                directoryPrefixes.insert(prefix);
                            } else {
                                normalized = prefix;
                            }
                        }
                        if (paths.contains(normalized) || directoryPrefixes.contains(normalized)) {
                            invalid = true;
                            return;
                        }
                        paths.insert(normalized);
                    } else {
                        if (!safeComponent(key) || pair.second.type() != lt::bdecode_node::dict_t) {
                            invalid = true;
                            return;
                        }
                        QStringList next = parts;
                        next << key;
                        walk(pair.second, next);
                    }
                }
            };
        walk(tree, {});
        if (invalid) {
            if (errorCode)
                *errorCode = rawRealCount > kMaxTorrentFiles ? QStringLiteral("too_many_files")
                                                            : QStringLiteral("invalid_torrent_path");
            return false;
        }
        return true;
    }
    if (files.list_size() > kMaxTorrentFiles) {
        if (errorCode)
            *errorCode = QStringLiteral("too_many_files");
        return false;
    }
    QSet<QString> paths;
    QSet<QString> directoryPrefixes;
    for (int i = 0; i < files.list_size(); ++i) {
        const auto file = files.list_at(i);
        if (file.type() != lt::bdecode_node::dict_t) {
            if (errorCode)
                *errorCode = QStringLiteral("invalid_torrent_path");
            return false;
        }
        const auto attr = file.dict_find_string("attr");
        if (attr && attr.string_length() > 0) {
            const std::string attrStr(attr.string_ptr(), static_cast<size_t>(attr.string_length()));
            if (attrStr.find('p') != std::string::npos)
                continue;
        }
        const auto pathList = file.dict_find_list("path");
        if (!pathList || pathList.list_size() <= 0) {
            if (errorCode)
                *errorCode = QStringLiteral("invalid_torrent_path");
            return false;
        }
        QStringList parts;
        for (int p = 0; p < pathList.list_size(); ++p) {
            const auto partNode = pathList.list_at(p);
            if (partNode.type() != lt::bdecode_node::string_t || partNode.string_length() <= 0) {
                if (errorCode)
                    *errorCode = QStringLiteral("invalid_torrent_path");
                return false;
            }
            const QString part = QString::fromUtf8(partNode.string_ptr(),
                                                   static_cast<int>(partNode.string_length()));
            if (!safeComponent(part)) {
                if (errorCode)
                    *errorCode = QStringLiteral("invalid_torrent_path");
                return false;
            }
            parts << part;
        }
        QString prefix = root;
        QString normalized;
        for (int p = 0; p < parts.size(); ++p) {
            prefix += QLatin1Char('/') + parts.at(p);
            if (p < parts.size() - 1) {
                if (paths.contains(prefix)) {
                    if (errorCode)
                        *errorCode = QStringLiteral("invalid_torrent_path");
                    return false;
                }
                directoryPrefixes.insert(prefix);
            } else {
                normalized = prefix;
            }
        }
        if (paths.contains(normalized) || directoryPrefixes.contains(normalized)) {
            if (errorCode)
                *errorCode = QStringLiteral("invalid_torrent_path");
            return false;
        }
        paths.insert(normalized);
    }
    return true;
}

bool validateTorrentInfo(const lt::torrent_info &info, QJsonArray *filesOut, QString *rootOut,
                         qint64 *totalOut, QString *errorCode) {
    const int count = info.num_files();
    if (count <= 0) {
        if (errorCode)
            *errorCode = QStringLiteral("unreadable_torrent");
        return false;
    }
    if (count > kMaxTorrentFiles) {
        if (errorCode)
            *errorCode = QStringLiteral("too_many_files");
        return false;
    }
    const QString root = QString::fromStdString(info.name());
    if (!safeComponent(root)) {
        if (errorCode)
            *errorCode = QStringLiteral("invalid_torrent_path");
        return false;
    }
    QJsonArray files;
    QSet<QString> paths;
    QSet<QString> directoryPrefixes;
    qint64 total = 0;
    int realCount = 0;
    for (int i = 0; i < count; ++i) {
        const lt::file_index_t index{i};
        if (info.files().pad_file_at(index))
            continue;
        ++realCount;
        if (!info.files().symlink(index).empty()) {
            if (errorCode)
                *errorCode = QStringLiteral("invalid_torrent_path");
            return false;
        }
        const QString raw = QString::fromStdString(info.files().file_path(index));
        if (raw.isEmpty() || raw.contains(QChar(0)) || raw.startsWith(QLatin1Char('/'))
            || raw.contains(QLatin1Char('\\'))) {
            if (errorCode)
                *errorCode = QStringLiteral("invalid_torrent_path");
            return false;
        }
        const QStringList parts = raw.split(QLatin1Char('/'), Qt::KeepEmptyParts);
        if (parts.isEmpty() || !safeComponent(parts.first()) || parts.first() != root) {
            if (errorCode)
                *errorCode = QStringLiteral("invalid_torrent_path");
            return false;
        }
        QString prefix;
        QString normalized;
        for (int p = 0; p < parts.size(); ++p) {
            if (!safeComponent(parts.at(p))) {
                if (errorCode)
                    *errorCode = QStringLiteral("invalid_torrent_path");
                return false;
            }
            if (p == 0)
                prefix = parts.at(p);
            else
                prefix += QLatin1Char('/') + parts.at(p);
            if (p < parts.size() - 1) {
                if (paths.contains(prefix)) {
                    if (errorCode)
                        *errorCode = QStringLiteral("invalid_torrent_path");
                    return false;
                }
                directoryPrefixes.insert(prefix);
            } else {
                normalized = prefix;
            }
        }
        if (paths.contains(normalized) || directoryPrefixes.contains(normalized)) {
            if (errorCode)
                *errorCode = QStringLiteral("invalid_torrent_path");
            return false;
        }
        paths.insert(normalized);
        const qint64 size = info.files().file_size(index);
        if (size < 0) {
            if (errorCode)
                *errorCode = QStringLiteral("invalid_torrent_path");
            return false;
        }
        total += size;
        QJsonObject entry;
        entry.insert(QStringLiteral("index"), i);
        entry.insert(QStringLiteral("path"), normalized);
        entry.insert(QStringLiteral("size"), static_cast<double>(size));
        entry.insert(QStringLiteral("selected"), true);
        files.append(entry);
    }
    if (realCount <= 0) {
        if (errorCode)
            *errorCode = QStringLiteral("unreadable_torrent");
        return false;
    }
    if (filesOut)
        *filesOut = files;
    if (rootOut)
        *rootOut = root;
    if (totalOut)
        *totalOut = total;
    return true;
}

std::shared_ptr<lt::torrent_info> loadTorrentBytes(const QByteArray &data, QString *errorCode) {
    if (data.size() > kTorrentFileLimit) {
        if (errorCode)
            *errorCode = QStringLiteral("torrent_too_large");
        return nullptr;
    }
    try {
        lt::load_torrent_limits limits;
        limits.max_buffer_size = static_cast<int>(kTorrentFileLimit);
        auto info = std::make_shared<lt::torrent_info>(
            lt::span<char const>(data.constData(), data.size()), limits, lt::from_span);
        if (!info->is_valid()) {
            if (errorCode)
                *errorCode = QStringLiteral("unreadable_torrent");
            return nullptr;
        }
        return info;
    } catch (...) {
        if (errorCode)
            *errorCode = QStringLiteral("unreadable_torrent");
        return nullptr;
    }
}

bool writePrivateFile(const QString &path, const QByteArray &data) {
    if (path.isEmpty())
        return false;
    const QFileInfo info(path);
    QDir dir(info.absolutePath());
    if (!dir.exists() && !QDir().mkpath(dir.absolutePath()))
        return false;
    QFile::setPermissions(dir.absolutePath(), QFileDevice::ReadOwner | QFileDevice::WriteOwner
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

bool readSmallFile(const QString &path, QByteArray *out, qint64 limit = kTorrentFileLimit) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    if (file.size() > limit)
        return false;
    *out = file.readAll();
    return out->size() <= limit;
}

QJsonObject manifestEntry(const QString &path, qint64 size, bool selected) {
    QJsonObject entry;
    entry.insert(QStringLiteral("path"), path);
    entry.insert(QStringLiteral("size"), static_cast<double>(size));
    entry.insert(QStringLiteral("selected"), selected);
    return entry;
}

#endif // CASCADE_HAVE_LIBTORRENT

} // namespace

struct TorrentEngine::Impl {
#ifdef CASCADE_HAVE_LIBTORRENT
    struct Task {
        TorrentTask spec;
        lt::torrent_handle handle;
        QJsonArray files;
        QStringList hashKeys;
        bool metadataReceived = false;
        bool awaitingConfirm = false;
        bool paused = false;
        bool seeding = false;
        bool terminal = false;
        QString reportedState;
        qint64 addedMs = 0;
        qint64 lastEmitMs = 0;
        qint64 lastSaveMs = 0;
        qint64 lastTrackerMs = 0;
        QString tracker;
        int trackerCount = 0;
        qint64 received = 0;
        qint64 size = -1;
        qint64 uploaded = 0;
        qint64 downloaded = 0;
        qint64 seedSeconds = 0;
        qint64 seedBaseSeconds = 0;
        qint64 seedStartedMs = 0;
        qint64 counterUploaded = 0;
        qint64 counterDownloaded = 0;
        qint64 lastSessionUpload = 0;
        qint64 lastSessionDownload = 0;

        void observeCounters(const lt::torrent_status &status) {
            const qint64 sessionUpload = status.total_payload_upload;
            const qint64 sessionDownload = status.total_payload_download;
            if (sessionUpload >= lastSessionUpload)
                counterUploaded += sessionUpload - lastSessionUpload;
            else
                counterUploaded += sessionUpload;
            lastSessionUpload = sessionUpload;
            if (sessionDownload >= lastSessionDownload)
                counterDownloaded += sessionDownload - lastSessionDownload;
            else
                counterDownloaded += sessionDownload;
            lastSessionDownload = sessionDownload;
            uploaded = counterUploaded;
            downloaded = counterDownloaded;
        }
    };

    std::unique_ptr<lt::session> session;
    QTimer *timer = nullptr;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    std::shared_ptr<std::atomic<bool>> alertQueued = std::make_shared<std::atomic<bool>>(false);
    QString selectedId;
    QHash<QString, Task> tasks;
    QHash<QString, QString> hashToId;
    QHash<QString, QString> pendingRemovals;
    QHash<QString, qint64> pendingRemovalAt;
    QHash<QString, QString> pendingDiscards;
    QHash<QString, qint64> pendingDiscardAt;

    void forgetHashKeys(const QStringList &keys) {
        for (const QString &key : keys)
            hashToId.remove(key);
    }
    bool dht = true;
    bool pex = true;
    bool lsd = false;
    bool upnp = false;
    bool natpmp = false;
    qint64 uploadLimit = 0;
    qint64 downloadLimit = 0;
    QString seedMode = QStringLiteral("off");
    double seedRatio = 1.0;
    int seedMinutes = 60;
    QVariantMap proxy{{QStringLiteral("type"), QStringLiteral("none")}};
    int requestedListenPort = 0;
    QString listenInterfaces = QStringLiteral("0.0.0.0:0,[::]:0");
    QString dataDir;

    QString privateTorrentPath(const Task &task) const {
        if (!task.spec.privateTorrentPath.isEmpty())
            return task.spec.privateTorrentPath;
        return dataDir + QLatin1Char('/') + task.spec.id + QStringLiteral(".torrent");
    }

    QString privateResumePath(const Task &task) const {
        if (!task.spec.privateResumePath.isEmpty())
            return task.spec.privateResumePath;
        return dataDir + QLatin1Char('/') + task.spec.id + QStringLiteral(".fastresume");
    }
#endif
};

TorrentEngine::TorrentEngine(QObject *parent) : QObject(parent), m_impl(new Impl) {}

TorrentEngine::~TorrentEngine() = default;

bool TorrentEngine::available() {
#ifdef CASCADE_HAVE_LIBTORRENT
    return true;
#else
    return false;
#endif
}

QString TorrentEngine::privateDirectory() {
    return dataDirectory();
}

QVariantMap TorrentEngine::inspectMagnet(const QString &uri) {
#ifdef CASCADE_HAVE_LIBTORRENT
    const QString trimmed = uri.trimmed();
    if (!trimmed.startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive))
        return errorMap(QStringLiteral("invalid_magnet"));
    lt::error_code ec;
    const lt::add_torrent_params params = lt::parse_magnet_uri(trimmed.toStdString(), ec);
    if (ec || (!params.info_hashes.has_v1() && !params.info_hashes.has_v2()))
        return errorMap(QStringLiteral("invalid_magnet"));
    const QString hash = hashHex(params.info_hashes);
    if (hash.isEmpty())
        return errorMap(QStringLiteral("invalid_magnet"));
    QVariantMap out{{QStringLiteral("ok"), true},
                    {QStringLiteral("infoHash"), hash},
                    {QStringLiteral("hashV1"), hashV1Hex(params.info_hashes)},
                    {QStringLiteral("hashV2"), hashV2Hex(params.info_hashes)},
                    {QStringLiteral("rootName"), QString::fromStdString(params.name)}};
    return out;
#else
    Q_UNUSED(uri);
    return errorMap(QStringLiteral("unsupported"));
#endif
}

QVariantMap TorrentEngine::inspectTorrentFile(const QString &path) {
#ifdef CASCADE_HAVE_LIBTORRENT
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile())
        return errorMap(QStringLiteral("unreadable_torrent"));
    if (info.size() > kTorrentFileLimit)
        return errorMap(QStringLiteral("torrent_too_large"));
    QByteArray data;
    if (!readSmallFile(path, &data))
        return errorMap(QStringLiteral("unreadable_torrent"));
    QString errorCode;
    auto parsed = loadTorrentBytes(data, &errorCode);
    if (!parsed)
        return errorMap(errorCode);
    if (!validateRawTorrentPaths(*parsed, &errorCode))
        return errorMap(errorCode);
    QJsonArray files;
    QString root;
    qint64 total = 0;
    if (!validateTorrentInfo(*parsed, &files, &root, &total, &errorCode))
        return errorMap(errorCode);
    QVariantMap out{{QStringLiteral("ok"), true},
                    {QStringLiteral("infoHash"), hashHex(parsed->info_hashes())},
                    {QStringLiteral("hashV1"), hashV1Hex(parsed->info_hashes())},
                    {QStringLiteral("hashV2"), hashV2Hex(parsed->info_hashes())},
                    {QStringLiteral("rootName"), root},
                    {QStringLiteral("files"), files.toVariantList()},
                    {QStringLiteral("size"), static_cast<double>(total)},
                    {QStringLiteral("fileCount"), files.size()}};
    return out;
#else
    Q_UNUSED(path);
    return errorMap(QStringLiteral("unsupported"));
#endif
}

void TorrentEngine::start() {
#ifdef CASCADE_HAVE_LIBTORRENT
    if (m_impl->session)
        return;
    m_impl->dataDir = privateDirectory();
    QDir().mkpath(m_impl->dataDir);
    QFile::setPermissions(m_impl->dataDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                                   | QFileDevice::ExeOwner);
    lt::settings_pack pack;
    pack.set_int(lt::settings_pack::alert_mask,
                 lt::alert_category::error | lt::alert_category::status | lt::alert_category::storage
                     | lt::alert_category::file_progress);
    pack.set_int(lt::settings_pack::max_metadata_size, static_cast<int>(kTorrentFileLimit));
    pack.set_str(lt::settings_pack::listen_interfaces, m_impl->listenInterfaces.toStdString());
    pack.set_bool(lt::settings_pack::enable_dht, m_impl->dht);
    pack.set_bool(lt::settings_pack::enable_lsd, m_impl->lsd);
    pack.set_bool(lt::settings_pack::enable_upnp, m_impl->upnp);
    pack.set_bool(lt::settings_pack::enable_natpmp, m_impl->natpmp);
    pack.set_int(lt::settings_pack::download_rate_limit, static_cast<int>(qMin<qint64>(m_impl->downloadLimit, 2000000000LL)));
    pack.set_int(lt::settings_pack::upload_rate_limit, static_cast<int>(qMin<qint64>(m_impl->uploadLimit, 2000000000LL)));
    pack.set_int(lt::settings_pack::active_downloads, -1);
    pack.set_int(lt::settings_pack::active_seeds, -1);
    pack.set_int(lt::settings_pack::active_limit, -1);
    m_impl->session = std::make_unique<lt::session>(pack);
    m_impl->alive->store(true);
    m_impl->alertQueued->store(false);
    auto alive = m_impl->alive;
    auto alertQueued = m_impl->alertQueued;
    m_impl->session->set_alert_notify([this, alive, alertQueued] {
        if (!alive->load(std::memory_order_acquire))
            return;
        if (alertQueued->exchange(true, std::memory_order_acq_rel))
            return;
        QMetaObject::invokeMethod(this, [this, alive, alertQueued] {
            alertQueued->store(false, std::memory_order_release);
            if (!alive->load(std::memory_order_acquire))
                return;
            drainAlerts();
        }, Qt::QueuedConnection);
    });
    m_impl->timer = new QTimer(this);
    m_impl->timer->setInterval(static_cast<int>(kProgressMs));
    m_impl->timer->setTimerType(Qt::CoarseTimer);
    connect(m_impl->timer, &QTimer::timeout, this, &TorrentEngine::onStatsTick);
    scheduleTimer();
#endif
}

void TorrentEngine::scheduleTimer() {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    if (!impl.timer)
        return;
    const bool busy = !impl.tasks.isEmpty() || !impl.pendingRemovals.isEmpty() || !impl.pendingDiscards.isEmpty();
    if (busy) {
        if (!impl.timer->isActive())
            impl.timer->start();
    } else if (impl.timer->isActive()) {
        impl.timer->stop();
    }
#endif
}

void TorrentEngine::drainAlerts() {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    if (!impl.session)
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    std::vector<lt::alert *> alerts;
    impl.session->pop_alerts(&alerts);
    for (lt::alert *alert : alerts) {
        if (auto *upd = lt::alert_cast<lt::state_update_alert>(alert)) {
            for (const lt::torrent_status &status : upd->status) {
                const QStringList keys = hashKeyList(status.handle.info_hashes());
                QString id;
                for (const QString &key : keys) {
                    if (impl.hashToId.contains(key)) {
                        id = impl.hashToId.value(key);
                        break;
                    }
                }
                if (id.isEmpty())
                    continue;
                auto it = impl.tasks.find(id);
                if (it == impl.tasks.end())
                    continue;
                Impl::Task &task = it.value();
                if (task.terminal || task.paused)
                    continue;
                if (task.awaitingConfirm && task.metadataReceived)
                    continue;
                const qint64 targetSize = status.total_wanted > 0 ? status.total_wanted : task.size;
                const qint64 received = status.total_wanted_done;
                task.observeCounters(status);
                const qint64 uploaded = task.uploaded;
                const qint64 downloaded = task.downloaded;
                const bool finishedNow = status.is_finished || status.is_seeding;
                if (finishedNow) {
                    if (task.seedStartedMs == 0)
                        task.seedStartedMs = now;
                    task.seedSeconds = task.seedBaseSeconds
                                       + qMax<qint64>(0, (now - task.seedStartedMs) / 1000);
                } else {
                    task.seedStartedMs = 0;
                    task.seedSeconds = task.seedBaseSeconds;
                }
                const qint64 seedSeconds = task.seedSeconds;
                task.received = received;
                if (targetSize > 0)
                    task.size = targetSize;
                if (finishedNow) {
                    const double ratio = downloaded > 0
                                             ? static_cast<double>(uploaded) / static_cast<double>(downloaded)
                                             : 0.0;
                    bool shouldComplete = (impl.seedMode == QStringLiteral("off"));
                    if (!shouldComplete && impl.seedMode == QStringLiteral("ratio") && ratio >= impl.seedRatio)
                        shouldComplete = true;
                    if (!shouldComplete && impl.seedMode == QStringLiteral("time")
                        && seedSeconds >= static_cast<qint64>(impl.seedMinutes) * 60)
                        shouldComplete = true;
                    if (shouldComplete) {
                        const qint64 finalSize = task.size > 0 ? task.size : received;
                        const QString doneId = task.spec.id;
                        const qint64 finalReceived = task.received;
                        const qint64 finalUploaded = task.uploaded;
                        const qint64 finalDownloaded = task.downloaded;
                        const qint64 finalSeedSeconds = task.seedSeconds;
                        const QStringList taskKeys = task.hashKeys;
                        lt::torrent_handle doneHandle = task.handle;
                        saveResume(doneId);
                        try {
                            impl.session->remove_torrent(doneHandle);
                        } catch (...) {
                        }
                        impl.forgetHashKeys(taskKeys);
                        impl.tasks.remove(doneId);
                        emit completed(doneId, finalReceived, finalSize, finalUploaded, finalDownloaded,
                                       finalSeedSeconds);
                        continue;
                    }
                    if (!task.seeding) {
                        task.seeding = true;
                        task.reportedState.clear();
                    }
                    if (task.reportedState != QStringLiteral("seeding")) {
                        task.reportedState = QStringLiteral("seeding");
                        emit stateChanged(id, QStringLiteral("seeding"), QString(), QString());
                    }
                } else {
                    const QString nextState = status.has_metadata ? QStringLiteral("downloading")
                                                                  : QStringLiteral("probing");
                    if (task.reportedState != nextState) {
                        task.reportedState = nextState;
                        emit stateChanged(id, nextState, QString(), QString());
                    }
                }
                if (now - task.lastEmitMs >= kProgressMs) {
                    task.lastEmitMs = now;
                    QVariantMap stats;
                    stats.insert(QStringLiteral("state"), task.reportedState);
                    stats.insert(QStringLiteral("received"), static_cast<double>(task.received));
                    stats.insert(QStringLiteral("size"), static_cast<double>(task.size));
                    stats.insert(QStringLiteral("downloadRate"), status.download_rate);
                    stats.insert(QStringLiteral("uploadRate"), status.upload_rate);
                    stats.insert(QStringLiteral("peers"), status.num_peers);
                    stats.insert(QStringLiteral("seeds"), status.num_seeds);
                    stats.insert(QStringLiteral("uploaded"), static_cast<double>(task.uploaded));
                    stats.insert(QStringLiteral("downloaded"), static_cast<double>(task.downloaded));
                    stats.insert(QStringLiteral("seedSeconds"), static_cast<double>(task.seedSeconds));
                    stats.insert(QStringLiteral("ratio"),
                                 task.downloaded > 0 ? static_cast<double>(task.uploaded) / task.downloaded : 0.0);
                    stats.insert(QStringLiteral("eta"),
                                 status.download_rate > 0 && task.size > task.received
                                     ? static_cast<double>((task.size - task.received) / status.download_rate)
                                     : -1.0);
                    if (id == impl.selectedId && !task.files.isEmpty() && task.handle.is_valid()) {
                        try {
                            task.handle.post_file_progress(lt::torrent_handle::piece_granularity);
                        } catch (...) {
                        }
                    }
                    if (task.lastTrackerMs == 0 || now - task.lastTrackerMs >= 30000) {
                        task.lastTrackerMs = now;
                        try {
                            const auto trackers = task.handle.trackers();
                            task.trackerCount = static_cast<int>(trackers.size());
                            task.tracker = trackers.empty() ? QString() : QString::fromStdString(trackers.front().url);
                        } catch (...) {
                        }
                    }
                    stats.insert(QStringLiteral("tracker"), task.tracker);
                    stats.insert(QStringLiteral("trackerCount"), task.trackerCount);
                    emit progress(id, stats);
                    if (now - task.lastSaveMs >= kStateSaveMs) {
                        task.lastSaveMs = now;
                        try {
                            if (task.handle.is_valid() && !task.awaitingConfirm)
                                task.handle.save_resume_data(lt::torrent_handle::save_info_dict);
                        } catch (...) {
                        }
                    }
                }
            }
            continue;
        }
        if (auto *fp = lt::alert_cast<lt::file_progress_alert>(alert)) {
            const QStringList keys = hashKeyList(fp->handle.info_hashes());
            QString id;
            for (const QString &key : keys) {
                if (impl.hashToId.contains(key)) {
                    id = impl.hashToId.value(key);
                    break;
                }
            }
            if (id.isEmpty() || id != impl.selectedId || !impl.tasks.contains(id))
                continue;
            const auto &task = impl.tasks[id];
            if (task.files.isEmpty())
                continue;
            QVariantList fileProgress;
            fileProgress.reserve(task.files.size());
            for (int i = 0; i < task.files.size(); ++i) {
                const QJsonObject entry = task.files.at(i).toObject();
                const int libtorrentIndex = entry.value(QStringLiteral("index")).toInt(i);
                const qint64 total = static_cast<qint64>(entry.value(QStringLiteral("size")).toDouble());
                const qint64 got = libtorrentIndex >= 0
                                           && libtorrentIndex < static_cast<int>(fp->files.size())
                                       ? fp->files[lt::file_index_t{libtorrentIndex}]
                                       : 0;
                double frac = total > 0 ? static_cast<double>(got) / total : 0.0;
                fileProgress.append(qBound(0.0, frac, 1.0));
            }
            QVariantMap stats;
            stats.insert(QStringLiteral("filesProgressOnly"), true);
            stats.insert(QStringLiteral("filesProgress"), fileProgress);
            emit progress(id, stats);
            continue;
        }
        if (auto *saved = lt::alert_cast<lt::save_resume_data_alert>(alert)) {
            const QStringList keys = hashKeyList(saved->handle.info_hashes());
            QString id;
            for (const QString &key : keys) {
                if (impl.hashToId.contains(key)) {
                    id = impl.hashToId.value(key);
                    break;
                }
            }
            if (id.isEmpty() || !impl.tasks.contains(id))
                continue;
            const auto &task = impl.tasks[id];
            if (task.awaitingConfirm)
                continue;
            try {
                const auto buf = lt::write_resume_data_buf(saved->params);
                writePrivateFile(impl.privateResumePath(task),
                                 QByteArray(buf.data(), static_cast<int>(buf.size())));
                if (task.metadataReceived && !QFileInfo::exists(impl.privateTorrentPath(task))) {
                    const auto tbuf = lt::write_torrent_file_buf(
                        saved->params, lt::write_flags::allow_missing_piece_layer);
                    writePrivateFile(impl.privateTorrentPath(task),
                                     QByteArray(tbuf.data(), static_cast<int>(tbuf.size())));
                }
            } catch (...) {
            }
            continue;
        }
        if (auto *removedAlert = lt::alert_cast<lt::torrent_removed_alert>(alert)) {
            const QStringList keys = hashKeyList(removedAlert->info_hashes);
            QString matchedKey;
            for (const QString &key : keys) {
                if (impl.pendingRemovals.contains(key) || impl.pendingDiscards.contains(key)) {
                    matchedKey = key;
                    break;
                }
            }
            if (!matchedKey.isEmpty() && impl.pendingRemovals.contains(matchedKey)) {
                const QString id = impl.pendingRemovals.take(matchedKey);
                impl.pendingRemovalAt.remove(matchedKey);
                emit removed(id, true, QString());
            }
            if (!matchedKey.isEmpty() && impl.pendingDiscards.contains(matchedKey)) {
                const QString id = impl.pendingDiscards.take(matchedKey);
                impl.pendingDiscardAt.remove(matchedKey);
                emit discarded(id, true, QString());
            }
            continue;
        }
        if (auto *meta = lt::alert_cast<lt::metadata_received_alert>(alert)) {
            const QStringList alertKeys = hashKeyList(meta->handle.info_hashes());
            const QString hash = hashHex(meta->handle.info_hashes());
            QString id;
            for (const QString &key : alertKeys) {
                if (impl.hashToId.contains(key)) {
                    id = impl.hashToId.value(key);
                    break;
                }
            }
            if (id.isEmpty() || !impl.tasks.contains(id))
                continue;
            auto &task = impl.tasks[id];
            if (task.metadataReceived)
                continue;
            const auto info = meta->handle.torrent_file();
            if (!info)
                continue;
            QJsonArray files;
            QString root;
            qint64 total = 0;
            QString errorCode;
            if (!validateRawTorrentPaths(*info, &errorCode)
                || !validateTorrentInfo(*info, &files, &root, &total, &errorCode)) {
                try {
                    impl.session->remove_torrent(meta->handle);
                } catch (...) {
                }
                impl.forgetHashKeys(task.hashKeys);
                impl.tasks.remove(id);
                emit failed(id, errorCode, QString());
                continue;
            }
            bool hashConflict = false;
            for (const QString &key : alertKeys) {
                if (impl.hashToId.contains(key) && impl.hashToId.value(key) != id) {
                    hashConflict = true;
                    break;
                }
            }
            if (hashConflict) {
                try {
                    impl.session->remove_torrent(meta->handle);
                } catch (...) {
                }
                impl.forgetHashKeys(task.hashKeys);
                impl.tasks.remove(id);
                emit failed(id, QStringLiteral("duplicate_torrent"), QString());
                continue;
            }
            for (const QString &key : alertKeys) {
                if (!key.isEmpty() && !task.hashKeys.contains(key)) {
                    task.hashKeys << key;
                    impl.hashToId.insert(key, id);
                }
            }
            task.metadataReceived = true;
            task.awaitingConfirm = true;
            task.files = files;
            task.spec.rootName = root;
            if (!hash.isEmpty())
                task.spec.infoHash = hash;
            task.spec.files = files;
            try {
                task.handle.pause();
            } catch (...) {
            }
            const QString torrentPath = impl.privateTorrentPath(task);
            bool wrote = false;
            try {
                lt::add_torrent_params atp;
                atp.ti = std::make_shared<lt::torrent_info>(*info);
                for (const auto &tracker : meta->handle.trackers())
                    atp.trackers.push_back(tracker.url);
                const auto buf = lt::write_torrent_file_buf(atp, lt::write_flags::allow_missing_piece_layer);
                wrote = writePrivateFile(torrentPath, QByteArray(buf.data(), static_cast<int>(buf.size())));
            } catch (...) {
                wrote = false;
            }
            if (wrote)
                task.spec.torrentPath = torrentPath;
            emit metadataReady(id, task.spec.infoHash, hashV1Hex(meta->handle.info_hashes()),
                               hashV2Hex(meta->handle.info_hashes()), root, files, total,
                               wrote ? torrentPath : QString());
            continue;
        }
        if (auto *err = lt::alert_cast<lt::torrent_error_alert>(alert)) {
            const QStringList keys = hashKeyList(err->handle.info_hashes());
            QString id;
            for (const QString &key : keys) {
                if (impl.hashToId.contains(key)) {
                    id = impl.hashToId.value(key);
                    break;
                }
            }
            if (id.isEmpty() || !impl.tasks.contains(id))
                continue;
            auto &task = impl.tasks[id];
            if (task.terminal)
                continue;
            task.terminal = true;
            try {
                impl.session->remove_torrent(task.handle);
            } catch (...) {
            }
            impl.forgetHashKeys(task.hashKeys);
            impl.tasks.remove(id);
            emit failed(id, QStringLiteral("torrent_error"), QString::fromStdString(err->error.message()));
            continue;
        }
        if (auto *fileErr = lt::alert_cast<lt::file_error_alert>(alert)) {
            const QStringList keys = hashKeyList(fileErr->handle.info_hashes());
            QString id;
            for (const QString &key : keys) {
                if (impl.hashToId.contains(key)) {
                    id = impl.hashToId.value(key);
                    break;
                }
            }
            if (id.isEmpty() || !impl.tasks.contains(id))
                continue;
            auto &task = impl.tasks[id];
            if (task.terminal)
                continue;
            task.terminal = true;
            try {
                impl.session->remove_torrent(task.handle);
            } catch (...) {
            }
            impl.forgetHashKeys(task.hashKeys);
            impl.tasks.remove(id);
            emit failed(id, QStringLiteral("file_error"), QString::fromStdString(fileErr->error.message()));
            continue;
        }
    }
    scheduleTimer();
#endif
}

void TorrentEngine::onStatsTick() {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    if (!impl.session)
        return;
    drainAlerts();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    bool needUpdate = false;
    if (!impl.tasks.isEmpty()) {
        const QList<QString> ids = impl.tasks.keys();
        for (const QString &id : ids) {
            auto it = impl.tasks.find(id);
            if (it == impl.tasks.end())
                continue;
            Impl::Task &task = it.value();
            if (task.terminal)
                continue;
            if (!task.handle.is_valid()) {
                impl.forgetHashKeys(task.hashKeys);
                emit failed(id, QStringLiteral("torrent_error"), QString());
                impl.tasks.erase(it);
                continue;
            }
            if (!task.metadataReceived && !task.paused && now - task.addedMs > kMetadataTimeoutMs) {
                task.terminal = true;
                try {
                    impl.session->remove_torrent(task.handle);
                } catch (...) {
                }
                impl.forgetHashKeys(task.hashKeys);
                impl.tasks.erase(it);
                emit failed(id, QStringLiteral("metadata_timeout"), QString());
                continue;
            }
            if (task.awaitingConfirm && task.metadataReceived)
                continue;
            if (task.paused)
                continue;
            needUpdate = true;
        }
    }
    if (needUpdate) {
        try {
            impl.session->post_torrent_updates();
        } catch (...) {
        }
    }
    if (!impl.pendingRemovals.isEmpty()) {
        const QStringList removalHashes = impl.pendingRemovals.keys();
        for (const QString &hash : removalHashes) {
            if (now - impl.pendingRemovalAt.value(hash) > 4000) {
                const QString id = impl.pendingRemovals.take(hash);
                impl.pendingRemovalAt.remove(hash);
                emit removed(id, false, QString());
            }
        }
    }
    if (!impl.pendingDiscards.isEmpty()) {
        const QStringList discardHashes = impl.pendingDiscards.keys();
        for (const QString &hash : discardHashes) {
            if (now - impl.pendingDiscardAt.value(hash) > 4000) {
                const QString id = impl.pendingDiscards.take(hash);
                impl.pendingDiscardAt.remove(hash);
                emit discarded(id, false, QString());
            }
        }
    }
    scheduleTimer();
#endif
}

// The helpers below are only compiled with libtorrent; the stubs keep the
// rest of the translation unit valid in builds without torrent support.

void TorrentEngine::shutdown() {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    impl.alive->store(false, std::memory_order_release);
    if (!impl.session)
        return;
    impl.session->set_alert_notify({});
    for (const QString &id : impl.tasks.keys())
        saveResume(id);
    if (impl.timer) {
        impl.timer->stop();
        impl.timer->deleteLater();
        impl.timer = nullptr;
    }
    try {
        impl.session->abort();
    } catch (...) {
    }
    impl.tasks.clear();
    impl.hashToId.clear();
    impl.pendingRemovals.clear();
    impl.pendingRemovalAt.clear();
    impl.pendingDiscards.clear();
    impl.pendingDiscardAt.clear();
    impl.session.reset();
#endif
}

void TorrentEngine::configure(const QVariantMap &config) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    if (config.contains(QStringLiteral("listenPort"))) {
        const int port = qBound(0, config.value(QStringLiteral("listenPort")).toInt(), 65535);
        impl.requestedListenPort = port;
        impl.listenInterfaces = port > 0
                                    ? QStringLiteral("0.0.0.0:%1,[::]:%1").arg(port)
                                    : QStringLiteral("0.0.0.0:0,[::]:0");
    }
    impl.dht = config.value(QStringLiteral("dht"), true).toBool();
    impl.pex = config.value(QStringLiteral("pex"), true).toBool();
    impl.lsd = config.value(QStringLiteral("lsd"), false).toBool();
    impl.upnp = config.value(QStringLiteral("upnp"), false).toBool();
    impl.natpmp = config.value(QStringLiteral("natpmp"), false).toBool();
    impl.uploadLimit = qMax<qint64>(0, config.value(QStringLiteral("uploadLimit")).toLongLong());
    impl.downloadLimit = qMax<qint64>(0, config.value(QStringLiteral("downloadLimit")).toLongLong());
    impl.seedMode = config.value(QStringLiteral("seedMode"), QStringLiteral("off")).toString();
    impl.seedRatio = qMax(0.001, config.value(QStringLiteral("seedRatio"), 1.0).toDouble());
    impl.seedMinutes = qMax(1, config.value(QStringLiteral("seedMinutes"), 60).toInt());
    if (config.contains(QStringLiteral("proxy")))
        impl.proxy = config.value(QStringLiteral("proxy")).toMap();
    if (!impl.session)
        return;
    lt::settings_pack pack;
    pack.set_str(lt::settings_pack::listen_interfaces, impl.listenInterfaces.toStdString());
    pack.set_bool(lt::settings_pack::enable_dht, impl.dht);
    pack.set_bool(lt::settings_pack::enable_lsd, impl.lsd);
    pack.set_bool(lt::settings_pack::enable_upnp, impl.upnp);
    pack.set_bool(lt::settings_pack::enable_natpmp, impl.natpmp);
    pack.set_int(lt::settings_pack::download_rate_limit, static_cast<int>(qMin<qint64>(impl.downloadLimit, 2000000000LL)));
    pack.set_int(lt::settings_pack::upload_rate_limit, static_cast<int>(qMin<qint64>(impl.uploadLimit, 2000000000LL)));
    applyProxyToPack(pack, impl.proxy);
    impl.session->apply_settings(pack);
    applyFlagsToTasks();
#else
    Q_UNUSED(config);
#endif
}

void TorrentEngine::setProxy(const QVariantMap &proxy) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    impl.proxy = proxy;
    if (!impl.session)
        return;
    lt::settings_pack pack;
    applyProxyToPack(pack, impl.proxy);
    pack.set_str(lt::settings_pack::listen_interfaces, impl.listenInterfaces.toStdString());
    impl.session->apply_settings(pack);
#else
    Q_UNUSED(proxy);
#endif
}

void TorrentEngine::setGlobalDownloadLimit(qint64 bytesPerSecond) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    impl.downloadLimit = qMax<qint64>(0, bytesPerSecond);
    if (!impl.session)
        return;
    lt::settings_pack pack;
    pack.set_int(lt::settings_pack::download_rate_limit,
                 static_cast<int>(qMin<qint64>(impl.downloadLimit, 2000000000LL)));
    impl.session->apply_settings(pack);
#else
    Q_UNUSED(bytesPerSecond);
#endif
}

void TorrentEngine::setUploadLimit(qint64 bytesPerSecond) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    impl.uploadLimit = qMax<qint64>(0, bytesPerSecond);
    if (!impl.session)
        return;
    lt::settings_pack pack;
    pack.set_int(lt::settings_pack::upload_rate_limit,
                 static_cast<int>(qMin<qint64>(impl.uploadLimit, 2000000000LL)));
    impl.session->apply_settings(pack);
#else
    Q_UNUSED(bytesPerSecond);
#endif
}

void TorrentEngine::setNetworkFlags(bool dht, bool pex, bool lsd, bool upnp, bool natpmp) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    impl.dht = dht;
    impl.pex = pex;
    impl.lsd = lsd;
    impl.upnp = upnp;
    impl.natpmp = natpmp;
    if (!impl.session)
        return;
    lt::settings_pack pack;
    pack.set_bool(lt::settings_pack::enable_dht, dht);
    pack.set_bool(lt::settings_pack::enable_lsd, lsd);
    pack.set_bool(lt::settings_pack::enable_upnp, upnp);
    pack.set_bool(lt::settings_pack::enable_natpmp, natpmp);
    impl.session->apply_settings(pack);
    applyFlagsToTasks();
#else
    Q_UNUSED(dht); Q_UNUSED(pex); Q_UNUSED(lsd); Q_UNUSED(upnp); Q_UNUSED(natpmp);
#endif
}

void TorrentEngine::setSeedPolicy(const QString &mode, double ratio, int minutes) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    impl.seedMode = (mode == QStringLiteral("ratio") || mode == QStringLiteral("time")
                     || mode == QStringLiteral("manual"))
                        ? mode
                        : QStringLiteral("off");
    impl.seedRatio = qMax(0.001, ratio);
    impl.seedMinutes = qMax(1, minutes);
#else
    Q_UNUSED(mode); Q_UNUSED(ratio); Q_UNUSED(minutes);
#endif
}

void TorrentEngine::changeListenPort(int port, int requestId) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    if (!impl.session) {
        emit listenPortResult(requestId, port, false, QStringLiteral("Torrent session is not running."));
        return;
    }
    const QVariantMap proxyMap = impl.proxy;
    const bool proxyActive = proxyMap.value(QStringLiteral("type")).toString() != QStringLiteral("none");
    const QString oldInterfaces = impl.listenInterfaces;
    const QString wanted = port > 0 ? QStringLiteral("0.0.0.0:%1,[::]:%1").arg(port)
                                    : QStringLiteral("0.0.0.0:0,[::]:0");
    if (proxyActive) {
        if (port > 0) {
            QTcpServer probe;
            if (!probe.listen(QHostAddress::AnyIPv4, static_cast<quint16>(port))) {
                emit listenPortResult(requestId, port, false,
                                      QStringLiteral("Could not listen on port %1. Choose another port.").arg(port));
                return;
            }
            probe.close();
        }
        lt::settings_pack pack;
        pack.set_str(lt::settings_pack::listen_interfaces, wanted.toStdString());
        impl.session->apply_settings(pack);
        impl.requestedListenPort = port;
        impl.listenInterfaces = wanted;
        emit listenPortResult(requestId, port, true, QString());
        return;
    }
    lt::settings_pack pack;
    pack.set_str(lt::settings_pack::listen_interfaces, wanted.toStdString());
    impl.session->apply_settings(pack);
    const unsigned short actual = impl.session->listen_port();
    if ((port > 0 && actual != static_cast<unsigned short>(port)) || (port == 0 && actual == 0)) {
        lt::settings_pack revert;
        revert.set_str(lt::settings_pack::listen_interfaces, oldInterfaces.toStdString());
        impl.session->apply_settings(revert);
        emit listenPortResult(requestId, port, false,
                              QStringLiteral("Could not listen on port %1. Choose another port.").arg(port));
        return;
    }
    impl.requestedListenPort = port;
    impl.listenInterfaces = wanted;
    emit listenPortResult(requestId, port, true, QString());
#else
    Q_UNUSED(port); Q_UNUSED(requestId);
#endif
}

void TorrentEngine::addTorrent(const TorrentTask &task) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    if (!impl.session || task.id.isEmpty())
        return;
    if (!validTaskPaths(task)) {
        emit failed(task.id, QStringLiteral("invalid_torrent_path"), QString());
        return;
    }
    if (impl.tasks.contains(task.id)) {
        auto &existing = impl.tasks[task.id];
        if (existing.paused && existing.handle.is_valid()) {
            try {
                existing.handle.resume();
            } catch (...) {
            }
            existing.paused = false;
            existing.reportedState.clear();
            existing.addedMs = QDateTime::currentMSecsSinceEpoch();
            existing.seedStartedMs = 0;
            if (existing.handle.is_valid()) {
                try {
                    existing.handle.set_download_limit(task.speedLimit > 0
                                                           ? static_cast<int>(qMin<qint64>(task.speedLimit, 2000000000LL))
                                                           : -1);
                } catch (...) {
                }
            }
            existing.spec = task;
        }
        return;
    }
    addTorrentInternal(task, false, true);
#else
    Q_UNUSED(task);
#endif
}

void TorrentEngine::confirmTorrent(const QString &id, const QJsonArray &files, bool start) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    auto it = impl.tasks.find(id);
    if (it == impl.tasks.end())
        return;
    TorrentTask spec = it.value().spec;
    spec.files = files;
    if (spec.torrentPath.isEmpty()) {
        const QString privatePath = it.value().spec.privateTorrentPath;
        if (!privatePath.isEmpty() && QFileInfo::exists(privatePath))
            spec.torrentPath = privatePath;
    }
    if (spec.torrentPath.isEmpty() || !QFileInfo::exists(spec.torrentPath)) {
        const QStringList keys = it.value().hashKeys;
        try {
            if (it.value().handle.is_valid())
                impl.session->remove_torrent(it.value().handle);
        } catch (...) {
        }
        impl.tasks.remove(id);
        impl.forgetHashKeys(keys);
        emit failed(id, QStringLiteral("unreadable_torrent"), QString());
        return;
    }
    const QStringList keys = it.value().hashKeys;
    try {
        if (it.value().handle.is_valid())
            impl.session->remove_torrent(it.value().handle);
    } catch (...) {
    }
    impl.tasks.remove(id);
    impl.forgetHashKeys(keys);
    addTorrentInternal(spec, !start);
#else
    Q_UNUSED(id); Q_UNUSED(files); Q_UNUSED(start);
#endif
}

void TorrentEngine::pauseTorrent(const QString &id) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    auto it = impl.tasks.find(id);
    if (it == impl.tasks.end())
        return;
    auto &task = it.value();
    qint64 observedSeedSeconds = task.seedSeconds;
    bool haveObservedSeed = false;
    if (task.handle.is_valid()) {
        try {
            const auto status = task.handle.status();
            task.observeCounters(status);
            if (task.seedStartedMs > 0 && (status.is_finished || status.is_seeding)) {
                const qint64 now = QDateTime::currentMSecsSinceEpoch();
                task.seedBaseSeconds += qMax<qint64>(0, (now - task.seedStartedMs) / 1000);
                task.seedSeconds = task.seedBaseSeconds;
                observedSeedSeconds = task.seedSeconds;
                haveObservedSeed = true;
            }
            task.handle.pause();
        } catch (...) {
        }
        saveResume(id);
    }
    task.seedStartedMs = 0;
    task.seedSeconds = task.seedBaseSeconds;
    if (haveObservedSeed)
        task.seedSeconds = observedSeedSeconds;
    task.paused = true;
    task.reportedState.clear();
#else
    Q_UNUSED(id);
#endif
}

void TorrentEngine::resumeTorrent(const QString &id) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    auto it = impl.tasks.find(id);
    if (it == impl.tasks.end())
        return;
    auto &task = it.value();
    if (task.handle.is_valid()) {
        try {
            task.handle.resume();
        } catch (...) {
        }
    }
    task.paused = false;
    task.reportedState.clear();
    task.seedStartedMs = 0;
    task.addedMs = QDateTime::currentMSecsSinceEpoch();
#else
    Q_UNUSED(id);
#endif
}

void TorrentEngine::removeTorrent(const QString &id) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    auto it = impl.tasks.find(id);
    if (it == impl.tasks.end() || !impl.session) {
        emit removed(id, true, QString());
        return;
    }
    const Impl::Task task = it.value();
    const bool handleValid = task.handle.is_valid();
    try {
        if (handleValid) {
            task.handle.pause();
            impl.session->remove_torrent(task.handle);
        }
    } catch (const std::exception &e) {
        emit removed(id, false, QString::fromUtf8(e.what()));
        return;
    } catch (...) {
        emit removed(id, false, QString());
        return;
    }
    impl.forgetHashKeys(task.hashKeys);
    impl.tasks.remove(id);
    if (!task.spec.infoHash.isEmpty()) {
        if (handleValid) {
            impl.pendingRemovals.insert(task.spec.infoHash, id);
            impl.pendingRemovalAt.insert(task.spec.infoHash, QDateTime::currentMSecsSinceEpoch());
            scheduleTimer();
        } else {
            emit removed(id, true, QString());
        }
    } else {
        emit removed(id, true, QString());
    }
#else
    Q_UNUSED(id);
#endif
}

void TorrentEngine::discardTorrent(const QString &id) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    auto it = impl.tasks.find(id);
    if (it == impl.tasks.end() || !impl.session) {
        emit discarded(id, true, QString());
        return;
    }
    const Impl::Task task = it.value();
    const bool handleValid = task.handle.is_valid();
    try {
        if (handleValid) {
            task.handle.pause();
            impl.session->remove_torrent(task.handle);
        }
    } catch (const std::exception &e) {
        emit discarded(id, false, QString::fromUtf8(e.what()));
        return;
    } catch (...) {
        emit discarded(id, false, QString());
        return;
    }
    impl.forgetHashKeys(task.hashKeys);
    impl.tasks.remove(id);
    if (!task.spec.infoHash.isEmpty() && handleValid) {
        impl.pendingDiscards.insert(task.spec.infoHash, id);
        impl.pendingDiscardAt.insert(task.spec.infoHash, QDateTime::currentMSecsSinceEpoch());
        scheduleTimer();
    } else {
        emit discarded(id, true, QString());
    }
#else
    Q_UNUSED(id);
#endif
}

void TorrentEngine::setFileSelection(const QString &id, const QVariantList &selectedIndices) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    auto it = impl.tasks.find(id);
    if (it == impl.tasks.end())
        return;
    auto &task = it.value();
    QSet<int> selected;
    for (const QVariant &value : selectedIndices)
        selected.insert(value.toInt());
    int totalFiles = task.files.size();
    if (task.handle.is_valid()) {
        try {
            const auto info = task.handle.torrent_file();
            if (info)
                totalFiles = info->num_files();
        } catch (...) {
        }
    }
    std::vector<lt::download_priority_t> priorities(static_cast<size_t>(qMax(0, totalFiles)),
                                                     lt::dont_download);
    for (int i = 0; i < task.files.size(); ++i) {
        QJsonObject entry = task.files.at(i).toObject();
        const bool on = selected.contains(i);
        entry.insert(QStringLiteral("selected"), on);
        task.files.replace(i, entry);
        const int libtorrentIndex = entry.value(QStringLiteral("index")).toInt(i);
        if (libtorrentIndex >= 0 && libtorrentIndex < totalFiles)
            priorities[static_cast<size_t>(libtorrentIndex)] = on ? lt::default_priority
                                                                  : lt::dont_download;
    }
    if (!priorities.empty() && task.handle.is_valid()) {
        try {
            task.handle.prioritize_files(priorities);
        } catch (...) {
        }
    }
    task.spec.files = task.files;
    task.lastEmitMs = 0;
#else
    Q_UNUSED(id); Q_UNUSED(selectedIndices);
#endif
}

void TorrentEngine::setSpeedLimit(const QString &id, qint64 bytesPerSecond) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    auto it = impl.tasks.find(id);
    if (it == impl.tasks.end() || !it.value().handle.is_valid())
        return;
    try {
        it.value().handle.set_download_limit(bytesPerSecond > 0 ? static_cast<int>(qMin<qint64>(bytesPerSecond, 2000000000LL)) : -1);
    } catch (...) {
    }
#else
    Q_UNUSED(id); Q_UNUSED(bytesPerSecond);
#endif
}

void TorrentEngine::setSelectedId(const QString &id) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    if (impl.selectedId == id)
        return;
    impl.selectedId = id;
    auto it = impl.tasks.find(id);
    if (it != impl.tasks.end() && it.value().handle.is_valid() && !it.value().files.isEmpty()
        && !it.value().awaitingConfirm) {
        try {
            it.value().handle.post_file_progress(lt::torrent_handle::piece_granularity);
        } catch (...) {
        }
    }
#else
    Q_UNUSED(id);
#endif
}

void TorrentEngine::stopSeeding(const QString &id) {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    auto it = impl.tasks.find(id);
    if (it == impl.tasks.end())
        return;
    bool canStop = it.value().seeding;
    if (!canStop && it.value().handle.is_valid()) {
        try {
            const auto status = it.value().handle.status();
            canStop = status.is_finished || status.is_seeding;
        } catch (...) {
        }
    }
    if (!canStop)
        return;
    completeTask(id);
#else
    Q_UNUSED(id);
#endif
}

void TorrentEngine::saveAll() {
#ifdef CASCADE_HAVE_LIBTORRENT
    auto &impl = *m_impl;
    for (const QString &id : impl.tasks.keys())
        saveResume(id);
#endif
}

QVariantMap TorrentEngine::sessionSnapshot() const {
    QVariantMap out;
#ifdef CASCADE_HAVE_LIBTORRENT
    const auto &impl = *m_impl;
    out.insert(QStringLiteral("dht"), impl.dht);
    out.insert(QStringLiteral("pex"), impl.pex);
    out.insert(QStringLiteral("lsd"), impl.lsd);
    out.insert(QStringLiteral("upnp"), impl.upnp);
    out.insert(QStringLiteral("natpmp"), impl.natpmp);
    out.insert(QStringLiteral("uploadLimit"), static_cast<double>(impl.uploadLimit));
    out.insert(QStringLiteral("downloadLimit"), static_cast<double>(impl.downloadLimit));
    out.insert(QStringLiteral("seedMode"), impl.seedMode);
    out.insert(QStringLiteral("seedRatio"), impl.seedRatio);
    out.insert(QStringLiteral("seedMinutes"), impl.seedMinutes);
    out.insert(QStringLiteral("proxy"), impl.proxy);
    if (impl.session) {
        const lt::settings_pack pack = impl.session->get_settings();
        out.insert(QStringLiteral("proxyType"), pack.get_int(lt::settings_pack::proxy_type));
        out.insert(QStringLiteral("proxyHost"), QString::fromStdString(pack.get_str(lt::settings_pack::proxy_hostname)));
        out.insert(QStringLiteral("proxyPort"), pack.get_int(lt::settings_pack::proxy_port));
        out.insert(QStringLiteral("proxyUsername"), QString::fromStdString(pack.get_str(lt::settings_pack::proxy_username)));
        out.insert(QStringLiteral("sessionDownloadLimit"), pack.get_int(lt::settings_pack::download_rate_limit));
        out.insert(QStringLiteral("sessionUploadLimit"), pack.get_int(lt::settings_pack::upload_rate_limit));
        out.insert(QStringLiteral("sessionDht"), pack.get_bool(lt::settings_pack::enable_dht));
        out.insert(QStringLiteral("sessionLsd"), pack.get_bool(lt::settings_pack::enable_lsd));
        out.insert(QStringLiteral("sessionUpnp"), pack.get_bool(lt::settings_pack::enable_upnp));
        out.insert(QStringLiteral("sessionNatpmp"), pack.get_bool(lt::settings_pack::enable_natpmp));
        out.insert(QStringLiteral("listenInterfaces"), QString::fromStdString(pack.get_str(lt::settings_pack::listen_interfaces)));
        out.insert(QStringLiteral("listenPort"), static_cast<int>(impl.session->listen_port()));
    }
#endif
    return out;
}

#ifdef CASCADE_HAVE_LIBTORRENT
// Out-of-line helpers live here so the public interface above stays free of
// libtorrent types.

void TorrentEngine::addTorrentInternal(const TorrentTask &task, bool startPaused, bool skipPathValidation) {
    auto &impl = *m_impl;
    if (!impl.session)
        return;
    QString normalizedSave;
    if (skipPathValidation) {
        normalizedSave = normalizeSaveDir(task.saveDir);
    } else if (!validTaskPaths(task, &normalizedSave)) {
        emit failed(task.id, QStringLiteral("invalid_torrent_path"), QString());
        return;
    }
    Impl::Task state;
    state.spec = task;
    state.spec.saveDir = normalizedSave;
    state.files = task.files;
    state.counterUploaded = task.uploaded;
    state.counterDownloaded = task.downloaded;
    state.uploaded = task.uploaded;
    state.downloaded = task.downloaded;
    state.seedBaseSeconds = task.seedSeconds;
    state.seedSeconds = task.seedSeconds;
    state.addedMs = QDateTime::currentMSecsSinceEpoch();
    if (state.spec.privateTorrentPath.isEmpty())
        state.spec.privateTorrentPath = impl.privateTorrentPath(state);
    if (state.spec.privateResumePath.isEmpty())
        state.spec.privateResumePath = impl.privateResumePath(state);
    if (state.spec.torrentPath.isEmpty() && !state.spec.files.isEmpty()
        && QFileInfo::exists(state.spec.privateTorrentPath))
        state.spec.torrentPath = state.spec.privateTorrentPath;

    const bool haveTorrent = !state.spec.torrentPath.isEmpty() && QFileInfo::exists(state.spec.torrentPath);
    const bool magnetMode = !haveTorrent && state.spec.magnetUri.trimmed().startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive);
    lt::error_code ec;
    lt::add_torrent_params atp;
    bool haveResume = false;
    {
        QByteArray resumeBytes;
        if (readSmallFile(state.spec.privateResumePath, &resumeBytes)) {
            lt::error_code resumeError;
            lt::add_torrent_params resumed = lt::read_resume_data(
                lt::span<char const>(resumeBytes.constData(), resumeBytes.size()), resumeError);
            if (!resumeError) {
                atp = std::move(resumed);
                haveResume = true;
            }
        }
    }
    if (magnetMode) {
        lt::error_code magnetError;
        lt::add_torrent_params params = lt::parse_magnet_uri(state.spec.magnetUri.toStdString(), magnetError);
        if (magnetError) {
            emit failed(task.id, QStringLiteral("invalid_magnet"), QString());
            return;
        }
        // Keep the metadata-only phase free of file writes until the Backend has
        // validated the manifest and resolved any destination collision.
        params.flags |= lt::torrent_flags::default_dont_download;
        params.flags &= ~lt::torrent_flags::paused;
        params.flags &= ~lt::torrent_flags::auto_managed;
        atp = std::move(params);
        state.awaitingConfirm = true;
        state.metadataReceived = false;
    } else {
        if (!haveTorrent) {
            emit failed(task.id, QStringLiteral("metadata_missing"), QString());
            return;
        }
        QByteArray torrentBytes;
        if (!readSmallFile(state.spec.torrentPath, &torrentBytes)) {
            emit failed(task.id, QStringLiteral("unreadable_torrent"), QString());
            return;
        }
        QString errorCode;
        auto parsed = loadTorrentBytes(torrentBytes, &errorCode);
        if (!parsed) {
            emit failed(task.id, errorCode, QString());
            return;
        }
        auto sharedInfo = std::make_shared<lt::torrent_info>(*parsed);
        if (!haveResume)
            atp = lt::add_torrent_params();
        atp.ti = sharedInfo;
        state.spec.infoHash = hashHex(parsed->info_hashes());
        state.metadataReceived = true;
        state.awaitingConfirm = false;
        if (state.files.isEmpty()) {
            QJsonArray files;
            QString root;
            qint64 total = 0;
            if (!validateTorrentInfo(*parsed, &files, &root, &total, &errorCode)) {
                emit failed(task.id, errorCode, QString());
                return;
            }
            state.files = files;
            state.spec.files = files;
            if (state.spec.rootName.isEmpty())
                state.spec.rootName = root;
        }
        applyManifestToAtp(atp, *parsed, state.files);
    }
    atp.save_path = state.spec.saveDir.toStdString();
    atp.flags &= ~lt::torrent_flags::auto_managed;
    if (!impl.dht)
        atp.flags |= lt::torrent_flags::disable_dht;
    else
        atp.flags &= ~lt::torrent_flags::disable_dht;
    if (!impl.pex)
        atp.flags |= lt::torrent_flags::disable_pex;
    else
        atp.flags &= ~lt::torrent_flags::disable_pex;
    if (!impl.lsd)
        atp.flags |= lt::torrent_flags::disable_lsd;
    else
        atp.flags &= ~lt::torrent_flags::disable_lsd;
    if (startPaused || state.spec.startPaused)
        atp.flags |= lt::torrent_flags::paused;
    else
        atp.flags &= ~lt::torrent_flags::paused;
    atp.total_uploaded = state.spec.uploaded;
    atp.total_downloaded = state.spec.downloaded;
    atp.seeding_time = static_cast<int>(qBound<qint64>(0, state.spec.seedSeconds, 2000000000LL));
    atp.download_limit = state.spec.speedLimit > 0
                             ? static_cast<int>(qMin<qint64>(state.spec.speedLimit, 2000000000LL))
                             : -1;
    if (state.awaitingConfirm) {
        // Initial magnet: default_dont_download already makes every file
        // unwanted; still clear resume priorities to avoid pre-confirm writes.
        atp.file_priorities.clear();
    } else {
        state.metadataReceived = true;
    }
    try {
        state.handle = impl.session->add_torrent(atp);
    } catch (const std::exception &e) {
        emit failed(task.id, QStringLiteral("torrent_error"), QString::fromUtf8(e.what()));
        return;
    } catch (...) {
        emit failed(task.id, QStringLiteral("torrent_error"), QString());
        return;
    }
    state.paused = (startPaused || state.spec.startPaused);
    const QStringList keys = hashKeyList(state.handle.info_hashes());
    state.hashKeys = keys;
    QString hash = hashHex(state.handle.info_hashes());
    if (hash.isEmpty())
        hash = state.spec.infoHash;
    if (!hash.isEmpty()) {
        state.spec.infoHash = hash;
        if (!state.hashKeys.contains(hash))
            state.hashKeys << hash;
    }
    for (const QString &key : state.hashKeys) {
        if (impl.hashToId.contains(key) && impl.hashToId.value(key) != task.id) {
            try {
                impl.session->remove_torrent(state.handle);
            } catch (...) {
            }
            emit failed(task.id, QStringLiteral("duplicate_torrent"), QString());
            return;
        }
    }
    for (const QString &key : state.hashKeys)
        impl.hashToId.insert(key, task.id);
    impl.tasks.insert(task.id, state);
    scheduleTimer();
}

void TorrentEngine::saveResume(const QString &id) {
    auto &impl = *m_impl;
    auto it = impl.tasks.find(id);
    if (it == impl.tasks.end())
        return;
    const Impl::Task &task = it.value();
    if (!task.handle.is_valid() || task.awaitingConfirm)
        return;
    try {
        const auto params = task.handle.get_resume_data();
        const auto buf = lt::write_resume_data_buf(params);
        writePrivateFile(impl.privateResumePath(task), QByteArray(buf.data(), static_cast<int>(buf.size())));
        if (task.metadataReceived && !QFileInfo::exists(impl.privateTorrentPath(task))) {
            const auto tbuf = lt::write_torrent_file_buf(params, lt::write_flags::allow_missing_piece_layer);
            writePrivateFile(impl.privateTorrentPath(task), QByteArray(tbuf.data(), static_cast<int>(tbuf.size())));
        }
    } catch (...) {
    }
}

void TorrentEngine::completeTask(const QString &id) {
    auto &impl = *m_impl;
    auto it = impl.tasks.find(id);
    if (it == impl.tasks.end())
        return;
    const Impl::Task task = it.value();
    qint64 received = task.received;
    qint64 size = task.size;
    qint64 uploaded = task.uploaded;
    qint64 downloaded = task.downloaded;
    qint64 seedSeconds = task.seedSeconds;
    if (task.handle.is_valid()) {
        try {
            const auto status = task.handle.status();
            received = status.total_wanted_done;
            if (status.total_wanted > 0)
                size = status.total_wanted;
            Impl::Task observed = task;
            observed.observeCounters(status);
            uploaded = observed.uploaded;
            downloaded = observed.downloaded;
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            if ((status.is_finished || status.is_seeding) && observed.seedStartedMs > 0)
                seedSeconds = observed.seedBaseSeconds + qMax<qint64>(0, (now - observed.seedStartedMs) / 1000);
            else
                seedSeconds = observed.seedBaseSeconds;
        } catch (...) {
        }
        saveResume(id);
        try {
            impl.session->remove_torrent(task.handle);
        } catch (...) {
        }
    }
    impl.tasks.remove(id);
    impl.forgetHashKeys(task.hashKeys);
    emit completed(id, received, size > 0 ? size : received, uploaded, downloaded, seedSeconds);
}

static void applyManifestToAtp(lt::add_torrent_params &atp,
                             const lt::torrent_info &info,
                             const QJsonArray &files) {
    atp.renamed_files.clear();
    const int count = info.num_files();
    atp.file_priorities.assign(static_cast<size_t>(qMax(0, count)), lt::dont_download);
    for (int i = 0; i < files.size(); ++i) {
        const QJsonObject entry = files.at(i).toObject();
        const int libtorrentIndex = entry.value(QStringLiteral("index")).toInt(i);
        if (libtorrentIndex < 0 || libtorrentIndex >= count)
            continue;
        const lt::file_index_t index{libtorrentIndex};
        if (info.files().pad_file_at(index))
            continue;
        const QString original = QString::fromStdString(info.files().file_path(index));
        const QString path = entry.value(QStringLiteral("path")).toString(original);
        const bool selected = entry.value(QStringLiteral("selected")).toBool(true);
        if (!path.isEmpty() && path != original)
            atp.renamed_files[index] = path.toStdString();
        atp.file_priorities[static_cast<size_t>(libtorrentIndex)] =
            selected ? lt::default_priority : lt::dont_download;
    }
}

static void applyProxyToPack(lt::settings_pack &pack, const QVariantMap &proxy) {
    const QString type = proxy.value(QStringLiteral("type"), QStringLiteral("none")).toString();
    if (type == QStringLiteral("none") || type.isEmpty()) {
        pack.set_int(lt::settings_pack::proxy_type, lt::settings_pack::none);
        pack.set_int(lt::settings_pack::proxy_port, 0);
        return;
    }
    const bool socks = type == QStringLiteral("socks5") || type == QStringLiteral("socks5h");
    const bool hasAuth = !proxy.value(QStringLiteral("username")).toString().isEmpty();
    int proxyType = lt::settings_pack::http;
    if (socks)
        proxyType = hasAuth ? lt::settings_pack::socks5_pw : lt::settings_pack::socks5;
    else
        proxyType = hasAuth ? lt::settings_pack::http_pw : lt::settings_pack::http;
    pack.set_int(lt::settings_pack::proxy_type, proxyType);
    pack.set_str(lt::settings_pack::proxy_hostname, proxy.value(QStringLiteral("host")).toString().toStdString());
    pack.set_int(lt::settings_pack::proxy_port, proxy.value(QStringLiteral("port")).toInt());
    if (hasAuth) {
        pack.set_str(lt::settings_pack::proxy_username, proxy.value(QStringLiteral("username")).toString().toStdString());
        pack.set_str(lt::settings_pack::proxy_password, proxy.value(QStringLiteral("password")).toString().toStdString());
    }
    pack.set_bool(lt::settings_pack::proxy_hostnames, true);
    pack.set_bool(lt::settings_pack::proxy_peer_connections, true);
}

void TorrentEngine::applyFlagsToTasks() {
    auto &impl = *m_impl;
    for (auto &task : impl.tasks) {
        if (!task.handle.is_valid())
            continue;
        try {
            if (impl.dht)
                task.handle.unset_flags(lt::torrent_flags::disable_dht);
            else
                task.handle.set_flags(lt::torrent_flags::disable_dht);
            if (impl.pex)
                task.handle.unset_flags(lt::torrent_flags::disable_pex);
            else
                task.handle.set_flags(lt::torrent_flags::disable_pex);
            if (impl.lsd)
                task.handle.unset_flags(lt::torrent_flags::disable_lsd);
            else
                task.handle.set_flags(lt::torrent_flags::disable_lsd);
        } catch (...) {
        }
    }
}
#endif
