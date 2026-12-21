#pragma once

#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QSet>
#include <QSocketNotifier>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <curl/curl.h>

#include <atomic>
#include <memory>

typedef void CURL;
typedef void CURLM;

// Everything one download needs. A paused or interrupted download comes back
// as the same spec plus `segments`: the byte ranges on disk already claimed.
struct DownloadSpec {
    QString id;
    QString url;
    QString finalUrl;
    QString fileName;
    QString saveDir;
    QString partPath;
    QString category;
    QString kind = QStringLiteral("http");  // http | video | audio
    QString referrer;
    QString userAgent;
    QString cookies;
    QString finalUrlCookies;
    QString etag;
    QString lastModified;
    QStringList headers;
    QStringList mirrors;
    QString subtitles;
    QString audioTrack;
    QString playlistItems;
    bool playlist = false;
    bool playlistNewOnly = false;
    QString videoFormat;
    QString videoTitle;
    QString videoContainer = QStringLiteral("mp4");
    QString audioFormat = QStringLiteral("mp3");
    QString saveTemplate;
    QString duplicateAction = QStringLiteral("rename"); // rename | overwrite | skip
    QString proxyMode = QStringLiteral("system");       // system | none | custom
    QString proxyUrl;
    qint64 size = -1;
    qint64 speedLimit = 0;
    int connections = 8;
    int maxRetries = 12;
    int connectTimeout = 25;
    bool audioOnly = false;
    bool embedSubtitles = false;
    bool embedThumbnail = false;
    bool embedMetadata = true;
    bool resumable = true;
    QJsonArray segments;
};

class DownloadEngine : public QObject {
    Q_OBJECT

public:
    explicit DownloadEngine(QObject *parent = nullptr);
    ~DownloadEngine() override;

public slots:
    void start();
    void shutdown();
    void enqueue(const DownloadSpec &spec);
    void pause(const QString &id);
    void resume(const DownloadSpec &spec);
    void cancel(const QString &id, bool removeFiles);
    void setSpeedLimit(const QString &id, qint64 bytesPerSecond);
    void setConnectionCount(const QString &id, int connections);
    void setGlobalSpeedLimit(qint64 bytesPerSecond);
    void setSelectedId(const QString &id);
    void removeActive(const QString &id);

signals:
    void probed(const QString &id, const QVariantMap &info);
    void progress(const QString &id, qint64 received, qint64 total, double speed, int active, qint64 eta);
    void stateChanged(const QString &id, const QString &state, const QString &message);
    void checkpoint(const QString &id, const QJsonArray &segments, qint64 received, qint64 total, bool resumable);
    void segments(const QString &id, const QVariantList &segments, int active);
    void completed(const QString &id, const QString &path, qint64 size);
    void failed(const QString &id, const QString &error);
    void failedWithCode(const QString &id, const QString &error, const QString &code);

private:
    struct Segment {
        qint64 start = 0;
        qint64 pos = 0;
        qint64 end = 0;  // -1 until known (a chunked stream)
        bool done = false;
        bool active = false;
    };

    struct Job;

    struct Limb {
        CURL *easy = nullptr;
        struct curl_slist *headers = nullptr;
        DownloadEngine *engine = nullptr;
        Job *job = nullptr;
        QString jobId;
        int segment = -1;
        bool probe = false;
        bool probeWithRange = true;
        bool isHttp = true;
        qint64 writePos = 0;
        bool trimmed = false;
        long httpCode = 0;
        QByteArray statusLine;
        QHash<QByteArray, QByteArray> responseHeaders;
        qint64 bytes = 0;
        bool limitPaused = false;
    };

