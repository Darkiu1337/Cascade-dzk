#include "ipcserver.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStandardPaths>
#include <QPointer>

namespace {
constexpr int kMaxBody = 2 * 1024 * 1024;

QByteArray headerValue(const QByteArray &headers, const QByteArray &name) {
    for (const QByteArray &line : headers.split('\n')) {
        const int colon = line.indexOf(':');
        if (colon < 0)
            continue;
        if (line.left(colon).trimmed().compare(name, Qt::CaseInsensitive) == 0)
            return line.mid(colon + 1).trimmed();
    }
    return {};
}
} // namespace

IpcServer::IpcServer(QObject *parent) : QObject(parent) {
    connect(&m_server, &QTcpServer::newConnection, this, &IpcServer::accept);
}

QString IpcServer::dataDirectory() {
    const QString override = qEnvironmentVariable("CASCADE_DATA_DIR");
    if (!override.isEmpty())
        return override;
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/cascade");
}

QString IpcServer::ipcFilePath() {
    return dataDirectory() + QStringLiteral("/ipc.json");
}

bool IpcServer::start() {
    QByteArray token(32, '\0');
    for (int i = 0; i < token.size(); ++i) {
        static const char hex[] = "0123456789abcdef";
        token[i] = hex[QRandomGenerator::system()->bounded(16)];
    }
    m_token = token;

    if (!m_server.listen(QHostAddress::LocalHost, 0)) {
        // A fixed fallback, for systems where ephemeral ports are restricted.
        if (!m_server.listen(QHostAddress::LocalHost, 47821))
            return false;
    }
    m_port = m_server.serverPort();

    QDir().mkpath(dataDirectory());
    const QString path = ipcFilePath();
    QJsonObject object;
    object.insert(QStringLiteral("port"), static_cast<int>(m_port));
    object.insert(QStringLiteral("token"), QString::fromLatin1(m_token));
    object.insert(QStringLiteral("pid"), static_cast<qint64>(QCoreApplication::applicationPid()));
    object.insert(QStringLiteral("version"), QCoreApplication::applicationVersion());

    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
        if (file.commit())
            QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    }
    return true;
}

void IpcServer::stop() {
    m_server.close();
    QFile::remove(ipcFilePath());
}

void IpcServer::accept() {
    while (QTcpSocket *socket = m_server.nextPendingConnection()) {
        socket->setParent(this);
        m_buffers.insert(socket, {});
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            m_buffers.remove(socket);
            socket->deleteLater();
        });
    }
}

void IpcServer::read(QTcpSocket *socket) {
    QByteArray &buffer = m_buffers[socket];
    buffer += socket->readAll();
    if (buffer.size() > kMaxBody + 65536) {
        reject(socket, 413, QStringLiteral("request too large"));
        return;
    }
    const int split = buffer.indexOf("\r\n\r\n");
    if (split < 0)
        return;
    const QByteArray headers = buffer.left(split);
    const int contentLength = headerValue(headers, "content-length").toInt();
    if (buffer.size() < split + 4 + contentLength)
        return;

    const QList<QByteArray> requestLine = headers.left(headers.indexOf("\r\n")).split(' ');
    if (requestLine.size() < 2) {
        reject(socket, 400, QStringLiteral("bad request"));
        return;
    }
    const QByteArray method = requestLine.at(0);
    const QByteArray path = requestLine.at(1);
    const QByteArray authorization = headerValue(headers, "authorization");
    const QByteArray expected = "Bearer " + m_token;
    if (authorization != expected) {
        reject(socket, 401, QStringLiteral("unauthorized"));
        return;
    }

    if (method == "GET" && path == "/v1/health") {
        QJsonObject reply;
        reply.insert(QStringLiteral("ok"), true);
        reply.insert(QStringLiteral("version"), QCoreApplication::applicationVersion());
        respond(socket, reply);
        return;
    }
    if (method != "POST" || path != "/v1/message") {
        reject(socket, 404, QStringLiteral("not found"));
        return;
    }

    const QByteArray body = buffer.mid(split + 4, contentLength);
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(body, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        reject(socket, 400, QStringLiteral("invalid JSON"));
        return;
    }
    m_buffers[socket].clear();

    QJsonObject message = document.object();
    if (!m_handler) {
        reject(socket, 503, QStringLiteral("app is not ready"));
        return;
    }
    QPointer<QTcpSocket> guarded(socket);
    m_handler(message, [this, guarded](const QJsonObject &reply) {
        if (!guarded)
            return;
        QJsonObject body = reply;
        if (!body.contains(QStringLiteral("ok")))
            body.insert(QStringLiteral("ok"), true);
        respond(guarded, body);
    });
}

void IpcServer::respond(QTcpSocket *socket, const QJsonObject &body, int status) {
    if (!socket)
        return;
    const QByteArray json = QJsonDocument(body).toJson(QJsonDocument::Compact);
    const QByteArray reason = status == 200 ? "OK" : status == 401 ? "Unauthorized"
                              : status == 404 ? "Not Found" : status == 413 ? "Payload Too Large"
                              : status == 405 ? "Method Not Allowed" : "Bad Request";
    QByteArray response = "HTTP/1.1 " + QByteArray::number(status) + ' ' + reason + "\r\n";
    response += "Content-Type: application/json\r\n";
    response += "Content-Length: " + QByteArray::number(json.size()) + "\r\n";
    response += "Connection: close\r\n\r\n";
    response += json;
    socket->write(response);
    socket->flush();
    socket->disconnectFromHost();
    socket->deleteLater();
    m_buffers.remove(socket);
}

void IpcServer::reject(QTcpSocket *socket, int status, const QString &message) {
    QJsonObject body;
    body.insert(QStringLiteral("ok"), false);
    QJsonObject error;
    error.insert(QStringLiteral("code"), message);
    error.insert(QStringLiteral("message"), message);
    body.insert(QStringLiteral("error"), error);
    respond(socket, body, status);
}
