#pragma once

#include <QAbstractListModel>
#include <QDBusUnixFileDescriptor>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QSqlDatabase>
#include <QLocalServer>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

#include "downloadengine.h"
#include "ipcserver.h"
#include "linkresolver.h"
#include "portalfilepicker.h"

class QProcess;
class TorrentEngine;

class Backend : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int totalCount READ totalCount NOTIFY countsChanged)
    Q_PROPERTY(int activeCount READ activeCount NOTIFY countsChanged)
    Q_PROPERTY(int queuedCount READ queuedCount NOTIFY countsChanged)
    Q_PROPERTY(int completedCount READ completedCount NOTIFY countsChanged)
    Q_PROPERTY(int failedCount READ failedCount NOTIFY countsChanged)
    Q_PROPERTY(int pausedCount READ pausedCount NOTIFY countsChanged)
    Q_PROPERTY(QVariantMap categoryCounts READ categoryCounts NOTIFY countsChanged)
    Q_PROPERTY(qint64 totalSpeed READ totalSpeed NOTIFY speedChanged)
    Q_PROPERTY(QVariantMap settings READ settings NOTIFY settingsChanged)
    Q_PROPERTY(QString themeMode READ themeMode WRITE setThemeMode NOTIFY settingsChanged)
    Q_PROPERTY(QVariantMap detail READ detail NOTIFY detailChanged)
    Q_PROPERTY(QString selectedId READ selectedId NOTIFY selectionChanged)
    Q_PROPERTY(QString filter READ filter NOTIFY filterChanged)
    Q_PROPERTY(QString category READ category NOTIFY filterChanged)
    Q_PROPERTY(QString search READ search NOTIFY filterChanged)
    Q_PROPERTY(bool browserConnected READ browserConnected NOTIFY browserChanged)
    Q_PROPERTY(bool hostInstalled READ browserHostInstalled NOTIFY browserChanged)
    Q_PROPERTY(QString browserName READ browserName NOTIFY browserChanged)
    Q_PROPERTY(QString extensionDir READ extensionPath CONSTANT)
    Q_PROPERTY(QString downloadDir READ downloadDir NOTIFY settingsChanged)
    Q_PROPERTY(QString folder READ folder WRITE setFolder NOTIFY settingsChanged)
    Q_PROPERTY(bool grabbing READ grabbing NOTIFY grabbingChanged)
    Q_PROPERTY(bool ytDlpAvailable READ ytDlpAvailable CONSTANT)
    Q_PROPERTY(bool ffmpegAvailable READ ffmpegAvailable CONSTANT)
    Q_PROPERTY(int visibleCount READ visibleCount NOTIFY filterChanged)
    Q_PROPERTY(bool queuePaused READ queuePaused NOTIFY queueChanged)
    Q_PROPERTY(bool scheduleBlocked READ scheduleBlocked NOTIFY scheduleChanged)
    Q_PROPERTY(QString scheduleStatus READ scheduleStatus NOTIFY scheduleChanged)
    Q_PROPERTY(QString sortKey READ sortKey NOTIFY filterChanged)
    Q_PROPERTY(bool sortDescending READ sortDescending NOTIFY filterChanged)
    Q_PROPERTY(QVariantMap stats READ stats NOTIFY countsChanged)
    Q_PROPERTY(bool caronaMode READ caronaMode NOTIFY settingsChanged)
    Q_PROPERTY(bool reducedMotion READ reducedMotion NOTIFY settingsChanged)
    Q_PROPERTY(bool torrentsAvailable READ torrentsAvailable CONSTANT)