    struct Job {
        DownloadSpec spec;
        QFile file;
        qint64 filePos = -1;
        bool fileOpen = false;
        qint64 size = -1;
        qint64 received = 0;
        qint64 speedLimit = 0;
        int target = 8;
        QString state;
        QString finalPath;
        QString partPath;
        QString error;
        QString etag;
        QString lastModified;
        QString contentType;
        QString finalUrl;
        QString fileName;
        bool resumed = false;
        bool resumable = true;
        QList<Segment> segments;
        QList<Limb *> limbs;
        QList<double> speedHistory;
        qint64 lastTick = 0;
        qint64 lastBytes = 0;
        double speed = 0;
        double rawSpeed = 0;
        qint64 lastSpeedSample = 0;
        qint64 retryAt = 0;
        int failures = 0;
        int targetCeiling = 8;
        int probeAttempts = 0;
        QProcess *process = nullptr;
        QByteArray processOut;
        QByteArray processErr;
        QString videoPath;
        bool paused = false;
        bool canceled = false;
        bool finishing = false;
        bool fsyncPending = false;
        std::shared_ptr<std::atomic<bool>> fsyncInFlight;
        bool disableRanges = false;
        bool sawThrottle = false;
        int mirrorCursor = 0;
        qint64 lastFsync = 0;
        double limitTokens = 0;
    };

    void tick();
    void onLimitTick();
    void onCurlTimeout();
    void onSocketActivated(int fd, int evBitmask);
    void scheduleHousekeeping();
    void updateSocket(curl_socket_t sock, int what);
    void clearSockets();
    bool hasActiveWork() const;
    bool hasLimitPaused() const;
    qint64 nextRetryDelayMs() const;
    void writeCheckpoint(Job *job);
    void startJob(Job *job);
    void startProbe(Job *job, bool withRange = true);
    void startVideo(Job *job);
    QString targetFor(const Job *job) const;
    bool rotateMirror(Job *job);
    QString cookiesForUrl(const Job *job, const QString &targetUrl) const;
    bool prepareFile(Job *job, bool resume);
    void beginSegments(Job *job);
    void assignWork(Job *job);
    bool spawnLimb(Job *job, int segment);
    void finishLimb(Job *job, Limb *limb, CURLcode result);
    void dropLimb(Job *job, Limb *limb);
    void finishJob(Job *job);
    void failJob(Job *job, const QString &message, const QString &code = {});
    void removeJob(Job *job);
    void emitProgress(Job *job);
    void emitSegments(Job *job);
    void refillLimitBuckets();
    void resumeLimitPaused();
    bool takeLimitBudget(Job *job, qint64 bytes);
    void applyProxy(CURL *easy, const DownloadSpec &spec) const;
    QString uniquePath(const QString &directory, const QString &fileName) const;
    QString sanitizeName(const QString &name) const;
    QString fileNameFromHeaders(const QHash<QByteArray, QByteArray> &headers) const;
    QString guessNameFromUrl(const QString &url) const;
    static QString readHeader(const QHash<QByteArray, QByteArray> &headers, const char *name);
    size_t writeCallback(char *data, size_t size, size_t count, Limb *limb);
    size_t headerCallback(char *data, size_t size, size_t count, Limb *limb);
    static size_t writeTrampoline(char *data, size_t size, size_t count, void *user);
    static size_t headerTrampoline(char *data, size_t size, size_t count, void *user);
    static int socketTrampoline(CURL *easy, curl_socket_t sock, int what, void *user, void *socketp);
    static int timerTrampoline(CURLM *multi, long timeoutMs, void *user);
    void handleMessages();
    qint64 now() const;

    struct SocketWatch {
        QSocketNotifier *read = nullptr;
        QSocketNotifier *write = nullptr;
    };

    CURLM *m_multi = nullptr;
    QHash<QString, Job *> m_jobs;
    QList<Job *> m_tickJobs;
    QHash<CURL *, Limb *> m_limbs;
    QHash<curl_socket_t, SocketWatch *> m_sockets;
    QTimer *m_timer = nullptr;
    QTimer *m_limitTimer = nullptr;
    QTimer *m_curlTimer = nullptr;
    QTimer *m_retryTimer = nullptr;
    QString m_selectedId;
    qint64 m_globalLimit = 0;
    double m_globalTokens = 0;
    qint64 m_lastRefill = 0;
    qint64 m_lastProgressEmit = 0;
    qint64 m_lastCheckpoint = 0;
    bool m_running = false;
};
