#pragma once

#include <QJsonArray>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <memory>

struct TorrentTask {
    QString id;
    QString magnetUri;
    QString torrentPath;
    QString privateTorrentPath;
    QString privateResumePath;
    QString saveDir;
    QString rootName;
    QJsonArray files;
    QString infoHash;
    qint64 uploaded = 0;
    qint64 downloaded = 0;
    qint64 seedSeconds = 0;
    qint64 speedLimit = 0;
    bool startPaused = false;
};

// Owns the libtorrent session on its own thread. Every libtorrent call is made
// on that thread; the Backend only talks to it through queued invocations and
// signals. The libtorrent headers stay private to the .cpp so the optional
// dependency never leaks into the rest of the app.
class TorrentEngine : public QObject {
    Q_OBJECT

public:
    explicit TorrentEngine(QObject *parent = nullptr);
    ~TorrentEngine() override;

    static bool available();
    static QString privateDirectory();
    static QVariantMap inspectMagnet(const QString &uri);
    static QVariantMap inspectTorrentFile(const QString &path);

public slots:
    void start();
    void shutdown();
    void configure(const QVariantMap &config);
    void setProxy(const QVariantMap &proxy);
    void setGlobalDownloadLimit(qint64 bytesPerSecond);
    void setUploadLimit(qint64 bytesPerSecond);
    void setNetworkFlags(bool dht, bool pex, bool lsd, bool upnp, bool natpmp);
    void setSeedPolicy(const QString &mode, double ratio, int minutes);
    void addTorrent(const TorrentTask &task);
    void confirmTorrent(const QString &id, const QJsonArray &files, bool start);
    void pauseTorrent(const QString &id);
    void resumeTorrent(const QString &id);
    void removeTorrent(const QString &id);
    void discardTorrent(const QString &id);
    void setFileSelection(const QString &id, const QVariantList &selectedIndices);
    void setSpeedLimit(const QString &id, qint64 bytesPerSecond);
    void setSelectedId(const QString &id);
    void stopSeeding(const QString &id);
    void changeListenPort(int port, int requestId);
    void saveAll();
    QVariantMap sessionSnapshot() const;

signals:
    void metadataReady(const QString &id, const QString &infoHash, const QString &hashV1,
                       const QString &hashV2, const QString &rootName, const QJsonArray &files,
                       qint64 totalSize, const QString &torrentPath);
    void progress(const QString &id, const QVariantMap &stats);
    void stateChanged(const QString &id, const QString &state, const QString &errorCode,
                      const QString &errorMessage);
    void completed(const QString &id, qint64 received, qint64 size, qint64 uploaded,
                   qint64 downloaded, qint64 seedSeconds);
    void failed(const QString &id, const QString &errorCode, const QString &errorMessage);
    void removed(const QString &id, bool ok, const QString &error);
    void discarded(const QString &id, bool ok, const QString &error);
    void listenPortResult(int requestId, int port, bool ok, const QString &error);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    void addTorrentInternal(const TorrentTask &task, bool startPaused, bool skipPathValidation = false);
    void saveResume(const QString &id);
    void drainAlerts();
    void onStatsTick();
    void scheduleTimer();
    void completeTask(const QString &id);
    void applyFlagsToTasks();
};
