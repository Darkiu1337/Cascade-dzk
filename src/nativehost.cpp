// The browser's native messaging host. Chromium and Firefox launch this tiny
// stdio program, which forwards JSON messages to the running app over loopback
// HTTP, launching the app first if needed. No Qt GUI, no window.
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <memory>
#include <thread>
#include <utility>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

constexpr int kMaxMessage = 1024 * 1024;
constexpr int kLaunchWaitMs = 12000;

QString dataDirectory() {
    const QString override = qEnvironmentVariable("CASCADE_DATA_DIR");
    if (!override.isEmpty())
        return override;
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/cascade");
}

QString ipcPath() {
    return dataDirectory() + QStringLiteral("/ipc.json");
}

bool readExact(char *data, int size) {
    int got = 0;
    while (got < size) {
        const size_t n = std::fread(data + got, 1, static_cast<size_t>(size - got), stdin);
        if (n == 0)
            return false;
        got += static_cast<int>(n);
    }
    return true;
}

bool readMessage(QByteArray *raw, QJsonObject *message) {
    unsigned char lengthBytes[4];
    if (!readExact(reinterpret_cast<char *>(lengthBytes), 4))
        return false;
    const quint32 length = static_cast<quint32>(lengthBytes[0])
                           | (static_cast<quint32>(lengthBytes[1]) << 8)
                           | (static_cast<quint32>(lengthBytes[2]) << 16)
                           | (static_cast<quint32>(lengthBytes[3]) << 24);
    if (length == 0 || length > kMaxMessage)
        return false;
    QByteArray buffer(static_cast<int>(length), '\0');
    if (!readExact(buffer.data(), static_cast<int>(length)))
        return false;
    const QJsonDocument document = QJsonDocument::fromJson(buffer);
    if (!document.isObject() || document.object().isEmpty())
        return false;
    *raw = std::move(buffer);
    *message = document.object();
    return true;
}

void writeMessage(const QJsonObject &object) {
    QByteArray json = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (json.size() > kMaxMessage) {
        QJsonObject tooLarge;
        tooLarge.insert(QStringLiteral("ok"), false);
        tooLarge.insert(QStringLiteral("error"),
                        QJsonObject{{QStringLiteral("code"), QStringLiteral("too_large")},
                                    {QStringLiteral("message"), QStringLiteral("reply is too large")}});
        if (object.contains(QStringLiteral("id")))
            tooLarge.insert(QStringLiteral("id"), object.value(QStringLiteral("id")));
        json = QJsonDocument(tooLarge).toJson(QJsonDocument::Compact);
    }
    const quint32 length = static_cast<quint32>(json.size());
    unsigned char bytes[4] = {static_cast<unsigned char>(length & 0xff),
                              static_cast<unsigned char>((length >> 8) & 0xff),
                              static_cast<unsigned char>((length >> 16) & 0xff),
                              static_cast<unsigned char>((length >> 24) & 0xff)};
    std::fwrite(bytes, 1, 4, stdout);
    std::fwrite(json.constData(), 1, static_cast<size_t>(json.size()), stdout);
    std::fflush(stdout);
}

QJsonObject errorReply(const QString &code, const QString &message) {
    QJsonObject reply;
    reply.insert(QStringLiteral("ok"), false);
    QJsonObject error;
    error.insert(QStringLiteral("code"), code);
    error.insert(QStringLiteral("message"), message);
    reply.insert(QStringLiteral("error"), error);
    return reply;
}

struct Ipc {
    quint16 port = 0;
    QString token;
    qint64 pid = 0;
    bool valid = false;
};

bool processAlive(qint64 pid) {
    if (pid <= 0)
        return true;
#ifdef Q_OS_UNIX
    if (::kill(static_cast<pid_t>(pid), 0) == 0)
        return true;
    return errno != ESRCH;
#else
    return true;
#endif
}

Ipc readIpc() {
    Ipc ipc;
    QFile file(ipcPath());
    if (!file.open(QIODevice::ReadOnly))
        return ipc;
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    ipc.port = static_cast<quint16>(object.value(QStringLiteral("port")).toInt());
    ipc.token = object.value(QStringLiteral("token")).toString();
    ipc.pid = static_cast<qint64>(object.value(QStringLiteral("pid")).toDouble(0));
    ipc.valid = ipc.port > 0 && !ipc.token.isEmpty() && processAlive(ipc.pid);
    return ipc;
}

