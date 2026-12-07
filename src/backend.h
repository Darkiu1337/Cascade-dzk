#pragma once

#include <QAbstractListModel>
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
        PausedRole
    };

    explicit Backend(QObject *parent = nullptr);
    ~Backend() override;

    int totalCount() const { return m_order.size(); }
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

    // QAbstractListModel
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE QString addDownload(const QVariantMap &fields);
    Q_INVOKABLE int addBatchText(const QString &text, const QString &saveDir = {});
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
    Q_INVOKABLE QVariantMap pendingDownload() const { return m_pendingDownload; }
    Q_INVOKABLE QString resolveDuplicate(const QString &action, const QString &customName = {});
    Q_INVOKABLE void dismissDuplicate();
    Q_INVOKABLE QVariantMap pendingDuplicate() const { return m_pendingDuplicateInfo; }
    void setThemeTokens(const QVariantMap &tokens);

    static QJsonObject parseVideoJson(const QByteArray &json);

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
    void showRequested();
    void openPage(const QString &page);
    void folderChosen(const QUrl &folder);
    void folderChoiceFailed(const QString &message);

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
        QJsonArray segments;
        double speed = 0;
        qint64 eta = -1;
        int activeConnections = 0;
        QList<double> speedHistory;
    };

    void initialize();
    void loadSettings();
    void saveSettings();
    void openDatabase();
    void loadRecords();
    void saveRecord(const Record &record, bool insert);
    void deleteRecord(const QString &id);
    void applyDefaults();
    void refreshVisible();
    void emitRow(const QString &id, const QVector<int> &roles);
    void pumpQueue();
    void startRecord(Record &record);
    DownloadSpec specFor(const Record &record) const;
    DownloadSpec specFromJson(const QJsonObject &object) const;
    QJsonObject specJson(const Record &record) const;
    QString categoryFor(const QString &fileName, const QString &mime = {}) const;
    QString folderFor(const QString &category) const;
    QString uniqueFileName(const QString &directory, const QString &fileName) const;
    QString suggestRedownloadName(const QString &directory, const QString &fileName) const;
    void handleIpc(const QJsonObject &message, IpcServer::Reply reply);
    QVariantMap captureSettings() const;
    void runVideoProbe(const QString &url, const QString &cookies, const QString &userAgent,
                       std::function<void(const QJsonObject &)> done);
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

    QHash<QString, Record> m_records;
    QList<QString> m_order;
    QList<QString> m_visible;
    QVariantMap m_settings;
    QVariantMap m_detail;
    QVariantMap m_pendingDownload;
    QVariantMap m_pendingDuplicateFields;
    QVariantMap m_pendingDuplicateInfo;
    QVariantMap m_themeTokens;
    QString m_selected;
    QString m_filter = QStringLiteral("all");
    QString m_category = QStringLiteral("all");
    QString m_search;
    QString m_folder;

    DownloadEngine *m_engine = nullptr;
    QThread m_engineThread;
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
    bool m_scheduleBlocked = false;
    QString m_lastClipboard;
    QHash<QString, QVariantList> m_liveSegments;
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
    bool m_grabSameHost = true;
};
