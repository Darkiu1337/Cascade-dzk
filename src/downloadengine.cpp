// The download engine: libcurl's multi interface, one easy handle per
// connection, IDM-style work stealing over byte ranges, positioned writes into
// a single .cascadepart file, and resumable segment state.
#include "downloadengine.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryFile>
#include <QUrl>
#include <QtConcurrent/QtConcurrent>
#include <QtMath>

#include <curl/curl.h>

#include <cerrno>
#include <csignal>
#include <cstring>

#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {
constexpr qint64 kMinSplit = 512 * 1024;   // never split a remainder smaller than this
constexpr qint64 kProgressMs = 400;        // calm UI refresh rate (2.5 Hz)
constexpr qint64 kCheckpointMs = 1500;     // resume state on disk
constexpr int kMaxProbeAttempts = 5;
constexpr qint64 kFsyncEveryMs = 15000;
// The speed limiter hands out byte budgets in small slices instead of letting
// libcurl burst a whole second at a time, so the rate stays flat and honest.
constexpr double kLimitBurstSeconds = 0.02;
constexpr qint64 kLimitMinBurst = 32 * 1024;

double limitBurst(qint64 rate) {
    return qMax<double>(static_cast<double>(kLimitMinBurst),
                        static_cast<double>(rate) * kLimitBurstSeconds);
}

double smoothSpeed(double current, double sample) {
    if (sample < 0.0)
        sample = 0.0;
    if (current <= 1.0 && sample > 0.0)
        return sample;
    const double alpha = sample > current ? 0.22 : 0.16;
    const double next = current + alpha * (sample - current);
    return next < 10.0 ? 0.0 : next;
}

QString originOf(const QString &url) {
    const QUrl parsed(url);
    if (!parsed.isValid() || parsed.host().isEmpty())
        return {};
    const int port = parsed.port(-1);
    return parsed.scheme().toLower() + QStringLiteral("://") + parsed.host().toLower()
           + (port > 0 ? QStringLiteral(":%1").arg(port) : QString());
}

QByteArray defaultAgent() {
    return QByteArrayLiteral(
        "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) "
        "Chrome/130.0 Safari/537.36 Cascade/1.0");
}

QString percentDecode(QString value) {
    return QUrl::fromPercentEncoding(value.toUtf8());
}

QString formatBytesForError(qint64 bytes) {
    const double gib = static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0);
    if (gib >= 1.0)
        return QStringLiteral("%1 GiB").arg(gib, 0, 'f', 1);
    return QStringLiteral("%1 MiB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0), 0, 'f', 1);
}

qint64 retryAfterMs(const QHash<QByteArray, QByteArray> &headers) {
    const QByteArray raw = headers.value("retry-after").trimmed();
    if (raw.isEmpty())
        return 0;
    bool ok = false;
    const qint64 seconds = raw.toLongLong(&ok);
    if (ok)
        return qBound<qint64>(0, seconds, 300LL) * 1000;
    QDateTime when = QDateTime::fromString(QString::fromLatin1(raw), Qt::RFC2822Date);
    if (!when.isValid())
        when = QDateTime::fromString(QString::fromLatin1(raw), Qt::ISODate);
    if (when.isValid()) {
        const qint64 delta = QDateTime::currentDateTimeUtc().msecsTo(when.toUTC());
        return qBound<qint64>(0, delta, 300000LL);
    }
    return 0;
}

} // namespace

DownloadEngine::DownloadEngine(QObject *parent) : QObject(parent) {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    m_multi = curl_multi_init();
    curl_multi_setopt(m_multi, CURLMOPT_MAX_TOTAL_CONNECTIONS, 64L);
    curl_multi_setopt(m_multi, CURLMOPT_SOCKETFUNCTION, &DownloadEngine::socketTrampoline);
    curl_multi_setopt(m_multi, CURLMOPT_SOCKETDATA, this);
    curl_multi_setopt(m_multi, CURLMOPT_TIMERFUNCTION, &DownloadEngine::timerTrampoline);
    curl_multi_setopt(m_multi, CURLMOPT_TIMERDATA, this);

    m_timer = new QTimer(this);
    m_timer->setInterval(static_cast<int>(kProgressMs));
    m_timer->setTimerType(Qt::CoarseTimer);
    connect(m_timer, &QTimer::timeout, this, &DownloadEngine::tick);

    m_limitTimer = new QTimer(this);
    m_limitTimer->setInterval(12);
    m_limitTimer->setTimerType(Qt::PreciseTimer);
    connect(m_limitTimer, &QTimer::timeout, this, &DownloadEngine::onLimitTick);

    m_curlTimer = new QTimer(this);
    m_curlTimer->setSingleShot(true);
    connect(m_curlTimer, &QTimer::timeout, this, &DownloadEngine::onCurlTimeout);

    m_retryTimer = new QTimer(this);
    m_retryTimer->setSingleShot(true);
    connect(m_retryTimer, &QTimer::timeout, this, &DownloadEngine::tick);
}

DownloadEngine::~DownloadEngine() {
    shutdown();
    clearSockets();
    if (m_multi)
        curl_multi_cleanup(m_multi);
}

qint64 DownloadEngine::now() const {
    return QDateTime::currentMSecsSinceEpoch();
}

bool DownloadEngine::hasActiveWork() const {
    for (const Job *job : m_jobs) {
        if (!job || job->paused || job->canceled)
            continue;
        if (!job->limbs.isEmpty() || job->process != nullptr
            || job->state == QStringLiteral("probing")
            || job->state == QStringLiteral("downloading"))
            return true;
    }
    return false;
}

bool DownloadEngine::hasLimitPaused() const {
    for (const Job *job : m_jobs) {
        if (!job || job->paused || job->canceled)
            continue;
        for (const Limb *limb : job->limbs) {
            if (limb->limitPaused)
                return true;
        }
    }
    return false;
}

qint64 DownloadEngine::nextRetryDelayMs() const {
    const qint64 moment = now();
    qint64 soonest = -1;
    for (const Job *job : m_jobs) {
        if (!job || job->paused || job->canceled || job->retryAt <= moment)
            continue;
        const qint64 delay = job->retryAt - moment;
        if (soonest < 0 || delay < soonest)
            soonest = delay;
    }
    return soonest;
}

void DownloadEngine::scheduleHousekeeping() {
    if (!hasActiveWork()) {
        m_timer->stop();
        m_limitTimer->stop();
        m_retryTimer->stop();
        return;
    }
    if (!m_timer->isActive())
        m_timer->start();
    if (hasLimitPaused()) {
        if (!m_limitTimer->isActive())
            m_limitTimer->start();
    } else {
        m_limitTimer->stop();
    }
    const qint64 retryDelay = nextRetryDelayMs();
    if (retryDelay >= 0) {
        m_retryTimer->start(static_cast<int>(qMin<qint64>(retryDelay, 60000)));
    } else {
        m_retryTimer->stop();
    }
}

void DownloadEngine::clearSockets() {
    for (SocketWatch *watch : m_sockets) {
        if (watch->read) {
            watch->read->setEnabled(false);
            watch->read->deleteLater();
        }
        if (watch->write) {
            watch->write->setEnabled(false);
            watch->write->deleteLater();
        }
        delete watch;
    }
    m_sockets.clear();
}

int DownloadEngine::socketTrampoline(CURL *easy, curl_socket_t sock, int what, void *user, void *socketp) {
    Q_UNUSED(easy);
    Q_UNUSED(socketp);
    auto *engine = static_cast<DownloadEngine *>(user);
    if (!engine)
        return 0;
    engine->updateSocket(sock, what);
    return 0;
}

int DownloadEngine::timerTrampoline(CURLM *multi, long timeoutMs, void *user) {
    Q_UNUSED(multi);
    auto *engine = static_cast<DownloadEngine *>(user);
    if (!engine || !engine->m_curlTimer)
        return 0;
    if (timeoutMs < 0)
        engine->m_curlTimer->stop();
    else
        engine->m_curlTimer->start(static_cast<int>(qMax<long>(0, timeoutMs)));
    return 0;
}

void DownloadEngine::updateSocket(curl_socket_t sock, int what) {
    if (what == CURL_POLL_REMOVE) {
        SocketWatch *watch = m_sockets.take(sock);
        if (watch) {
            if (watch->read) {
                watch->read->setEnabled(false);
                watch->read->deleteLater();
            }
            if (watch->write) {
                watch->write->setEnabled(false);
                watch->write->deleteLater();
            }
            delete watch;
        }
        return;
    }
    SocketWatch *watch = m_sockets.value(sock);
    if (!watch) {
        watch = new SocketWatch;
        watch->read = new QSocketNotifier(static_cast<qintptr>(sock), QSocketNotifier::Read, this);
        watch->read->setEnabled(false);
        connect(watch->read, &QSocketNotifier::activated, this, [this, sock] {
            onSocketActivated(static_cast<int>(sock), CURL_CSELECT_IN);
        });
        watch->write = new QSocketNotifier(static_cast<qintptr>(sock), QSocketNotifier::Write, this);
        watch->write->setEnabled(false);
        connect(watch->write, &QSocketNotifier::activated, this, [this, sock] {
            onSocketActivated(static_cast<int>(sock), CURL_CSELECT_OUT);
        });
        m_sockets.insert(sock, watch);
    }
    watch->read->setEnabled(what == CURL_POLL_IN || what == CURL_POLL_INOUT);
    watch->write->setEnabled(what == CURL_POLL_OUT || what == CURL_POLL_INOUT);
}

void DownloadEngine::onSocketActivated(int fd, int evBitmask) {
    if (!m_multi)
        return;
    refillLimitBuckets();
    int running = 0;
    curl_multi_socket_action(m_multi, static_cast<curl_socket_t>(fd), evBitmask, &running);
    handleMessages();
    scheduleHousekeeping();
}

void DownloadEngine::onCurlTimeout() {
    if (!m_multi)
        return;
    refillLimitBuckets();
    int running = 0;
    curl_multi_socket_action(m_multi, CURL_SOCKET_TIMEOUT, 0, &running);
    handleMessages();
    scheduleHousekeeping();
}

void DownloadEngine::onLimitTick() {
    if (!m_multi)
        return;
    refillLimitBuckets();
    resumeLimitPaused();
    int running = 0;
    curl_multi_socket_action(m_multi, CURL_SOCKET_TIMEOUT, 0, &running);
    handleMessages();
    if (!hasLimitPaused())
        m_limitTimer->stop();
}

