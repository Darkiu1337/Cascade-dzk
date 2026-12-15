#include "linkresolver.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

#include <utility>

namespace {

constexpr int kMaxItems = 2000;
constexpr int kMaxDepthFolders = 200;

QString cleanPathPart(QString name) {
    static const QRegularExpression unsafeChars(QStringLiteral("[/\\\\:*?\"<>|\\x00-\\x1f]"));
    name.replace(unsafeChars, QStringLiteral("_"));
    name = name.trimmed();
    while (name.startsWith('.'))
        name.remove(0, 1);
    return name;
}

QString joinSubFolder(const QString &parent, const QString &child) {
    const QString clean = cleanPathPart(child);
    if (clean.isEmpty())
        return parent;
    return parent.isEmpty() ? clean : parent + QStringLiteral("/") + clean;
}

QString decodeHtmlEntities(QString s) {
    s.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    s.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    s.replace(QStringLiteral("&#39;"), QStringLiteral("'"));
    return s;
}

QByteArray defaultUserAgent() {
    return QByteArrayLiteral("Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36");
}

} // namespace

LinkResolver::LinkResolver(QNetworkAccessManager *net, QObject *parent)
    : QObject(parent), m_net(net) {}

QString LinkResolver::extractMediaFireFolderKey(const QString &url) {
    const QUrl parsed(url.trimmed());
    const QString host = parsed.host().toLower();
    if (!host.endsWith(QStringLiteral("mediafire.com")))
        return {};
    static const QRegularExpression folderRe(QStringLiteral("^/folder/([a-zA-Z0-9]+)(?:/|$)"));
    const auto m = folderRe.match(parsed.path());
    if (m.hasMatch())
        return m.captured(1);
    // Legacy format: mediafire.com/?folderkey (13 chars typical)
    const QString query = parsed.query();
    static const QRegularExpression legacyRe(QStringLiteral("^([a-zA-Z0-9]{13})$"));
    if (parsed.path() == QStringLiteral("/") && legacyRe.match(query).hasMatch())
        return query;
    return {};
}

QString LinkResolver::extractMediaFireFileKey(const QString &url) {
    const QUrl parsed(url.trimmed());
    const QString host = parsed.host().toLower();
    if (!host.endsWith(QStringLiteral("mediafire.com")))
        return {};
    // Direct CDN links (downloadXXXX.mediafire.com) do NOT need page resolution.
    if (host.startsWith(QStringLiteral("download")))
        return {};
    static const QRegularExpression fileRe(QStringLiteral("^/(?:file|file_premium|view|download)/([a-zA-Z0-9]+)(?:/|$)"));
    const auto m = fileRe.match(parsed.path());
    if (m.hasMatch())
        return m.captured(1);
    const QString query = parsed.query();
    static const QRegularExpression legacyRe(QStringLiteral("^([a-zA-Z0-9]{15})$"));
    if (parsed.path() == QStringLiteral("/") && legacyRe.match(query).hasMatch())
        return query;
    return {};
}

bool LinkResolver::extractTwitterStatus(const QString &url, QString *user, QString *statusId, int *photoIndex) {
    const QUrl parsed(url.trimmed());
    if (!parsed.isValid() || (parsed.scheme() != QStringLiteral("http") && parsed.scheme() != QStringLiteral("https")))
        return false;
    const QString host = parsed.host().toLower();
    const bool isX = host == QStringLiteral("x.com") || host.endsWith(QStringLiteral(".x.com"))
                     || host == QStringLiteral("twitter.com") || host.endsWith(QStringLiteral(".twitter.com"));
    if (!isX)
        return false;
    static const QRegularExpression re(QStringLiteral("^/([^/]+)/status/(\\d+)(?:/photo/(\\d+))?(?:/|$)"));
    const auto m = re.match(parsed.path());
    if (!m.hasMatch())
        return false;
    if (user)
        *user = m.captured(1);
    if (statusId)
        *statusId = m.captured(2);
    if (photoIndex)
        *photoIndex = m.captured(3).isEmpty() ? 0 : m.captured(3).toInt();
    return true;
}

bool LinkResolver::isSupportedFolderUrl(const QString &url) {
    return !providerName(url).isEmpty();
}

bool LinkResolver::isResolvableFileUrl(const QString &url) {
    if (!extractMediaFireFileKey(url).isEmpty())
        return true;
    int photoIndex = 0;
    if (extractTwitterStatus(url, nullptr, nullptr, &photoIndex) && photoIndex > 0)
        return true;
    const QUrl parsed(url.trimmed());
    const QString host = parsed.host().toLower();
    if ((host == QStringLiteral("pixeldrain.com") || host.endsWith(QStringLiteral(".pixeldrain.com")))
        && parsed.path().startsWith(QStringLiteral("/u/"))) {
        return true;
    }
    return false;
}