public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        FileNameRole,
        UrlRole,
        HostRole,
        StatusRole,
        SizeRole,
        ReceivedRole,
        ProgressRole,
        SpeedRole,
        EtaRole,
        CategoryRole,
        KindRole,
        ErrorRole,
        SavePathRole,
        SaveDirRole,
        ConnectionsRole,
        ActiveConnectionsRole,
        AddedRole,
        FinishedRole,
        ResumableRole,
        PausedRole,
        PriorityRole,
        PackageRole,
        ChecksumStatusRole,
        ArchivedRole,
        ExtractedRole,
        TorrentUploadRateRole,
        TorrentRatioRole,
        TorrentPeersRole,
        TorrentSeedsRole,
        TorrentUploadedRole,
        TorrentDownloadedRole,
        TorrentSeedSecondsRole,
        TorrentInfoHashRole,
        TorrentTrackerRole,
        TorrentMetadataRole,
        TorrentPayloadCompleteRole,
        TorrentFilesRole,
        RemovingRole
    };

    explicit Backend(QObject *parent = nullptr);
    ~Backend() override;

    int totalCount() const;
    int activeCount() const;
    int queuedCount() const;
    int completedCount() const;
    int failedCount() const;
    int pausedCount() const;
    QVariantMap categoryCounts() const;
    qint64 totalSpeed() const;
    QVariantMap settings() const { return m_settings; }
    QString themeMode() const;
    void setThemeMode(const QString &mode);
    QVariantMap detail() const { return m_detail; }
    QString selectedId() const { return m_selected; }
    QString filter() const { return m_filter; }
    QString category() const { return m_category; }
    QString search() const { return m_search; }
    bool browserConnected() const { return m_browserConnected; }
    QString browserName() const { return m_browserName; }
    QString downloadDir() const;
    QString folder() const { return m_folder; }
    void setFolder(const QString &folder);
    bool grabbing() const { return m_grabActive; }
    bool ytDlpAvailable() const;
    bool ffmpegAvailable() const;
    int visibleCount() const { return m_visible.size(); }
    bool queuePaused() const { return m_queuePaused; }
    bool scheduleBlocked() const { return m_scheduleBlocked; }
    QString scheduleStatus() const { return m_scheduleStatus; }
    QString sortKey() const { return m_sortKey; }
    bool sortDescending() const { return m_sortDescending; }
    QVariantMap stats() const;
    bool caronaMode() const;
    bool reducedMotion() const;
    bool torrentsAvailable() const;

    // QAbstractListModel
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE QString addDownload(const QVariantMap &fields);
    Q_INVOKABLE QVariantMap addDownloadChecked(const QVariantMap &fields);
    Q_INVOKABLE QVariantMap checkTorrentFile(const QString &path);
    Q_INVOKABLE void chooseTorrentFile();
    Q_INVOKABLE bool setTorrentFileSelection(const QString &id, const QVariantList &selectedIndices);
    Q_INVOKABLE void stopSeeding(const QString &id);
    Q_INVOKABLE QString kindForDownload(const QString &id) const;
    Q_INVOKABLE int addBatchText(const QString &text, const QString &saveDir = {},
                                 bool start = true, int connections = 0);
    Q_INVOKABLE int addBatchItems(const QVariantList &items);
    Q_INVOKABLE QString addVideoDownload(const QVariantMap &fields);
    Q_INVOKABLE QString acceptDownload(const QVariantMap &fields);
    Q_INVOKABLE void pauseDownload(const QString &id);
    Q_INVOKABLE void resumeDownload(const QString &id);
    Q_INVOKABLE void toggleDownload(const QString &id);
    Q_INVOKABLE void removeDownload(const QString &id, bool removeFile = false);
    Q_INVOKABLE void restartDownload(const QString &id);
    Q_INVOKABLE void setDownloadConnections(const QString &id, int connections);
    Q_INVOKABLE void setDownloadSpeedLimit(const QString &id, qint64 bytesPerSecond);
    Q_INVOKABLE void setDownloadPriority(const QString &id, int priority);
    Q_INVOKABLE void moveDownload(const QString &id, int delta);
    Q_INVOKABLE void pauseQueue();
    Q_INVOKABLE void resumeQueue();
    Q_INVOKABLE void verifyDownload(const QString &id);
    Q_INVOKABLE void refreshDownloadUrl(const QString &id, const QString &url, const QString &cookies = {});
    Q_INVOKABLE void redownloadDownload(const QString &id);
    Q_INVOKABLE void extractDownload(const QString &id);
    Q_INVOKABLE void setCaronaMode(bool enabled);
    Q_INVOKABLE QString exportQueue(const QString &path = {});
    Q_INVOKABLE int importQueue(const QString &path = {});
    Q_INVOKABLE void purgeHistory();
    Q_INVOKABLE void setSort(const QString &key, bool descending);
    Q_INVOKABLE void refreshCookies(const QString &id, const QString &cookies, const QString &finalUrlCookies = {});
    Q_INVOKABLE void setDownloadExtractAfter(const QString &id, bool enabled);
    Q_INVOKABLE bool isVideoSiteUrl(const QString &url) const;
    Q_INVOKABLE bool isFolderUrl(const QString &url) const;
    Q_INVOKABLE QString folderProvider(const QString &url) const;
    Q_INVOKABLE void openFile(const QString &id);
    Q_INVOKABLE void revealFile(const QString &id);
    Q_INVOKABLE void copyText(const QString &text);
    Q_INVOKABLE void openFolderFor(const QString &id);
    Q_INVOKABLE void selectDownload(const QString &id);
    Q_INVOKABLE void setFilter(const QString &filter);
    Q_INVOKABLE void setCategory(const QString &category);
    Q_INVOKABLE void setSearch(const QString &search);
    Q_INVOKABLE void setSetting(const QString &key, const QVariant &value);
    Q_INVOKABLE void chooseFolder(const QString &current = {});
    Q_INVOKABLE void probeVideo(const QString &url, const QString &cookies = {},
                                const QString &userAgent = {});
    Q_INVOKABLE void startGrab(const QString &url, int depth, const QString &extensions,
                               bool sameHost = true);
    Q_INVOKABLE void cancelGrab();
    Q_INVOKABLE void addGrabResults(const QVariantList &urls, const QString &packageFolder = {});
    Q_INVOKABLE void openUrl(const QString &url);
    Q_INVOKABLE void addUrls(const QVariantList &urls);
    Q_INVOKABLE QString humanSize(qint64 bytes) const;
    Q_INVOKABLE int rowForDownload(const QString &id) const;
    Q_INVOKABLE QString idAtRow(int row) const;
    Q_INVOKABLE void pauseAll();
    Q_INVOKABLE void resumeAll();
    Q_INVOKABLE void openDownloadFolder();
    Q_INVOKABLE bool browserHostInstalled() const;
    Q_INVOKABLE QString extensionPath() const;
    Q_INVOKABLE bool installBrowserHost();
    Q_INVOKABLE void openExtensionFolder();
    Q_INVOKABLE void showToast(const QString &message, const QString &kind = QStringLiteral("info"));
    Q_INVOKABLE void clearFinished();
    Q_INVOKABLE void dismissPendingDownload();
    Q_INVOKABLE void activatePendingDownload(const QVariantMap &payload);
    Q_INVOKABLE QVariantMap pendingDownload() const { return m_pendingDownload; }
    Q_INVOKABLE QString resolveDuplicate(const QString &action, const QString &customName = {});
    Q_INVOKABLE void dismissDuplicate();
    Q_INVOKABLE QVariantMap pendingDuplicate() const { return m_pendingDuplicateInfo; }
    Q_INVOKABLE QString handleCommand(const QString &command, const QVariantMap &args = {});
    void setThemeTokens(const QVariantMap &tokens);

    static QJsonObject parseVideoJson(const QByteArray &json);
    static QString instanceServerName();