QString DownloadEngine::cookiesForUrl(const Job *job, const QString &targetUrl) const {
    if (!job)
        return {};
    const QString targetOrigin = originOf(targetUrl);
    if (targetOrigin.isEmpty())
        return job->spec.cookies;
    if (!job->spec.finalUrl.isEmpty() && !job->spec.finalUrlCookies.isEmpty()
        && originOf(job->spec.finalUrl) == targetOrigin) {
        return job->spec.finalUrlCookies;
    }
    if (originOf(job->spec.url) == targetOrigin)
        return job->spec.cookies;
    return {};
}

void DownloadEngine::start() {
}

// ---------------------------------------------------------------------------
// Public commands. Each arrives over a queued connection, so the whole engine
// (including its QFile handles) lives on one thread.

void DownloadEngine::enqueue(const DownloadSpec &spec) {
    if (spec.id.isEmpty() || spec.url.isEmpty())
        return;
    if (m_jobs.contains(spec.id)) {
        Job *existing = m_jobs.value(spec.id);
        if (existing->state == QStringLiteral("paused")) {
            resume(spec);
            return;
        }
        return;
    }
    auto *job = new Job;
    job->spec = spec;
    job->target = qBound(1, spec.connections, 16);
    job->targetCeiling = job->target;
    job->size = spec.size;
    job->speedLimit = spec.speedLimit;
    job->retryAt = 0;
    job->lastTick = now();
    job->lastFsync = job->lastTick;
    m_jobs.insert(spec.id, job);
    startJob(job);
    scheduleHousekeeping();
}

void DownloadEngine::resume(const DownloadSpec &spec) {
    Job *job = m_jobs.value(spec.id);
    if (!job) {
        enqueue(spec);
        return;
    }
    // A pause inside this run keeps its live segment table; a resume after a
    // restart brings one in the spec and the probe loads it below.
    job->spec = spec;
    job->speedLimit = spec.speedLimit;
    job->target = qBound(1, spec.connections, 16);
    job->targetCeiling = job->target;
    job->paused = false;
    job->canceled = false;
    job->failures = 0;
    job->retryAt = 0;
    if (job->process) {
        if (job->process->state() == QProcess::NotRunning) {
            // The extractor ended while spawn was held; start it again.
            job->process->deleteLater();
            job->process = nullptr;
            startVideo(job);
            scheduleHousekeeping();
            return;
        }
#ifdef Q_OS_UNIX
        const qint64 pid = job->process->processId();
        if (pid > 0)
            ::kill(-static_cast<pid_t>(pid), SIGCONT);
#endif
        job->state = QStringLiteral("downloading");
        emit stateChanged(job->spec.id, job->state, {});
        scheduleHousekeeping();
        return;
    }
    startProbe(job, !job->disableRanges);
    scheduleHousekeeping();
}

void DownloadEngine::pause(const QString &id) {
    Job *job = m_jobs.value(id);
    if (!job)
        return;
    job->paused = true;
    job->state = QStringLiteral("paused");
    job->speed = 0;
    if (job->process) {
#ifdef Q_OS_UNIX
        const qint64 pid = job->process->processId();
        if (pid > 0)
            ::kill(-static_cast<pid_t>(pid), SIGSTOP);
#endif
    } else {
        for (Limb *limb : QList<Limb *>(job->limbs))
            dropLimb(job, limb);
        if (job->fileOpen) {
            job->file.flush();
#ifdef Q_OS_UNIX
            if (job->file.handle() >= 0)
                ::fsync(job->file.handle());
#endif
            job->file.close();
            job->fileOpen = false;
        }
        writeCheckpoint(job);
    }
    emitProgress(job);
    emit stateChanged(id, job->state, {});
    scheduleHousekeeping();
}

void DownloadEngine::cancel(const QString &id, bool removeFiles) {
    Job *job = m_jobs.value(id);
    if (!job)
        return;
    job->canceled = true;
    if (job->process) {
        // Disconnect first: terminate() can run the finished handler, which
        // would delete the job underneath us.
        job->process->disconnect(this);
#ifdef Q_OS_UNIX
        const qint64 pid = job->process->processId();
        if (pid > 0) {
            ::kill(-static_cast<pid_t>(pid), SIGCONT);
            ::kill(-static_cast<pid_t>(pid), SIGTERM);
        }
#endif
        job->process->terminate();
        if (!job->process->waitForFinished(1200)) {
#ifdef Q_OS_UNIX
            if (pid > 0)
                ::kill(-static_cast<pid_t>(pid), SIGKILL);
#endif
            job->process->kill();
            job->process->waitForFinished(500);
        }
        job->process->deleteLater();
        job->process = nullptr;
    }
    for (Limb *limb : QList<Limb *>(job->limbs))
        dropLimb(job, limb);
    if (job->fileOpen) {
        job->file.close();
        job->fileOpen = false;
    }
    if (removeFiles) {
        if (!job->partPath.isEmpty())
            QFile::remove(job->partPath);
        if (!job->finalPath.isEmpty() && QFileInfo::exists(job->finalPath))
            QFile::remove(job->finalPath);
    }
    removeJob(job);
}

void DownloadEngine::removeActive(const QString &id) {
    cancel(id, false);
}

void DownloadEngine::setSpeedLimit(const QString &id, qint64 bytesPerSecond) {
    Job *job = m_jobs.value(id);
    if (!job)
        return;
    job->speedLimit = qMax<qint64>(0, bytesPerSecond);
    job->limitTokens = job->speedLimit > 0 ? qMin(job->limitTokens, limitBurst(job->speedLimit)) : 0;
    resumeLimitPaused();
}

void DownloadEngine::setConnectionCount(const QString &id, int connections) {
    Job *job = m_jobs.value(id);
    if (!job)
        return;
    const int wanted = qBound(1, connections, 16);
    job->target = wanted;
    job->targetCeiling = wanted;
    if (job->state == QStringLiteral("downloading")) {
        // Shrinking is immediate; growing gets work on the next tick.
        for (int i = job->limbs.size() - 1; i >= 0 && job->limbs.size() > wanted; --i)
            if (!job->limbs[i]->probe)
                dropLimb(job, job->limbs[i]);
        assignWork(job);
    }
}

void DownloadEngine::setGlobalSpeedLimit(qint64 bytesPerSecond) {
    m_globalLimit = qMax<qint64>(0, bytesPerSecond);
    m_globalTokens = m_globalLimit > 0 ? qMin(m_globalTokens, limitBurst(m_globalLimit)) : 0;
    resumeLimitPaused();
}

void DownloadEngine::setSelectedId(const QString &id) {
    if (m_selectedId == id)
        return;
    m_selectedId = id;
    Job *job = m_jobs.value(id);
    if (job && !job->paused && !job->canceled && !job->segments.isEmpty())
        emitSegments(job);
}

void DownloadEngine::shutdown() {
    m_timer->stop();
    m_limitTimer->stop();
    m_curlTimer->stop();
    m_retryTimer->stop();
    for (Job *job : QList<Job *>(m_jobs.values())) {
        if (job->process) {
            // See cancel(): no handler may delete the job while we still use it.
            job->process->disconnect(this);
#ifdef Q_OS_UNIX
            const qint64 pid = job->process->processId();
            if (pid > 0) {
                ::kill(-static_cast<pid_t>(pid), SIGCONT);
                ::kill(-static_cast<pid_t>(pid), SIGTERM);
            }
#endif
            job->process->terminate();
            if (!job->process->waitForFinished(1000)) {
#ifdef Q_OS_UNIX
                if (pid > 0)
                    ::kill(-static_cast<pid_t>(pid), SIGKILL);
#endif
                job->process->kill();
                job->process->waitForFinished(500);
            }
            job->process->deleteLater();
            job->process = nullptr;
        }
        for (Limb *limb : QList<Limb *>(job->limbs))
            dropLimb(job, limb);
        if (job->fileOpen) {
            job->file.flush();
#ifdef Q_OS_UNIX
            if (job->file.handle() >= 0)
                ::fsync(job->file.handle());
#endif
            job->file.close();
            job->fileOpen = false;
        }
        delete job;
    }
    m_jobs.clear();
    m_limbs.clear();
    clearSockets();
}

// ---------------------------------------------------------------------------
// Probing. One GET with Range: 0-0 tells us the size, whether ranges work,
// the final URL, validators, and the file name, in a single round trip.

void DownloadEngine::startJob(Job *job) {
    job->state = QStringLiteral("probing");
    emit stateChanged(job->spec.id, job->state, {});
    if (job->spec.kind == QStringLiteral("video") || job->spec.kind == QStringLiteral("audio")) {
        startVideo(job);
        return;
    }
    startProbe(job);
}

void DownloadEngine::applyProxy(CURL *easy, const DownloadSpec &spec) const {
    if (!easy)
        return;
    if (spec.proxyMode == QStringLiteral("none")) {
        curl_easy_setopt(easy, CURLOPT_PROXY, "");
    } else if (spec.proxyMode == QStringLiteral("custom") && !spec.proxyUrl.trimmed().isEmpty()) {
        curl_easy_setopt(easy, CURLOPT_PROXY, spec.proxyUrl.trimmed().toUtf8().constData());
    }
}

QString DownloadEngine::targetFor(const Job *job) const {
    if (!job)
        return {};
    if (job->mirrorCursor > 0 && job->mirrorCursor <= job->spec.mirrors.size())
        return job->spec.mirrors.at(job->mirrorCursor - 1);
    return job->spec.finalUrl.isEmpty() ? job->spec.url : job->spec.finalUrl;
}

bool DownloadEngine::rotateMirror(Job *job) {
    if (!job || job->spec.mirrors.isEmpty())
        return false;
    if (job->mirrorCursor >= job->spec.mirrors.size())
        return false;
    ++job->mirrorCursor;
    job->finalUrl.clear();
    job->probeAttempts = 0;
    // Validators belong to the previous origin; a different mirror must not be
    // compared against them or receive them in If-Range.
    job->etag.clear();
    job->lastModified.clear();
    job->spec.etag.clear();
    job->spec.lastModified.clear();
    return true;
}