QString LinkResolver::providerName(const QString &url) {
    const QUrl parsed(url.trimmed());
    if (!parsed.isValid() || (parsed.scheme() != QStringLiteral("http") && parsed.scheme() != QStringLiteral("https")))
        return {};
    const QString host = parsed.host().toLower();
    const QString path = parsed.path();

    if (!extractMediaFireFolderKey(url).isEmpty())
        return QStringLiteral("MediaFire");
    int photoIndex = 0;
    if (extractTwitterStatus(url, nullptr, nullptr, &photoIndex) && photoIndex > 0)
        return QStringLiteral("X / Twitter");
    if ((host == QStringLiteral("pixeldrain.com") || host.endsWith(QStringLiteral(".pixeldrain.com")))
        && (path.startsWith(QStringLiteral("/l/")) || path.startsWith(QStringLiteral("/u/")))) {
        return QStringLiteral("Pixeldrain");
    }
    if ((host == QStringLiteral("gofile.io") || host.endsWith(QStringLiteral(".gofile.io")))
        && path.startsWith(QStringLiteral("/d/"))) {
        return QStringLiteral("Gofile");
    }
    static const QRegularExpression githubReleasesRe(QStringLiteral("^/[^/]+/[^/]+/releases(?:/|$)"));
    static const QRegularExpression archiveOrgRe(QStringLiteral("^/(?:details|download)/[^/]+"));
    if (host == QStringLiteral("github.com") && githubReleasesRe.match(path).hasMatch())
        return QStringLiteral("GitHub");
    if ((host == QStringLiteral("archive.org") || host == QStringLiteral("www.archive.org"))
        && archiveOrgRe.match(path).hasMatch()) {
        return QStringLiteral("Archive.org");
    }
    if ((host == QStringLiteral("huggingface.co") || host == QStringLiteral("www.huggingface.co"))
        && path.contains(QStringLiteral("/tree/"))) {
        return QStringLiteral("Hugging Face");
    }
    return {};
}

// ---------------------------------------------------------------------------
// Pure parsers (also covered by unit tests).

LinkResolver::ResolveResult LinkResolver::parseMediaFireFilePage(const QByteArray &html, int httpCode,
                                                                 bool cfMitigated) {
    ResolveResult res;
    const QString text = QString::fromUtf8(html);
    if (cfMitigated || (httpCode == 403 && text.contains(QStringLiteral("cf-chl"), Qt::CaseInsensitive))
        || text.contains(QStringLiteral("challenges.cloudflare.com"), Qt::CaseInsensitive)) {
        res.challengeRequired = true;
        res.error = tr("MediaFire requested browser verification — open the link in your browser to download.");
        return res;
    }

    // 1. Scrambled base64 download link (data-scrambled-url="...")
    static const QRegularExpression scrambledRe(
        QStringLiteral("data-scrambled-url\\s*=\\s*[\"']([A-Za-z0-9+/=_-]+)[\"']"),
        QRegularExpression::CaseInsensitiveOption);
    if (const auto m = scrambledRe.match(text); m.hasMatch()) {
        const QString decoded = QString::fromUtf8(QByteArray::fromBase64(m.captured(1).toUtf8())).trimmed();
        if (decoded.startsWith(QStringLiteral("http://")) || decoded.startsWith(QStringLiteral("https://"))) {
            res.ok = true;
            res.directUrl = decoded;
            return res;
        }
    }

    // 2. Direct downloadButton href
    static const QRegularExpression buttonRe(
        QStringLiteral("<a[^>]+id\\s*=\\s*[\"']downloadButton[\"'][^>]+href\\s*=\\s*[\"'](https?://[^\"']+)[\"']"),
        QRegularExpression::CaseInsensitiveOption);
    if (const auto m = buttonRe.match(text); m.hasMatch()) {
        res.ok = true;
        res.directUrl = decodeHtmlEntities(m.captured(1));
        return res;
    }

    // 3. Fallback: href before id="downloadButton" or any download*.mediafire.com link
    static const QRegularExpression directRe(
        QStringLiteral("href\\s*=\\s*[\"'](https?://download\\d*\\.mediafire\\.com/[^\"']+)[\"']"),
        QRegularExpression::CaseInsensitiveOption);
    if (const auto m = directRe.match(text); m.hasMatch()) {
        res.ok = true;
        res.directUrl = decodeHtmlEntities(m.captured(1));
        return res;
    }

    res.error = httpCode >= 400
                    ? tr("MediaFire refused the request (HTTP %1).").arg(httpCode)
                    : tr("Could not find the direct download link on MediaFire.");
    return res;
}

QList<LinkResolver::FileEntry> LinkResolver::parseFxTwitterJson(const QJsonObject &root, const QString &user,
                                                                const QString &statusId, QString *packageName) {
    QList<FileEntry> out;
    const QJsonObject tweet = root.value(QStringLiteral("tweet")).toObject();
    const QString author = tweet.value(QStringLiteral("author")).toObject()
                               .value(QStringLiteral("screen_name")).toString();
    const QString handle = !author.isEmpty() ? author : user;
    if (packageName)
        *packageName = cleanPathPart(QStringLiteral("%1_%2").arg(handle, statusId));

    const QJsonObject media = tweet.value(QStringLiteral("media")).toObject();
    QJsonArray items = media.value(QStringLiteral("all")).toArray();
    if (items.isEmpty()) {
        for (const QJsonValue &v : media.value(QStringLiteral("photos")).toArray())
            items.append(v);
        for (const QJsonValue &v : media.value(QStringLiteral("videos")).toArray())
            items.append(v);
    }

    int idx = 0;
    for (const QJsonValue &val : items) {
        const QJsonObject obj = val.toObject();
        const QString url = obj.value(QStringLiteral("url")).toString();
        if (url.isEmpty())
            continue;
        ++idx;
        const QString type = obj.value(QStringLiteral("type")).toString();
        QString ext = QFileInfo(QUrl(url).path()).suffix().toLower();
        if (ext.isEmpty())
            ext = (type == QStringLiteral("video") || type == QStringLiteral("gif"))
                      ? QStringLiteral("mp4")
                      : QStringLiteral("jpg");
        FileEntry entry;
        entry.url = url;
        entry.fileName = cleanPathPart(QStringLiteral("%1_%2_%3.%4").arg(handle, statusId).arg(idx).arg(ext));
        entry.size = static_cast<qint64>(obj.value(QStringLiteral("size")).toDouble(-1));
        entry.referrer = QStringLiteral("https://x.com/");
        out.append(entry);
    }
    return out;
}