int timeoutForType(const QString &type) {
    if (type == QStringLiteral("probeVideo"))
        return 58000;
    if (type == QStringLiteral("probeStream"))
        return 35000;
    if (type == QStringLiteral("addLink"))
        return 20000;
    if (type == QStringLiteral("hello") || type == QStringLiteral("status"))
        return 4000;
    return 20000;
}

bool launchApp() {
    QString executable = QCoreApplication::applicationDirPath() + QStringLiteral("/cascade");
    if (!QFileInfo::exists(executable))
        executable = QStandardPaths::findExecutable(QStringLiteral("cascade"));
    if (executable.isEmpty())
        executable = QDir::homePath() + QStringLiteral("/.local/bin/cascade");
    if (!QFileInfo::exists(executable))
        return false;
    // The app must not inherit this process's stdio: that is the browser's
    // native messaging pipe, and anything the app printed there would corrupt
    // the framed protocol (and keep the pipe open after the host exits).
    QProcess process;
    process.setProgram(executable);
    process.setArguments({QStringLiteral("--background")});
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    return process.startDetached();
}

class Host : public QObject {
public:
    Host() {
        m_manager.setProxy(QNetworkProxy::NoProxy);
        m_launchTimer.setInterval(100);
        connect(&m_launchTimer, &QTimer::timeout, this, [this] { pollLaunch(); });
    }

    void handleMessage(const QJsonObject &message, const QByteArray &rawBody) {
        const QJsonValue id = message.value(QStringLiteral("id"));
        const QString type = message.value(QStringLiteral("type")).toString();
        ++m_pending;
        if (type == QStringLiteral("hostPing")) {
            QJsonObject reply;
            reply.insert(QStringLiteral("ok"), true);
            QJsonObject host;
            host.insert(QStringLiteral("version"), QCoreApplication::applicationVersion());
            host.insert(QStringLiteral("dataDir"), dataDirectory());
            reply.insert(QStringLiteral("host"), host);
            finish(id, reply);
            return;
        }
        auto req = QSharedPointer<Request>::create();
        req->id = id;
        req->type = type;
        // Forward the exact JSON received from the extension instead of re-encoding it.
        req->body = rawBody;
        req->timeoutMs = timeoutForType(type);
        req->noLaunch = message.value(QStringLiteral("noLaunch")).toBool(false);
        send(req, false);
    }

    void readerClosed() {
        m_readerClosed = true;
        if (m_pending == 0)
            QCoreApplication::quit();
    }

private:
    struct Request {
        QJsonValue id;
        QString type;
        QByteArray body;
        int timeoutMs = 20000;
        bool noLaunch = false;
        bool launched = false;
        QString staleToken;
        quint16 stalePort = 0;
    };