void DownloadEngine::startProbe(Job *job, bool withRange) {
    for (const Limb *limb : job->limbs)
        if (limb->probe)
            return;
    job->state = QStringLiteral("probing");
    job->error.clear();
    job->retryAt = 0;
    emit stateChanged(job->spec.id, job->state, {});

    const QString target = targetFor(job);
    const QString scheme = QUrl(target).scheme().toLower();
    const bool isHttp = scheme == QStringLiteral("http") || scheme == QStringLiteral("https");

    Limb *limb = new Limb;
    limb->engine = this;
    limb->job = job;
    limb->jobId = job->spec.id;
    limb->probe = true;
    limb->probeWithRange = withRange && isHttp && !job->disableRanges;
    limb->isHttp = isHttp;
    limb->httpCode = 0;

    CURL *easy = curl_easy_init();
    limb->easy = easy;
    if (!easy) {
        delete limb;
        failJob(job, tr("Could not initialise the network library."));
        return;
    }

    curl_easy_setopt(easy, CURLOPT_URL, target.toUtf8().constData());
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(easy, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "identity");
    if (limb->probeWithRange)
        curl_easy_setopt(easy, CURLOPT_RANGE, "0-0");
    else if (!isHttp)
        curl_easy_setopt(easy, CURLOPT_NOBODY, 1L);
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, static_cast<long>(qBound(5, job->spec.connectTimeout, 180)));
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, 512L);
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, 60L);
    applyProxy(easy, job->spec);
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, &DownloadEngine::writeTrampoline);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, limb);
    curl_easy_setopt(easy, CURLOPT_HEADERFUNCTION, &DownloadEngine::headerTrampoline);
    curl_easy_setopt(easy, CURLOPT_HEADERDATA, limb);
    curl_easy_setopt(easy, CURLOPT_USERAGENT,
                     job->spec.userAgent.isEmpty() ? defaultAgent().constData() : job->spec.userAgent.toUtf8().constData());

    QList<QByteArray> lines;
    const QString cookies = cookiesForUrl(job, target);
    if (!cookies.isEmpty())
        lines << "Cookie: " + cookies.toUtf8();
    if (!job->spec.referrer.isEmpty())
        lines << "Referer: " + job->spec.referrer.toUtf8();
    if (limb->probeWithRange) {
        const QString ifRangeEtag = !job->spec.etag.isEmpty() ? job->spec.etag : job->etag;
        const QString ifRangeModified = !job->spec.lastModified.isEmpty() ? job->spec.lastModified : job->lastModified;
        if (!ifRangeEtag.isEmpty() && (!job->segments.isEmpty() || !job->spec.segments.isEmpty()))
            lines << "If-Range: " + ifRangeEtag.toUtf8();
        else if (!ifRangeModified.isEmpty() && (!job->segments.isEmpty() || !job->spec.segments.isEmpty()))
            lines << "If-Range: " + ifRangeModified.toUtf8();
    }
    for (const QString &header : job->spec.headers) {
        const QString trimmed = header.trimmed();
        if (trimmed.isEmpty() || trimmed.contains('\n') || trimmed.contains('\r'))
            continue;
        const QString lower = trimmed.section(':', 0, 0).trimmed().toLower();
        if (lower == "cookie" || lower == "referer" || lower == "user-agent" || lower == "range"
            || lower == "if-range" || lower == "host")
            continue;
        lines << trimmed.toUtf8();
    }
    for (const QByteArray &line : lines)
        limb->headers = curl_slist_append(limb->headers, line.constData());
    if (limb->headers)
        curl_easy_setopt(easy, CURLOPT_HTTPHEADER, limb->headers);

    curl_easy_setopt(easy, CURLOPT_PRIVATE, limb);
    curl_multi_add_handle(m_multi, easy);
    m_limbs.insert(easy, limb);
    job->limbs.append(limb);
}

void DownloadEngine::handleMessages() {
    CURLMsg *message = nullptr;
    int remaining = 0;
    while ((message = curl_multi_info_read(m_multi, &remaining))) {
        if (message->msg != CURLMSG_DONE)
            continue;
        CURL *easy = message->easy_handle;
        Limb *limb = m_limbs.value(easy);
        if (!limb)
            continue;
        Job *job = m_jobs.value(limb->jobId);
        if (!job) {
            curl_multi_remove_handle(m_multi, easy);
            m_limbs.remove(easy);
            if (limb->headers)
                curl_slist_free_all(limb->headers);
            curl_easy_cleanup(easy);
            delete limb;
            continue;
        }
        long httpCode = 0;
        curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &httpCode);
        limb->httpCode = httpCode;
        char *effective = nullptr;
        if (curl_easy_getinfo(easy, CURLINFO_EFFECTIVE_URL, &effective) == CURLE_OK && effective)
            job->finalUrl = QString::fromUtf8(effective);

        if (limb->probe) {
            const CURLcode result = message->data.result;
            const long code = httpCode;
            const bool probeWithRange = limb->probeWithRange;
            const bool isHttp = limb->isHttp;
            curl_off_t contentLengthInfo = -1;
            curl_easy_getinfo(easy, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &contentLengthInfo);
            const QHash<QByteArray, QByteArray> headers = limb->responseHeaders;
            curl_multi_remove_handle(m_multi, easy);
            m_limbs.remove(easy);
            job->limbs.removeOne(limb);
            if (limb->headers)
                curl_slist_free_all(limb->headers);
            curl_easy_cleanup(easy);
            delete limb;

            if (job->paused || job->canceled)
                continue;

            if (result != CURLE_OK && result != CURLE_WRITE_ERROR) {
                const bool transient = result == CURLE_OPERATION_TIMEDOUT || result == CURLE_COULDNT_CONNECT
                                       || result == CURLE_RECV_ERROR || result == CURLE_SEND_ERROR
                                       || result == CURLE_PARTIAL_FILE || result == CURLE_GOT_NOTHING;
                if (transient || code >= 500) {
                    if (rotateMirror(job)) {
                        startProbe(job);
                        continue;
                    }
                    if (++job->probeAttempts <= kMaxProbeAttempts) {
                        const qint64 hinted = retryAfterMs(headers);
                        job->retryAt = now() + (hinted > 0
                            ? hinted
                            : qMin<qint64>(30000, 500LL * (1LL << qMin(job->probeAttempts, 6))));
                        emit stateChanged(job->spec.id, QStringLiteral("probing"),
                                          tr("Connection failed, retrying…"));
                        continue;
                    }
                    failJob(job, curl_easy_strerror(result), QStringLiteral("network"));
                    continue;
                }
                failJob(job, curl_easy_strerror(result), QStringLiteral("network"));
                continue;
            }

            const bool wasResumed = !job->segments.isEmpty() || !job->spec.segments.isEmpty();
            const QString contentRange = QString::fromUtf8(headers.value("content-range"));

            if (isHttp) {
                if (code == 408 || code == 429 || code == 503 || code >= 500) {
                    if (rotateMirror(job)) {
                        startProbe(job);
                        continue;
                    }
                    if (++job->probeAttempts <= kMaxProbeAttempts) {
                        const qint64 hinted = retryAfterMs(headers);
                        job->retryAt = now() + (hinted > 0
                            ? hinted
                            : qMin<qint64>(30000, 500LL * (1LL << qMin(job->probeAttempts, 6))));
                        emit stateChanged(job->spec.id, QStringLiteral("probing"),
                                          tr("Server busy, retrying…"));
                        continue;
                    }
                    const QString busyCode = (code == 429 || code == 503)
                                                 ? QStringLiteral("rate_limited")
                                                 : QStringLiteral("server_busy");
                    failJob(job, tr("The server is busy (HTTP %1).").arg(code), busyCode);
                    continue;
                }
                // Some servers reject Range: 0-0 with 416/400/501 even though a normal GET works.
                if ((code == 416 || code == 400 || code == 501) && probeWithRange && !wasResumed
                    && !contentRange.contains(QStringLiteral("*/0"))) {
                    job->disableRanges = true;
                    startProbe(job, false);
                    continue;
                }
                if (code == 416 && contentRange.contains(QStringLiteral("*/0"))) {
                    // Valid empty (0-byte) resource.
                } else if (code < 200 || code >= 300) {
                    if (rotateMirror(job)) {
                        startProbe(job);
                        continue;
                    }
                    const QString refusedCode = (code == 401 || code == 403)
                        ? QStringLiteral("auth_expired")
                        : (code == 404 || code == 410 || code == 451)
                              ? QStringLiteral("not_found")
                              : QStringLiteral("http_error");
                    failJob(job, tr("The server refused the download (HTTP %1).").arg(code), refusedCode);
                    continue;
                }
            }

            static const QRegularExpression rangeRe(QStringLiteral("bytes\\s+(\\d+)-(\\d+)/(\\d+)"));
            const auto match = rangeRe.match(contentRange);
            qint64 total = -1;
            bool ranges = false;
            if (!isHttp) {
                total = contentLengthInfo >= 0 ? static_cast<qint64>(contentLengthInfo) : -1;
                ranges = false;
            } else if (code == 416 && contentRange.contains(QStringLiteral("*/0"))) {
                total = 0;
                ranges = false;
            } else if (match.hasMatch()) {
                total = match.captured(3).toLongLong();
                ranges = !job->disableRanges;
            } else if (code == 200) {
                const QString length = QString::fromUtf8(headers.value("content-length"));
                if (!length.isEmpty())
                    total = length.toLongLong();
                ranges = false;
            } else if (code == 416) {
                failJob(job, tr("The server rejected the request range."), QStringLiteral("range"));
                continue;
            }

            const qint64 previousSize = job->size;
            const QString previousEtag = job->etag;
            const QString previousLastModified = job->lastModified;
            job->resumable = ranges;
            job->size = total;
            // A server that ignores Range gets exactly one connection: more
            // would each receive the whole file from byte zero.
            if (!ranges)
                job->target = 1;
            job->etag = QString::fromUtf8(headers.value("etag"));
            job->lastModified = QString::fromUtf8(headers.value("last-modified"));
            job->contentType = QString::fromUtf8(headers.value("content-type"));

            // A resume (or a mirror switch) with a changed file must never mix
            // old bytes with new ones: validate against both the persisted spec
            // and the validators/size learned from the first probe.
            const qint64 expectedTotal = job->spec.size > 0 ? job->spec.size : previousSize;
            if ((wasResumed || !job->spec.segments.isEmpty())
                && (expectedTotal > 0 && total > 0 && expectedTotal != total)) {
                failJob(job, tr("The file changed on the server, so it cannot be resumed."),
                        QStringLiteral("file_changed"));
                continue;
            }
            const QString expectedEtag = job->spec.etag.isEmpty() ? previousEtag : job->spec.etag;
            if (wasResumed && !expectedEtag.isEmpty() && !job->etag.isEmpty()
                && expectedEtag != job->etag) {
                failJob(job, tr("The file changed on the server, so it cannot be resumed."),
                        QStringLiteral("file_changed"));
                continue;
            }
            const QString expectedModified = job->spec.lastModified.isEmpty() ? previousLastModified
                                                                              : job->spec.lastModified;
            if (wasResumed && !expectedModified.isEmpty() && !job->lastModified.isEmpty()
                && expectedModified != job->lastModified) {
                failJob(job, tr("The file changed on the server, so it cannot be resumed."),
                        QStringLiteral("file_changed"));
                continue;
            }
            if (!ranges && wasResumed) {
                failJob(job, tr("The server no longer supports resuming this file."),
                        QStringLiteral("range"));
                continue;
            }

            if (job->segments.isEmpty() && !job->spec.segments.isEmpty()) {
                for (const QJsonValue &value : job->spec.segments) {
                    const QJsonObject object = value.toObject();
                    Segment segment;
                    segment.start = static_cast<qint64>(object.value("s").toDouble());
                    segment.pos = static_cast<qint64>(object.value("p").toDouble());
                    segment.end = static_cast<qint64>(object.value("e").toDouble(-1));
                    segment.done = object.value("d").toBool(false);
                    if (segment.pos < segment.start)
                        segment.pos = segment.start;
                    if (segment.end >= 0 && segment.pos > segment.end)
                        segment.pos = segment.end;
                    if (total > 0)
                        segment.end = segment.end < 0 ? total : qMin(segment.end, total);
                    job->segments.append(segment);
                }
            }

            job->fileName = job->spec.fileName;
            if (job->fileName.isEmpty())
                job->fileName = fileNameFromHeaders(headers);
            if (job->fileName.isEmpty())
                job->fileName = guessNameFromUrl(job->finalUrl.isEmpty() ? job->spec.url : job->finalUrl);
            job->fileName = sanitizeName(job->fileName);
            if (job->fileName.isEmpty())
                job->fileName = QStringLiteral("download");

            if (!prepareFile(job, !job->segments.isEmpty())) {
                failJob(job, job->error.isEmpty() ? tr("Could not open the destination file.") : job->error);
                continue;
            }
            if (job->segments.isEmpty()) {
                beginSegments(job);
            } else {
                qint64 received = 0;
                for (const Segment &segment : job->segments)
                    received += qMax<qint64>(0, (segment.done ? segment.end : segment.pos) - segment.start);
                job->received = received;
            }

            job->resumed = !job->segments.isEmpty() && job->received > 0;
            job->state = QStringLiteral("downloading");
            job->retryAt = 0;
            job->failures = 0;
            job->probeAttempts = 0;
            job->lastTick = now();
            job->lastBytes = job->received;

            QVariantMap info;
            info.insert(QStringLiteral("fileName"), job->fileName);
            info.insert(QStringLiteral("saveDir"), QDir::cleanPath(QFileInfo(job->finalPath).absolutePath()));
            info.insert(QStringLiteral("finalPath"), job->finalPath);
            info.insert(QStringLiteral("partPath"), job->partPath);
            info.insert(QStringLiteral("size"), job->size);
            info.insert(QStringLiteral("resumable"), job->resumable);
            info.insert(QStringLiteral("etag"), job->etag);
            info.insert(QStringLiteral("lastModified"), job->lastModified);
            info.insert(QStringLiteral("contentType"), job->contentType);
            info.insert(QStringLiteral("finalUrl"), job->finalUrl);
            const QString digest = QString::fromUtf8(headers.value("digest"));
            if (!digest.isEmpty())
                info.insert(QStringLiteral("digest"), digest);
            // Content-MD5 on a 206 content-range is the digest of the partial
            // entity (the 0-0 probe), not of the whole file.
            const QString contentMd5 = QString::fromUtf8(headers.value("content-md5"));
            if (!contentMd5.isEmpty() && (!isHttp || code == 200))
                info.insert(QStringLiteral("contentMd5"), contentMd5);
            emit probed(job->spec.id, info);
            emit stateChanged(job->spec.id, job->state, {});
            if (job->size == 0) {
                finishJob(job);
                continue;
            }
            writeCheckpoint(job);
            assignWork(job);
            continue;
        }

        finishLimb(job, limb, message->data.result);
    }
}

