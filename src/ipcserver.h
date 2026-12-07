#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>

#include <functional>

// A loopback HTTP server for the browser's native messaging host. It binds
// 127.0.0.1 only, requires a per-install bearer token, and writes the port and
// token to ipc.json where the host finds them.
class IpcServer : public QObject {
    Q_OBJECT

public:
    using Reply = std::function<void(const QJsonObject &)>;
    using Handler = std::function<void(const QJsonObject &, Reply)>;

    explicit IpcServer(QObject *parent = nullptr);

    void setHandler(Handler handler) { m_handler = std::move(handler); }
    bool start();
    void stop();
    QString token() const { return m_token; }
    quint16 port() const { return m_port; }
    static QString ipcFilePath();
    static QString dataDirectory();

private:
    void accept();
    void read(QTcpSocket *socket);
    void respond(QTcpSocket *socket, const QJsonObject &body, int status = 200);
    void reject(QTcpSocket *socket, int status, const QString &message);

    QTcpServer m_server;
    QHash<QTcpSocket *, QByteArray> m_buffers;
    QByteArray m_token;
    quint16 m_port = 0;
    Handler m_handler;
};