    void send(const QSharedPointer<Request> &req, bool afterLaunch) {
        Ipc ipc = readIpc();
        if (!ipc.valid) {
            if (!afterLaunch && !req->noLaunch) {
                req->launched = true;
                beginLaunch(req);
                return;
            }
            finishError(req, QStringLiteral("app_unreachable"),
                        QStringLiteral("Cascade is not running"));
            return;
        }
        if (!afterLaunch && ipc.valid) {
            req->staleToken = ipc.token;
            req->stalePort = ipc.port;
        }
        const int timeoutMs = afterLaunch ? qMax(req->timeoutMs, 20000) : req->timeoutMs;
        QNetworkRequest request(QUrl(QStringLiteral("http://127.0.0.1:%1/v1/message").arg(ipc.port)));
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        request.setRawHeader("Authorization", "Bearer " + ipc.token.toLatin1());
        request.setTransferTimeout(timeoutMs);
        QNetworkReply *reply = m_manager.post(request, req->body);
        auto *timer = new QTimer(reply);
        timer->setSingleShot(true);
        timer->setInterval(timeoutMs + 500);
        connect(timer, &QTimer::timeout, reply, [reply] {
            if (reply->isRunning())
                reply->abort();
        });
        timer->start();
        connect(reply, &QNetworkReply::finished, this, [this, reply, req, afterLaunch] {
            const QByteArray payload = reply->readAll();
            const QNetworkReply::NetworkError netErr = reply->error();
            const QString errStr = reply->errorString();
            const bool wasRunning = reply->isRunning();
            Q_UNUSED(wasRunning);
            reply->deleteLater();
            if (netErr != QNetworkReply::NoError && payload.isEmpty()) {
                const bool timedOut = netErr == QNetworkReply::TimeoutError
                                      || netErr == QNetworkReply::OperationCanceledError;
                if (!timedOut && !afterLaunch && !req->noLaunch && !req->launched) {
                    req->launched = true;
                    beginLaunch(req);
                    return;
                }
                finishError(req, timedOut ? QStringLiteral("timeout") : QStringLiteral("app_unreachable"),
                            errStr.isEmpty() ? QStringLiteral("Cascade is not running") : errStr);
                return;
            }
            QJsonParseError parseError;
            const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
            if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
                finish(idOr(req), errorReply(QStringLiteral("bad_reply"),
                                             QStringLiteral("the app sent an invalid reply")));
                return;
            }
            finish(idOr(req), document.object());
        });
    }

    static QJsonValue idOr(const QSharedPointer<Request> &req) { return req->id; }

    void beginLaunch(const QSharedPointer<Request> &req) {
        if (!m_waiting.contains(req))
            m_waiting.append(req);
        if (m_launching)
            return;
        if (!launchApp()) {
            const QList<QSharedPointer<Request>> waiting = m_waiting;
            m_waiting.clear();
            for (const auto &pending : waiting)
                finishError(pending, QStringLiteral("app_unreachable"),
                            QStringLiteral("Cascade could not be started"));
            return;
        }
        m_launching = true;
        m_launchTimer.start();
        m_launchElapsed.start();
    }

    void pollLaunch() {
        if (m_waiting.isEmpty()) {
            m_launchTimer.stop();
            m_launching = false;
            return;
        }
        const Ipc ipc = readIpc();
        if (ipc.valid) {
            const QList<QSharedPointer<Request>> waiting = m_waiting;
            m_waiting.clear();
            for (const auto &req : waiting) {
                // Requests sent against the previous app instance stay waiting until the new
                // instance publishes a different token (or port), or the launch times out.
                const bool aimedAtOldInstance =
                    !req->staleToken.isEmpty() && ipc.token == req->staleToken
                    && (req->stalePort == 0 || ipc.port == req->stalePort);
                if (aimedAtOldInstance)
                    m_waiting.append(req);
                else
                    send(req, true);
            }
            if (m_waiting.isEmpty()) {
                m_launchTimer.stop();
                m_launching = false;
                return;
            }
        }
        if (m_launchElapsed.elapsed() >= kLaunchWaitMs) {
            const QList<QSharedPointer<Request>> waiting = m_waiting;
            m_waiting.clear();
            m_launchTimer.stop();
            m_launching = false;
            for (const auto &req : waiting)
                finishError(req, QStringLiteral("app_unreachable"),
                            QStringLiteral("Cascade did not start in time"));
        }
    }

    void finish(const QJsonValue &id, QJsonObject reply) {
        // The request id is part of the transport envelope. Payloads (e.g. probeVideo carries the
        // site's own video id) must never shadow it, or the extension cannot match the reply.
        if (!id.isUndefined())
            reply.insert(QStringLiteral("id"), id);
        writeMessage(reply);
        if (m_pending > 0)
            --m_pending;
        if (m_pending == 0 && m_readerClosed)
            QCoreApplication::quit();
    }

    void finishError(const QSharedPointer<Request> &req, const QString &code, const QString &message) {
        finish(req->id, errorReply(code, message));
    }

    QNetworkAccessManager m_manager;
    QTimer m_launchTimer;
    QElapsedTimer m_launchElapsed;
    QList<QSharedPointer<Request>> m_waiting;
    bool m_launching = false;
    int m_pending = 0;
    bool m_readerClosed = false;
};

} // namespace

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("cascade-native-host"));
    app.setApplicationVersion(QStringLiteral("1.2.0"));

    Host host;
    std::thread reader([&host] {
        while (true) {
            QByteArray raw;
            QJsonObject message;
            if (!readMessage(&raw, &message))
                break;
            QMetaObject::invokeMethod(&host, [&host, message, raw] { host.handleMessage(message, raw); },
                                      Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(&host, [&host] { host.readerClosed(); }, Qt::QueuedConnection);
    });
    const int result = app.exec();
    if (reader.joinable())
        reader.join();
    return result;
}