// ---------------------------------------------------------------------------
// Segment bookkeeping.

void DownloadEngine::beginSegments(Job *job) {
    job->segments.clear();
    Segment whole;
    whole.start = 0;
    whole.pos = 0;
    whole.end = job->size > 0 ? job->size : -1;
    job->segments.append(whole);
    job->received = 0;
}

void DownloadEngine::assignWork(Job *job) {
    if (!job || job->state != QStringLiteral("downloading") || job->paused || job->canceled)
        return;
    if (job->retryAt > now())
        return;

    // Keep every connection busy until the last byte, stealing work from the
    // widest remaining range and splitting it in half. Only one limb may work
    // on a range at a time; a split hands the new half to a free connection.
    while (true) {
        int active = 0;
        for (const Limb *limb : job->limbs)
            if (!limb->probe)
                ++active;
        if (active >= job->target)
            break;

        int idle = -1;
        int splittable = -1;
        qint64 idleRemaining = 0;
        qint64 splitRemaining = 0;
        for (int i = 0; i < job->segments.size(); ++i) {
            const Segment &segment = job->segments.at(i);
            if (segment.done)
                continue;
            const qint64 remaining = segment.end < 0 ? -1 : segment.end - segment.pos;
            if (remaining == 0)
                continue;
            if (!segment.active && (idle < 0 || remaining < 0 || remaining > idleRemaining)) {
                idleRemaining = remaining;
                idle = i;
            }
            if (segment.active && remaining > 2 * kMinSplit && remaining > splitRemaining) {
                splitRemaining = remaining;
                splittable = i;
            }
        }
        if (idle < 0 && splittable < 0)
            break;

        if (idle >= 0 && job->segments[idle].end < 0) {
            if (!spawnLimb(job, idle))
                break;
            continue;
        }
        if (idle >= 0 && (splittable < 0 || idleRemaining <= 2 * kMinSplit)) {
            if (!spawnLimb(job, idle))
                break;
            continue;
        }
        if (idle >= 0 && idleRemaining > 2 * kMinSplit) {
            Segment &segment = job->segments[idle];
            const qint64 mid = segment.pos + (segment.end - segment.pos) / 2;
            Segment split;
            split.start = mid;
            split.pos = mid;
            split.end = segment.end;
            segment.end = mid;
            job->segments.append(split);
            if (!spawnLimb(job, job->segments.size() - 1))
                break;
            continue;
        }
        if (splittable >= 0) {
            Segment &segment = job->segments[splittable];
            const qint64 mid = segment.pos + (segment.end - segment.pos) / 2;
            Segment split;
            split.start = mid;
            split.pos = mid;
            split.end = segment.end;
            segment.end = mid;
            job->segments.append(split);
            if (!spawnLimb(job, job->segments.size() - 1))
                break;
            continue;
        }
        break;
    }
}

bool DownloadEngine::spawnLimb(Job *job, int index) {
    if (index < 0 || index >= job->segments.size())
        return false;
    Segment &segment = job->segments[index];
    if (segment.done || segment.active || (segment.end >= 0 && segment.pos >= segment.end))
        return false;
    segment.active = true;

    Limb *limb = new Limb;
    limb->engine = this;
    limb->job = job;
    limb->jobId = job->spec.id;
    limb->segment = index;
    limb->probe = false;
    limb->writePos = segment.pos;

    CURL *easy = curl_easy_init();
    limb->easy = easy;
    if (!easy) {
        delete limb;
        return false;
    }
    job->limbs.append(limb);
    m_limbs.insert(easy, limb);

    const QString target = targetFor(job);
    const QString scheme = QUrl(target).scheme().toLower();
    limb->isHttp = scheme == QStringLiteral("http") || scheme == QStringLiteral("https");

    curl_easy_setopt(easy, CURLOPT_URL, target.toUtf8().constData());
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(easy, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "identity");
    if (job->resumable && limb->isHttp) {
        const QByteArray range = segment.end >= 0
            ? QByteArray::number(segment.pos) + "-" + QByteArray::number(segment.end - 1)
            : QByteArray::number(segment.pos) + "-";
        curl_easy_setopt(easy, CURLOPT_RANGE, range.constData());
    }
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, static_cast<long>(qBound(5, job->spec.connectTimeout, 180)));
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, 45L);
    applyProxy(easy, job->spec);
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, &DownloadEngine::writeTrampoline);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, limb);
    curl_easy_setopt(easy, CURLOPT_HEADERFUNCTION, &DownloadEngine::headerTrampoline);
    curl_easy_setopt(easy, CURLOPT_HEADERDATA, limb);
    curl_easy_setopt(easy, CURLOPT_USERAGENT,
                     job->spec.userAgent.isEmpty() ? defaultAgent().constData() : job->spec.userAgent.toUtf8().constData());

    QList<QByteArray> lines;
    const QString cookies = cookiesForUrl(job, target);
    if (!cookies.isEmpty())
        lines << "Cookie: " + cookies.toUtf8();
    if (!job->spec.referrer.isEmpty())
        lines << "Referer: " + job->spec.referrer.toUtf8();
    if (job->resumable && limb->isHttp) {
        if (!job->etag.isEmpty())
            lines << "If-Range: " + job->etag.toUtf8();
        else if (!job->lastModified.isEmpty())
            lines << "If-Range: " + job->lastModified.toUtf8();
    }
    for (const QString &header : job->spec.headers) {
        const QString trimmed = header.trimmed();
        if (trimmed.isEmpty() || trimmed.contains('\n') || trimmed.contains('\r'))
            continue;
        const QString lower = trimmed.section(':', 0, 0).trimmed().toLower();
        if (lower == "cookie" || lower == "referer" || lower == "user-agent" || lower == "range"
            || lower == "if-range" || lower == "host")
            continue;
        lines << trimmed.toUtf8();
    }
    for (const QByteArray &line : lines)
        limb->headers = curl_slist_append(limb->headers, line.constData());
    if (limb->headers)
        curl_easy_setopt(easy, CURLOPT_HTTPHEADER, limb->headers);
    curl_easy_setopt(easy, CURLOPT_PRIVATE, limb);

    if (curl_multi_add_handle(m_multi, easy) != CURLM_OK) {
        dropLimb(job, limb);
        return false;
    }
    return true;
}