signals:
    void countsChanged();
    void speedChanged();
    void settingsChanged();
    void detailChanged();
    void selectionChanged();
    void filterChanged();
    void browserChanged();
    void grabbingChanged();
    void toast(const QString &message, const QString &kind);
    void downloadRequested(const QVariantMap &payload);
    void duplicateDetected(const QVariantMap &info);
    void batchRequested(const QVariantMap &payload);
    void videoRequested(const QVariantMap &payload);
    void videoProbeStarted(const QString &url);
    void videoProbeReady(const QVariantMap &result);
    void videoProbeFailed(const QString &message);
    void grabProgress(int pages, int found, const QString &current);
    void grabFinished(const QVariantList &urls, const QString &packageName, const QString &provider);
    void grabFailed(const QString &message);
    void queueChanged();
    void scheduleChanged();
    void showRequested();
    void newDownloadRequested();
    void openPage(const QString &page);
    void folderChosen(const QUrl &folder);
    void folderChoiceFailed(const QString &message);
    void torrentFileChosen(const QUrl &file);
    void torrentPortChangeFailed(const QString &message);

private:
    struct Record {
        QString id;
        QString url;
        QString finalUrl;
        QString fileName;
        QString saveDir;
        QString partPath;
        QString kind = QStringLiteral("http");
        QString category;
        QString status = QStringLiteral("queued");
        QString error;
        QString etag;
        QString lastModified;
        QString contentType;
        qint64 size = -1;
        qint64 received = 0;
        qint64 speedLimit = 0;
        qint64 addedAt = 0;
        qint64 finishedAt = 0;
        int connections = 8;
        int position = 0;
        bool resumable = true;
        bool audioOnly = false;
        QString videoFormat;
        QString videoTitle;
        QString duplicateAction;
        QString referrer;
        QString userAgent;
        QString cookies;
        QString finalUrlCookies;
        QStringList headers;
        QStringList mirrors;
        QString packageId;
        QString packageName;
        QString checksumAlgo;
        QString checksumExpected;
        QString checksumActual;
        QString checksumStatus = QStringLiteral("none");
        QString errorCode;
        QString subtitles;
        QString audioTrack;
        QString playlistItems;
        QString pageUrl;
        QString archiveId;
        QString torrentInfoHash;
        QString torrentHashV1;
        QString torrentHashV2;
        QString torrentPath;
        QJsonArray torrentFiles;
        quint64 torrentFilesVersion = 0;
        qint64 torrentUploaded = 0;
        qint64 torrentDownloaded = 0;
        qint64 torrentSeedSeconds = 0;
        double torrentUploadRate = 0;
        double torrentRatio = 0;
        int torrentPeers = 0;
        int torrentSeeds = 0;
        QString torrentTracker;
        int torrentTrackerCount = 0;
        QString torrentPrevStatus;
        bool torrentPayloadComplete = false;
        qint64 torrentLastSave = 0;
        QJsonArray segments;
        double speed = 0;
        qint64 eta = -1;
        int activeConnections = 0;
        int priority = 1;
        int retryCount = 0;
        bool archived = false;
        bool extracted = false;
        bool playlist = false;
        bool playlistNewOnly = false;
        bool extractAfter = false;
        bool incognito = false;
        QList<double> speedHistory;
    };

    void initialize();
    void loadSettings();
    void saveSettings();
    void openDatabase();
    void loadRecords();
    void saveRecord(const Record &record, bool insert);
    void saveHttpCheckpoint(const Record &record);
    void saveTorrentCheckpoint(const Record &record);
    void deleteRecord(const QString &id);
    void applyDefaults();
    void refreshVisible();
    void rebuildVisibleIndex();
    void emitRow(const QString &id, const QVector<int> &roles);
    void pumpQueue();
    void startRecord(Record &record);
    QString addHttpDownload(const QVariantMap &fields);
    QVariantMap addTorrentDownloadChecked(const QVariantMap &fields);
    QString torrentErrorMessage(const QString &code, const QString &fallback = {}) const;
    bool validateTorrentSaveDir(const QString &saveDir) const;
    bool validateTorrentManifestPaths(const QString &saveDir, const QJsonArray &files) const;
    bool torrentStartPathsValid(const Record &record) const;
    bool ensureTorrentStartPaths(Record &record);
    bool torrentRootCollides(const QString &saveDir, const QString &rootName, const QJsonArray &files) const;
    bool hashMatchesRecord(const Record &existing, const QString &hashV1, const QString &hashV2,
                           const QString &primary) const;
    bool canOverwriteTorrentRoot(const QString &saveDir, const QString &rootName, const QJsonArray &files,
                                 const QString &ignoreId = {}) const;
    QJsonArray rewriteTorrentRoot(const QJsonArray &files, const QString &oldRoot, const QString &newRoot) const;
    QString uniqueTorrentRoot(const QString &saveDir, const QString &rootName, const QJsonArray &files) const;
    void removeTorrentManifestFiles(const QString &saveDir, const QJsonArray &files, bool pruneDirectories) const;
    void removeTorrentPrivateFiles(const QString &id, const QString &torrentPath) const;
    void confirmTorrentRemoval(const QString &id, bool removeFiles);
    void handleTorrentMetadata(const QString &id, const QString &infoHash, const QString &hashV1,
                               const QString &hashV2, const QString &rootName, const QJsonArray &files,
                               qint64 totalSize, const QString &torrentPath);
    bool applyTorrentCollisionResolution(const QString &id, const QString &action, const QString &customName);
    void dispatchTorrentStart(Record &record);
    void dispatchTorrentRestore(const QString &id);
    void discardTorrentAndRestart(const QString &id);
    QVariantMap torrentProxyConfig() const;
    void configureTorrentEngine();
    void persistTorrentRecord(Record &record, bool force = false);
    DownloadSpec specFor(const Record &record) const;
    DownloadSpec specFromJson(const QJsonObject &object) const;
    QJsonObject specJson(const Record &record) const;
    QString categoryFor(const QString &fileName, const QString &mime = {}) const;
    QString folderFor(const QString &category) const;
    QString uniqueFileName(const QString &directory, const QString &fileName) const;
    QString suggestRedownloadName(const QString &directory, const QString &fileName) const;
    void handleIpc(const QJsonObject &message, IpcServer::Reply reply);
    bool resolveLinkForPopup(const QString &input, const QVariantMap &meta, const QString &source,
                             std::function<void(const QVariantMap &)> onPayload,
                             QString *errorCode, QString *errorMessage);
    void showDownloadPopup(const QVariantMap &payload);
    void showNextPendingDownload();
    QVariantMap captureSettings() const;
    void runVideoProbe(const QString &url, const QString &cookies, const QString &userAgent,
                       std::function<void(const QJsonObject &)> done, bool flatPlaylist = false,
                       bool useCache = true);
    void startVideoProbeProcess(const QString &url, const QString &cookies, const QString &userAgent,
                                bool flatPlaylist, bool allowFastPath, qint64 deadlineMs,
                                std::function<void(const QJsonObject &)> done);
    QString videoProbeKey(const QString &url, const QString &cookies, const QString &userAgent,
                          bool flatPlaylist) const;
    void runStreamProbe(const QString &url, const QJsonObject &message, IpcServer::Reply reply);
    void sendDesktopNotification(const QString &title, const QString &body);
    void fetchNextGrab();
    void finishGrab();
    void saveAll();
    void applySchedule();
    void updateDetail();
    bool isActive(const Record &record) const;
    Record *record(const QString &id);
    const Record *record(const QString &id) const;
    void markState(Record &record, const QString &status, const QString &error = {});
    void notify(const QString &message, const QString &kind = QStringLiteral("info"));
    void verifyFileAsync(const QString &id, const QString &path, const QString &algo, const QString &expected);
    void scheduleRetry(const QString &id, const QString &errorCode);
    void applyNetworkProxy();
    void applyEffectiveLimit();
    void updateSleepInhibitor();
    void runPostActions();
    bool extractArchive(const QString &archivePath, const QString &destination, QString *error = nullptr);
    QString hostForRule(const QString &url) const;
    QVariantMap siteRuleFor(const QString &url) const;
    void beginBatch();
    void endBatch();
    void beginDbTransaction();
    void endDbTransaction();
    void pauseDownloadImpl(const QString &id, bool deferred);
    void resumeDownloadImpl(const QString &id, bool deferred);
    bool markBrowserSeen(const QString &browser = {}, bool updateBrowser = false);

    struct SiteRule {
        QString host;
        QVariantMap values;
    };

    struct CountsCache {
        bool valid = false;
        int total = 0;
        int active = 0;
        int queued = 0;
        int completed = 0;
        int failed = 0;
        int paused = 0;
        QVariantMap categoryCounts;
        QVariantMap stats;
    };
    void ensureCountsCache() const;

    QHash<QString, Record> m_records;
    QList<QString> m_order;
    QList<QString> m_visible;
    QHash<QString, int> m_visibleIndex;
    mutable QList<SiteRule> m_siteRulesCache;
    mutable QString m_siteRulesSource;
    mutable bool m_siteRulesCacheReady = false;
    mutable CountsCache m_countsCache;
    mutable bool m_speedCacheValid = false;
    mutable qint64 m_totalSpeedCache = 0;
    QVariantMap m_settings;
    QVariantMap m_detail;
    mutable QString m_torrentFilesCacheId;
    mutable quint64 m_torrentFilesCacheVersion = 0;
    mutable bool m_torrentFilesCacheCompleted = false;
    mutable QVariantList m_torrentFilesCache;
    QVariantMap m_pendingDownload;
    QList<QVariantMap> m_pendingPopupQueue;
    QVariantMap m_pendingDuplicateFields;
    QVariantMap m_pendingDuplicateInfo;
    QVariantMap m_themeTokens;
    QString m_selected;
    QString m_syncedSelected;
    QString m_filter = QStringLiteral("all");
    QString m_category = QStringLiteral("all");
    QString m_search;
    QString m_folder;

    DownloadEngine *m_engine = nullptr;
    QThread m_engineThread;
    TorrentEngine *m_torrentEngine = nullptr;
    QThread m_torrentThread;
    QSet<QString> m_removingIds;
    QHash<QString, bool> m_removingDeleteFiles;
    QHash<QString, QVariantList> m_torrentFileProgress;
    QHash<QString, QString> m_torrentSources;
    int m_torrentPortRequest = 0;
    int m_pendingListenPort = -1;
    IpcServer m_ipc;
    PortalDirectoryPicker m_picker;
    QLocalServer m_instance;
    QSqlDatabase m_db;
    QString m_dbConnection;
    QTimer m_saveTimer;
    QTimer m_browserTimer;
    QNetworkAccessManager *m_net = nullptr;
    LinkResolver *m_resolver = nullptr;
    QTimer m_clipboardTimer;
    QTimer m_scheduleTimer;
    QSet<QString> m_schedulePaused;
    QSet<QString> m_queuePausedIds;
    bool m_scheduleBlocked = false;
    QString m_scheduleStatus;
    bool m_queuePaused = false;
    QString m_sortKey = QStringLiteral("added");
    bool m_sortDescending = true;
    int m_nextPosition = 0;
    QDBusUnixFileDescriptor m_inhibitFd;
    bool m_inhibitRequested = false;
    bool m_inhibitPending = false;
    QString m_extensionVersion;
    QString m_extensionInstallType;
    bool m_postActionRunning = false;
    bool m_postActionArmed = false;
    QSet<QString> m_extractingIds;
    QSet<QString> m_verifyingIds;
    bool m_liveSegmentsDirty = false;
    int m_batchDepth = 0;
    bool m_batchChanged = false;
    bool m_batchPump = false;
    QString m_batchSelected;
    int m_dbTxDepth = 0;
    bool m_dbTxActive = false;
    QString m_lastClipboard;
    QHash<QString, QVariantList> m_liveSegments;
    struct CachedVideoProbe {
        QJsonObject reply;
        qint64 at = 0;
    };
    QHash<QString, CachedVideoProbe> m_videoProbeCache;
    QHash<QString, QList<std::function<void(const QJsonObject &)>>> m_videoProbeInFlight;
    qint64 m_lastHello = 0;
    bool m_browserConnected = false;
    QString m_browserName;
    bool m_quitting = false;

    // Site grabber
    struct GrabPage {
        QUrl url;
        int depth = 0;
    };
    QList<GrabPage> m_grabQueue;
    QSet<QString> m_grabSeen;
    QSet<QString> m_grabResults;
    QString m_grabHost;
    QStringList m_grabExtensions;
    int m_grabDepth = 1;
    int m_grabPages = 0;
    int m_grabMaxPages = 200;
    bool m_grabActive = false;
    bool m_grabFromBrowser = false;
    bool m_grabSameHost = true;
};