QList<LinkResolver::FileEntry> LinkResolver::parseMediaFireFilesJson(const QJsonObject &root,
                                                                     const QString &subFolder,
                                                                     bool *hasMore) {
    QList<FileEntry> out;
    const QJsonObject content = root.value(QStringLiteral("response")).toObject()
                                    .value(QStringLiteral("folder_content")).toObject();
    if (hasMore)
        *hasMore = content.value(QStringLiteral("more_chunks")).toString().toLower() == QStringLiteral("yes");

    const QJsonArray files = content.value(QStringLiteral("files")).toArray();
    for (const QJsonValue &val : files) {
        const QJsonObject obj = val.toObject();
        const QString quickkey = obj.value(QStringLiteral("quickkey")).toString();
        QString link = obj.value(QStringLiteral("links")).toObject()
                           .value(QStringLiteral("normal_download")).toString();
        if (link.isEmpty() && !quickkey.isEmpty())
            link = QStringLiteral("https://www.mediafire.com/file/%1/file").arg(quickkey);
        if (link.isEmpty())
            continue;
        FileEntry entry;
        entry.url = link;
        entry.fileName = obj.value(QStringLiteral("filename")).toString();
        if (entry.fileName.isEmpty())
            entry.fileName = quickkey;
        const QJsonValue sz = obj.value(QStringLiteral("size"));
        entry.size = sz.isString() ? sz.toString().toLongLong() : static_cast<qint64>(sz.toDouble(-1));
        entry.subFolder = subFolder;
        entry.referrer = QStringLiteral("https://www.mediafire.com/");
        entry.needsResolve = true;
        out.append(entry);
    }
    return out;
}

QList<QPair<QString, QString>> LinkResolver::parseMediaFireFoldersJson(const QJsonObject &root, bool *hasMore) {
    QList<QPair<QString, QString>> out;
    const QJsonObject content = root.value(QStringLiteral("response")).toObject()
                                    .value(QStringLiteral("folder_content")).toObject();
    if (hasMore)
        *hasMore = content.value(QStringLiteral("more_chunks")).toString().toLower() == QStringLiteral("yes");

    const QJsonArray folders = content.value(QStringLiteral("folders")).toArray();
    for (const QJsonValue &val : folders) {
        const QJsonObject obj = val.toObject();
        const QString key = obj.value(QStringLiteral("folderkey")).toString();
        const QString name = obj.value(QStringLiteral("name")).toString();
        if (!key.isEmpty())
            out.append({key, name});
    }
    return out;
}

QList<LinkResolver::FileEntry> LinkResolver::parsePixeldrainListJson(const QJsonObject &root, QString *packageName) {
    QList<FileEntry> out;
    if (packageName)
        *packageName = cleanPathPart(root.value(QStringLiteral("title")).toString());
    const QJsonArray files = root.value(QStringLiteral("files")).toArray();
    for (const QJsonValue &val : files) {
        const QJsonObject obj = val.toObject();
        const QString id = obj.value(QStringLiteral("id")).toString();
        if (id.isEmpty())
            continue;
        FileEntry entry;
        entry.url = QStringLiteral("https://pixeldrain.com/api/file/%1?download").arg(id);
        entry.fileName = obj.value(QStringLiteral("name")).toString();
        if (entry.fileName.isEmpty())
            entry.fileName = id;
        entry.size = static_cast<qint64>(obj.value(QStringLiteral("size")).toDouble(-1));
        entry.referrer = QStringLiteral("https://pixeldrain.com/");
        out.append(entry);
    }
    return out;
}

QList<LinkResolver::FileEntry> LinkResolver::parseGofileContentJson(const QJsonObject &root, const QString &token,
                                                                    const QString &subFolder,
                                                                    QString *packageName) {
    QList<FileEntry> out;
    const QJsonObject data = root.value(QStringLiteral("data")).toObject();
    if (packageName && packageName->isEmpty())
        *packageName = cleanPathPart(data.value(QStringLiteral("name")).toString());

    const QJsonObject children = data.value(QStringLiteral("children")).toObject();
    for (auto it = children.begin(); it != children.end(); ++it) {
        const QJsonObject child = it.value().toObject();
        if (child.value(QStringLiteral("type")).toString() != QStringLiteral("file"))
            continue;
        const QString link = child.value(QStringLiteral("link")).toString();
        if (link.isEmpty())
            continue;
        FileEntry entry;
        entry.url = link;
        entry.fileName = child.value(QStringLiteral("name")).toString();
        entry.size = static_cast<qint64>(child.value(QStringLiteral("size")).toDouble(-1));
        entry.subFolder = subFolder;
        entry.referrer = QStringLiteral("https://gofile.io/");
        if (!token.isEmpty()) {
            entry.cookies = QStringLiteral("accountToken=%1").arg(token);
            entry.headers.insert(QStringLiteral("Authorization"), QStringLiteral("Bearer %1").arg(token));
        }
        out.append(entry);
    }
    return out;
}