void DownloadEngine::finishLimb(Job *job, Limb *limb, CURLcode result) {
    const int index = limb->segment;
    const long code = limb->httpCode;
    const bool trimmed = limb->trimmed;
    const bool isHttp = limb->isHttp;
    const qint64 hintedRetry = retryAfterMs(limb->responseHeaders);
    const int active = [&] {
        int count = 0;
        for (const Limb *item : job->limbs)
            if (!item->probe)
                ++count;
        return count;
    }();

    dropLimb(job, limb);
    if (job->paused || job->canceled)
        return;

    if (index < 0 || index >= job->segments.size())
        return;
    Segment &segment = job->segments[index];
    segment.active = false;

    const bool httpOk = !isHttp || code == 0 || code == 200 || code == 206;
    const bool complete = httpOk && (segment.end < 0
        ? result == CURLE_OK
        : segment.pos >= segment.end);

    if (complete) {
        if (segment.end >= 0)
            segment.pos = segment.end;
        segment.done = true;
        job->failures = 0;
        job->retryAt = 0;
        assignWork(job);
        bool allDone = true;
        for (const Segment &item : job->segments)
            if (!item.done)
                allDone = false;
        if (allDone)
            finishJob(job);
        return;
    }

    if (!trimmed && !job->error.isEmpty()) {
        failJob(job, job->error, QStringLiteral("disk_error"));
        return;
    }

    if (isHttp && code == 416) {
        if (segment.end >= 0 && segment.pos >= segment.end) {
            segment.done = true;
            assignWork(job);
            bool allDone = true;
            for (const Segment &item : job->segments)
                if (!item.done)
                    allDone = false;
            if (allDone)
                finishJob(job);
            return;
        }
        failJob(job, tr("The server rejected the request range."), QStringLiteral("range"));
        return;
    }

    if (isHttp && (code == 401 || code == 404 || code == 410 || code == 451)) {
        if (rotateMirror(job)) {
            // Validate the next mirror against the existing partial file before
            // writing any more bytes, and drop connections to the old origin.
            for (Limb *other : QList<Limb *>(job->limbs))
                dropLimb(job, other);
            if (job->fileOpen) {
                job->file.flush();
                job->file.close();
                job->fileOpen = false;
            }
            job->finalUrl.clear();
            job->retryAt = 0;
            job->failures = 0;
            job->target = qBound(1, job->spec.connections, 16);
            job->state = QStringLiteral("probing");
            startProbe(job);
            return;
        }
        const QString refusedCode = (code == 401) ? QStringLiteral("auth_expired")
                                                  : QStringLiteral("not_found");
        failJob(job, tr("The server refused the download (HTTP %1).").arg(code), refusedCode);
        return;
    }

    if (isHttp && code == 403) {
        if (active > 1) {
            // Treat 403 during a multi-connection download as throttling, not
            // as an expired cookie; the remaining limbs back off and retry.
            job->sawThrottle = true;
            job->target = qMax(1, qMin(job->target, active - 1));
            job->targetCeiling = job->target;
        } else {
            if (rotateMirror(job)) {
                for (Limb *other : QList<Limb *>(job->limbs))
                    dropLimb(job, other);
                if (job->fileOpen) {
                    job->file.flush();
                    job->file.close();
                    job->fileOpen = false;
                }
                job->finalUrl.clear();
                job->retryAt = 0;
                job->failures = 0;
                job->target = qBound(1, job->spec.connections, 16);
                job->state = QStringLiteral("probing");
                startProbe(job);
                return;
            }
            failJob(job, tr("The server refused the download (HTTP %1).").arg(code),
                    QStringLiteral("auth_expired"));
            return;
        }
    }

    // A server that throttles connection count: back off to what it allows and
    // remember it, so the remaining ranges still finish over fewer sockets.
    if (isHttp && (code == 429 || code == 503)) {
        job->target = qMax(1, qMin(job->target, active - 1));
        job->targetCeiling = job->target;
    } else if (isHttp && code >= 400 && code < 500 && code != 408 && code != 403) {
        failJob(job, tr("The server refused the download (HTTP %1).").arg(code), QStringLiteral("http_error"));
        return;
    }
    if (isHttp && code == 200 && job->resumable && segment.start > 0) {
        failJob(job, tr("The server stopped honouring byte ranges."), QStringLiteral("range"));
        return;
    }
    if (result == CURLE_WRITE_ERROR && !trimmed && httpOk) {
        failJob(job, job->error.isEmpty() ? tr("Could not write to the destination file.") : job->error,
                QStringLiteral("disk_error"));
        return;
    }

    ++job->failures;
    const int maxFailures = qBound(0, job->spec.maxRetries, 30);
    if (job->failures > maxFailures) {
        const QString finalCode = isHttp && (code == 429 || code == 503 || code == 408
                                             || (code == 403 && job->sawThrottle))
            ? QStringLiteral("rate_limited")
            : QStringLiteral("network");
        failJob(job, result == CURLE_OK ? tr("The connection kept closing before the file was complete.")
                                        : QString::fromUtf8(curl_easy_strerror(result)),
                finalCode);
        return;
    }
    const qint64 backoff = hintedRetry > 0
        ? hintedRetry
        : qMin<qint64>(30000, 400LL * (1LL << qMin(job->failures, 6)));
    job->retryAt = now() + backoff;
    emit stateChanged(job->spec.id, QStringLiteral("downloading"),
                      hintedRetry > 0 ? tr("Server asked to wait, retrying…")
                                      : tr("Connection lost, retrying…"));
}

void DownloadEngine::dropLimb(Job *job, Limb *limb) {
    if (!limb)
        return;
    if (job && limb->segment >= 0 && limb->segment < job->segments.size())
        job->segments[limb->segment].active = false;
    if (limb->easy) {
        curl_multi_remove_handle(m_multi, limb->easy);
        m_limbs.remove(limb->easy);
        curl_easy_cleanup(limb->easy);
    }
    if (limb->headers)
        curl_slist_free_all(limb->headers);
    if (job)
        job->limbs.removeOne(limb);
    delete limb;
}

// ---------------------------------------------------------------------------
// libcurl callbacks.

size_t DownloadEngine::writeTrampoline(char *data, size_t size, size_t count, void *user) {
    auto *limb = static_cast<Limb *>(user);
    if (!limb || !limb->engine)
        return 0;
    return limb->engine->writeCallback(data, size, count, limb);
}

size_t DownloadEngine::writeCallback(char *data, size_t size, size_t count, Limb *limb) {
    const size_t bytes = size * count;
    if (limb->probe) {
        // Headers have arrived; the body is not needed for a probe, and a
        // server that ignores Range would otherwise send the whole file.
        return 0;
    }

    Job *job = limb->job;
    if (!job || job->paused || job->canceled)
        return 0;
    if (limb->segment < 0 || limb->segment >= job->segments.size())
        return 0;

    // Never write an HTTP error response body (4xx/5xx) into the destination file.
    if (limb->isHttp && limb->httpCode > 0 && limb->httpCode != 200 && limb->httpCode != 206)
        return 0;

    Segment &segment = job->segments[limb->segment];
    if (limb->isHttp && job->resumable && segment.start > 0 && limb->httpCode == 200)
        return 0;
    if (segment.end >= 0 && segment.pos >= segment.end) {
        limb->trimmed = true;
        return 0;
    }
    // Pause until the token bucket can pay for this chunk. libcurl re-delivers
    // the same buffer after curl_easy_pause(CURLPAUSE_CONT), so nothing is lost.
    if (!takeLimitBudget(job, static_cast<qint64>(bytes))) {
        limb->limitPaused = true;
        if (m_limitTimer && !m_limitTimer->isActive())
            m_limitTimer->start();
        return CURL_WRITEFUNC_PAUSE;
    }
    limb->bytes += static_cast<qint64>(bytes);
    size_t take = bytes;
    if (segment.end >= 0) {
        const qint64 room = segment.end - segment.pos;
        if (room <= 0) {
            limb->trimmed = true;
            return 0;
        }
        take = static_cast<size_t>(qMin<qint64>(static_cast<qint64>(bytes), room));
    }
    if (!job->fileOpen) {
        job->error = tr("The destination file was closed.");
        return 0;
    }
#ifdef Q_OS_UNIX
    const int fd = job->file.handle();
    if (fd < 0) {
        job->error = tr("The destination file was closed.");
        return 0;
    }
    size_t writtenTotal = 0;
    while (writtenTotal < take) {
        const ssize_t n = ::pwrite(fd, data + writtenTotal, take - writtenTotal,
                                   static_cast<off_t>(segment.pos + static_cast<qint64>(writtenTotal)));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            job->error = tr("Could not write to the destination file: %1")
                             .arg(QString::fromLocal8Bit(std::strerror(errno)));
            return 0;
        }
        if (n == 0) {
            job->error = tr("Could not write to the destination file.");
            return 0;
        }
        writtenTotal += static_cast<size_t>(n);
    }
    const qint64 wrote = static_cast<qint64>(writtenTotal);
#else
    if (job->filePos != segment.pos) {
        if (!job->file.seek(segment.pos)) {
            job->filePos = -1;
            job->error = tr("Could not seek in the destination file.");
            return 0;
        }
        job->filePos = segment.pos;
    }
    const qint64 wrote = job->file.write(data, static_cast<qint64>(take));
    if (wrote != static_cast<qint64>(take)) {
        job->filePos = -1;
        job->error = tr("Could not write to the destination file: %1").arg(job->file.errorString());
        return 0;
    }
    job->filePos += wrote;
#endif
    segment.pos += wrote;
    job->received += wrote;
    job->fsyncPending = true;
    if (take < bytes) {
        limb->trimmed = true;
        return 0;
    }
    return bytes;
}

size_t DownloadEngine::headerTrampoline(char *data, size_t size, size_t count, void *user) {
    auto *limb = static_cast<Limb *>(user);
    if (!limb || !limb->engine)
        return 0;
    return limb->engine->headerCallback(data, size, count, limb);
}

