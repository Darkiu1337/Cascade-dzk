#pragma once

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

// Multi-provider folder and file-host link resolver (JDownloader2-style LinkGrabber):
// MediaFire folders/files, Pixeldrain lists/files, Gofile folders, GitHub Releases,
// Internet Archive items, and Hugging Face repositories.
class LinkResolver : public QObject {
    Q_OBJECT

public:
    struct FileEntry {
        QString url;
        QString fileName;
        qint64 size = -1;
        QString subFolder;
        QString referrer;
        QString cookies;
        QVariantMap headers;
        bool needsResolve = false;
    };

    struct ResolveResult {
        bool ok = false;
        bool challengeRequired = false;
        QString directUrl;
        QString fileName;
        qint64 size = -1;
        QString error;
    };

    explicit LinkResolver(QNetworkAccessManager *net, QObject *parent = nullptr);

    static bool isSupportedFolderUrl(const QString &url);
    static bool isResolvableFileUrl(const QString &url);
    static QString providerName(const QString &url);

    // Pure parsers exposed for deterministic unit tests.
    static QString extractMediaFireFolderKey(const QString &url);
    static QString extractMediaFireFileKey(const QString &url);
    static bool extractTwitterStatus(const QString &url, QString *user = nullptr,
                                     QString *statusId = nullptr, int *photoIndex = nullptr);
    static ResolveResult parseMediaFireFilePage(const QByteArray &html, int httpCode, bool cfMitigated);
    static QList<FileEntry> parseFxTwitterJson(const QJsonObject &root, const QString &user,
                                               const QString &statusId, QString *packageName = nullptr);
    static QList<FileEntry> parseMediaFireFilesJson(const QJsonObject &root, const QString &subFolder,
                                                    bool *hasMore = nullptr);
    static QList<QPair<QString, QString>> parseMediaFireFoldersJson(const QJsonObject &root,
                                                                    bool *hasMore = nullptr);
    static QList<FileEntry> parsePixeldrainListJson(const QJsonObject &root, QString *packageName = nullptr);
    static QList<FileEntry> parseGofileContentJson(const QJsonObject &root, const QString &token,
                                                   const QString &subFolder, QString *packageName = nullptr);
    static QList<FileEntry> parseGitHubReleasesJson(const QJsonDocument &doc, QString *packageName = nullptr);
    static QList<FileEntry> parseArchiveOrgMetadataJson(const QJsonObject &root, const QString &identifier,
                                                        QString *packageName = nullptr);
    static QList<FileEntry> parseHuggingFaceTreeJson(const QJsonDocument &doc, const QString &repoPath,
                                                     const QString &branch, bool isDataset);

    void resolveFolder(const QString &url, const QString &cookies = {});
    void cancel();
    bool active() const { return m_active; }

    // Just-in-time single file resolution (e.g. MediaFire file page -> direct CDN link).
    void resolveFileUrl(const QString &url, const QString &cookies, const QString &userAgent,
                        std::function<void(const ResolveResult &)> callback);

signals:
    void progress(int pages, int files, const QString &status);
    void finished(const QVariantList &items, const QString &packageName, const QString &provider);
    void failed(const QString &message);

private:
    struct MediaFireJob {
        QString folderKey;
        QString subFolder;
        QString contentType; // "files" or "folders"
        int chunk = 1;
    };

    void startMediaFireFolder(const QString &folderKey);
    void pumpMediaFire();
    void startPixeldrain(const QString &url);
    void startGofile(const QString &contentId);
    void fetchGofileContent(const QString &contentId, const QString &token, const QString &subFolder);
    void startGitHubReleases(const QString &url);
    void startArchiveOrg(const QString &identifier);
    void startHuggingFace(const QString &url);
    void startTwitterStatus(const QString &user, const QString &statusId);
    void finishSuccess();
    void failWith(const QString &message);
    QNetworkRequest makeRequest(const QUrl &url, const QString &cookies = {}, const QString &referer = {}) const;

    QNetworkAccessManager *m_net = nullptr;
    bool m_active = false;
    int m_pages = 0;
    QString m_provider;
    QString m_packageName;
    QString m_cookies;
    QString m_cookieHost;
    QList<FileEntry> m_items;
    QSet<QString> m_seenUrls;
    QList<QPointer<QNetworkReply>> m_inflight;

    // MediaFire recursive queue
    QList<MediaFireJob> m_mfQueue;
    QSet<QString> m_mfSeenFolders;

    // Gofile recursive counter
    int m_gofilePending = 0;
};