QList<LinkResolver::FileEntry> LinkResolver::parseGitHubReleasesJson(const QJsonDocument &doc, QString *packageName) {
    QList<FileEntry> out;
    QJsonArray releases;
    if (doc.isArray()) {
        // Take the latest release (first entry) when browsing /releases.
        const QJsonArray arr = doc.array();
        if (!arr.isEmpty())
            releases.append(arr.first());
    } else if (doc.isObject()) {
        releases.append(doc.object());
    }
    for (const QJsonValue &rval : releases) {
        const QJsonObject rel = rval.toObject();
        const QString tag = rel.value(QStringLiteral("tag_name")).toString();
        const QString name = rel.value(QStringLiteral("name")).toString();
        if (packageName && packageName->isEmpty())
            *packageName = cleanPathPart(!tag.isEmpty() ? tag : name);
        const QJsonArray assets = rel.value(QStringLiteral("assets")).toArray();
        for (const QJsonValue &aval : assets) {
            const QJsonObject asset = aval.toObject();
            const QString url = asset.value(QStringLiteral("browser_download_url")).toString();
            if (url.isEmpty())
                continue;
            FileEntry entry;
            entry.url = url;
            entry.fileName = asset.value(QStringLiteral("name")).toString();
            entry.size = static_cast<qint64>(asset.value(QStringLiteral("size")).toDouble(-1));
            out.append(entry);
        }
    }
    return out;
}

QList<LinkResolver::FileEntry> LinkResolver::parseArchiveOrgMetadataJson(const QJsonObject &root,
                                                                         const QString &identifier,
                                                                         QString *packageName) {
    QList<FileEntry> out;
    const QJsonObject meta = root.value(QStringLiteral("metadata")).toObject();
    if (packageName) {
        const QString title = meta.value(QStringLiteral("title")).toString();
        *packageName = cleanPathPart(!title.isEmpty() ? title : identifier);
    }
    const QJsonArray files = root.value(QStringLiteral("files")).toArray();
    for (const QJsonValue &val : files) {
        const QJsonObject obj = val.toObject();
        const QString name = obj.value(QStringLiteral("name")).toString();
        if (name.isEmpty())
            continue;
        // Skip internal Archive.org metadata/torrent sidecars unless they're the only files.
        const QString source = obj.value(QStringLiteral("source")).toString();
        if (source == QStringLiteral("metadata") || name.endsWith(QStringLiteral("_meta.xml"))
            || name.endsWith(QStringLiteral("_files.xml")) || name.endsWith(QStringLiteral("_meta.sqlite"))) {
            continue;
        }
        FileEntry entry;
        entry.url = QStringLiteral("https://archive.org/download/%1/%2")
                        .arg(identifier, QString::fromUtf8(QUrl::toPercentEncoding(name, "/")));
        const QFileInfo fi(name);
        entry.fileName = fi.fileName();
        const QString relDir = fi.path();
        if (!relDir.isEmpty() && relDir != QStringLiteral("."))
            entry.subFolder = relDir;
        const QJsonValue sz = obj.value(QStringLiteral("size"));
        entry.size = sz.isString() ? sz.toString().toLongLong() : static_cast<qint64>(sz.toDouble(-1));
        out.append(entry);
    }
    return out;
}

QList<LinkResolver::FileEntry> LinkResolver::parseHuggingFaceTreeJson(const QJsonDocument &doc,
                                                                      const QString &repoPath,
                                                                      const QString &branch,
                                                                      bool isDataset) {
    QList<FileEntry> out;
    const QString prefix = isDataset ? QStringLiteral("datasets/") : QString();
    for (const QJsonValue &val : doc.array()) {
        const QJsonObject obj = val.toObject();
        if (obj.value(QStringLiteral("type")).toString() != QStringLiteral("file"))
            continue;
        const QString path = obj.value(QStringLiteral("path")).toString();
        if (path.isEmpty())
            continue;
        FileEntry entry;
        entry.url = QStringLiteral("https://huggingface.co/%1%2/resolve/%3/%4?download=true")
                        .arg(prefix, repoPath, branch, QString::fromUtf8(QUrl::toPercentEncoding(path, "/")));
        const QFileInfo fi(path);
        entry.fileName = fi.fileName();
        const QString relDir = fi.path();
        if (!relDir.isEmpty() && relDir != QStringLiteral("."))
            entry.subFolder = relDir;
        const QJsonObject lfs = obj.value(QStringLiteral("lfs")).toObject();
        entry.size = lfs.contains(QStringLiteral("size"))
                         ? static_cast<qint64>(lfs.value(QStringLiteral("size")).toDouble(-1))
                         : static_cast<qint64>(obj.value(QStringLiteral("size")).toDouble(-1));
        out.append(entry);
    }
    return out;
}

// ---------------------------------------------------------------------------
// Live network orchestration.

QNetworkRequest LinkResolver::makeRequest(const QUrl &url, const QString &cookies, const QString &referer) const {
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, defaultUserAgent());
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(25000);
    QString cookieHeader = cookies;
    if (cookieHeader.isEmpty() && !m_cookies.isEmpty() && !m_cookieHost.isEmpty()) {
        const QString host = url.host().toLower();
        if (host == m_cookieHost || host.endsWith(QStringLiteral(".") + m_cookieHost))
            cookieHeader = m_cookies;
    }
    if (!cookieHeader.isEmpty())
        req.setRawHeader("Cookie", cookieHeader.toUtf8());
    if (!referer.isEmpty())
        req.setRawHeader("Referer", referer.toUtf8());
    return req;
}