size_t DownloadEngine::headerCallback(char *data, size_t size, size_t count, Limb *limb) {
    const size_t bytes = size * count;
    const QByteArray line = QByteArray(data, static_cast<int>(bytes)).trimmed();
    if (line.startsWith("HTTP/")) {
        limb->httpCode = line.split(' ').value(1).toLong();
        limb->responseHeaders.clear();
        return bytes;
    }
    const int colon = line.indexOf(':');
    if (colon > 0) {
        const QByteArray key = line.left(colon).trimmed().toLower();
        const QByteArray value = line.mid(colon + 1).trimmed();
        limb->responseHeaders.insert(key, value);
    }
    return bytes;
}

// ---------------------------------------------------------------------------
// Files.

QString DownloadEngine::sanitizeName(const QString &name) const {
    QString clean = name;
    clean.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|\\x00-\\x1f]")), QStringLiteral("_"));
    clean = clean.trimmed();
    while (clean.startsWith('.'))
        clean.remove(0, 1);
    if (clean.size() > 220)
        clean = clean.left(220);
    if (clean.isEmpty())
        clean = QStringLiteral("download");
    return clean;
}

QString DownloadEngine::uniquePath(const QString &directory, const QString &fileName) const {
    const QFileInfo info(fileName);
    const QString base = info.completeBaseName().isEmpty() ? fileName : info.completeBaseName();
    const QString suffix = info.suffix().isEmpty() ? QString() : QStringLiteral(".") + info.suffix();
    QString candidate = QDir(directory).filePath(fileName);
    if (!QFileInfo::exists(candidate) && !QFileInfo::exists(candidate + QStringLiteral(".cascadepart")))
        return candidate;
    for (int i = 2; i < 10000; ++i) {
        candidate = QDir(directory).filePath(QStringLiteral("%1 (%2)%3").arg(base).arg(i).arg(suffix));
        if (!QFileInfo::exists(candidate) && !QFileInfo::exists(candidate + QStringLiteral(".cascadepart")))
            return candidate;
    }
    return QDir(directory).filePath(QStringLiteral("%1-%2%3")
                                        .arg(base)
                                        .arg(QDateTime::currentMSecsSinceEpoch())
                                        .arg(suffix));
}

QString DownloadEngine::readHeader(const QHash<QByteArray, QByteArray> &headers, const char *name) {
    return QString::fromUtf8(headers.value(QByteArray(name).toLower()));
}

QString DownloadEngine::fileNameFromHeaders(const QHash<QByteArray, QByteArray> &headers) const {
    const QString disposition = readHeader(headers, "content-disposition");
    if (disposition.isEmpty())
        return {};
    static const QRegularExpression extended(
        QStringLiteral("filename\\*\\s*=\\s*(?:UTF-8|utf-8)''([^;]+)"), QRegularExpression::CaseInsensitiveOption);
    auto match = extended.match(disposition);
    if (match.hasMatch())
        return percentDecode(match.captured(1).trimmed());
    static const QRegularExpression plain(
        QStringLiteral("filename\\s*=\\s*\"([^\"]+)\"|filename\\s*=\\s*([^;]+)"),
        QRegularExpression::CaseInsensitiveOption);
    match = plain.match(disposition);
    if (match.hasMatch()) {
        QString value = match.captured(1);
        if (value.isEmpty())
            value = match.captured(2).trimmed();
        return percentDecode(value);
    }
    return {};
}

QString DownloadEngine::guessNameFromUrl(const QString &url) const {
    const QUrl parsed(url);
    QString name = QFileInfo(parsed.path()).fileName();
    if (name.isEmpty())
        name = parsed.host();
    return percentDecode(name);
}

