// The browser's native messaging host. Chromium and Firefox launch this tiny
// stdio program, which forwards one JSON message to the running app over
// loopback HTTP, launching the app first if needed. No Qt GUI, no window.
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include <cstdio>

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

QJsonObject readMessage() {
    unsigned char lengthBytes[4];
    if (!readExact(reinterpret_cast<char *>(lengthBytes), 4))
        return {};
    const quint32 length = static_cast<quint32>(lengthBytes[0])
                           | (static_cast<quint32>(lengthBytes[1]) << 8)
                           | (static_cast<quint32>(lengthBytes[2]) << 16)
                           | (static_cast<quint32>(lengthBytes[3]) << 24);
    if (length == 0 || length > kMaxMessage)
        return {};
    QByteArray buffer(static_cast<int>(length), '\0');
    if (!readExact(buffer.data(), static_cast<int>(length)))
        return {};
    return QJsonDocument::fromJson(buffer).object();
}

void writeMessage(const QJsonObject &object) {
    QByteArray json = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (json.size() > kMaxMessage)
        json = R"({"ok":false,"error":{"code":"too_large","message":"reply is too large"}})";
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
    bool valid = false;
};

Ipc readIpc() {
    Ipc ipc;
    QFile file(ipcPath());
    if (!file.open(QIODevice::ReadOnly))
        return ipc;
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    ipc.port = static_cast<quint16>(object.value(QStringLiteral("port")).toInt());
    ipc.token = object.value(QStringLiteral("token")).toString();
    ipc.valid = ipc.port > 0 && !ipc.token.isEmpty();
    return ipc;
}

QJsonObject post(const Ipc &ipc, const QByteArray &body, int timeoutMs, QString *error) {
    QNetworkAccessManager manager;
    QNetworkRequest request(QUrl(QStringLiteral("http://127.0.0.1:%1/v1/message").arg(ipc.port)));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("Authorization", "Bearer " + ipc.token.toLatin1());
    request.setTransferTimeout(timeoutMs);
    QNetworkReply *reply = manager.post(request, body);
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timer.start(timeoutMs + 500);
    loop.exec();
    if (!reply->isFinished()) {
        reply->abort();
        *error = QStringLiteral("timeout");
        return {};
    }
    const QByteArray payload = reply->readAll();
    const bool failed = reply->error() != QNetworkReply::NoError;
    if (failed && payload.isEmpty()) {
        *error = reply->errorString();
        return {};
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        *error = QStringLiteral("the app sent an invalid reply");
        return {};
    }
    return document.object();
}

bool launchApp() {
    QString executable = QStandardPaths::findExecutable(QStringLiteral("cascade"));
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

bool waitForApp(Ipc *ipc, int milliseconds) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < milliseconds) {
        *ipc = readIpc();
        if (ipc->valid)
            return true;
#ifdef Q_OS_UNIX
        usleep(120 * 1000);
#else
        Sleep(120);
#endif
    }
    return false;
}

} // namespace

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("cascade-native-host"));
    app.setApplicationVersion(QStringLiteral("1.0.0"));

    while (true) {
        const QJsonObject message = readMessage();
        if (message.isEmpty())
            break;
        const QJsonValue id = message.value(QStringLiteral("id"));
        const QString type = message.value(QStringLiteral("type")).toString();

        QJsonObject reply;
        if (type == QStringLiteral("hostPing")) {
            reply.insert(QStringLiteral("ok"), true);
            QJsonObject host;
            host.insert(QStringLiteral("version"), app.applicationVersion());
            host.insert(QStringLiteral("dataDir"), dataDirectory());
            reply.insert(QStringLiteral("host"), host);
        } else {
            const bool noLaunch = message.value(QStringLiteral("noLaunch")).toBool(false);
            const QByteArray body = QJsonDocument(message).toJson(QJsonDocument::Compact);
            Ipc ipc = readIpc();
            QString error;
            QJsonObject answer;
            if (ipc.valid)
                answer = post(ipc, body, 2500, &error);
            if (answer.isEmpty() && !noLaunch) {
                const bool launched = launchApp();
                if (launched && waitForApp(&ipc, kLaunchWaitMs)) {
                    error.clear();
                    answer = post(ipc, body, 20000, &error);
                } else {
                }
            }
            if (answer.isEmpty()) {
                reply = errorReply(QStringLiteral("app_unreachable"),
                                   error.isEmpty() ? QStringLiteral("Cascade is not running") : error);
            } else {
                reply = answer;
            }
        }
        if (!id.isUndefined() && !reply.contains(QStringLiteral("id")))
            reply.insert(QStringLiteral("id"), id);
        writeMessage(reply);
    }
    return 0;
}