void LinkResolver::cancel() {
    m_active = false;
    m_cookies.clear();
    m_cookieHost.clear();
    m_mfQueue.clear();
    m_mfSeenFolders.clear();
    m_gofilePending = 0;
    for (const QPointer<QNetworkReply> &reply : m_inflight) {
        if (reply)
            reply->abort();
    }
    m_inflight.clear();
}

void LinkResolver::resolveFolder(const QString &url, const QString &cookies) {
    cancel();
    m_provider = providerName(url);
    QString twUser, twId;
    const bool isTwitter = extractTwitterStatus(url, &twUser, &twId);
    if (m_provider.isEmpty() && isTwitter)
        m_provider = QStringLiteral("X / Twitter");
    if (m_provider.isEmpty()) {
        emit failed(tr("Unsupported folder link."));
        return;
    }
    m_active = true;
    m_pages = 0;
    m_packageName.clear();
    m_cookies = cookies;
    m_cookieHost = QUrl(url).host().toLower();
    while (m_cookieHost.startsWith(QStringLiteral("www.")))
        m_cookieHost.remove(0, 4);
    m_items.clear();
    m_seenUrls.clear();
    emit progress(0, 0, m_provider);

    if (m_provider == QStringLiteral("MediaFire")) {
        startMediaFireFolder(extractMediaFireFolderKey(url));
    } else if (m_provider == QStringLiteral("X / Twitter")) {
        startTwitterStatus(twUser, twId);
    } else if (m_provider == QStringLiteral("Pixeldrain")) {
        startPixeldrain(url);
    } else if (m_provider == QStringLiteral("Gofile")) {
        const QUrl parsed(url.trimmed());
        const QString id = parsed.path().section(QStringLiteral("/d/"), 1).section('/', 0, 0);
        startGofile(id);
    } else if (m_provider == QStringLiteral("GitHub")) {
        startGitHubReleases(url);
    } else if (m_provider == QStringLiteral("Archive.org")) {
        const QUrl parsed(url.trimmed());
        const QString id = parsed.path().section('/', 2, 2);
        startArchiveOrg(id);
    } else if (m_provider == QStringLiteral("Hugging Face")) {
        startHuggingFace(url);
    } else {
        failWith(tr("Unsupported folder link."));
    }
}

void LinkResolver::startMediaFireFolder(const QString &folderKey) {
    if (folderKey.isEmpty()) {
        failWith(tr("Could not read the MediaFire folder key."));
        return;
    }
    m_mfSeenFolders.insert(folderKey);
    const QUrl infoUrl(QStringLiteral("https://www.mediafire.com/api/1.5/folder/get_info.php?folder_key=%1&response_format=json")
                           .arg(folderKey));
    QNetworkReply *reply = m_net->get(makeRequest(infoUrl));
    m_inflight.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, folderKey] {
        reply->deleteLater();
        m_inflight.removeAll(reply);
        if (!m_active)
            return;
        ++m_pages;
        if (reply->error() == QNetworkReply::NoError) {
            const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
            const QString name = root.value(QStringLiteral("response")).toObject()
                                     .value(QStringLiteral("folder_info")).toObject()
                                     .value(QStringLiteral("name")).toString();
            if (!name.isEmpty())
                m_packageName = cleanPathPart(name);
        }
        m_mfQueue.append({folderKey, QString(), QStringLiteral("files"), 1});
        m_mfQueue.append({folderKey, QString(), QStringLiteral("folders"), 1});
        emit progress(m_pages, m_items.size(),
                      m_packageName.isEmpty() ? QStringLiteral("MediaFire") : m_packageName);
        pumpMediaFire();
    });
}

void LinkResolver::pumpMediaFire() {
    if (!m_active)
        return;
    if (m_mfQueue.isEmpty() || m_items.size() >= kMaxItems) {
        finishSuccess();
        return;
    }
    const MediaFireJob job = m_mfQueue.takeFirst();
    const QUrl url(QStringLiteral("https://www.mediafire.com/api/1.5/folder/get_content.php"
                                  "?folder_key=%1&content_type=%2&chunk=%3&response_format=json")
                       .arg(job.folderKey, job.contentType)
                       .arg(job.chunk));
    QNetworkReply *reply = m_net->get(makeRequest(url));
    m_inflight.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, job] {
        reply->deleteLater();
        m_inflight.removeAll(reply);
        if (!m_active)
            return;
        ++m_pages;
        if (reply->error() != QNetworkReply::NoError) {
            if (m_items.isEmpty() && m_mfQueue.isEmpty()) {
                failWith(tr("Could not read the MediaFire folder: %1").arg(reply->errorString()));
                return;
            }
            pumpMediaFire();
            return;
        }
        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        const QString result = root.value(QStringLiteral("response")).toObject()
                                   .value(QStringLiteral("result")).toString();
        if (result == QStringLiteral("Error")) {
            const QString msg = root.value(QStringLiteral("response")).toObject()
                                    .value(QStringLiteral("message")).toString();
            if (m_items.isEmpty() && m_mfQueue.isEmpty()) {
                failWith(msg.isEmpty() ? tr("MediaFire returned an error for this folder.") : msg);
                return;
            }
            pumpMediaFire();
            return;
        }

        bool more = false;
        if (job.contentType == QStringLiteral("files")) {
            QList<FileEntry> files = parseMediaFireFilesJson(root, job.subFolder, &more);
            for (FileEntry &f : files) {
                if (m_items.size() >= kMaxItems)
                    break;
                if (!m_cookies.isEmpty())
                    f.cookies = m_cookies;
                if (!m_seenUrls.contains(f.url)) {
                    m_seenUrls.insert(f.url);
                    m_items.append(std::move(f));
                }
            }
        } else {
            const auto folders = parseMediaFireFoldersJson(root, &more);
            for (const auto &pair : folders) {
                if (m_mfSeenFolders.size() >= kMaxDepthFolders || m_mfSeenFolders.contains(pair.first))
                    continue;
                m_mfSeenFolders.insert(pair.first);
                const QString nextSub = joinSubFolder(job.subFolder, pair.second);
                m_mfQueue.append({pair.first, nextSub, QStringLiteral("files"), 1});
                m_mfQueue.append({pair.first, nextSub, QStringLiteral("folders"), 1});
            }
        }
        if (more && job.chunk < 50 && m_items.size() < kMaxItems)
            m_mfQueue.prepend({job.folderKey, job.subFolder, job.contentType, job.chunk + 1});

        emit progress(m_pages, m_items.size(),
                      job.subFolder.isEmpty() ? m_packageName : job.subFolder);
        pumpMediaFire();
    });
}