bool DownloadEngine::prepareFile(Job *job, bool resume) {
    QDir directory(job->spec.saveDir.isEmpty()
                       ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
                       : job->spec.saveDir);
    if (!directory.exists() && !directory.mkpath(QStringLiteral("."))) {
        job->error = tr("Could not create the folder %1.").arg(directory.absolutePath());
        return false;
    }

    if (resume && !job->partPath.isEmpty() && QFileInfo::exists(job->partPath)) {
        // Reuse the partial file chosen earlier in this job (e.g. after a mirror
        // switch renamed it through uniquePath).
        if (job->finalPath.isEmpty()) {
            static const QString partSuffix = QStringLiteral(".cascadepart");
            job->finalPath = job->partPath.endsWith(partSuffix)
                ? job->partPath.chopped(partSuffix.size())
                : job->partPath;
        }
    } else if (resume && !job->spec.partPath.isEmpty() && QFileInfo::exists(job->spec.partPath)) {
        job->partPath = job->spec.partPath;
        static const QString partSuffix = QStringLiteral(".cascadepart");
        job->finalPath = job->spec.partPath.endsWith(partSuffix)
            ? job->spec.partPath.chopped(partSuffix.size())
            : job->spec.partPath;
        if (job->spec.fileName.isEmpty())
            job->fileName = QFileInfo(job->finalPath).fileName();
    } else if (resume && QFileInfo::exists(directory.filePath(job->fileName + QStringLiteral(".cascadepart")))) {
        job->partPath = directory.filePath(job->fileName + QStringLiteral(".cascadepart"));
        job->finalPath = directory.filePath(job->fileName);
    } else {
        resume = false;
        const QString direct = directory.filePath(job->fileName);
        if (job->spec.duplicateAction == QStringLiteral("skip") && QFileInfo::exists(direct)) {
            job->finalPath = direct;
            job->partPath.clear();
            job->error = tr("File already exists.");
            return false;
        }
        const QString target = job->spec.duplicateAction == QStringLiteral("overwrite")
                                   ? direct
                                   : uniquePath(directory.absolutePath(), job->fileName);
        job->finalPath = target;
        job->partPath = target + QStringLiteral(".cascadepart");
    }

    if (!resume) {
        job->segments.clear();
    }
    job->file.setFileName(job->partPath);
#ifdef Q_OS_UNIX
    if (!job->file.open(QIODevice::ReadWrite | QIODevice::Unbuffered)) {
#else
    if (!job->file.open(QIODevice::ReadWrite)) {
#endif
        job->error = tr("Could not open %1 for writing: %2")
                         .arg(job->partPath, job->file.errorString());
        return false;
    }
    job->fileOpen = true;
    job->filePos = -1;

    if (job->size > 0) {
        const qint64 current = job->file.size();
        if (current > job->size) {
            if (!job->file.resize(job->size)) {
                job->error = tr("Could not truncate the partial file to the expected size.");
                return false;
            }
        }
        qint64 present = 0;
        if (!job->segments.isEmpty()) {
            for (const Segment &segment : job->segments)
                present += qMax<qint64>(0, (segment.done ? segment.end : segment.pos) - segment.start);
        } else {
            present = qMin(current, job->size);
        }
        QStorageInfo storage(directory.absoluteFilePath(QStringLiteral(".")));
        if (storage.isValid() && storage.isReady()) {
            const qint64 needed = qMax<qint64>(0, job->size - present);
            if (storage.bytesAvailable() >= 0 && needed > storage.bytesAvailable()) {
                job->error = tr("Not enough free disk space: %1 needed, %2 available.")
                                 .arg(formatBytesForError(needed),
                                      formatBytesForError(storage.bytesAvailable()));
                return false;
            }
        }
        if (current < job->size && !job->file.resize(job->size)) {
            job->error = tr("Could not extend the destination file: %1").arg(job->file.errorString());
            return false;
        }
    }
    job->filePos = -1;
    return true;
}

// ---------------------------------------------------------------------------
// Speed, progress, checkpoints.

void DownloadEngine::refillLimitBuckets() {
    const qint64 moment = now();
    if (m_lastRefill == 0) {
        m_lastRefill = moment;
        return;
    }
    const double seconds = static_cast<double>(qMax<qint64>(0, moment - m_lastRefill)) / 1000.0;
    m_lastRefill = moment;
    if (seconds <= 0.0)
        return;
    m_globalTokens = m_globalLimit > 0
                         ? qMin(limitBurst(m_globalLimit),
                                m_globalTokens + static_cast<double>(m_globalLimit) * seconds)
                         : 0.0;
    for (Job *job : m_jobs) {
        job->limitTokens = job->speedLimit > 0
                               ? qMin(limitBurst(job->speedLimit),
                                      job->limitTokens + static_cast<double>(job->speedLimit) * seconds)
                               : 0.0;
    }
}

bool DownloadEngine::takeLimitBudget(Job *job, qint64 bytes) {
    if (job->speedLimit <= 0 && m_globalLimit <= 0)
        return true;
    if (job->speedLimit > 0 && job->limitTokens < static_cast<double>(bytes))
        return false;
    if (m_globalLimit > 0 && m_globalTokens < static_cast<double>(bytes))
        return false;
    if (job->speedLimit > 0)
        job->limitTokens -= static_cast<double>(bytes);
    if (m_globalLimit > 0)
        m_globalTokens -= static_cast<double>(bytes);
    return true;
}

void DownloadEngine::resumeLimitPaused() {
    for (Job *job : m_jobs) {
        const bool jobReady = job->speedLimit <= 0 || job->limitTokens > 0.0;
        for (Limb *limb : job->limbs) {
            if (!limb->limitPaused || !limb->easy)
                continue;
            if (m_globalLimit > 0 && m_globalTokens <= 0.0)
                continue;
            if (!jobReady)
                continue;
            limb->limitPaused = false;
            curl_easy_pause(limb->easy, CURLPAUSE_CONT);
        }
    }
}

void DownloadEngine::emitSegments(Job *job) {
    if (!job || job->spec.id != m_selectedId)
        return;
    int active = 0;
    for (const Limb *limb : job->limbs)
        if (!limb->probe)
            ++active;
    QVariantList ranges;
    ranges.reserve(job->segments.size());
    for (const Segment &segment : job->segments) {
        QVariantMap map;
        map.insert(QStringLiteral("start"), segment.start);
        map.insert(QStringLiteral("pos"), segment.pos);
        map.insert(QStringLiteral("end"), segment.end);
        map.insert(QStringLiteral("done"), segment.done);
        ranges.append(map);
    }
    emit segments(job->spec.id, ranges, active);
}

void DownloadEngine::emitProgress(Job *job) {
    int active = 0;
    for (const Limb *limb : job->limbs)
        if (!limb->probe)
            ++active;
    const qint64 eta = (job->size > 0 && job->speed > 1.0)
                           ? static_cast<qint64>((job->size - job->received) / job->speed)
                           : -1;
    // Send segments first so the backend can build one detail snapshot per tick,
    // and only build the variant list when this download is selected in the UI.
    if (job->spec.id == m_selectedId)
        emitSegments(job);
    emit progress(job->spec.id, job->received, job->size, job->speed, active, eta);
}

void DownloadEngine::writeCheckpoint(Job *job) {
    if (!job || job->spec.kind == QStringLiteral("video") || job->spec.kind == QStringLiteral("audio"))
        return;
    QJsonArray segments;
    for (const Segment &segment : job->segments) {
        QJsonObject object;
        object.insert(QStringLiteral("s"), static_cast<double>(segment.start));
        object.insert(QStringLiteral("p"), static_cast<double>(segment.pos));
        object.insert(QStringLiteral("e"), static_cast<double>(segment.end));
        object.insert(QStringLiteral("d"), segment.done);
        segments.append(object);
    }
    emit checkpoint(job->spec.id, segments, job->received, job->size, job->resumable);
}

void DownloadEngine::tick() {
    if (!m_multi)
        return;
    refillLimitBuckets();
    resumeLimitPaused();
    int running = 0;
    curl_multi_socket_action(m_multi, CURL_SOCKET_TIMEOUT, 0, &running);
    handleMessages();

    const qint64 moment = now();
    m_tickJobs.clear();
    m_tickJobs.reserve(m_jobs.size());
    for (Job *job : m_jobs)
        m_tickJobs.append(job);
    for (Job *job : m_tickJobs) {
        if (!job || job->paused || job->canceled)
            continue;
        const QString jobId = job->spec.id;
        if (job->process) {
            // yt-dlp jobs feed rawSpeed from stdout/stderr; smooth with EMA on the
            // steady progress tick so speed numbers and the graph never jump abruptly.
            if (moment - job->lastTick >= kProgressMs) {
                job->lastTick = moment;
                const bool stale = job->lastSpeedSample > 0 && (moment - job->lastSpeedSample) > 3000;
                const double sample = stale ? 0.0 : job->rawSpeed;
                job->speed = smoothSpeed(job->speed, sample);
                if (job->state == QStringLiteral("downloading") && job->speed > 0) {
                    job->speedHistory.append(job->speed);
                    while (job->speedHistory.size() > 80)
                        job->speedHistory.removeFirst();
                }
            }
            continue;
        }
        if (job->state == QStringLiteral("downloading")) {
            if (job->retryAt > 0 && job->retryAt <= moment)
                job->retryAt = 0;
            if (job->retryAt == 0)
                assignWork(job);
        } else if (job->state == QStringLiteral("probing")) {
            if (job->retryAt > 0 && job->retryAt <= moment)
                job->retryAt = 0;
            if (job->retryAt == 0 && job->limbs.isEmpty()) {
                startProbe(job);
                if (m_jobs.value(jobId) != job)
                    continue;
            }
        }
        if (moment - job->lastTick >= kProgressMs) {
            const qint64 elapsed = qMax<qint64>(1, moment - job->lastTick);
            const qint64 delta = job->received - job->lastBytes;
            const double instant = (static_cast<double>(delta) * 1000.0) / static_cast<double>(elapsed);
            job->speed = smoothSpeed(job->speed, instant);
            job->lastBytes = job->received;
            job->lastTick = moment;
            if (job->state == QStringLiteral("downloading")) {
                job->speedHistory.append(job->speed);
                while (job->speedHistory.size() > 80)
                    job->speedHistory.removeFirst();
            }
        }
        if (job->fsyncPending && moment - job->lastFsync >= kFsyncEveryMs && job->fileOpen) {
#ifdef Q_OS_UNIX
            if (job->file.handle() >= 0) {
                if (!job->fsyncInFlight)
                    job->fsyncInFlight = std::make_shared<std::atomic<bool>>(false);
                if (!job->fsyncInFlight->exchange(true)) {
                    const int dupFd = ::dup(job->file.handle());
                    if (dupFd >= 0) {
                        auto flag = job->fsyncInFlight;
                        (void)QtConcurrent::run([dupFd, flag] {
                            ::fdatasync(dupFd);
                            ::close(dupFd);
                            flag->store(false);
                        });
                        job->fsyncPending = false;
                        job->lastFsync = moment;
                    } else {
                        job->fsyncInFlight->store(false);
                    }
                }
            }
#else
            job->fsyncPending = false;
            job->lastFsync = moment;
#endif
        }
    }

    if (moment - m_lastProgressEmit >= kProgressMs) {
        m_lastProgressEmit = moment;
        for (Job *job : m_jobs)
            if (job && !job->paused && !job->canceled)
                emitProgress(job);
    }
    if (moment - m_lastCheckpoint >= kCheckpointMs) {
        m_lastCheckpoint = moment;
        for (Job *job : m_jobs)
            if (job->state == QStringLiteral("downloading") && job->fileOpen) {
#ifndef Q_OS_UNIX
                job->file.flush();
#endif
                writeCheckpoint(job);
            }
    }

    scheduleHousekeeping();
}

// ---------------------------------------------------------------------------
// Completion and failure.

void DownloadEngine::finishJob(Job *job) {
    if (!job || job->finishing)
        return;
    job->finishing = true;
    if (job->size > 0 && job->received < job->size) {
        // A short body is not a completed file.
        job->state = QStringLiteral("failed");
        failJob(job, tr("The download ended before the file was complete."));
        return;
    }
    if (job->fileOpen) {
        job->file.flush();
#ifdef Q_OS_UNIX
        if (job->file.handle() >= 0)
            ::fsync(job->file.handle());
#endif
        job->file.close();
        job->fileOpen = false;
    }
    if (job->finalPath.isEmpty() || job->partPath.isEmpty()) {
        failJob(job, tr("The destination file was never set."));
        return;
    }
    if (QFileInfo::exists(job->finalPath)) {
        if (job->spec.duplicateAction == QStringLiteral("overwrite")) {
            QFile::remove(job->finalPath);
        } else {
            // Keep both: the completed part file gets the next free name.
            job->finalPath = uniquePath(QFileInfo(job->finalPath).absolutePath(),
                                        QFileInfo(job->finalPath).fileName());
        }
    }
    if (!QFile::rename(job->partPath, job->finalPath)) {
        failJob(job, tr("Could not move the finished file into place."));
        return;
    }
    const qint64 size = job->size > 0 ? job->size : job->received;
    job->state = QStringLiteral("completed");
    emit progress(job->spec.id, size, size, 0, 0, 0);
    emit stateChanged(job->spec.id, job->state, {});
    emit completed(job->spec.id, job->finalPath, size);
    removeJob(job);
}

void DownloadEngine::failJob(Job *job, const QString &message, const QString &code) {
    if (!job)
        return;
    for (Limb *limb : QList<Limb *>(job->limbs))
        dropLimb(job, limb);
    if (job->fileOpen) {
        job->file.flush();
        job->file.close();
        job->fileOpen = false;
    }
    job->state = QStringLiteral("failed");
    const QString id = job->spec.id;
    // Keep a resumable part file, discard a stream that can only start over.
    if (!job->resumable && !job->partPath.isEmpty())
        QFile::remove(job->partPath);
    removeJob(job);
    emit stateChanged(id, QStringLiteral("failed"), message);
    emit failed(id, message);
    emit failedWithCode(id, message, code);
}

void DownloadEngine::removeJob(Job *job) {
    if (!job)
        return;
    m_jobs.remove(job->spec.id);
    if (job->process) {
        job->process->disconnect(this);
        job->process->deleteLater();
        job->process = nullptr;
    }
    delete job;
    if (m_jobs.isEmpty()) {
        m_timer->stop();
        m_limitTimer->stop();
        m_retryTimer->stop();
    }
}

// ---------------------------------------------------------------------------
// Video and audio through yt-dlp. It does the extraction, manifest handling
// and muxing; we show its progress and own pause, cancel and the list.

void DownloadEngine::startVideo(Job *job) {
    const QString tool = QStandardPaths::findExecutable(QStringLiteral("yt-dlp"));
    if (tool.isEmpty()) {
        emit stateChanged(job->spec.id, QStringLiteral("failed"),
                          tr("yt-dlp is not installed, so video downloads are unavailable."));
        emit failed(job->spec.id, tr("yt-dlp is not installed (install the yt-dlp package)."));
        emit failedWithCode(job->spec.id, tr("yt-dlp is not installed."), QStringLiteral("yt_dlp_missing"));
        removeJob(job);
        return;
    }
    QDir directory(job->spec.saveDir.isEmpty()
                       ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
                       : job->spec.saveDir);
    if (!directory.exists() && !directory.mkpath(QStringLiteral("."))) {
        emit failed(job->spec.id, tr("Could not create the folder %1.").arg(directory.absolutePath()));
        emit failedWithCode(job->spec.id, tr("Could not create the destination folder."),
                            QStringLiteral("disk_error"));
        removeJob(job);
        return;
    }

    job->state = QStringLiteral("downloading");
    job->process = new QProcess(this);
    job->process->setProgram(tool);
    job->process->setWorkingDirectory(directory.absolutePath());
    job->process->setProcessChannelMode(QProcess::SeparateChannels);
#ifdef Q_OS_UNIX
    // Put yt-dlp and its child ffmpeg in their own process group so pause and
    // cancel act on the whole pipeline without leaving orphaned ffmpeg workers.
    job->process->setChildProcessModifier([] { ::setpgid(0, 0); });
#endif
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    job->process->setProcessEnvironment(env);

    QStringList args;
    args << QStringLiteral("--no-warnings") << QStringLiteral("--newline") << QStringLiteral("--no-mtime")
         << QStringLiteral("--progress")
         << QStringLiteral("--concurrent-fragments") << QStringLiteral("4")
         << QStringLiteral("--progress-template")
         << QStringLiteral("download:cascade:%(progress.downloaded_bytes)s|%(progress.total_bytes,progress.total_bytes_estimate)s|%(progress.speed)s|%(progress.eta)s")
         << QStringLiteral("--print") << QStringLiteral("after_move:filepath");
    if (job->spec.playlist) {
        args << QStringLiteral("--yes-playlist");
        if (!job->spec.playlistItems.trimmed().isEmpty())
            args << QStringLiteral("--playlist-items") << job->spec.playlistItems.trimmed();
        if (job->spec.playlistNewOnly)
            args << QStringLiteral("--download-archive")
                 << directory.filePath(QStringLiteral(".cascade-archive.txt"));
    } else {
        args << QStringLiteral("--no-playlist");
    }
    if (job->spec.audioOnly) {
        const QString audioFmt = job->spec.audioFormat.isEmpty() ? QStringLiteral("mp3") : job->spec.audioFormat;
        args << QStringLiteral("-f") << (job->spec.videoFormat.isEmpty() ? QStringLiteral("bestaudio/best") : job->spec.videoFormat)
             << QStringLiteral("-x") << QStringLiteral("--audio-format") << audioFmt
             << QStringLiteral("--audio-quality") << QStringLiteral("0");
    } else {
        const QString container = job->spec.videoContainer.isEmpty() ? QStringLiteral("mp4") : job->spec.videoContainer;
        args << QStringLiteral("-f")
             << (job->spec.videoFormat.isEmpty() ? QStringLiteral("bestvideo*+bestaudio/best") : job->spec.videoFormat)
             << QStringLiteral("--merge-output-format") << container;
    }
    if (job->spec.embedMetadata)
        args << QStringLiteral("--embed-metadata");
    if (job->spec.embedThumbnail)
        args << QStringLiteral("--embed-thumbnail");
    if (!job->spec.subtitles.trimmed().isEmpty() && job->spec.subtitles.trimmed() != QStringLiteral("none")
        && !job->spec.audioOnly) {
        args << QStringLiteral("--write-subs") << QStringLiteral("--embed-subs")
             << QStringLiteral("--sub-langs") << job->spec.subtitles.trimmed();
    } else if (job->spec.embedSubtitles && !job->spec.audioOnly && job->spec.subtitles.trimmed() != QStringLiteral("none")) {
        args << QStringLiteral("--write-subs") << QStringLiteral("--embed-subs") << QStringLiteral("--sub-langs") << QStringLiteral("all,-live_chat");
    }
    const qint64 rateCap = (job->speedLimit > 0 && m_globalLimit > 0)
                               ? qMin(job->speedLimit, m_globalLimit)
                               : qMax(job->speedLimit, m_globalLimit);
    if (rateCap > 0)
        args << QStringLiteral("--limit-rate") << QString::number(qMax<qint64>(1024, rateCap));
    if (job->spec.proxyMode == QStringLiteral("none"))
        args << QStringLiteral("--proxy") << QStringLiteral("");
    else if (job->spec.proxyMode == QStringLiteral("custom") && !job->spec.proxyUrl.trimmed().isEmpty())
        args << QStringLiteral("--proxy") << job->spec.proxyUrl.trimmed();
    if (job->spec.duplicateAction == QStringLiteral("overwrite"))
        args << QStringLiteral("--force-overwrites");
    if (job->spec.duplicateAction == QStringLiteral("rename_custom") && !job->spec.fileName.isEmpty()) {
        QString stem = job->spec.fileName;
        const int dot = stem.lastIndexOf('.');
        if (dot > 0)
            stem = stem.left(dot);
        stem.replace(QLatin1Char('%'), QStringLiteral("%%"));
        args << QStringLiteral("-o") << (stem + QStringLiteral(".%(ext)s"));
    } else {
        args << QStringLiteral("-o") << QStringLiteral("%(title).180B [%(id)s].%(ext)s");
    }
    // Pass browser cookies via a scoped Netscape cookie file instead of --add-header Cookie:,
    // so YouTube/CDN requests to secondary domains (googlevideo.com) are never broken.
    if (!job->spec.cookies.isEmpty()) {
        const QString host = QUrl(job->spec.url).host().toLower();
        if (!host.isEmpty()) {
            const QStringList parts = host.split('.');
            const QString domain = parts.size() >= 2
                                       ? QStringLiteral(".") + parts.at(parts.size() - 2) + QStringLiteral(".") + parts.last()
                                       : host;
            auto *cookieFile = new QTemporaryFile(QDir::tempPath() + QStringLiteral("/cascade-cookies-XXXXXX.txt"),
                                                  job->process);
            cookieFile->setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            if (cookieFile->open()) {
                cookieFile->write("# Netscape HTTP Cookie File\n");
                for (const QString &pair : job->spec.cookies.split(';')) {
                    const QString trimmed = pair.trimmed();
                    const int eq = trimmed.indexOf('=');
                    if (eq <= 0)
                        continue;
                    const QString k = trimmed.left(eq).trimmed();
                    const QString v = trimmed.mid(eq + 1).trimmed();
                    if (k.isEmpty())
                        continue;
                    const QString line = QStringLiteral("%1\tTRUE\t/\tTRUE\t0\t%2\t%3\n").arg(domain, k, v);
                    cookieFile->write(line.toUtf8());
                }
                cookieFile->flush();
                cookieFile->close();
                args << QStringLiteral("--cookies") << cookieFile->fileName();
            }
        }
    }
    if (!job->spec.referrer.isEmpty())
        args << QStringLiteral("--add-header") << QStringLiteral("Referer:") + job->spec.referrer;
    if (!job->spec.userAgent.isEmpty())
        args << QStringLiteral("--user-agent") << job->spec.userAgent;
    for (const QString &header : job->spec.headers) {
        if (header.trimmed().isEmpty() || header.contains('\n') || header.contains('\r'))
            continue;
        args << QStringLiteral("--add-header") << header.trimmed();
    }
    args << job->spec.url;
    job->process->setArguments(args);

    auto handleProgressLine = [this, job](const QByteArray &line) -> bool {
        if (!line.startsWith("cascade:"))
            return false;
        const QList<QByteArray> parts = line.mid(8).split('|');
        if (parts.size() >= 3) {
            const QByteArray p0 = parts.at(0).trimmed();
            const QByteArray p1 = parts.at(1).trimmed();
            const QByteArray p2 = parts.at(2).trimmed();
            if (p0 != "NA" && !p0.isEmpty())
                job->received = qMax<qint64>(0, static_cast<qint64>(p0.toDouble()));
            if (p1 != "NA" && !p1.isEmpty()) {
                const qint64 total = static_cast<qint64>(p1.toDouble());
                if (total > 0)
                    job->size = total;
            }
            if (p2 != "NA" && !p2.isEmpty()) {
                const double s = qMax(0.0, p2.toDouble());
                job->rawSpeed = s;
                job->lastSpeedSample = now();
                if (job->speed <= 1.0 && s > 0.0) {
                    job->speed = s;
                    emitProgress(job);
                }
            }
        }
        return true;
    };

    connect(job->process, &QProcess::readyReadStandardOutput, this, [this, job, handleProgressLine] {
        if (!m_jobs.contains(job->spec.id))
            return;
        job->processOut += job->process->readAllStandardOutput();
        while (true) {
            const int newline = job->processOut.indexOf('\n');
            if (newline < 0)
                break;
            const QByteArray line = job->processOut.left(newline).trimmed();
            job->processOut.remove(0, newline + 1);
            if (handleProgressLine(line))
                continue;
            if (!line.isEmpty() && line.startsWith('/') && QFileInfo::exists(QString::fromUtf8(line)))
                job->videoPath = QString::fromUtf8(line);
        }
    });
    connect(job->process, &QProcess::readyReadStandardError, this, [this, job, handleProgressLine] {
        if (!m_jobs.contains(job->spec.id))
            return;
        const QByteArray chunk = job->process->readAllStandardError();
        for (const QByteArray &raw : chunk.split('\n')) {
            const QByteArray line = raw.trimmed();
            if (line.isEmpty() || handleProgressLine(line))
                continue;
            job->processErr += line + '\n';
        }
        if (job->processErr.size() > 8192)
            job->processErr = job->processErr.right(8192);
    });
    connect(job->process, &QProcess::finished, this,
            [this, job](int exitCode, QProcess::ExitStatus status) {
                if (!m_jobs.contains(job->spec.id))
                    return;
                const QByteArray rest = job->process ? job->process->readAllStandardOutput() : QByteArray();
                job->processOut += rest;
                const QList<QByteArray> lines = job->processOut.split('\n');
                for (const QByteArray &raw : lines) {
                    const QByteArray line = raw.trimmed();
                    if (line.startsWith('/') && QFileInfo::exists(QString::fromUtf8(line)))
                        job->videoPath = QString::fromUtf8(line);
                }
                job->processOut.clear();
                if (job->canceled) {
                    removeJob(job);
                    return;
                }
                if (job->paused) {
                    job->state = QStringLiteral("paused");
                    emit stateChanged(job->spec.id, job->state, {});
                    return;
                }
                if (exitCode == 0 && status == QProcess::NormalExit) {
                    if (job->videoPath.isEmpty()) {
                        // Find the newest file in the folder as a fallback.
                        const QDir dir(job->spec.saveDir);
                        const QFileInfoList files = dir.entryInfoList(QDir::Files, QDir::Time);
                        if (!files.isEmpty())
                            job->videoPath = files.first().absoluteFilePath();
                    }
                    const qint64 size = job->videoPath.isEmpty() ? job->received : QFileInfo(job->videoPath).size();
                    job->size = size;
                    job->received = size;
                    job->state = QStringLiteral("completed");
                    emit stateChanged(job->spec.id, job->state, {});
                    emit progress(job->spec.id, size, size, 0, 0, 0);
                    emit completed(job->spec.id, job->videoPath, size);
                    removeJob(job);
                } else {
                    QString reason = QString::fromUtf8(job->processErr).trimmed();
                    if (reason.isEmpty())
                        reason = tr("yt-dlp exited with code %1.").arg(exitCode);
                    const QStringList tail = reason.split('\n');
                    emit stateChanged(job->spec.id, QStringLiteral("failed"), tail.last());
                    emit failed(job->spec.id, tail.last());
                    emit failedWithCode(job->spec.id, tail.last(), QStringLiteral("video_failed"));
                    removeJob(job);
                }
            });

    job->process->start();
    if (!job->process->waitForStarted(3000)) {
        emit stateChanged(job->spec.id, QStringLiteral("failed"), tr("Could not start yt-dlp."));
        emit failed(job->spec.id, tr("Could not start yt-dlp."));
        emit failedWithCode(job->spec.id, tr("Could not start yt-dlp."), QStringLiteral("video_failed"));
        removeJob(job);
        return;
    }
    emit stateChanged(job->spec.id, job->state, {});
}