void LinkResolver::startPixeldrain(const QString &url) {
    const QUrl parsed(url.trimmed());
    const QString path = parsed.path();
    const bool isList = path.startsWith(QStringLiteral("/l/"));
    const QString id = path.section('/', 2, 2);
    if (id.isEmpty()) {
        failWith(tr("Could not read the Pixeldrain link."));
        return;
    }
    const QUrl apiUrl = isList ? QUrl(QStringLiteral("https://pixeldrain.com/api/list/%1").arg(id))
                               : QUrl(QStringLiteral("https://pixeldrain.com/api/file/%1/info").arg(id));
    QNetworkReply *reply = m_net->get(makeRequest(apiUrl));
    m_inflight.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, isList, id] {
        reply->deleteLater();
        m_inflight.removeAll(reply);
        if (!m_active)
            return;
        ++m_pages;
        if (reply->error() != QNetworkReply::NoError) {
            failWith(tr("Could not read Pixeldrain: %1").arg(reply->errorString()));
            return;
        }
        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        if (isList) {
            m_items = parsePixeldrainListJson(root, &m_packageName);
        } else {
            FileEntry entry;
            entry.url = QStringLiteral("https://pixeldrain.com/api/file/%1?download").arg(id);
            entry.fileName = root.value(QStringLiteral("name")).toString();
            if (entry.fileName.isEmpty())
                entry.fileName = id;
            entry.size = static_cast<qint64>(root.value(QStringLiteral("size")).toDouble(-1));
            entry.referrer = QStringLiteral("https://pixeldrain.com/");
            m_items.append(entry);
        }
        finishSuccess();
    });
}

void LinkResolver::startGofile(const QString &contentId) {
    if (contentId.isEmpty()) {
        failWith(tr("Could not read the Gofile folder link."));
        return;
    }
    // Create an anonymous guest token via Gofile's public API.
    QNetworkRequest tokenReq = makeRequest(QUrl(QStringLiteral("https://api.gofile.io/accounts")));
    tokenReq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_net->post(tokenReq, QByteArrayLiteral("{}"));
    m_inflight.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, contentId] {
        reply->deleteLater();
        m_inflight.removeAll(reply);
        if (!m_active)
            return;
        ++m_pages;
        if (reply->error() != QNetworkReply::NoError) {
            failWith(tr("Could not connect to Gofile: %1").arg(reply->errorString()));
            return;
        }
        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        const QString token = root.value(QStringLiteral("data")).toObject()
                                  .value(QStringLiteral("token")).toString();
        if (token.isEmpty()) {
            failWith(tr("Gofile did not issue an access token."));
            return;
        }
        m_gofilePending = 0;
        fetchGofileContent(contentId, token, QString());
    });
}

void LinkResolver::fetchGofileContent(const QString &contentId, const QString &token, const QString &subFolder) {
    if (!m_active)
        return;
    ++m_gofilePending;
    QNetworkRequest req = makeRequest(QUrl(QStringLiteral("https://api.gofile.io/contents/%1?wt=4fd6sg89d7s6").arg(contentId)));
    req.setRawHeader("Authorization", "Bearer " + token.toUtf8());
    QNetworkReply *reply = m_net->get(req);
    m_inflight.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, token, subFolder] {
        reply->deleteLater();
        m_inflight.removeAll(reply);
        --m_gofilePending;
        if (!m_active)
            return;
        ++m_pages;
        if (reply->error() != QNetworkReply::NoError) {
            if (m_gofilePending <= 0 && m_items.isEmpty()) {
                failWith(tr("Could not read the Gofile folder: %1").arg(reply->errorString()));
                return;
            }
        } else {
            const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
            QList<FileEntry> files = parseGofileContentJson(root, token, subFolder, &m_packageName);
            for (FileEntry &f : files) {
                if (m_items.size() >= kMaxItems)
                    break;
                if (!m_seenUrls.contains(f.url)) {
                    m_seenUrls.insert(f.url);
                    m_items.append(std::move(f));
                }
            }
            // Recurse into subfolders
            const QJsonObject children = root.value(QStringLiteral("data")).toObject()
                                             .value(QStringLiteral("children")).toObject();
            for (auto it = children.begin(); it != children.end(); ++it) {
                const QJsonObject child = it.value().toObject();
                if (child.value(QStringLiteral("type")).toString() == QStringLiteral("folder")) {
                    const QString id = child.value(QStringLiteral("id")).toString();
                    const QString name = child.value(QStringLiteral("name")).toString();
                    if (!id.isEmpty() && m_pages < kMaxDepthFolders)
                        fetchGofileContent(id, token, joinSubFolder(subFolder, name));
                }
            }
        }
        emit progress(m_pages, m_items.size(), subFolder.isEmpty() ? m_packageName : subFolder);
        if (m_gofilePending <= 0)
            finishSuccess();
    });
}

void LinkResolver::startGitHubReleases(const QString &url) {
    const QUrl parsed(url.trimmed());
    const QStringList segs = parsed.path().split('/', Qt::SkipEmptyParts);
    if (segs.size() < 3) {
        failWith(tr("Could not read the GitHub release link."));
        return;
    }
    const QString owner = segs.at(0);
    const QString repo = segs.at(1);
    QUrl apiUrl;
    if (segs.size() >= 5 && segs.at(3) == QStringLiteral("tag")) {
        apiUrl = QUrl(QStringLiteral("https://api.github.com/repos/%1/%2/releases/tags/%3")
                          .arg(owner, repo, segs.at(4)));
    } else {
        apiUrl = QUrl(QStringLiteral("https://api.github.com/repos/%1/%2/releases?per_page=1").arg(owner, repo));
    }
    QNetworkRequest req = makeRequest(apiUrl);
    req.setRawHeader("Accept", "application/vnd.github+json");
    QNetworkReply *reply = m_net->get(req);
    m_inflight.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, repo] {
        reply->deleteLater();
        m_inflight.removeAll(reply);
        if (!m_active)
            return;
        ++m_pages;
        if (reply->error() != QNetworkReply::NoError) {
            failWith(tr("Could not read GitHub releases: %1").arg(reply->errorString()));
            return;
        }
        QString tag;
        m_items = parseGitHubReleasesJson(QJsonDocument::fromJson(reply->readAll()), &tag);
        m_packageName = cleanPathPart(tag.isEmpty() ? repo : (repo + QStringLiteral("-") + tag));
        finishSuccess();
    });
}

void LinkResolver::startArchiveOrg(const QString &identifier) {
    if (identifier.isEmpty()) {
        failWith(tr("Could not read the Archive.org item link."));
        return;
    }
    const QUrl apiUrl(QStringLiteral("https://archive.org/metadata/%1").arg(identifier));
    QNetworkReply *reply = m_net->get(makeRequest(apiUrl));
    m_inflight.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, identifier] {
        reply->deleteLater();
        m_inflight.removeAll(reply);
        if (!m_active)
            return;
        ++m_pages;
        if (reply->error() != QNetworkReply::NoError) {
            failWith(tr("Could not read Archive.org: %1").arg(reply->errorString()));
            return;
        }
        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        m_items = parseArchiveOrgMetadataJson(root, identifier, &m_packageName);
        finishSuccess();
    });
}

void LinkResolver::startHuggingFace(const QString &url) {
    const QUrl parsed(url.trimmed());
    QStringList segs = parsed.path().split('/', Qt::SkipEmptyParts);
    bool isDataset = false;
    if (!segs.isEmpty() && segs.first() == QStringLiteral("datasets")) {
        isDataset = true;
        segs.removeFirst();
    }
    const int treeIdx = segs.indexOf(QStringLiteral("tree"));
    if (treeIdx < 2 || treeIdx + 1 >= segs.size()) {
        failWith(tr("Could not read the Hugging Face folder link."));
        return;
    }
    const QString repoPath = segs.mid(0, treeIdx).join('/');
    const QString branch = segs.at(treeIdx + 1);
    const QString subPath = segs.mid(treeIdx + 2).join('/');
    const QString kind = isDataset ? QStringLiteral("datasets") : QStringLiteral("models");
    QString apiStr = QStringLiteral("https://huggingface.co/api/%1/%2/tree/%3").arg(kind, repoPath, branch);
    if (!subPath.isEmpty())
        apiStr += QStringLiteral("/") + subPath;
    apiStr += QStringLiteral("?recursive=true");

    QNetworkReply *reply = m_net->get(makeRequest(QUrl(apiStr)));
    m_inflight.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, repoPath, branch, isDataset] {
        reply->deleteLater();
        m_inflight.removeAll(reply);
        if (!m_active)
            return;
        ++m_pages;
        if (reply->error() != QNetworkReply::NoError) {
            failWith(tr("Could not read Hugging Face: %1").arg(reply->errorString()));
            return;
        }
        m_packageName = cleanPathPart(repoPath.section('/', -1));
        m_items = parseHuggingFaceTreeJson(QJsonDocument::fromJson(reply->readAll()), repoPath, branch, isDataset);
        finishSuccess();
    });
}

void LinkResolver::startTwitterStatus(const QString &user, const QString &statusId) {
    if (statusId.isEmpty()) {
        failWith(tr("Could not read the X post link."));
        return;
    }
    const QString handle = user.isEmpty() ? QStringLiteral("i") : user;
    const QUrl apiUrl(QStringLiteral("https://api.fxtwitter.com/%1/status/%2").arg(handle, statusId));
    QNetworkReply *reply = m_net->get(makeRequest(apiUrl));
    m_inflight.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, handle, statusId] {
        reply->deleteLater();
        m_inflight.removeAll(reply);
        if (!m_active)
            return;
        ++m_pages;
        if (reply->error() != QNetworkReply::NoError) {
            failWith(tr("Could not read the X post: %1").arg(reply->errorString()));
            return;
        }
        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        m_items = parseFxTwitterJson(root, handle, statusId, &m_packageName);
        if (m_items.isEmpty()) {
            failWith(tr("No downloadable images or videos found in this post."));
            return;
        }
        finishSuccess();
    });
}

void LinkResolver::finishSuccess() {
    if (!m_active)
        return;
    m_active = false;
    m_cookies.clear();
    m_cookieHost.clear();
    QVariantList list;
    list.reserve(m_items.size());
    for (const FileEntry &entry : m_items) {
        QVariantMap map;
        map.insert(QStringLiteral("url"), entry.url);
        map.insert(QStringLiteral("fileName"), entry.fileName);
        map.insert(QStringLiteral("size"), entry.size);
        if (!entry.subFolder.isEmpty())
            map.insert(QStringLiteral("subFolder"), entry.subFolder);
        if (!entry.referrer.isEmpty())
            map.insert(QStringLiteral("referrer"), entry.referrer);
        if (!entry.cookies.isEmpty())
            map.insert(QStringLiteral("cookies"), entry.cookies);
        if (!entry.headers.isEmpty())
            map.insert(QStringLiteral("headers"), entry.headers);
        list.append(map);
    }
    emit finished(list, m_packageName, m_provider);
}

void LinkResolver::failWith(const QString &message) {
    m_active = false;
    m_cookies.clear();
    m_cookieHost.clear();
    emit failed(message);
}

// ---------------------------------------------------------------------------
// Single file URL resolution (just-in-time before downloading).

void LinkResolver::resolveFileUrl(const QString &url, const QString &cookies, const QString &userAgent,
                                  std::function<void(const ResolveResult &)> callback) {
    const QUrl parsed(url.trimmed());
    const QString host = parsed.host().toLower();

    // Pixeldrain /u/<id> -> direct /api/file/<id>?download
    if ((host == QStringLiteral("pixeldrain.com") || host.endsWith(QStringLiteral(".pixeldrain.com")))
        && parsed.path().startsWith(QStringLiteral("/u/"))) {
        const QString id = parsed.path().section('/', 2, 2);
        ResolveResult res;
        res.ok = !id.isEmpty();
        res.directUrl = QStringLiteral("https://pixeldrain.com/api/file/%1?download").arg(id);
        callback(res);
        return;
    }

    // X / Twitter /photo/<n> -> resolve original-resolution image via FxTwitter public API
    QString twUser, twId;
    int twPhoto = 0;
    if (extractTwitterStatus(url, &twUser, &twId, &twPhoto) && twPhoto > 0) {
        const QString handle = twUser.isEmpty() ? QStringLiteral("i") : twUser;
        const QUrl apiUrl(QStringLiteral("https://api.fxtwitter.com/%1/status/%2").arg(handle, twId));
        QNetworkReply *reply = m_net->get(makeRequest(apiUrl));
        connect(reply, &QNetworkReply::finished, this, [reply, handle, twId, twPhoto, callback] {
            const QByteArray body = reply->readAll().left(2 * 1024 * 1024);
            const QString errStr = reply->errorString();
            const bool netErr = reply->error() != QNetworkReply::NoError && body.isEmpty();
            reply->deleteLater();
            ResolveResult res;
            if (netErr) {
                res.error = errStr;
                callback(res);
                return;
            }
            const QList<FileEntry> entries = parseFxTwitterJson(QJsonDocument::fromJson(body).object(), handle, twId);
            if (entries.isEmpty()) {
                res.error = tr("No downloadable images or videos found in this post.");
                callback(res);
                return;
            }
            const int idx = qBound(0, twPhoto - 1, entries.size() - 1);
            res.ok = true;
            res.directUrl = entries.at(idx).url;
            res.fileName = entries.at(idx).fileName;
            res.size = entries.at(idx).size;
            callback(res);
        });
        return;
    }

    // MediaFire /file/<quickkey>/... -> fetch file page and extract downloadButton / data-scrambled-url
    if (!extractMediaFireFileKey(url).isEmpty()) {
        QNetworkRequest req = makeRequest(parsed, cookies, QStringLiteral("https://www.mediafire.com/"));
        if (!userAgent.isEmpty())
            req.setHeader(QNetworkRequest::UserAgentHeader, userAgent.toUtf8());
        QNetworkReply *reply = m_net->get(req);
        connect(reply, &QNetworkReply::finished, this, [reply, callback] {
            const int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const bool cfMitigated = !reply->rawHeader("cf-mitigated").isEmpty();
            const QByteArray body = reply->readAll().left(2 * 1024 * 1024);
            const QString errStr = reply->errorString();
            const bool netErr = reply->error() != QNetworkReply::NoError && body.isEmpty();
            reply->deleteLater();
            if (netErr) {
                ResolveResult res;
                res.error = errStr;
                callback(res);
                return;
            }
            callback(parseMediaFireFilePage(body, httpCode, cfMitigated));
        });
        return;
    }

    ResolveResult passthrough;
    passthrough.ok = true;
    passthrough.directUrl = url;
    callback(passthrough);
}
