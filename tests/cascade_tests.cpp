#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QDBusMetaType>
#include <QSqlDatabase>
#include <QtMath>
#include <QSqlQuery>
#include <QSqlError>
#include <QUrl>
#include <QTcpServer>
#include <QTcpSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTime>
#include <QtTest>

#include "backend.h"
#include "iconprovider.h"
#include "clivalidation.h"
#include "extractor.h"
#include "metalink.h"
#include "theme.h"
#include "torrentengine.h"
#include "translator.h"
#include <QCryptographicHash>

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class RangeServer : public QTcpServer {
    Q_OBJECT
public:
    enum Mode { Ranges, RejectRangeFallback, Always400 };

    explicit RangeServer(Mode mode = Ranges, QObject *parent = nullptr) : QTcpServer(parent), m_mode(mode) {
        m_payload.resize(mode == Ranges ? 2 * 1024 * 1024 : 128 * 1024);
        for (int i = 0; i < m_payload.size(); ++i)
            m_payload[i] = static_cast<char>((i * 31 + 7) & 0xff);
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
                    QByteArray &buffer = m_buffers[socket];
                    buffer += socket->readAll();
                    if (!buffer.contains("\r\n\r\n"))
                        return;
                    const QList<QByteArray> lines = buffer.left(buffer.indexOf("\r\n\r\n")).split('\n');
                    bool hasRange = false;
                    qint64 from = 0;
                    qint64 to = m_payload.size() - 1;
                    for (const QByteArray &line : lines) {
                        if (line.toLower().startsWith("range: bytes=")) {
                            hasRange = true;
                            const QByteArray range = line.mid(13).trimmed();
                            const QByteArray first = range.split('-').value(0);
                            const QByteArray last = range.split('-').value(1);
                            from = first.toLongLong();
                            if (!last.isEmpty())
                                to = last.toLongLong();
                            else
                                to = m_payload.size() - 1;
                            if (from < 0 || from >= m_payload.size())
                                from = 0;
                            if (to >= m_payload.size())
                                to = m_payload.size() - 1;
                        }
                    }
                    QByteArray response;
                    if (m_mode == Always400) {
                        const QByteArray body = "Bad Request from upstream server";
                        response = "HTTP/1.1 400 Bad Request\r\nContent-Type: text/plain\r\nContent-Length: "
                                   + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
                    } else if (m_mode == RejectRangeFallback && hasRange) {
                        response = "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                    } else if (m_mode == RejectRangeFallback) {
                        response = "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: "
                                   + QByteArray::number(m_payload.size()) + "\r\nConnection: close\r\n\r\n" + m_payload;
                    } else {
                        const QByteArray body = m_payload.mid(from, to - from + 1);
                        response = "HTTP/1.1 206 Partial Content\r\n";
                        response += "Content-Type: application/octet-stream\r\n";
                        response += "Accept-Ranges: bytes\r\n";
                        response += "Content-Range: bytes " + QByteArray::number(from) + "-"
                                    + QByteArray::number(to) + "/" + QByteArray::number(m_payload.size()) + "\r\n";
                        response += "ETag: \"cascade-test\"\r\n";
                        response += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
                        response += "Connection: close\r\n\r\n";
                        response += body;
                    }
                    socket->write(response);
                    socket->flush();
                    socket->disconnectFromHost();
                    m_buffers.remove(socket);
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }

    QByteArray payload() const { return m_payload; }

private:
    Mode m_mode;
    QByteArray m_payload;
    QHash<QTcpSocket *, QByteArray> m_buffers;
};


#ifdef CASCADE_HAVE_LIBTORRENT
#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/bencode.hpp>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/entry.hpp>
#include <libtorrent/file_storage.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/torrent_flags.hpp>
#include <libtorrent/torrent_info.hpp>

namespace {

struct TorrentFixture {
    QString seedDir;
    QString torrentPath;
    QString infoHash;
    QString hashV1;
    QString hashV2;
    QString magnet;
    QString magnetV2;
};

QString v1Hex(const lt::info_hash_t &hashes) {
    return QString::fromLatin1(QByteArray(hashes.v1.data(), 20).toHex());
}

TorrentFixture makeTorrentFixture(const QString &workDir, const QString &rootName,
                                  const QList<QPair<QString, QByteArray>> &files,
                                  const QString &announceUrl) {
    TorrentFixture fixture;
    fixture.seedDir = workDir + QStringLiteral("/seed");
    QDir().mkpath(fixture.seedDir);
    lt::file_storage storage;
    for (const auto &file : files) {
        const QString full = fixture.seedDir + QLatin1Char('/') + file.first;
        QDir().mkpath(QFileInfo(full).absolutePath());
        QFile out(full);
        if (!out.open(QIODevice::WriteOnly))
            continue;
        out.write(file.second);
        out.close();
        storage.add_file(file.first.toStdString(), static_cast<std::int64_t>(file.second.size()));
    }
    lt::create_torrent creator(storage, 16 * 1024);
    creator.add_tracker(announceUrl.toStdString());
    lt::set_piece_hashes(creator, fixture.seedDir.toStdString());
    const auto bytes = lt::bencode(creator.generate());
    fixture.torrentPath = workDir + QLatin1Char('/') + rootName + QStringLiteral(".torrent");
    QFile torrentFile(fixture.torrentPath);
    if (torrentFile.open(QIODevice::WriteOnly)) {
        torrentFile.write(bytes.data(), static_cast<qint64>(bytes.size()));
        torrentFile.close();
    }
    lt::torrent_info info(fixture.torrentPath.toStdString());
    fixture.hashV1 = v1Hex(info.info_hashes());
    fixture.hashV2 = info.info_hashes().has_v2()
                         ? QString::fromLatin1(QByteArray(info.info_hashes().v2.data(), 32).toHex())
                         : QString();
    fixture.infoHash = fixture.hashV1;
    fixture.magnet = QStringLiteral("magnet:?xt=urn:btih:%1&dn=%2&tr=%3")
                         .arg(fixture.infoHash, QString::fromLatin1(QUrl::toPercentEncoding(rootName)),
                              QString::fromLatin1(QUrl::toPercentEncoding(announceUrl)));
    if (!fixture.hashV2.isEmpty()) {
        fixture.magnetV2 = QStringLiteral("magnet:?xt=urn:btmh:1220%1&dn=%2&tr=%3")
                               .arg(fixture.hashV2,
                                    QString::fromLatin1(QUrl::toPercentEncoding(rootName)),
                                    QString::fromLatin1(QUrl::toPercentEncoding(announceUrl)));
    }
    return fixture;
}

std::unique_ptr<lt::session> startTorrentSeeder(const QString &torrentPath, const QString &seedDir,
                                                 quint16 *portOut) {
    lt::settings_pack pack;
    pack.set_bool(lt::settings_pack::enable_dht, false);
    pack.set_bool(lt::settings_pack::enable_lsd, false);
    pack.set_bool(lt::settings_pack::enable_upnp, false);
    pack.set_bool(lt::settings_pack::enable_natpmp, false);
    QTcpServer probe;
    if (!probe.listen(QHostAddress::LocalHost))
        return nullptr;
    const quint16 chosenPort = probe.serverPort();
    probe.close();
    pack.set_str(lt::settings_pack::listen_interfaces,
                 std::string("127.0.0.1:") + std::to_string(chosenPort));
    auto session = std::make_unique<lt::session>(pack);
    lt::add_torrent_params atp;
    atp.ti = std::make_shared<lt::torrent_info>(torrentPath.toStdString());
    atp.save_path = seedDir.toStdString();
    atp.flags |= lt::torrent_flags::seed_mode;
    atp.flags |= lt::torrent_flags::disable_dht;
    atp.flags |= lt::torrent_flags::disable_lsd;
    atp.flags |= lt::torrent_flags::disable_pex;
    atp.flags &= ~lt::torrent_flags::paused;
    atp.flags &= ~lt::torrent_flags::auto_managed;
    session->add_torrent(atp);
    if (portOut)
        *portOut = chosenPort;
    return session;
}

std::shared_ptr<quint16> startLocalTracker(QTcpServer *server) {
    if (!server->listen(QHostAddress::LocalHost))
        return nullptr;
    auto port = std::make_shared<quint16>(0);
    QObject::connect(server, &QTcpServer::newConnection, server, [server, port] {
        while (QTcpSocket *socket = server->nextPendingConnection()) {
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, port] {
                const QByteArray req = socket->readAll();
                const int portIdx = req.indexOf("&port=");
                const int portEnd = portIdx >= 0 ? req.indexOf('&', portIdx + 1) : -1;
                const int requestPort = portIdx >= 0 && portEnd > 0
                                            ? req.mid(portIdx + 6, portEnd - portIdx - 6).toInt()
                                            : -1;
                const bool requesterIsSeed = requestPort == static_cast<int>(*port);
                const quint16 peerPort = *port;
                QByteArray body;
                if (requesterIsSeed) {
                    body = "d8:intervali60e5:peers0:e";
                } else {
                    body = "d8:intervali60e5:peers6:";
                    body.append(static_cast<char>(127));
                    body.append(static_cast<char>(0));
                    body.append(static_cast<char>(0));
                    body.append(static_cast<char>(1));
                    body.append(static_cast<char>((peerPort >> 8) & 0xff));
                    body.append(static_cast<char>(peerPort & 0xff));
                    body.append('e');
                }
                const QByteArray response = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: "
                                            + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
                socket->write(response);
                socket->flush();
                socket->disconnectFromHost();
            });
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        }
    });
    return port;
}

QByteArray makeRawTorrent(const QString &rootName, const QStringList &pathParts, int length) {
    lt::entry torrent;
    torrent.dict()["announce"] = "http://127.0.0.1:9/announce";
    lt::entry info;
    info.dict()["name"] = rootName.toStdString();
    info.dict()["piece length"] = 16384;
    info.dict()["pieces"] = std::string(20, '\0');
    lt::entry file;
    file.dict()["length"] = length;
    lt::entry pathList;
    for (const QString &part : pathParts)
        pathList.list().push_back(part.toStdString());
    file.dict()["path"] = pathList;
    lt::entry filesList;
    filesList.list().push_back(file);
    info.dict()["files"] = filesList;
    torrent.dict()["info"] = info;
    const auto bytes = lt::bencode(torrent);
    return QByteArray(bytes.data(), static_cast<int>(bytes.size()));
}

QByteArray makeManyFilesTorrent(int fileCount) {
    lt::entry torrent;
    torrent.dict()["announce"] = "http://127.0.0.1:9/announce";
    lt::entry info;
    info.dict()["name"] = "many";
    info.dict()["piece length"] = 1024 * 1024;
    info.dict()["pieces"] = std::string(20, '\0');
    lt::entry filesList;
    for (int i = 0; i < fileCount; ++i) {
        lt::entry file;
        file.dict()["length"] = 1;
        lt::entry pathList;
        pathList.list().push_back(std::string("many"));
        pathList.list().push_back("f" + std::to_string(i));
        file.dict()["path"] = pathList;
        filesList.list().push_back(file);
    }
    info.dict()["files"] = filesList;
    torrent.dict()["info"] = info;
    const auto bytes = lt::bencode(torrent);
    return QByteArray(bytes.data(), static_cast<int>(bytes.size()));
}

} // namespace
#endif


QJsonObject askBackendIpc(const QJsonObject &payload) {
    QByteArray ipcBytes;
    for (int attempt = 0; attempt < 60 && ipcBytes.isEmpty(); ++attempt) {
        QFile ipc(IpcServer::ipcFilePath());
        if (ipc.open(QIODevice::ReadOnly))
            ipcBytes = ipc.readAll();
        if (ipcBytes.isEmpty())
            QTest::qWait(50);
    }
    const QJsonObject info = QJsonDocument::fromJson(ipcBytes).object();
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(info.value("port").toInt()));
    if (!socket.waitForConnected(2000))
        return {};
    const QByteArray body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    QByteArray request = "POST /v1/message HTTP/1.1\r\nHost: 127.0.0.1\r\n";
    request += "Authorization: Bearer " + info.value("token").toString().toUtf8() + "\r\n";
    request += "Content-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n";
    request += body;
    socket.write(request);
    socket.flush();
    QElapsedTimer timer;
    timer.start();
    QByteArray response;
    while (timer.elapsed() < 3000) {
        QCoreApplication::processEvents();
        if (socket.waitForReadyRead(50))
            response += socket.readAll();
        if (response.contains("\r\n\r\n")) {
            const int split = response.indexOf("\r\n\r\n");
            const QByteArray headers = response.left(split);
            const int contentLengthIdx = headers.toLower().indexOf("content-length:");
            int length = 0;
            if (contentLengthIdx >= 0) {
                const QByteArray line = headers.mid(contentLengthIdx).split('\r').value(0);
                length = line.mid(line.indexOf(':') + 1).trimmed().toInt();
            }
            if (length == 0 || response.size() >= split + 4 + length)
                return QJsonDocument::fromJson(response.mid(split + 4)).object();
        }
    }
    return {};
}

class CascadeTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QQuickStyle::setStyle("Material");
        // Local test servers bind 127.0.0.1 and must not route through an ambient HTTP proxy.
        qputenv("NO_PROXY", "127.0.0.1,localhost");
        qputenv("no_proxy", "127.0.0.1,localhost");
    }

    void themeModeSwitchesToCascadeMidnight() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.mode(), QString("omarchy"));
        theme.setMode("cascade");
        QCOMPARE(theme.mode(), QString("cascade"));
        QCOMPARE(theme.accent(), QColor("#C8323C"));
        QCOMPARE(theme.accentSecondary(), QColor("#D46238"));
        QCOMPARE(theme.background(), QColor("#070707"));
        QCOMPARE(theme.accentForeground(), QColor("#FFFFFF"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 5);
        QCOMPARE(theme.controlRadius(), 6);
        QCOMPARE(theme.panelRadius(), 10);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
        QCOMPARE(theme.controlRadius(), 6);
        QCOMPARE(theme.panelRadius(), 10);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void backendAddsAndFilters() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        Backend backend;
        QCOMPARE(backend.totalCount(), 0);
        QVERIFY(backend.addDownload({{QStringLiteral("url"), QStringLiteral("not a link")}}).isEmpty());

        const QString id = backend.addDownload({{QStringLiteral("url"), QStringLiteral("http://127.0.0.1:1/file.zip")},
                                                {QStringLiteral("saveDir"), data.path()}});
        QVERIFY(!id.isEmpty());
        QCOMPARE(backend.totalCount(), 1);
        QCOMPARE(backend.rowForDownload(id), 0);
        backend.setFilter("completed");
        QCOMPARE(backend.rowCount(), 0);
        backend.setFilter("all");
        QCOMPARE(backend.rowCount(), 1);
        backend.removeDownload(id, false);
        QCOMPARE(backend.totalCount(), 0);
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void engineDownloadsAllRanges() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        RangeServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));

        Backend backend;
        const QString url = QStringLiteral("http://127.0.0.1:%1/file.bin").arg(server.serverPort());
        const QString id = backend.addDownload({{QStringLiteral("url"), url},
                                                {QStringLiteral("saveDir"), data.path()},
                                                {QStringLiteral("fileName"), QStringLiteral("file.bin")},
                                                {QStringLiteral("connections"), 4},
                                                {QStringLiteral("size"), server.payload().size()}});
        QVERIFY(!id.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(backend.data(backend.index(0), Backend::StatusRole).toString(),
                                  QStringLiteral("completed"), 8000);
        QFile file(data.path() + "/file.bin");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.size(), qint64(server.payload().size()));
        QCOMPARE(file.readAll(), server.payload());
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void engineResumesFromSegments() {
        QTemporaryDir dir;
        RangeServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const QByteArray payload = server.payload();

        DownloadEngine engine;
        QThread thread;
        engine.moveToThread(&thread);
        auto stopEngine = qScopeGuard([&] {
            if (thread.isRunning()) {
                QMetaObject::invokeMethod(&engine, &DownloadEngine::shutdown, Qt::BlockingQueuedConnection);
                thread.quit();
                thread.wait(3000);
            }
        });
        QSignalSpy completed(&engine, &DownloadEngine::completed);
        QSignalSpy failed(&engine, &DownloadEngine::failed);
        thread.start();

        const QString part = dir.path() + "/resume.bin.cascadepart";
        {
            QFile file(part);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QVERIFY(file.write(payload.left(payload.size() / 2)) == payload.size() / 2);
        }

        DownloadSpec spec;
        spec.id = "resume-test";
        spec.url = QStringLiteral("http://127.0.0.1:%1/file.bin").arg(server.serverPort());
        spec.saveDir = dir.path();
        spec.fileName = "resume.bin";
        spec.partPath = part;
        spec.size = payload.size();
        spec.connections = 4;
        spec.etag = "\"cascade-test\"";
        QJsonObject segment;
        segment.insert("s", 0);
        segment.insert("p", payload.size() / 2);
        segment.insert("e", payload.size());
        segment.insert("d", false);
        spec.segments = QJsonArray{segment};

        QMetaObject::invokeMethod(&engine, [&engine, spec] { engine.enqueue(spec); }, Qt::QueuedConnection);
        QTRY_VERIFY_WITH_TIMEOUT(completed.count() > 0 || failed.count() > 0, 10000);
        QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().at(1).toString()));

        QFile file(dir.path() + "/resume.bin");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.size(), qint64(payload.size()));
        QCOMPARE(file.readAll(), payload);
    }

    void engineHonorsGlobalSpeedLimit() {
        QTemporaryDir dir;
        RangeServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const QByteArray payload = server.payload();

        DownloadEngine engine;
        QThread thread;
        engine.moveToThread(&thread);
        auto stopEngine = qScopeGuard([&] {
            if (thread.isRunning()) {
                QMetaObject::invokeMethod(&engine, &DownloadEngine::shutdown, Qt::BlockingQueuedConnection);
                thread.quit();
                thread.wait(3000);
            }
        });
        QSignalSpy completed(&engine, &DownloadEngine::completed);
        QSignalSpy failed(&engine, &DownloadEngine::failed);
        QSignalSpy progress(&engine, &DownloadEngine::progress);
        thread.start();

        DownloadSpec spec;
        spec.id = "limit-test";
        spec.url = QStringLiteral("http://127.0.0.1:%1/file.bin").arg(server.serverPort());
        spec.saveDir = dir.path();
        spec.fileName = "limited.bin";
        spec.size = payload.size();
        spec.connections = 4;

        const qint64 limit = 1024 * 1024;
        QMetaObject::invokeMethod(&engine, [&engine, limit] { engine.setGlobalSpeedLimit(limit); },
                                  Qt::QueuedConnection);
        QElapsedTimer elapsed;
        elapsed.start();
        QMetaObject::invokeMethod(&engine, [&engine, spec] { engine.enqueue(spec); }, Qt::QueuedConnection);
        QTRY_VERIFY_WITH_TIMEOUT(completed.count() > 0 || failed.count() > 0, 15000);
        QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().at(1).toString()));

        // 2 MiB at 1 MiB/s has to take about two seconds. A bursty limiter had
        // finished this in a fraction of the time and then gone quiet.
        QVERIFY2(elapsed.elapsed() >= 1400, qPrintable(QStringLiteral("finished in %1 ms").arg(elapsed.elapsed())));
        double peak = 0;
        for (const QList<QVariant> &signal : progress)
            peak = qMax(peak, signal.at(3).toDouble());
        QVERIFY2(peak <= limit * 1.25, qPrintable(QStringLiteral("peak %1 B/s").arg(peak)));

        QFile file(dir.path() + "/limited.bin");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), payload);
    }

    void engineRejectsHttp4xxErrors() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        RangeServer server(RangeServer::Always400);
        QVERIFY(server.listen(QHostAddress::LocalHost));

        Backend backend;
        const QString url = QStringLiteral("http://127.0.0.1:%1/bad.bin").arg(server.serverPort());
        const QString id = backend.addDownload({{QStringLiteral("url"), url},
                                                {QStringLiteral("saveDir"), data.path()},
                                                {QStringLiteral("fileName"), QStringLiteral("bad.bin")}});
        QVERIFY(!id.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(backend.data(backend.index(0), Backend::StatusRole).toString(),
                                  QStringLiteral("failed"), 6000);
        QVERIFY(!QFileInfo::exists(data.path() + "/bad.bin"));
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void engineFallsBackWhenRangeRejected() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        RangeServer server(RangeServer::RejectRangeFallback);
        QVERIFY(server.listen(QHostAddress::LocalHost));

        Backend backend;
        const QString url = QStringLiteral("http://127.0.0.1:%1/norange.bin").arg(server.serverPort());
        const QString id = backend.addDownload({{QStringLiteral("url"), url},
                                                {QStringLiteral("saveDir"), data.path()},
                                                {QStringLiteral("fileName"), QStringLiteral("norange.bin")},
                                                {QStringLiteral("connections"), 4}});
        QVERIFY(!id.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(backend.data(backend.index(0), Backend::StatusRole).toString(),
                                  QStringLiteral("completed"), 8000);
        QFile file(data.path() + "/norange.bin");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), server.payload());
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void engineDownloadsVideoViaYtDlpAndReportsProgress() {
        if (QStandardPaths::findExecutable(QStringLiteral("yt-dlp")).isEmpty())
            QSKIP("yt-dlp not installed");
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        RangeServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));

        Backend backend;
        backend.setSetting(QStringLiteral("embedMetadata"), false);
        const QString url = QStringLiteral("http://127.0.0.1:%1/sample.mp4").arg(server.serverPort());
        const QString id = backend.addVideoDownload({{QStringLiteral("pageUrl"), url},
                                                     {QStringLiteral("saveDir"), data.path()},
                                                     {QStringLiteral("title"), QStringLiteral("Local Video")},
                                                     {QStringLiteral("formatId"), QStringLiteral("best")}});
        QVERIFY(!id.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(backend.data(backend.index(backend.rowForDownload(id)), Backend::StatusRole).toString(),
                                  QStringLiteral("completed"), 10000);
        const qint64 received = backend.data(backend.index(backend.rowForDownload(id)), Backend::ReceivedRole).toLongLong();
        QCOMPARE(received, qint64(server.payload().size()));
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void videoJsonParsesYtDlpFormatIds() {
        const QByteArray sample =
            "{"
            "\"id\":\"aqz-KE-bpKQ\","
            "\"title\":\"Sample Video\","
            "\"duration\":185,"
            "\"formats\":["
            "{\"format_id\":\"137\",\"vcodec\":\"avc1\",\"acodec\":\"none\",\"ext\":\"mp4\",\"height\":1080,\"fps\":60,\"tbr\":4200,\"filesize\":52428800},"
            "{\"format_id\":\"136\",\"vcodec\":\"avc1\",\"acodec\":\"none\",\"ext\":\"mp4\",\"height\":720,\"fps\":30,\"tbr\":1800,\"filesize\":20971520},"
            "{\"format_id\":\"251\",\"vcodec\":\"none\",\"acodec\":\"opus\",\"ext\":\"webm\",\"abr\":160,\"filesize\":3145728},"
            "{\"format_id\":\"sb0\",\"vcodec\":\"none\",\"acodec\":\"none\",\"ext\":\"mhtml\"}"
            "]"
            "}";
        const QJsonObject parsed = Backend::parseVideoJson(sample);
        QVERIFY(parsed.value("ok").toBool());
        QCOMPARE(parsed.value("title").toString(), QString("Sample Video"));
        // The site's video id is payload, not the transport envelope id.
        QCOMPARE(parsed.value("videoId").toString(), QString("aqz-KE-bpKQ"));
        QVERIFY(!parsed.contains("id"));
        const QJsonArray formats = parsed.value("formats").toArray();
        // Best MP4 + 1080p60 + 720p + Audio MP3 + Audio WEBM = 5 entries
        QCOMPARE(formats.size(), 5);
        QCOMPARE(formats.at(1).toObject().value("id").toString(), QString("137+bestaudio/best"));
        QCOMPARE(formats.at(2).toObject().value("id").toString(), QString("136+bestaudio/best"));
        QCOMPARE(formats.at(4).toObject().value("id").toString(), QString("251"));
    }

    void nativeHostRoundTripIgnoresProxyAndHonorsDeadline() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        Backend backend;

        const QString hostBin = QCoreApplication::applicationDirPath() + QStringLiteral("/cascade-native-host");
        QVERIFY(QFileInfo::exists(hostBin));

        QProcess host;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("CASCADE_DATA_DIR"), data.path());
        // Deliberately point HTTP_PROXY at a dead port to prove nativehost bypasses proxies.
        env.insert(QStringLiteral("http_proxy"), QStringLiteral("http://127.0.0.1:1"));
        env.insert(QStringLiteral("HTTP_PROXY"), QStringLiteral("http://127.0.0.1:1"));
        host.setProcessEnvironment(env);
        host.start(hostBin);
        QVERIFY(host.waitForStarted(3000));

        auto sendAndRead = [&](const QByteArray &json) -> QJsonObject {
            const quint32 len = static_cast<quint32>(json.size());
            char hdr[4] = {char(len & 0xff), char((len >> 8) & 0xff),
                           char((len >> 16) & 0xff), char((len >> 24) & 0xff)};
            host.write(hdr, 4);
            host.write(json);
            QByteArray out;
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < 4000) {
                QCoreApplication::processEvents();
                if (host.waitForReadyRead(25))
                    out += host.readAllStandardOutput();
                if (out.size() >= 4) {
                    const quint32 rlen = static_cast<unsigned char>(out[0])
                                         | (static_cast<unsigned char>(out[1]) << 8)
                                         | (static_cast<unsigned char>(out[2]) << 16)
                                         | (static_cast<unsigned char>(out[3]) << 24);
                    if (out.size() >= static_cast<int>(4 + rlen))
                        return QJsonDocument::fromJson(out.mid(4, static_cast<int>(rlen))).object();
                }
            }
            return {};
        };

        const QJsonObject helloReply = sendAndRead(
            "{\"id\":\"h1\",\"type\":\"hello\",\"protocol\":1,\"version\":\"1.0.0\",\"browser\":\"brave\",\"userAgent\":\"test\"}");
        QCOMPARE(helloReply.value("ok").toBool(), true);
        QCOMPARE(helloReply.value("id").toString(), QString("h1"));
        QCOMPARE(backend.browserName(), QString("brave"));

        // An expired deadline must be declined cleanly with accepted: false.
        const QJsonObject expired = sendAndRead(
            "{\"id\":\"d1\",\"type\":\"download\",\"url\":\"https://example.com/a.zip\",\"deadline\":1000,\"incognito\":false,\"userAgent\":\"test\",\"source\":\"capture\"}");
        QCOMPARE(expired.value("ok").toBool(), true);
        QCOMPARE(expired.value("accepted").toBool(), false);

        host.closeWriteChannel();
        host.waitForFinished(2000);
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void nativeHostHandlesConcurrentRequests() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        QTcpServer fake;
        QVERIFY(fake.listen(QHostAddress::LocalHost));
        QList<QTcpSocket *> sockets;
        connect(&fake, &QTcpServer::newConnection, this, [&] {
            while (QTcpSocket *socket = fake.nextPendingConnection()) {
                sockets << socket;
                auto buffer = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, this, [socket, buffer] {
                    *buffer += socket->readAll();
                    const int split = buffer->indexOf("\r\n\r\n");
                    if (split < 0)
                        return;
                    QByteArray headers = buffer->left(split);
                    int length = 0;
                    for (const QByteArray &line : headers.split('\n')) {
                        if (line.toLower().startsWith("content-length:"))
                            length = line.mid(line.indexOf(':') + 1).trimmed().toInt();
                    }
                    if (buffer->size() < split + 4 + length)
                        return;
                    const QByteArray body = buffer->mid(split + 4, length);
                    *buffer = buffer->mid(split + 4 + length);
                    const bool slow = body.contains("\"slow\"");
                    auto reply = [socket, slow] {
                        if (!socket || socket->state() != QAbstractSocket::ConnectedState)
                            return;
                        // Payloads may carry their own "id" field (e.g. a video id); the host must
                        // still tag every reply with the request's correlation id.
                        const QByteArray json = slow ? "{\"ok\":true,\"kind\":\"slow\",\"id\":\"payload-slow\"}"
                                                     : "{\"ok\":true,\"kind\":\"fast\",\"id\":\"payload-fast\"}";
                        const QByteArray response = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                                                    + QByteArray::number(json.size())
                                                    + "\r\nConnection: close\r\n\r\n" + json;
                        socket->write(response);
                        socket->flush();
                        socket->disconnectFromHost();
                    };
                    if (slow)
                        QTimer::singleShot(700, socket, reply);
                    else
                        reply();
                });
            }
        });
        const QString ipcFile = IpcServer::ipcFilePath();
        QDir().mkpath(QFileInfo(ipcFile).absolutePath());
        const QJsonObject ipc{{QStringLiteral("port"), fake.serverPort()},
                              {QStringLiteral("token"), QStringLiteral("test-token")},
                              {QStringLiteral("pid"), QCoreApplication::applicationPid()}};
        QVERIFY(write(ipcFile, QJsonDocument(ipc).toJson(QJsonDocument::Compact)));

        const QString hostBin = QCoreApplication::applicationDirPath() + QStringLiteral("/cascade-native-host");
        QVERIFY(QFileInfo::exists(hostBin));
        QProcess host;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("CASCADE_DATA_DIR"), data.path());
        host.setProcessEnvironment(env);
        host.start(hostBin);
        QVERIFY(host.waitForStarted(3000));
        auto send = [&](const QByteArray &json) {
            const quint32 len = static_cast<quint32>(json.size());
            char hdr[4] = {char(len & 0xff), char((len >> 8) & 0xff),
                           char((len >> 16) & 0xff), char((len >> 24) & 0xff)};
            host.write(hdr, 4);
            host.write(json);
        };
        send(R"({"id":"slow1","type":"slow","noLaunch":true})");
        send(R"({"id":"fast1","type":"fast","noLaunch":true})");
        QByteArray out;
        QList<QJsonObject> replies;
        QElapsedTimer timer;
        timer.start();
        while (replies.size() < 2 && timer.elapsed() < 5000) {
            QCoreApplication::processEvents();
            if (host.waitForReadyRead(50))
                out += host.readAllStandardOutput();
            while (out.size() >= 4) {
                const quint32 rlen = static_cast<unsigned char>(out[0])
                                     | (static_cast<unsigned char>(out[1]) << 8)
                                     | (static_cast<unsigned char>(out[2]) << 16)
                                     | (static_cast<unsigned char>(out[3]) << 24);
                if (out.size() < static_cast<int>(4 + rlen))
                    break;
                replies << QJsonDocument::fromJson(out.mid(4, static_cast<int>(rlen))).object();
                out.remove(0, static_cast<int>(4 + rlen));
            }
        }
        QCOMPARE(replies.size(), 2);
        QCOMPARE(replies.first().value("id").toString(), QStringLiteral("fast1"));
        QCOMPARE(replies.first().value("kind").toString(), QStringLiteral("fast"));
        QCOMPARE(replies.last().value("id").toString(), QStringLiteral("slow1"));
        host.closeWriteChannel();
        host.waitForFinished(2000);
        qDeleteAll(sockets);
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void browserHelloAnswersCaptureSettings() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        Backend backend;

        QByteArray ipcBytes;
        for (int attempt = 0; attempt < 60 && ipcBytes.isEmpty(); ++attempt) {
            QFile ipc(IpcServer::ipcFilePath());
            if (ipc.open(QIODevice::ReadOnly))
                ipcBytes = ipc.readAll();
            if (ipcBytes.isEmpty())
                QTest::qWait(50);
        }
        QVERIFY(!ipcBytes.isEmpty());
        const QJsonObject info = QJsonDocument::fromJson(ipcBytes).object();
        QVERIFY(info.value("port").toInt() > 0);
        QVERIFY(!info.value("token").toString().isEmpty());

        QTcpSocket socket;
        socket.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(info.value("port").toInt()));
        QVERIFY(socket.waitForConnected(2000));
        const QByteArray body = R"({"id":"t1","type":"hello","protocol":1,"version":"1.0.0","browser":"chrome","userAgent":"test"})";
        QByteArray request = "POST /v1/message HTTP/1.1\r\nHost: 127.0.0.1\r\n";
        request += "Authorization: Bearer " + info.value("token").toString().toUtf8() + "\r\n";
        request += "Content-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n";
        request += body;
        socket.write(request);
        socket.flush();
        QTRY_VERIFY_WITH_TIMEOUT(socket.bytesAvailable() > 0, 4000);
        QByteArray response = socket.readAll();
        while (socket.waitForReadyRead(150))
            response += socket.readAll();
        QVERIFY(response.contains("\r\n\r\n"));
        const int split = response.indexOf("\r\n\r\n");
        const QJsonObject reply = QJsonDocument::fromJson(response.mid(split + 4)).object();
        QCOMPARE(reply.value("ok").toBool(), true);
        QCOMPARE(reply.value("app").toObject().value("name").toString(), QString("Cascade"));
        QVERIFY(reply.value("settings").toObject().value("captureEnabled").toBool());
        QVERIFY(backend.browserConnected());

        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void engineHonorsDuplicateActionAndCategoryFolders() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        RangeServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));

        Backend backend;
        backend.setSetting(QStringLiteral("downloadDir"), data.path());
        backend.setSetting(QStringLiteral("organizeByCategory"), true);
        backend.setSetting(QStringLiteral("duplicateAction"), QStringLiteral("overwrite"));

        // Pre-populate an existing file inside Archives/ to verify overwrite + category subfolder.
        const QString archiveDir = data.path() + "/Archives";
        QVERIFY(QDir().mkpath(archiveDir));
        const QString targetPath = archiveDir + "/pkg.zip";
        QVERIFY(write(targetPath, "stale"));

        const QString url = QStringLiteral("http://127.0.0.1:%1/pkg.zip").arg(server.serverPort());
        const QString id = backend.addDownload({{QStringLiteral("url"), url},
                                                {QStringLiteral("saveDir"), data.path()},
                                                {QStringLiteral("fileName"), QStringLiteral("pkg.zip")},
                                                {QStringLiteral("connections"), 2}});
        QVERIFY(!id.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(backend.data(backend.index(backend.rowForDownload(id)), Backend::StatusRole).toString(),
                                  QStringLiteral("completed"), 8000);
        QFile overwritten(targetPath);
        QVERIFY(overwritten.open(QIODevice::ReadOnly));
        QCOMPARE(overwritten.size(), qint64(server.payload().size()));
        overwritten.close();

        // Now test skip mode: existing file stays intact and download reports file exists.
        backend.setSetting(QStringLiteral("duplicateAction"), QStringLiteral("skip"));
        const QString skipTarget = archiveDir + "/keep.zip";
        QVERIFY(write(skipTarget, "original-bytes"));
        const QString skipId = backend.addDownload({{QStringLiteral("url"), url},
                                                    {QStringLiteral("saveDir"), data.path()},
                                                    {QStringLiteral("fileName"), QStringLiteral("keep.zip")}});
        QVERIFY(!skipId.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(backend.data(backend.index(backend.rowForDownload(skipId)), Backend::StatusRole).toString(),
                                  QStringLiteral("failed"), 5000);
        QFile kept(skipTarget);
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QCOMPARE(kept.readAll(), QByteArray("original-bytes"));

        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void linkResolverParsesProvidersAndMediaFire() {
        // Provider detection
        QCOMPARE(LinkResolver::providerName("https://www.mediafire.com/folder/rw4h9lzh3ocvx/RJ01026177"),
                 QString("MediaFire"));
        QCOMPARE(LinkResolver::extractMediaFireFolderKey("https://www.mediafire.com/folder/rw4h9lzh3ocvx/RJ01026177"),
                 QString("rw4h9lzh3ocvx"));
        QCOMPARE(LinkResolver::providerName("https://pixeldrain.com/l/AbCd1234"), QString("Pixeldrain"));
        QCOMPARE(LinkResolver::providerName("https://gofile.io/d/XyZ987"), QString("Gofile"));
        QCOMPARE(LinkResolver::providerName("https://github.com/Darkiu1337/Cascade-dzk/releases"),
                 QString("GitHub"));
        QCOMPARE(LinkResolver::providerName("https://archive.org/details/sample-pack"), QString("Archive.org"));
        QCOMPARE(LinkResolver::providerName("https://huggingface.co/datasets/org/repo/tree/main"),
                 QString("Hugging Face"));
        QVERIFY(!LinkResolver::isSupportedFolderUrl("https://example.com/file.zip"));

        // MediaFire folder JSON parser
        const QJsonObject mfFiles = QJsonDocument::fromJson(
            "{\"response\":{\"folder_content\":{\"more_chunks\":\"yes\",\"files\":["
            "{\"quickkey\":\"abc123\",\"filename\":\"part1.rar\",\"size\":\"2147483648\","
            "\"links\":{\"normal_download\":\"https://www.mediafire.com/file/abc123/part1.rar/file\"}}"
            "]}}}").object();
        bool more = false;
        const auto parsedMf = LinkResolver::parseMediaFireFilesJson(mfFiles, "Disc1", &more);
        QVERIFY(more);
        QCOMPARE(parsedMf.size(), 1);
        QCOMPARE(parsedMf.first().fileName, QString("part1.rar"));
        QCOMPARE(parsedMf.first().size, qint64(2147483648));
        QCOMPARE(parsedMf.first().subFolder, QString("Disc1"));

        // MediaFire file page parser (data-scrambled-url + Cloudflare challenge detection)
        const QByteArray scrambled = QByteArray("https://download1234.mediafire.com/tok/part1.rar").toBase64();
        const auto okPage = LinkResolver::parseMediaFireFilePage(
            "<a id=\"downloadButton\" data-scrambled-url=\"" + scrambled + "\">Download</a>", 200, false);
        QVERIFY(okPage.ok);
        QCOMPARE(okPage.directUrl, QString("https://download1234.mediafire.com/tok/part1.rar"));

        const auto cfPage = LinkResolver::parseMediaFireFilePage("<html>Just a moment...</html>", 403, true);
        QVERIFY(!cfPage.ok);
        QVERIFY(cfPage.challengeRequired);

        // Pixeldrain list parser
        const QJsonObject pdList = QJsonDocument::fromJson(
            "{\"title\":\"Album\",\"files\":[{\"id\":\"p1\",\"name\":\"track.flac\",\"size\":12345}]}").object();
        QString pdPkg;
        const auto pdItems = LinkResolver::parsePixeldrainListJson(pdList, &pdPkg);
        QCOMPARE(pdPkg, QString("Album"));
        QCOMPARE(pdItems.size(), 1);
        QCOMPARE(pdItems.first().url, QString("https://pixeldrain.com/api/file/p1?download"));

        // Gofile parser
        const QJsonObject gf = QJsonDocument::fromJson(
            "{\"data\":{\"name\":\"Pack\",\"children\":{\"c1\":{\"type\":\"file\",\"name\":\"a.7z\",\"size\":999,\"link\":\"https://store1.gofile.io/download/a.7z\"}}}}").object();
        QString gfPkg;
        const auto gfItems = LinkResolver::parseGofileContentJson(gf, "tok123", "", &gfPkg);
        QCOMPARE(gfPkg, QString("Pack"));
        QCOMPARE(gfItems.size(), 1);
        QCOMPARE(gfItems.first().cookies, QString("accountToken=tok123"));

        // GitHub release parser
        const QJsonDocument gh = QJsonDocument::fromJson(
            "[{\"tag_name\":\"v1.0\",\"assets\":[{\"name\":\"app.AppImage\",\"size\":5000,\"browser_download_url\":\"https://github.com/a/b/releases/download/v1.0/app.AppImage\"}]}]");
        QString ghTag;
        const auto ghItems = LinkResolver::parseGitHubReleasesJson(gh, &ghTag);
        QCOMPARE(ghTag, QString("v1.0"));
        QCOMPARE(ghItems.size(), 1);

        // Archive.org metadata parser
        const QJsonObject ao = QJsonDocument::fromJson(
            "{\"metadata\":{\"title\":\"Old Pack\"},\"files\":["
            "{\"name\":\"sub/file.zip\",\"size\":\"4096\",\"source\":\"original\"},"
            "{\"name\":\"id_meta.xml\",\"size\":\"100\",\"source\":\"metadata\"}]}").object();
        QString aoPkg;
        const auto aoItems = LinkResolver::parseArchiveOrgMetadataJson(ao, "old-pack", &aoPkg);
        QCOMPARE(aoPkg, QString("Old Pack"));
        QCOMPARE(aoItems.size(), 1);
        QCOMPARE(aoItems.first().subFolder, QString("sub"));

        // X / Twitter photo links must NOT be treated as yt-dlp video pages,
        // and must resolve cleanly via FxTwitter JSON.
        QString twUser, twId;
        int twPhoto = 0;
        const QString xPhotoUrl = QStringLiteral("https://x.com/arhansinghal/status/2129737967459872865/photo/1");
        QVERIFY(LinkResolver::extractTwitterStatus(xPhotoUrl, &twUser, &twId, &twPhoto));
        QCOMPARE(twUser, QString("arhansinghal"));
        QCOMPARE(twId, QString("2129737967459872865"));
        QCOMPARE(twPhoto, 1);
        QCOMPARE(LinkResolver::providerName(xPhotoUrl), QString("X / Twitter"));
        QVERIFY(LinkResolver::isResolvableFileUrl(xPhotoUrl));

        const QJsonObject fx = QJsonDocument::fromJson(
            "{\"tweet\":{\"author\":{\"screen_name\":\"arhansinghal\"},\"media\":{\"all\":["
            "{\"type\":\"photo\",\"url\":\"https://pbs.twimg.com/media/A.jpg?name=orig\"},"
            "{\"type\":\"photo\",\"url\":\"https://pbs.twimg.com/media/B.jpg?name=orig\"}"
            "]}}}").object();
        QString fxPkg;
        const auto fxItems = LinkResolver::parseFxTwitterJson(fx, twUser, twId, &fxPkg);
        QCOMPARE(fxPkg, QString("arhansinghal_2129737967459872865"));
        QCOMPARE(fxItems.size(), 2);
        QCOMPARE(fxItems.first().fileName, QString("arhansinghal_2129737967459872865_1.jpg"));
    }

    void browserPromptWindowLoadsCleanly() {
        QTemporaryDir data, config, themeDir;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        Translator translator(themeDir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(themeDir.path());
        Backend backend;

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("icon"), new IconImageProvider());
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/BrowserPromptWindow.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *prompt = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(prompt);
        QVERIFY(prompt->flags().testFlag(Qt::Dialog));
        QVERIFY(prompt->flags().testFlag(Qt::FramelessWindowHint));
        QCOMPARE(prompt->minimumWidth(), prompt->maximumWidth());
        QCOMPARE(prompt->minimumHeight(), prompt->maximumHeight());

        QVariantMap payload;
        payload.insert(QStringLiteral("url"), QStringLiteral("https://example.com/archive.tar.gz"));
        payload.insert(QStringLiteral("filename"), QStringLiteral("archive.tar.gz"));
        payload.insert(QStringLiteral("fileSize"), 42 * 1024 * 1024);
        payload.insert(QStringLiteral("mime"), QStringLiteral("application/gzip"));
        QMetaObject::invokeMethod(prompt, "openBrowser", Q_ARG(QVariant, QVariant::fromValue(payload)));
        QTRY_VERIFY(prompt->isVisible());
        QVERIFY(QTest::qWaitForWindowExposed(prompt));
        QMetaObject::invokeMethod(prompt, "dismiss");
        QTRY_VERIFY(!prompt->isVisible());

        QVariantMap torrentPayload;
        const QString magnet = QStringLiteral(
            "magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567&dn=Ubuntu.iso");
        torrentPayload.insert(QStringLiteral("kind"), QStringLiteral("torrent"));
        torrentPayload.insert(QStringLiteral("url"), magnet);
        torrentPayload.insert(QStringLiteral("magnet"), magnet);
        torrentPayload.insert(QStringLiteral("fileName"), QStringLiteral("Ubuntu.iso"));
        torrentPayload.insert(QStringLiteral("fileSize"), 4096);
        torrentPayload.insert(QStringLiteral("fileCount"), 3);
        QMetaObject::invokeMethod(prompt, "openBrowser", Q_ARG(QVariant, QVariant::fromValue(torrentPayload)));
        QTRY_VERIFY(prompt->isVisible());
        QVERIFY(QTest::qWaitForWindowExposed(prompt));
        QCOMPARE(prompt->property("isTorrent").toBool(), true);
        QMetaObject::invokeMethod(prompt, "dismiss");
        QTRY_VERIFY(!prompt->isVisible());

        QVariantMap localTorrent;
        localTorrent.insert(QStringLiteral("url"), QStringLiteral("file:///tmp/local.torrent"));
        localTorrent.insert(QStringLiteral("torrentFile"), QStringLiteral("/tmp/local.torrent"));
        localTorrent.insert(QStringLiteral("fileName"), QStringLiteral("local"));
        QMetaObject::invokeMethod(prompt, "openBrowser", Q_ARG(QVariant, QVariant::fromValue(localTorrent)));
        QTRY_VERIFY(prompt->isVisible());
        QVERIFY(QTest::qWaitForWindowExposed(prompt));
        QCOMPARE(prompt->property("isTorrent").toBool(), true);
        QMetaObject::invokeMethod(prompt, "dismiss");
        QTRY_VERIFY(!prompt->isVisible());

#ifdef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir promptWork;
        const TorrentFixture promptFixture = makeTorrentFixture(promptWork.path(), QStringLiteral("prompt.bin"),
            {{QStringLiteral("prompt.bin"), QByteArray(1024, 'P')}},
            QStringLiteral("http://127.0.0.1:9/announce"));
        const QString promptSaveDir = data.path() + QStringLiteral("/prompt-save");
        backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
        backend.pauseQueue();
        QVariantMap localTorrentPayload;
        localTorrentPayload.insert(QStringLiteral("kind"), QStringLiteral("torrent"));
        localTorrentPayload.insert(QStringLiteral("url"), QUrl::fromLocalFile(promptFixture.torrentPath).toString());
        localTorrentPayload.insert(QStringLiteral("torrentFile"), promptFixture.torrentPath);
        localTorrentPayload.insert(QStringLiteral("fileName"), QStringLiteral("prompt.bin"));
        localTorrentPayload.insert(QStringLiteral("saveDir"), promptSaveDir);
        localTorrentPayload.insert(QStringLiteral("source"), QStringLiteral("desktop"));
        QMetaObject::invokeMethod(prompt, "openBrowser", Q_ARG(QVariant, QVariant::fromValue(localTorrentPayload)));
        QTRY_VERIFY(prompt->isVisible());
        QMetaObject::invokeMethod(prompt, "submit");
        QTRY_VERIFY(!prompt->isVisible());
        QCOMPARE(backend.totalCount(), 1);
        const QString promptId = backend.idAtRow(0);
        QVERIFY(!promptId.isEmpty());
        QCOMPARE(backend.kindForDownload(promptId), QStringLiteral("torrent"));
        QCOMPARE(backend.data(backend.index(backend.rowForDownload(promptId)), Backend::SaveDirRole).toString(),
                 promptSaveDir);
        QVERIFY(backend.pendingDownload().isEmpty());
        backend.removeDownload(promptId, false);
        QTRY_VERIFY_WITH_TIMEOUT(backend.rowForDownload(promptId) < 0, 5000);
#endif

        const QVariant filters = PortalDirectoryPicker::torrentFileFilters();
        QVERIFY(filters.isValid());
        QCOMPARE(QByteArray(QDBusMetaType::typeToSignature(filters.metaType())),
                 QByteArray("a(sa(us))"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void duplicateDetectionPromptsAndResolves() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        RangeServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));

        Backend backend;
        QCOMPARE(backend.settings().value(QStringLiteral("duplicateAction")).toString(), QStringLiteral("ask"));
        QSignalSpy dupSpy(&backend, &Backend::duplicateDetected);

        const QString url = QStringLiteral("http://127.0.0.1:%1/archive.tar.gz").arg(server.serverPort());
        const QString firstId = backend.addDownload({{QStringLiteral("url"), url},
                                                     {QStringLiteral("saveDir"), data.path()},
                                                     {QStringLiteral("fileName"), QStringLiteral("archive.tar.gz")}});
        QVERIFY(!firstId.isEmpty());
        QCOMPARE(dupSpy.count(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(backend.data(backend.index(backend.rowForDownload(firstId)), Backend::StatusRole).toString(),
                                  QStringLiteral("completed"), 8000);

        // 1. Re-adding same URL/file triggers duplicateDetected with a (redownload) suggestion.
        const QString blockedId = backend.addDownload({{QStringLiteral("url"), url},
                                                       {QStringLiteral("saveDir"), data.path()},
                                                       {QStringLiteral("fileName"), QStringLiteral("archive.tar.gz")}});
        QVERIFY(blockedId.isEmpty());
        QCOMPARE(dupSpy.count(), 1);
        const QVariantMap info = dupSpy.first().at(0).toMap();
        QCOMPARE(info.value(QStringLiteral("inList")).toBool(), true);
        QCOMPARE(info.value(QStringLiteral("onDisk")).toBool(), true);
        QCOMPARE(info.value(QStringLiteral("suggestedName")).toString(), QStringLiteral("archive (redownload).tar.gz"));

        // Ignore leaves list and disk unchanged.
        QVERIFY(backend.resolveDuplicate(QStringLiteral("skip")).isEmpty());
        QCOMPARE(backend.totalCount(), 1);

        // 2. Rename downloads under the redownload filename alongside the original.
        QVERIFY(backend.addDownload({{QStringLiteral("url"), url},
                                     {QStringLiteral("saveDir"), data.path()},
                                     {QStringLiteral("fileName"), QStringLiteral("archive.tar.gz")}}).isEmpty());
        QCOMPARE(dupSpy.count(), 2);
        const QString renamedId = backend.resolveDuplicate(QStringLiteral("rename"),
                                                           QStringLiteral("archive (redownload).tar.gz"));
        QVERIFY(!renamedId.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(backend.data(backend.index(backend.rowForDownload(renamedId)), Backend::StatusRole).toString(),
                                  QStringLiteral("completed"), 8000);
        QVERIFY(QFileInfo::exists(data.path() + "/archive (redownload).tar.gz"));
        QCOMPARE(backend.totalCount(), 2);

        // 3. A file existing only on disk (not in list) also triggers the prompt,
        //    and "overwrite" deletes the old file and downloads fresh.
        const QString diskOnly = data.path() + "/diskonly.bin";
        QVERIFY(write(diskOnly, "old"));
        const QString diskUrl = QStringLiteral("http://127.0.0.1:%1/diskonly.bin").arg(server.serverPort());
        QVERIFY(backend.addDownload({{QStringLiteral("url"), diskUrl},
                                     {QStringLiteral("saveDir"), data.path()},
                                     {QStringLiteral("fileName"), QStringLiteral("diskonly.bin")}}).isEmpty());
        QCOMPARE(dupSpy.count(), 3);
        const QVariantMap diskInfo = dupSpy.last().at(0).toMap();
        QCOMPARE(diskInfo.value(QStringLiteral("inList")).toBool(), false);
        QCOMPARE(diskInfo.value(QStringLiteral("onDisk")).toBool(), true);
        QCOMPARE(diskInfo.value(QStringLiteral("suggestedName")).toString(), QStringLiteral("diskonly (redownload).bin"));

        const QString overwrittenId = backend.resolveDuplicate(QStringLiteral("overwrite"));
        QVERIFY(!overwrittenId.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(backend.data(backend.index(backend.rowForDownload(overwrittenId)), Backend::StatusRole).toString(),
                                  QStringLiteral("completed"), 8000);
        QFile refreshed(diskOnly);
        QVERIFY(refreshed.open(QIODevice::ReadOnly));
        QCOMPARE(refreshed.size(), qint64(server.payload().size()));

        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void duplicatePromptWindowLoadsCleanly() {
        QTemporaryDir data, config, themeDir;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        Translator translator(themeDir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(themeDir.path());
        Backend backend;

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("icon"), new IconImageProvider());
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/DuplicatePromptWindow.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *prompt = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(prompt);
        QVERIFY(prompt->flags().testFlag(Qt::Dialog));
        QVERIFY(prompt->flags().testFlag(Qt::FramelessWindowHint));
        QCOMPARE(prompt->minimumWidth(), prompt->maximumWidth());
        QCOMPARE(prompt->minimumHeight(), prompt->maximumHeight());

        QVariantMap info;
        info.insert(QStringLiteral("fileName"), QStringLiteral("archive.tar.gz"));
        info.insert(QStringLiteral("existingPath"), QStringLiteral("/tmp/archive.tar.gz"));
        info.insert(QStringLiteral("existingStatus"), QStringLiteral("completed"));
        info.insert(QStringLiteral("existingSize"), 1024 * 1024);
        info.insert(QStringLiteral("inList"), true);
        info.insert(QStringLiteral("onDisk"), true);
        info.insert(QStringLiteral("suggestedName"), QStringLiteral("archive (redownload).tar.gz"));
        QMetaObject::invokeMethod(prompt, "openDuplicate", Q_ARG(QVariant, QVariant::fromValue(info)));
        QTRY_VERIFY(prompt->isVisible());
        QVERIFY(QTest::qWaitForWindowExposed(prompt));
        QMetaObject::invokeMethod(prompt, "chooseIgnore");
        QTRY_VERIFY(!prompt->isVisible());

        QVariantMap torrentInfo;
        torrentInfo.insert(QStringLiteral("torrent"), true);
        torrentInfo.insert(QStringLiteral("fileName"), QStringLiteral("Cascade-1.0"));
        torrentInfo.insert(QStringLiteral("existingPath"), QStringLiteral("/tmp/Cascade-1.0"));
        torrentInfo.insert(QStringLiteral("inList"), true);
        torrentInfo.insert(QStringLiteral("onDisk"), true);
        torrentInfo.insert(QStringLiteral("canOverwrite"), false);
        torrentInfo.insert(QStringLiteral("suggestedName"), QStringLiteral("Cascade-1.0 (1)"));
        QMetaObject::invokeMethod(prompt, "openDuplicate", Q_ARG(QVariant, QVariant::fromValue(torrentInfo)));
        QTRY_VERIFY(prompt->isVisible());
        QCOMPARE(prompt->property("isTorrent").toBool(), true);
        QCOMPARE(prompt->property("canOverwriteTorrent").toBool(), false);
        QMetaObject::invokeMethod(prompt, "chooseIgnore");
        QTRY_VERIFY(!prompt->isVisible());

        const QVariant filters = PortalDirectoryPicker::torrentFileFilters();
        QVERIFY(filters.isValid());
        QCOMPARE(QByteArray(QDBusMetaType::typeToSignature(filters.metaType())),
                 QByteArray("a(sa(us))"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void themeFontScaleAndReducedMotion() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        const int base = theme.textSize();
        theme.setFontScale(1.2);
        QVERIFY(theme.textSize() > base);
        QVERIFY(theme.fontScale() > 1.19);
        theme.setReducedMotion(true);
        QVERIFY(theme.reducedMotion());
    }

    void checksumVerificationAndMismatch() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        RangeServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        Backend backend;
        const QString url = QStringLiteral("http://127.0.0.1:%1/file.bin").arg(server.serverPort());
        const QByteArray expected = QCryptographicHash::hash(server.payload(), QCryptographicHash::Sha256).toHex();
        const QString goodId = backend.addDownload({
            {QStringLiteral("url"), url}, {QStringLiteral("saveDir"), data.path()},
            {QStringLiteral("fileName"), QStringLiteral("good.bin")},
            {QStringLiteral("connections"), 2},
            {QStringLiteral("checksum"), QStringLiteral("sha256:") + QString::fromLatin1(expected)}});
        QVERIFY(!goodId.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(
            backend.data(backend.index(backend.rowForDownload(goodId)), Backend::StatusRole).toString(),
            QStringLiteral("completed"), 8000);
        QTRY_COMPARE_WITH_TIMEOUT(
            backend.data(backend.index(backend.rowForDownload(goodId)), Backend::ChecksumStatusRole).toString(),
            QStringLiteral("ok"), 5000);
        backend.selectDownload(goodId);
        QTRY_COMPARE(backend.detail().value(QStringLiteral("checksumActual")).toString(), QString::fromLatin1(expected));

        const QString badId = backend.addDownload({
            {QStringLiteral("url"), url}, {QStringLiteral("saveDir"), data.path()},
            {QStringLiteral("fileName"), QStringLiteral("bad.bin")},
            {QStringLiteral("connections"), 2}, {QStringLiteral("source"), QStringLiteral("batch")},
            {QStringLiteral("checksum"), QStringLiteral("sha256:") + QString(64, QLatin1Char('0'))}});
        QVERIFY(!badId.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(
            backend.data(backend.index(backend.rowForDownload(badId)), Backend::ChecksumStatusRole).toString(),
            QStringLiteral("mismatch"), 9000);
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void queuePausePriorityAndRefreshUrl() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        RangeServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        Backend backend;
        backend.setSetting(QStringLiteral("maxConcurrent"), 1);
        backend.pauseQueue();
        QVERIFY(backend.queuePaused());
        const QString url = QStringLiteral("http://127.0.0.1:%1/file.bin").arg(server.serverPort());
        const QString queuedId = backend.addDownload({
            {QStringLiteral("url"), url}, {QStringLiteral("saveDir"), data.path()},
            {QStringLiteral("fileName"), QStringLiteral("queued.bin")},
            {QStringLiteral("connections"), 1}});
        QVERIFY(!queuedId.isEmpty());
        const int row = backend.rowForDownload(queuedId);
        QCOMPARE(backend.data(backend.index(row), Backend::StatusRole).toString(), QStringLiteral("queued"));
        backend.setDownloadPriority(queuedId, 2);
        QCOMPARE(backend.data(backend.index(backend.rowForDownload(queuedId)), Backend::PriorityRole).toInt(), 2);
        const QString pausedId = backend.addDownload({
            {QStringLiteral("url"), url}, {QStringLiteral("saveDir"), data.path()},
            {QStringLiteral("fileName"), QStringLiteral("paused.bin")},
            {QStringLiteral("connections"), 1}, {QStringLiteral("start"), false},
            {QStringLiteral("source"), QStringLiteral("batch")}});
        QVERIFY(!pausedId.isEmpty());
        QCOMPARE(backend.data(backend.index(backend.rowForDownload(pausedId)), Backend::StatusRole).toString(),
                 QStringLiteral("paused"));
        backend.moveDownload(queuedId, -1);
        QCOMPARE(backend.sortKey(), QStringLiteral("position"));
        QCOMPARE(backend.sortDescending(), true);
        backend.resumeQueue();
        QVERIFY(!backend.queuePaused());
        QTRY_COMPARE_WITH_TIMEOUT(
            backend.data(backend.index(backend.rowForDownload(queuedId)), Backend::StatusRole).toString(),
            QStringLiteral("completed"), 8000);
        QCOMPARE(backend.data(backend.index(backend.rowForDownload(pausedId)), Backend::StatusRole).toString(),
                 QStringLiteral("paused"));

        // Update an expired/failed link while keeping the same record.
        RangeServer bad(RangeServer::Always400);
        QVERIFY(bad.listen(QHostAddress::LocalHost));
        const QString badUrl = QStringLiteral("http://127.0.0.1:%1/file.bin").arg(bad.serverPort());
        const QString failedId = backend.addDownload({
            {QStringLiteral("url"), badUrl}, {QStringLiteral("saveDir"), data.path()},
            {QStringLiteral("fileName"), QStringLiteral("renew.bin")},
            {QStringLiteral("source"), QStringLiteral("batch")},
            {QStringLiteral("connections"), 1}});
        QVERIFY(!failedId.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(
            backend.data(backend.index(backend.rowForDownload(failedId)), Backend::StatusRole).toString(),
            QStringLiteral("failed"), 6000);
        backend.refreshDownloadUrl(failedId, url);
        QTRY_COMPARE_WITH_TIMEOUT(
            backend.data(backend.index(backend.rowForDownload(failedId)), Backend::StatusRole).toString(),
            QStringLiteral("completed"), 8000);
        QFile renewed(data.path() + "/renew.bin");
        QVERIFY(renewed.open(QIODevice::ReadOnly));
        QCOMPARE(renewed.readAll(), server.payload());
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void historyArchiveExportImportAndCli() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        RangeServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const QString url = QStringLiteral("http://127.0.0.1:%1/file.bin").arg(server.serverPort());
        {
            Backend backend;
            const QString completedId = backend.addDownload({
                {QStringLiteral("url"), url}, {QStringLiteral("saveDir"), data.path()},
                {QStringLiteral("fileName"), QStringLiteral("history.bin")},
                {QStringLiteral("connections"), 2}});
            QTRY_COMPARE_WITH_TIMEOUT(
                backend.data(backend.index(backend.rowForDownload(completedId)), Backend::StatusRole).toString(),
                QStringLiteral("completed"), 8000);
            backend.clearFinished();
            backend.setFilter(QStringLiteral("history"));
            QTRY_VERIFY(backend.rowCount() > 0);
            QVERIFY(backend.data(backend.index(0), Backend::ArchivedRole).toBool());
            QVERIFY(backend.stats().value(QStringLiteral("archived")).toInt() >= 1);
            backend.purgeHistory();
            QCOMPARE(backend.rowCount(), 0);

            const QString exported = data.path() + "/queue.json";
            const QJsonObject addReply = QJsonDocument::fromJson(backend.handleCommand(QStringLiteral("add"),
                {{QStringLiteral("urls"), QVariantList{QStringLiteral("https://example.com/one.zip")}},
                 {QStringLiteral("paused"), true}}).toUtf8()).object();
            QVERIFY(addReply.value(QStringLiteral("ok")).toBool());
            QCOMPARE(addReply.value(QStringLiteral("count")).toInt(), 1);
            const QString statusReply = backend.handleCommand(QStringLiteral("status"));
            QVERIFY(QJsonDocument::fromJson(statusReply.toUtf8()).object().value(QStringLiteral("ok")).toBool());
            const QString saved = backend.exportQueue(exported);
            QCOMPARE(saved, exported);

            // Secret cookies must never be exported.
            backend.addDownload({{QStringLiteral("url"), QStringLiteral("https://example.com/secret.zip")},
                                 {QStringLiteral("saveDir"), data.path()},
                                 {QStringLiteral("cookies"), QStringLiteral("session=supersecret")},
                                 {QStringLiteral("start"), false},
                                 {QStringLiteral("source"), QStringLiteral("batch")}});
            backend.exportQueue(exported);
            QFile exportedFile(exported);
            QVERIFY(exportedFile.open(QIODevice::ReadOnly));
            const QByteArray json = exportedFile.readAll();
            QVERIFY(!json.contains("supersecret"));
            const QJsonObject root = QJsonDocument::fromJson(json).object();
            QCOMPARE(root.value(QStringLiteral("format")).toString(), QStringLiteral("cascade-queue"));
            QCOMPARE(root.value(QStringLiteral("items")).toArray().size(), 2);

            const QJsonObject badCommand = QJsonDocument::fromJson(
                backend.handleCommand(QStringLiteral("add"), {}).toUtf8()).object();
            QCOMPARE(badCommand.value(QStringLiteral("ok")).toBool(), false);
        }
        qputenv("CASCADE_DATA_DIR", (data.path() + "/imported").toUtf8());
        qputenv("CASCADE_CONFIG_DIR", (data.path() + "/config2").toUtf8());
        {
            Backend imported;
            const int count = imported.importQueue(data.path() + "/queue.json");
            QCOMPARE(count, 2);
        }
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void backendPersistsPriorityExtractAndLowPriority() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        QString id;
        {
            Backend backend;
            id = backend.addDownload({{QStringLiteral("url"), QStringLiteral("https://example.com/archive.zip")},
                                      {QStringLiteral("saveDir"), data.path()},
                                      {QStringLiteral("fileName"), QStringLiteral("archive.zip")},
                                      {QStringLiteral("priority"), 0},
                                      {QStringLiteral("extractAfter"), true},
                                      {QStringLiteral("start"), false},
                                      {QStringLiteral("source"), QStringLiteral("batch")}});
            QVERIFY(!id.isEmpty());
            QCOMPARE(backend.data(backend.index(backend.rowForDownload(id)), Backend::PriorityRole).toInt(), 0);
        }
        {
            Backend reopened;
            const int row = reopened.rowForDownload(id);
            QVERIFY(row >= 0);
            QCOMPARE(reopened.data(reopened.index(row), Backend::PriorityRole).toInt(), 0);
            QCOMPARE(reopened.data(reopened.index(row), Backend::StatusRole).toString(), QStringLiteral("paused"));
            reopened.selectDownload(id);
            QCOMPARE(reopened.detail().value(QStringLiteral("extractAfter")).toBool(), true);
        }
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void metalinkAndSafeExtraction() {
        const QString digest = QString(QCryptographicHash::hash("hello cascade", QCryptographicHash::Sha256).toHex());
        const QByteArray meta = QStringLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><metalink><files><file name=\"sample.iso\">"
            "<size>12345</size><hash type=\"sha-256\">%1</hash>"
            "<url>https://mirror.example/sample.iso</url><url>ftp://ftp.example/sample.iso</url>"
            "<url>file:///etc/passwd</url></file></files></metalink>").arg(digest).toUtf8();
        QList<MetalinkEntry> entries;
        QString error;
        QVERIFY2(Metalink::parse(meta, &entries, &error), qPrintable(error));
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().fileName, QStringLiteral("sample.iso"));
        QCOMPARE(entries.first().size, qint64(12345));
        QCOMPARE(entries.first().mirrors.size(), 2);
        QCOMPARE(entries.first().checksumAlgorithm, QStringLiteral("sha256"));
        QCOMPARE(entries.first().checksumExpected, digest);

        QTemporaryDir work;
        QVERIFY(write(work.filePath("hello.txt"), "safe content"));
        QProcess zip;
        zip.setWorkingDirectory(work.path());
        zip.start(QStringLiteral("zip"), {QStringLiteral("-q"), QStringLiteral("safe.zip"), QStringLiteral("hello.txt")});
        if (!zip.waitForFinished(5000) || zip.exitCode() != 0)
            QSKIP("zip tool unavailable");
        const QString safeOut = work.filePath("safe-out");
        QVERIFY2(Extractor::extractToDirectory(work.filePath("safe.zip"), safeOut, {}, &error), qPrintable(error));
        QFile extracted(safeOut + "/hello.txt");
        QVERIFY(extracted.open(QIODevice::ReadOnly));
        QCOMPARE(extracted.readAll(), QByteArray("safe content"));

        // A zip entry escaping the destination must be rejected and cleaned up.
        QProcess python;
        python.setWorkingDirectory(work.path());
        const QStringList pythonArgs{QStringLiteral("-c"),
            QStringLiteral("import zipfile; z=zipfile.ZipFile('evil.zip','w'); z.writestr('../evil.txt','boom'); z.close()")};
        python.start(QStringLiteral("python3"), pythonArgs);
        if (!python.waitForFinished(5000) || python.exitCode() != 0)
            QSKIP("python3 unavailable for malicious archive fixture");
        QCOMPARE(python.exitCode(), 0);
        const QString evilOut = work.filePath("evil-out");
        QVERIFY(!Extractor::extractToDirectory(work.filePath("evil.zip"), evilOut, {}, &error));
        QVERIFY(!QFileInfo::exists(evilOut));
        QVERIFY(!QFileInfo::exists(work.filePath("evil.txt")));

        // Ordinary "./" prefixed entries are relative paths, not traversal.
        const QStringList dottedArgs{QStringLiteral("-c"),
            QStringLiteral("import zipfile; z=zipfile.ZipFile('dotted.zip','w'); "
                           "z.writestr('./dotted/hello.txt','dotted'); z.close()")};
        python.start(QStringLiteral("python3"), dottedArgs);
        QVERIFY(python.waitForFinished(5000));
        const QString dottedOut = work.filePath("dotted-out");
        QVERIFY2(Extractor::extractToDirectory(work.filePath("dotted.zip"), dottedOut, {}, &error), qPrintable(error));
        QFile dotted(dottedOut + "/dotted/hello.txt");
        QVERIFY(dotted.open(QIODevice::ReadOnly));
        QCOMPARE(dotted.readAll(), QByteArray("dotted"));

        // Hardlink entries are rejected like symlinks.
        const QStringList hardlinkArgs{QStringLiteral("-c"),
            QStringLiteral("import tarfile; t=tarfile.open('hardlink.tar','w'); "
                           "i=tarfile.TarInfo('link.txt'); i.type=tarfile.LNKTYPE; i.linkname='hello.txt'; "
                           "t.addfile(i); t.close()")};
        python.start(QStringLiteral("python3"), hardlinkArgs);
        QVERIFY(python.waitForFinished(5000));
        QCOMPARE(python.exitCode(), 0);
        QVERIFY(QFileInfo::exists(work.filePath("hardlink.tar")));
        const QString hardlinkOut = work.filePath("hardlink-out");
        QVERIFY(!Extractor::extractToDirectory(work.filePath("hardlink.tar"), hardlinkOut, {}, &error));
        QVERIFY2(error.contains(QStringLiteral("Links and special files"), Qt::CaseInsensitive), qPrintable(error));
        QVERIFY(!QFileInfo::exists(hardlinkOut));
    }

    void browserIpcQueueAndDiagnostics() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        Backend backend;
        QByteArray ipcBytes;
        for (int attempt = 0; attempt < 60 && ipcBytes.isEmpty(); ++attempt) {
            QFile ipc(IpcServer::ipcFilePath());
            if (ipc.open(QIODevice::ReadOnly))
                ipcBytes = ipc.readAll();
            if (ipcBytes.isEmpty())
                QTest::qWait(50);
        }
        const QJsonObject info = QJsonDocument::fromJson(ipcBytes).object();
        auto ask = [&](const QJsonObject &payload) -> QJsonObject {
            QTcpSocket socket;
            socket.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(info.value("port").toInt()));
            if (!socket.waitForConnected(2000))
                return {};
            const QByteArray body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
            QByteArray request = "POST /v1/message HTTP/1.1\r\nHost: 127.0.0.1\r\n";
            request += "Authorization: Bearer " + info.value("token").toString().toUtf8() + "\r\n";
            request += "Content-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n";
            request += body;
            socket.write(request);
            socket.flush();
            QElapsedTimer timer;
            timer.start();
            QByteArray response;
            while (timer.elapsed() < 3000) {
                QCoreApplication::processEvents();
                if (socket.waitForReadyRead(50))
                    response += socket.readAll();
                if (response.contains("\r\n\r\n")) {
                    const int split = response.indexOf("\r\n\r\n");
                    const QByteArray headers = response.left(split);
                    const int contentLengthIdx = headers.toLower().indexOf("content-length:");
                    int length = 0;
                    if (contentLengthIdx >= 0) {
                        const QByteArray line = headers.mid(contentLengthIdx).split('\r').value(0);
                        length = line.mid(line.indexOf(':') + 1).trimmed().toInt();
                    }
                    if (length == 0 || response.size() >= split + 4 + length)
                        return QJsonDocument::fromJson(response.mid(split + 4)).object();
                }
            }
            return {};
        };
        const QJsonObject helloReply = ask({{QStringLiteral("id"), QStringLiteral("h")},
                                            {QStringLiteral("type"), QStringLiteral("hello")},
                                            {QStringLiteral("protocol"), 1},
                                            {QStringLiteral("browser"), QStringLiteral("firefox")}});
        QVERIFY(helloReply.value("capabilities").toArray().contains(QStringLiteral("queue")));
        const QJsonObject queueReply = ask({{QStringLiteral("id"), QStringLiteral("q")},
                                            {QStringLiteral("type"), QStringLiteral("queue")}});
        QVERIFY(queueReply.value("ok").toBool(true));
        QVERIFY(queueReply.value("queue").toObject().contains(QStringLiteral("items")));
        const QJsonObject diagnostics = ask({{QStringLiteral("id"), QStringLiteral("d")},
                                             {QStringLiteral("type"), QStringLiteral("diagnostics")}});
        QCOMPARE(diagnostics.value("app").toObject().value("name").toString(), QStringLiteral("Cascade"));
        QVERIFY(diagnostics.contains(QStringLiteral("browserHostInstalled")));

        // DASH probe keeps per-adaptation metadata (audio/language/bandwidth).
        QTcpServer dashServer;
        QVERIFY(dashServer.listen(QHostAddress::LocalHost));
        connect(&dashServer, &QTcpServer::newConnection, this, [&dashServer] {
            while (QTcpSocket *socket = dashServer.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    socket->readAll();
                    const QByteArray xml =
                        "<?xml version=\"1.0\"?><MPD><Period><AdaptationSet contentType=\"audio\" lang=\"pt-BR\" label=\"Portuguese\">"
                        "<Representation id=\"a1\" bandwidth=\"128000\" width=\"640\" height=\"360\">"
                        "<BaseURL>audio.m4a</BaseURL></Representation></AdaptationSet>"
                        "<AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v1\" bandwidth=\"2500000\" width=\"1280\" height=\"720\">"
                        "<BaseURL>video.mp4</BaseURL></Representation></AdaptationSet></Period></MPD>";
                    const QByteArray response = "HTTP/1.1 200 OK\r\nContent-Type: application/dash+xml\r\nContent-Length: "
                                                + QByteArray::number(xml.size()) + "\r\nConnection: close\r\n\r\n" + xml;
                    socket->write(response);
                    socket->flush();
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        const QJsonObject streamReply = ask({{QStringLiteral("id"), QStringLiteral("s")},
                                             {QStringLiteral("type"), QStringLiteral("probeStream")},
                                             {QStringLiteral("url"),
                                              QStringLiteral("http://127.0.0.1:%1/manifest.mpd").arg(dashServer.serverPort())}});
        // The IPC handler reply for probeStream does not carry the request id; inspect variants directly.
        const QJsonArray variants = streamReply.value(QStringLiteral("variants")).toArray();
        QCOMPARE(variants.size(), 2);
        bool sawAudio = false;
        bool sawVideo = false;
        for (const QJsonValue &value : variants) {
            const QJsonObject variant = value.toObject();
            if (variant.value(QStringLiteral("kind")).toString() == QStringLiteral("audio")) {
                sawAudio = true;
                QCOMPARE(variant.value(QStringLiteral("language")).toString(), QStringLiteral("pt-BR"));
                QCOMPARE(variant.value(QStringLiteral("label")).toString(), QStringLiteral("Portuguese"));
                QCOMPARE(variant.value(QStringLiteral("bandwidth")).toInt(), 128000);
                QCOMPARE(variant.value(QStringLiteral("width")).toInt(), 640);
            } else if (variant.value(QStringLiteral("kind")).toString() == QStringLiteral("video")) {
                sawVideo = true;
                QCOMPARE(variant.value(QStringLiteral("height")).toInt(), 720);
            }
        }
        QVERIFY(sawAudio);
        QVERIFY(sawVideo);
        const QJsonObject unsupported = ask({{QStringLiteral("id"), QStringLiteral("u")},
                                             {QStringLiteral("type"), QStringLiteral("nope")}});
        QCOMPARE(unsupported.value("ok").toBool(), false);
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void torrentIntegrationBasics() {
#ifdef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir data, config, work;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        QTcpServer tracker;
        auto trackerPort = startLocalTracker(&tracker);
        QVERIFY(trackerPort);
        const QString announce = QStringLiteral("http://127.0.0.1:%1/announce").arg(tracker.serverPort());
        const QByteArray payloadA(64 * 1024, 'A');
        const QByteArray payloadB(48 * 1024, 'B');
        const TorrentFixture fixture = makeTorrentFixture(
            work.path(), QStringLiteral("bundle"),
            {{QStringLiteral("bundle/a.bin"), payloadA}, {QStringLiteral("bundle/sub/b.bin"), payloadB}},
            announce);
        QVERIFY(QFileInfo::exists(fixture.torrentPath));
        quint16 seederPort = 0;
        auto seeder = startTorrentSeeder(fixture.torrentPath, fixture.seedDir, &seederPort);
        *trackerPort = seederPort;
        QVERIFY(seederPort != 0);

        Backend backend;
        QVERIFY(backend.torrentsAvailable());
        backend.setSetting(QStringLiteral("torrentDht"), false);
        backend.setSetting(QStringLiteral("torrentPeX"), false);
        backend.setSetting(QStringLiteral("torrentLsd"), false);
        backend.setSetting(QStringLiteral("torrentUpnp"), false);
        backend.setSetting(QStringLiteral("torrentNatPmp"), false);
        backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
        const QString saveDir = data.path() + QStringLiteral("/saves");
        const QVariantMap addFields{{QStringLiteral("url"), fixture.torrentPath},
                                    {QStringLiteral("saveDir"), saveDir},
                                    {QStringLiteral("source"), QStringLiteral("manual")}};
        const QVariantMap added = backend.addDownloadChecked(addFields);
        const QString id = added.value(QStringLiteral("id")).toString();
        QVERIFY2(!id.isEmpty(), qPrintable(added.value(QStringLiteral("errorMessage")).toString()));
        auto status = [&] {
            const int row = backend.rowForDownload(id);
            return row < 0 ? QString() : backend.data(backend.index(row), Backend::StatusRole).toString();
        };
        QTest::qWait(4000);
        QTRY_COMPARE_WITH_TIMEOUT(status(), QStringLiteral("completed"), 15000);
        QFile a(saveDir + QStringLiteral("/bundle/a.bin"));
        QVERIFY(a.open(QIODevice::ReadOnly));
        QCOMPARE(a.readAll(), payloadA);
        QFile b(saveDir + QStringLiteral("/bundle/sub/b.bin"));
        QVERIFY(b.open(QIODevice::ReadOnly));
        QCOMPARE(b.readAll(), payloadB);
        const int row = backend.rowForDownload(id);
        QCOMPARE(backend.data(backend.index(row), Backend::KindRole).toString(), QStringLiteral("torrent"));
        QCOMPARE(backend.data(backend.index(row), Backend::CategoryRole).toString(), QStringLiteral("Torrents"));
        QCOMPARE(backend.data(backend.index(row), Backend::TorrentInfoHashRole).toString(), fixture.infoHash);
        QVERIFY(backend.data(backend.index(row), Backend::TorrentMetadataRole).toBool());
        backend.selectDownload(id);
        const QVariantMap detail = backend.detail();
        QCOMPARE(detail.value(QStringLiteral("torrentFiles")).toList().size(), 2);
        QCOMPARE(detail.value(QStringLiteral("torrentFilesSelectable")).toBool(), false);

        const QVariantMap duplicate = backend.addDownloadChecked(addFields);
        QCOMPARE(duplicate.value(QStringLiteral("errorCode")).toString(), QStringLiteral("duplicate_torrent"));
        QCOMPARE(backend.totalCount(), 1);

        // Archived history must not block adding the same torrent again.
        backend.clearFinished();
        QVERIFY(backend.checkTorrentFile(fixture.torrentPath).value(QStringLiteral("ok")).toBool());
        const QVariantMap readded = backend.addDownloadChecked({
            {QStringLiteral("url"), fixture.torrentPath},
            {QStringLiteral("saveDir"), data.path() + QStringLiteral("/re-added")},
            {QStringLiteral("source"), QStringLiteral("manual")},
            {QStringLiteral("start"), false}});
        const QString readdedId = readded.value(QStringLiteral("id")).toString();
        QVERIFY2(!readdedId.isEmpty(), qPrintable(readded.value(QStringLiteral("errorMessage")).toString()));
        backend.removeDownload(readdedId, false);
        QTRY_VERIFY_WITH_TIMEOUT(backend.rowForDownload(readdedId) < 0, 5000);

        // Restarting an archived torrent must unarchive and queue it (schedule blocks the start here).
        const QString outsideWindow = QTime::currentTime().hour() < 12 ? QStringLiteral("13:00-14:00")
                                                                       : QStringLiteral("01:00-02:00");
        backend.setSetting(QStringLiteral("scheduleDays"), QStringLiteral("1,2,3,4,5,6,7"));
        backend.setSetting(QStringLiteral("scheduleWindows"), outsideWindow);
        backend.setSetting(QStringLiteral("scheduleEnabled"), true);
        backend.restartDownload(id);
        QTRY_COMPARE_WITH_TIMEOUT(status(), QStringLiteral("queued"), 5000);
        QVERIFY(backend.rowForDownload(id) >= 0);

        backend.removeDownload(id, false);
        QTRY_VERIFY_WITH_TIMEOUT(backend.rowForDownload(id) < 0, 5000);
        backend.setSetting(QStringLiteral("scheduleEnabled"), false);

        const QString magnetSave = data.path() + QStringLiteral("/magnet");
        const QVariantMap magnetFields{{QStringLiteral("url"), fixture.magnet},
                                       {QStringLiteral("saveDir"), magnetSave},
                                       {QStringLiteral("source"), QStringLiteral("manual")}};
        const QVariantMap magnetAdded = backend.addDownloadChecked(magnetFields);
        const QString magnetId = magnetAdded.value(QStringLiteral("id")).toString();
        QVERIFY2(!magnetId.isEmpty(), qPrintable(magnetAdded.value(QStringLiteral("errorMessage")).toString()));
        auto magnetStatus = [&] {
            const int r = backend.rowForDownload(magnetId);
            return r < 0 ? QString() : backend.data(backend.index(r), Backend::StatusRole).toString();
        };
        QTRY_COMPARE_WITH_TIMEOUT(magnetStatus(), QStringLiteral("completed"), 15000);
        QFile magnetA(magnetSave + QStringLiteral("/bundle/a.bin"));
        QVERIFY(magnetA.open(QIODevice::ReadOnly));
        QCOMPARE(magnetA.readAll(), payloadA);
        QVERIFY(QFileInfo::exists(TorrentEngine::privateDirectory() + QLatin1Char('/') + magnetId
                                  + QStringLiteral(".torrent")));
        backend.removeDownload(magnetId, false);
        QTRY_VERIFY_WITH_TIMEOUT(backend.rowForDownload(magnetId) < 0, 5000);
        if (!fixture.magnetV2.isEmpty()) {
            const QString v2Save = data.path() + QStringLiteral("/magnet-v2");
            const QVariantMap v2Fields{{QStringLiteral("url"), fixture.magnetV2},
                                       {QStringLiteral("saveDir"), v2Save},
                                       {QStringLiteral("source"), QStringLiteral("manual")}};
            const QVariantMap v2Added = backend.addDownloadChecked(v2Fields);
            const QString v2Id = v2Added.value(QStringLiteral("id")).toString();
            QVERIFY2(!v2Id.isEmpty(), qPrintable(v2Added.value(QStringLiteral("errorMessage")).toString()));
            auto v2Status = [&] {
                const int r = backend.rowForDownload(v2Id);
                return r < 0 ? QString() : backend.data(backend.index(r), Backend::StatusRole).toString();
            };
            QTRY_COMPARE_WITH_TIMEOUT(v2Status(), QStringLiteral("completed"), 15000);
            QFile v2File(v2Save + QStringLiteral("/bundle/a.bin"));
            QVERIFY(v2File.open(QIODevice::ReadOnly));
            QCOMPARE(v2File.readAll(), payloadA);
        }
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
#else
        QSKIP("built without libtorrent-rasterbar");
#endif
    }

    void torrentSelectionPauseQueueAndDelete() {
#ifdef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir data, config, work;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        QTcpServer tracker;
        auto trackerPort = startLocalTracker(&tracker);
        QVERIFY(trackerPort);
        const QString announce = QStringLiteral("http://127.0.0.1:%1/announce").arg(tracker.serverPort());
        const QByteArray payloadA(64 * 1024, 'A');
        const QByteArray payloadB(40 * 1024, 'B');
        const TorrentFixture fixture = makeTorrentFixture(
            work.path(), QStringLiteral("bundle"),
            {{QStringLiteral("bundle/a.bin"), payloadA}, {QStringLiteral("bundle/sub/b.bin"), payloadB}},
            announce);
        quint16 seederPort = 0;
        auto seeder = startTorrentSeeder(fixture.torrentPath, fixture.seedDir, &seederPort);
        *trackerPort = seederPort;
        QVERIFY(seederPort != 0);

        Backend backend;
        backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
        backend.setSetting(QStringLiteral("torrentDht"), false);
        backend.setSetting(QStringLiteral("torrentPeX"), false);
        backend.setSetting(QStringLiteral("torrentLsd"), false);
        backend.setSetting(QStringLiteral("torrentUpnp"), false);
        backend.setSetting(QStringLiteral("torrentNatPmp"), false);
        const QString saveDir = data.path() + QStringLiteral("/saves");
        const QVariantMap added = backend.addDownloadChecked({
            {QStringLiteral("url"), fixture.torrentPath},
            {QStringLiteral("saveDir"), saveDir},
            {QStringLiteral("start"), false},
            {QStringLiteral("source"), QStringLiteral("manual")}});
        const QString id = added.value(QStringLiteral("id")).toString();
        QVERIFY2(!id.isEmpty(), qPrintable(added.value(QStringLiteral("errorMessage")).toString()));
        QCOMPARE(backend.data(backend.index(backend.rowForDownload(id)), Backend::StatusRole).toString(),
                 QStringLiteral("paused"));
        backend.selectDownload(id);
        QCOMPARE(backend.detail().value(QStringLiteral("torrentFiles")).toList().size(), 2);
        QCOMPARE(backend.detail().value(QStringLiteral("torrentFilesSelectable")).toBool(), true);
        QVERIFY(backend.setTorrentFileSelection(id, QVariantList{0}));
        QVERIFY(!backend.setTorrentFileSelection(id, QVariantList{}));
        const QVariantMap selectedDetail = backend.detail();
        QCOMPARE(selectedDetail.value(QStringLiteral("size")).toLongLong(), qint64(payloadA.size()));
        const QVariantList files = selectedDetail.value(QStringLiteral("torrentFiles")).toList();
        QCOMPARE(files.at(0).toMap().value(QStringLiteral("selected")).toBool(), true);
        QCOMPARE(files.at(1).toMap().value(QStringLiteral("selected")).toBool(), false);

        backend.resumeDownload(id);
        QTRY_COMPARE_WITH_TIMEOUT(
            backend.data(backend.index(backend.rowForDownload(id)), Backend::StatusRole).toString(),
            QStringLiteral("completed"), 15000);
        QFile a(saveDir + QStringLiteral("/bundle/a.bin"));
        QVERIFY(a.open(QIODevice::ReadOnly));
        QCOMPARE(a.readAll(), payloadA);
        QVERIFY(!QFileInfo::exists(saveDir + QStringLiteral("/bundle/sub/b.bin")));
        const int row = backend.rowForDownload(id);
        QCOMPARE(backend.data(backend.index(row), Backend::ReceivedRole).toLongLong(), qint64(payloadA.size()));
        const QString keepPath = saveDir + QStringLiteral("/bundle/keep.txt");
        QVERIFY(write(keepPath, "foreign"));
        backend.removeDownload(id, true);
        QTRY_VERIFY_WITH_TIMEOUT(backend.rowForDownload(id) < 0, 6000);
        QVERIFY(!QFileInfo::exists(saveDir + QStringLiteral("/bundle/a.bin")));
        QVERIFY(QFileInfo::exists(keepPath));
        QVERIFY(!QFileInfo::exists(TorrentEngine::privateDirectory() + QLatin1Char('/') + id
                                   + QStringLiteral(".torrent")));

        const QString saveDir2 = data.path() + QStringLiteral("/saves2");
        const QVariantMap added2 = backend.addDownloadChecked({
            {QStringLiteral("url"), fixture.torrentPath},
            {QStringLiteral("saveDir"), saveDir2},
            {QStringLiteral("source"), QStringLiteral("manual")}});
        const QString id2 = added2.value(QStringLiteral("id")).toString();
        QVERIFY2(!id2.isEmpty(), qPrintable(added2.value(QStringLiteral("errorMessage")).toString()));
        QTRY_COMPARE_WITH_TIMEOUT(
            backend.data(backend.index(backend.rowForDownload(id2)), Backend::StatusRole).toString(),
            QStringLiteral("completed"), 15000);
        backend.removeDownload(id2, false);
        QTRY_VERIFY_WITH_TIMEOUT(backend.rowForDownload(id2) < 0, 6000);
        QVERIFY(QFileInfo::exists(saveDir2 + QStringLiteral("/bundle/a.bin")));
        QVERIFY(!QFileInfo::exists(TorrentEngine::privateDirectory() + QLatin1Char('/') + id2
                                   + QStringLiteral(".torrent")));
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
#else
        QSKIP("built without libtorrent-rasterbar");
#endif
    }

    void torrentValidationLimitsAndCollisions() {
#ifdef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir data, config, work;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        QTcpServer tracker;
        auto trackerPort = startLocalTracker(&tracker);
        QVERIFY(trackerPort);
        const QString announce = QStringLiteral("http://127.0.0.1:%1/announce").arg(tracker.serverPort());
        Backend backend;
        backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
        backend.setSetting(QStringLiteral("torrentDht"), false);

        const QString evilPath = work.path() + QStringLiteral("/evil.torrent");
        QVERIFY(write(evilPath, makeRawTorrent(QStringLiteral("evil"),
                                               {QStringLiteral(".."), QStringLiteral("evil.txt")}, 4)));
        const QString evilSave = data.path() + QStringLiteral("/evil-save");
        const QVariantMap evilResult = backend.addDownloadChecked({
            {QStringLiteral("url"), evilPath},
            {QStringLiteral("saveDir"), evilSave},
            {QStringLiteral("source"), QStringLiteral("manual")}});
        QCOMPARE(evilResult.value(QStringLiteral("errorCode")).toString(), QStringLiteral("invalid_torrent_path"));
        QVERIFY(evilResult.value(QStringLiteral("id")).toString().isEmpty());
        QVERIFY(!QFileInfo::exists(evilSave + QStringLiteral("/../evil.txt")));
        QCOMPARE(backend.totalCount(), 0);

        const QString hugePath = work.path() + QStringLiteral("/huge.torrent");
        QFile huge(hugePath);
        QVERIFY(huge.open(QIODevice::WriteOnly));
        huge.write(QByteArray(10 * 1024 * 1024 + 1, 'x'));
        huge.close();
        const QVariantMap hugeResult = backend.addDownloadChecked({
            {QStringLiteral("url"), hugePath}, {QStringLiteral("saveDir"), data.path() + QStringLiteral("/huge")},
            {QStringLiteral("source"), QStringLiteral("manual")}});
        QCOMPARE(hugeResult.value(QStringLiteral("errorCode")).toString(), QStringLiteral("torrent_too_large"));

        const QString manyPath = work.path() + QStringLiteral("/many.torrent");
        QVERIFY(write(manyPath, makeManyFilesTorrent(20001)));
        const QVariantMap manyResult = backend.addDownloadChecked({
            {QStringLiteral("url"), manyPath}, {QStringLiteral("saveDir"), data.path() + QStringLiteral("/many")},
            {QStringLiteral("source"), QStringLiteral("manual")}});
        QCOMPARE(manyResult.value(QStringLiteral("errorCode")).toString(), QStringLiteral("too_many_files"));

        const TorrentFixture weird = makeTorrentFixture(work.path(), QStringLiteral("weird"),
            {{QStringLiteral("weird/a.bin"), QByteArray(8 * 1024, 'W')},
             {QStringLiteral("weird/b.bin"), QByteArray(4 * 1024, 'w')}}, announce);
        quint16 weirdPort = 0;
        auto weirdSeeder = startTorrentSeeder(weird.torrentPath, weird.seedDir, &weirdPort);
        *trackerPort = weirdPort;
        const QString symlinkSave = data.path() + QStringLiteral("/symlink-save");
        QVERIFY(QDir().mkpath(symlinkSave));
        QVERIFY(QFile::link(QStringLiteral("/etc/hostname"), symlinkSave + QStringLiteral("/weird")));
        const QVariantMap symlinkResult = backend.addDownloadChecked({
            {QStringLiteral("url"), weird.torrentPath}, {QStringLiteral("saveDir"), symlinkSave},
            {QStringLiteral("source"), QStringLiteral("manual")}});
        QCOMPARE(symlinkResult.value(QStringLiteral("errorCode")).toString(), QStringLiteral("invalid_torrent_path"));
        QVERIFY(QFileInfo(symlinkSave + QStringLiteral("/weird")).isSymLink());

        const TorrentFixture overwriteFix = makeTorrentFixture(work.path(), QStringLiteral("overwrite.bin"),
            {{QStringLiteral("overwrite.bin"), QByteArray(8 * 1024, 'N')}}, announce);
        quint16 overwritePort = 0;
        auto overwriteSeeder = startTorrentSeeder(overwriteFix.torrentPath, overwriteFix.seedDir, &overwritePort);
        *trackerPort = overwritePort;
        const QString overwriteSave = data.path() + QStringLiteral("/overwrite-save");
        QVERIFY(QDir().mkpath(overwriteSave));
        QVERIFY(write(overwriteSave + QStringLiteral("/overwrite.bin"), "old"));
        backend.setSetting(QStringLiteral("duplicateAction"), QStringLiteral("overwrite"));
        const QVariantMap overwriteAdd = backend.addDownloadChecked({
            {QStringLiteral("url"), overwriteFix.torrentPath}, {QStringLiteral("saveDir"), overwriteSave},
            {QStringLiteral("source"), QStringLiteral("manual")}});
        const QString overwriteId = overwriteAdd.value(QStringLiteral("id")).toString();
        QVERIFY2(!overwriteId.isEmpty(), qPrintable(overwriteAdd.value(QStringLiteral("errorMessage")).toString()));
        QTRY_COMPARE_WITH_TIMEOUT(
            backend.data(backend.index(backend.rowForDownload(overwriteId)), Backend::StatusRole).toString(),
            QStringLiteral("completed"), 15000);
        QFile overwritten(overwriteSave + QStringLiteral("/overwrite.bin"));
        QVERIFY(overwritten.open(QIODevice::ReadOnly));
        QCOMPARE(overwritten.readAll(), QByteArray(8 * 1024, 'N'));

        const TorrentFixture unsafeFix = makeTorrentFixture(work.path(), QStringLiteral("unsafedir"),
            {{QStringLiteral("unsafedir/file.txt"), QByteArray(4 * 1024, 'U')},
             {QStringLiteral("unsafedir/second.txt"), QByteArray(4 * 1024, 'V')}}, announce);
        const QString unsafeSave = data.path() + QStringLiteral("/unsafe-save");
        QVERIFY(QDir().mkpath(unsafeSave + QStringLiteral("/unsafedir")));
        QVERIFY(write(unsafeSave + QStringLiteral("/unsafedir/foreign.txt"), "keep"));
        const QVariantMap unsafeAdd = backend.addDownloadChecked({
            {QStringLiteral("url"), unsafeFix.torrentPath}, {QStringLiteral("saveDir"), unsafeSave},
            {QStringLiteral("source"), QStringLiteral("manual")}});
        QCOMPARE(unsafeAdd.value(QStringLiteral("errorCode")).toString(), QStringLiteral("path_conflict"));
        QVERIFY(unsafeAdd.value(QStringLiteral("errorMessage")).toString().contains(
            QStringLiteral("That folder has other files")));
        QVERIFY(QFileInfo::exists(unsafeSave + QStringLiteral("/unsafedir/foreign.txt")));
        QVERIFY(!QFileInfo::exists(unsafeSave + QStringLiteral("/unsafedir/file.txt")));

        // A magnet collision from a non-interactive source must not open a duplicate prompt,
        // and retrying a failed collision must not bypass the conflict check.
        quint16 unsafePort = 0;
        auto unsafeSeeder = startTorrentSeeder(unsafeFix.torrentPath, unsafeFix.seedDir, &unsafePort);
        *trackerPort = unsafePort;
        const QString cliMagnetSave = data.path() + QStringLiteral("/cli-magnet-save");
        QVERIFY(QDir().mkpath(cliMagnetSave + QStringLiteral("/unsafedir")));
        QVERIFY(write(cliMagnetSave + QStringLiteral("/unsafedir/foreign.txt"), "keep-cli"));
        backend.setSetting(QStringLiteral("duplicateAction"), QStringLiteral("ask"));
        QSignalSpy cliDupSpy(&backend, &Backend::duplicateDetected);
        const QVariantMap cliMagnet = backend.addDownloadChecked({
            {QStringLiteral("url"), unsafeFix.magnet},
            {QStringLiteral("saveDir"), cliMagnetSave},
            {QStringLiteral("source"), QStringLiteral("cli")}});
        const QString cliMagnetId = cliMagnet.value(QStringLiteral("id")).toString();
        QVERIFY(!cliMagnetId.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(
            backend.data(backend.index(backend.rowForDownload(cliMagnetId)), Backend::StatusRole).toString(),
            QStringLiteral("failed"), 15000);
        QCOMPARE(cliDupSpy.count(), 0);
        backend.selectDownload(cliMagnetId);
        QCOMPARE(backend.detail().value(QStringLiteral("errorCode")).toString(), QStringLiteral("path_conflict"));
        QVERIFY(QFileInfo::exists(cliMagnetSave + QStringLiteral("/unsafedir/foreign.txt")));
        QVERIFY(!QFileInfo::exists(cliMagnetSave + QStringLiteral("/unsafedir/file.txt")));
        backend.setSetting(QStringLiteral("duplicateAction"), QStringLiteral("overwrite"));
        backend.resumeDownload(cliMagnetId);
        QCOMPARE(backend.data(backend.index(backend.rowForDownload(cliMagnetId)), Backend::StatusRole).toString(),
                 QStringLiteral("failed"));
        QCOMPARE(backend.detail().value(QStringLiteral("errorCode")).toString(), QStringLiteral("path_conflict"));
        QVERIFY(QFileInfo::exists(cliMagnetSave + QStringLiteral("/unsafedir/foreign.txt")));
        QVERIFY(!QFileInfo::exists(cliMagnetSave + QStringLiteral("/unsafedir/file.txt")));
        backend.removeDownload(cliMagnetId, false);
        QTRY_VERIFY_WITH_TIMEOUT(backend.rowForDownload(cliMagnetId) < 0, 5000);
        Q_UNUSED(unsafeSeeder);

        const TorrentFixture renameFix = makeTorrentFixture(work.path(), QStringLiteral("rename.bin"),
            {{QStringLiteral("rename.bin"), QByteArray(4 * 1024, 'R')}}, announce);
        quint16 renamePort = 0;
        auto renameSeeder = startTorrentSeeder(renameFix.torrentPath, renameFix.seedDir, &renamePort);
        *trackerPort = renamePort;
        const QString renameSave = data.path() + QStringLiteral("/rename-save");
        QVERIFY(QDir().mkpath(renameSave));
        QVERIFY(write(renameSave + QStringLiteral("/rename.bin"), "old-rename"));
        backend.setSetting(QStringLiteral("duplicateAction"), QStringLiteral("rename"));
        const QVariantMap renameAdd = backend.addDownloadChecked({
            {QStringLiteral("url"), renameFix.torrentPath}, {QStringLiteral("saveDir"), renameSave},
            {QStringLiteral("source"), QStringLiteral("manual")}});
        const QString renameId = renameAdd.value(QStringLiteral("id")).toString();
        QVERIFY(!renameId.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(
            backend.data(backend.index(backend.rowForDownload(renameId)), Backend::StatusRole).toString(),
            QStringLiteral("completed"), 15000);
        QCOMPARE(backend.data(backend.index(backend.rowForDownload(renameId)), Backend::FileNameRole).toString(),
                 QStringLiteral("rename.bin (1)"));
        QFile renamedOld(renameSave + QStringLiteral("/rename.bin"));
        QVERIFY(renamedOld.open(QIODevice::ReadOnly));
        QCOMPARE(renamedOld.readAll(), QByteArray("old-rename"));
        QFile renamedNew(renameSave + QStringLiteral("/rename.bin (1)"));
        QVERIFY(renamedNew.open(QIODevice::ReadOnly));
        QCOMPARE(renamedNew.readAll(), QByteArray(4 * 1024, 'R'));

        const TorrentFixture recordFix = makeTorrentFixture(work.path(), QStringLiteral("recorddir"),
            {{QStringLiteral("recorddir/one.txt"), QByteArray(2 * 1024, '1')},
             {QStringLiteral("recorddir/two.txt"), QByteArray(2 * 1024, '2')}}, announce);
        const QString recordSave = data.path() + QStringLiteral("/record-save");
        QVERIFY(QDir().mkpath(recordSave + QStringLiteral("/recorddir")));
        QVERIFY(write(recordSave + QStringLiteral("/recorddir/one.txt"), "old-one"));
        const QString existingHttp = backend.addDownload({
            {QStringLiteral("url"), QStringLiteral("https://example.com/one.txt")},
            {QStringLiteral("saveDir"), recordSave + QStringLiteral("/recorddir")},
            {QStringLiteral("fileName"), QStringLiteral("one.txt")},
            {QStringLiteral("source"), QStringLiteral("batch")},
            {QStringLiteral("start"), false}});
        QVERIFY(!existingHttp.isEmpty());
        backend.setSetting(QStringLiteral("duplicateAction"), QStringLiteral("overwrite"));
        const QVariantMap relatedAdd = backend.addDownloadChecked({
            {QStringLiteral("url"), recordFix.torrentPath},
            {QStringLiteral("saveDir"), recordSave},
            {QStringLiteral("source"), QStringLiteral("manual")}});
        QCOMPARE(relatedAdd.value(QStringLiteral("errorCode")).toString(), QStringLiteral("path_conflict"));
        QFile relatedFile(recordSave + QStringLiteral("/recorddir/one.txt"));
        QVERIFY(relatedFile.open(QIODevice::ReadOnly));
        QCOMPARE(relatedFile.readAll(), QByteArray("old-one"));

        const TorrentFixture skipFix = makeTorrentFixture(work.path(), QStringLiteral("skip.bin"),
            {{QStringLiteral("skip.bin"), QByteArray(4 * 1024, 'S')}}, announce);
        const QString skipSave = data.path() + QStringLiteral("/skip-save");
        QVERIFY(QDir().mkpath(skipSave));
        QVERIFY(write(skipSave + QStringLiteral("/skip.bin"), "old-skip"));
        const int beforeSkip = backend.totalCount();
        backend.setSetting(QStringLiteral("duplicateAction"), QStringLiteral("skip"));
        const QVariantMap skipAdd = backend.addDownloadChecked({
            {QStringLiteral("url"), skipFix.torrentPath}, {QStringLiteral("saveDir"), skipSave},
            {QStringLiteral("source"), QStringLiteral("manual")}});
        QCOMPARE(skipAdd.value(QStringLiteral("errorCode")).toString(), QStringLiteral("path_conflict"));
        QVERIFY(skipAdd.value(QStringLiteral("id")).toString().isEmpty());
        QCOMPARE(backend.totalCount(), beforeSkip);
        QFile skipped(skipSave + QStringLiteral("/skip.bin"));
        QVERIFY(skipped.open(QIODevice::ReadOnly));
        QCOMPARE(skipped.readAll(), QByteArray("old-skip"));

        const TorrentFixture askFix = makeTorrentFixture(work.path(), QStringLiteral("ask.bin"),
            {{QStringLiteral("ask.bin"), QByteArray(4 * 1024, 'Q')}}, announce);
        quint16 askPort = 0;
        auto askSeeder = startTorrentSeeder(askFix.torrentPath, askFix.seedDir, &askPort);
        *trackerPort = askPort;
        const QString askSave = data.path() + QStringLiteral("/ask-save");
        QVERIFY(QDir().mkpath(askSave));
        QVERIFY(write(askSave + QStringLiteral("/ask.bin"), "old-ask"));
        backend.setSetting(QStringLiteral("duplicateAction"), QStringLiteral("ask"));
        QSignalSpy dupSpy(&backend, &Backend::duplicateDetected);
        const QVariantMap askAdd = backend.addDownloadChecked({
            {QStringLiteral("url"), askFix.torrentPath}, {QStringLiteral("saveDir"), askSave},
            {QStringLiteral("source"), QStringLiteral("manual")}});
        QVERIFY(askAdd.value(QStringLiteral("id")).toString().isEmpty());
        QCOMPARE(dupSpy.count(), 1);
        const QVariantMap info = dupSpy.first().at(0).toMap();
        QCOMPARE(info.value(QStringLiteral("torrent")).toBool(), true);
        QCOMPARE(info.value(QStringLiteral("canOverwrite")).toBool(), true);
        const QString resolved = backend.resolveDuplicate(QStringLiteral("rename"), QStringLiteral("custom.bin"));
        QVERIFY2(!resolved.isEmpty(), "torrent ask rename");
        QTRY_COMPARE_WITH_TIMEOUT(
            backend.data(backend.index(backend.rowForDownload(resolved)), Backend::StatusRole).toString(),
            QStringLiteral("completed"), 15000);
        QFile askedOld(askSave + QStringLiteral("/ask.bin"));
        QVERIFY(askedOld.open(QIODevice::ReadOnly));
        QCOMPARE(askedOld.readAll(), QByteArray("old-ask"));
        QFile askedNew(askSave + QStringLiteral("/custom.bin"));
        QVERIFY(askedNew.open(QIODevice::ReadOnly));
        QCOMPARE(askedNew.readAll(), QByteArray(4 * 1024, 'Q'));

        // A torrent whose paths fail validation must not keep a queue slot from the next job.
        backend.setSetting(QStringLiteral("maxConcurrent"), 1);
        const QString goodPath = work.path() + QStringLiteral("/queue-good.torrent");
        const QString badPath = work.path() + QStringLiteral("/queue-bad.torrent");
        QVERIFY(write(goodPath, makeRawTorrent(QStringLiteral("queuegood"), {QStringLiteral("file.bin")}, 4)));
        QVERIFY(write(badPath, makeRawTorrent(QStringLiteral("queuebad"), {QStringLiteral("file.bin")}, 4)));
        const QString badSave = data.path() + QStringLiteral("/queue-bad-save");
        QVERIFY(QDir().mkpath(badSave));
        const QVariantMap goodAdd = backend.addDownloadChecked({
            {QStringLiteral("url"), goodPath},
            {QStringLiteral("saveDir"), data.path() + QStringLiteral("/queue-good-save")},
            {QStringLiteral("source"), QStringLiteral("manual")},
            {QStringLiteral("start"), false},
            {QStringLiteral("priority"), 1}});
        const QString goodId = goodAdd.value(QStringLiteral("id")).toString();
        QVERIFY(!goodId.isEmpty());
        const QVariantMap badAdd = backend.addDownloadChecked({
            {QStringLiteral("url"), badPath},
            {QStringLiteral("saveDir"), badSave},
            {QStringLiteral("source"), QStringLiteral("manual")},
            {QStringLiteral("start"), false},
            {QStringLiteral("priority"), 2}});
        const QString badId = badAdd.value(QStringLiteral("id")).toString();
        QVERIFY(!badId.isEmpty());
        QVERIFY(QDir(badSave).removeRecursively());
        QVERIFY(QFile::link(data.path(), badSave));
        backend.resumeAll();
        QTRY_COMPARE_WITH_TIMEOUT(
            backend.data(backend.index(backend.rowForDownload(badId)), Backend::StatusRole).toString(),
            QStringLiteral("failed"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(
            backend.data(backend.index(backend.rowForDownload(goodId)), Backend::StatusRole).toString()
                != QStringLiteral("queued"), 5000);

        Q_UNUSED(weirdSeeder);
        Q_UNUSED(weirdPort);
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
#else
        QSKIP("built without libtorrent-rasterbar");
#endif
    }

    void torrentSeedingRestoreAndPortSettings() {
#ifdef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir data, config, work;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        QTcpServer tracker;
        auto trackerPort = startLocalTracker(&tracker);
        QVERIFY(trackerPort);
        const QString announce = QStringLiteral("http://127.0.0.1:%1/announce").arg(tracker.serverPort());
        const TorrentFixture fixture = makeTorrentFixture(work.path(), QStringLiteral("seed.bin"),
            {{QStringLiteral("seed.bin"), QByteArray(32 * 1024, 'Z')}}, announce);
        quint16 seederPort = 0;
        auto seeder = startTorrentSeeder(fixture.torrentPath, fixture.seedDir, &seederPort);
        *trackerPort = seederPort;
        QTcpServer tracker2;
        auto trackerPort2 = startLocalTracker(&tracker2);
        QVERIFY(trackerPort2);
        const QString announce2 = QStringLiteral("http://127.0.0.1:%1/announce").arg(tracker2.serverPort());
        const TorrentFixture fixture2b = makeTorrentFixture(work.path() + QStringLiteral("/three"),
            QStringLiteral("seed2.bin"),
            {{QStringLiteral("seed2.bin"), QByteArray(32 * 1024, 'Y')}}, announce2);
        quint16 seederPort2 = 0;
        auto seeder2 = startTorrentSeeder(fixture2b.torrentPath, fixture2b.seedDir, &seederPort2);
        *trackerPort2 = seederPort2;

        QString restoredId;
        {
            Backend backend;
            const QVariantMap defaults = backend.settings();
            QCOMPARE(defaults.value(QStringLiteral("torrentSeedMode")).toString(), QStringLiteral("off"));
            QCOMPARE(defaults.value(QStringLiteral("torrentSeedRatio")).toDouble(), 1.0);
            QCOMPARE(defaults.value(QStringLiteral("torrentSeedMinutes")).toInt(), 60);
            QCOMPARE(defaults.value(QStringLiteral("torrentListenPort")).toInt(), 0);
            QCOMPARE(defaults.value(QStringLiteral("torrentDht")).toBool(), true);
            QCOMPARE(defaults.value(QStringLiteral("torrentPeX")).toBool(), true);
            QCOMPARE(defaults.value(QStringLiteral("torrentLsd")).toBool(), false);
            QCOMPARE(defaults.value(QStringLiteral("torrentUpnp")).toBool(), false);
            QCOMPARE(defaults.value(QStringLiteral("torrentNatPmp")).toBool(), false);
            QCOMPARE(defaults.value(QStringLiteral("torrentUploadLimit")).toLongLong(), 0);
            backend.setSetting(QStringLiteral("torrentSeedRatio"), -5.0);
            QCOMPARE(backend.settings().value(QStringLiteral("torrentSeedRatio")).toDouble(), 1.0);
            backend.setSetting(QStringLiteral("torrentSeedMinutes"), 0);
            QCOMPARE(backend.settings().value(QStringLiteral("torrentSeedMinutes")).toInt(), 60);
            backend.setSetting(QStringLiteral("torrentUploadLimit"), -100);
            QCOMPARE(backend.settings().value(QStringLiteral("torrentUploadLimit")).toLongLong(), 0);
            backend.setSetting(QStringLiteral("torrentSeedMode"), QStringLiteral("bogus"));
            QCOMPARE(backend.settings().value(QStringLiteral("torrentSeedMode")).toString(), QStringLiteral("off"));
            backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
            backend.setSetting(QStringLiteral("torrentDht"), false);
            backend.setSetting(QStringLiteral("torrentPeX"), false);
            backend.setSetting(QStringLiteral("torrentSeedMode"), QStringLiteral("manual"));
            const QString saveDir = data.path() + QStringLiteral("/seed-save");
            const QVariantMap added = backend.addDownloadChecked({
                {QStringLiteral("url"), fixture.torrentPath}, {QStringLiteral("saveDir"), saveDir},
                {QStringLiteral("source"), QStringLiteral("manual")}});
            const QString id = added.value(QStringLiteral("id")).toString();
            QVERIFY2(!id.isEmpty(), qPrintable(added.value(QStringLiteral("errorMessage")).toString()));
            auto status = [&](const QString &downloadId) {
                const int row = backend.rowForDownload(downloadId);
                return row < 0 ? QString() : backend.data(backend.index(row), Backend::StatusRole).toString();
            };
            QTRY_COMPARE_WITH_TIMEOUT(status(id), QStringLiteral("seeding"), 15000);
            backend.selectDownload(id);
            QCOMPARE(backend.detail().value(QStringLiteral("torrentPayloadComplete")).toBool(), true);
            QCOMPARE(backend.detail().value(QStringLiteral("torrentFilesSelectable")).toBool(), false);
            QVERIFY(!backend.setTorrentFileSelection(id, QVariantList{0}));
            backend.toggleDownload(id);
            QTRY_COMPARE_WITH_TIMEOUT(status(id), QStringLiteral("paused"), 5000);
            QCOMPARE(backend.detail().value(QStringLiteral("torrentPrevStatus")).toString(),
                     QStringLiteral("seeding"));
            backend.toggleDownload(id);
            QTRY_COMPARE_WITH_TIMEOUT(status(id), QStringLiteral("seeding"), 8000);
            QVERIFY(QFileInfo::exists(TorrentEngine::privateDirectory() + QLatin1Char('/') + id
                                      + QStringLiteral(".torrent")));
            backend.pauseQueue();
            QTRY_COMPARE_WITH_TIMEOUT(status(id), QStringLiteral("paused"), 5000);
            QCOMPARE(backend.detail().value(QStringLiteral("torrentPrevStatus")).toString(),
                     QStringLiteral("seeding"));
            backend.resumeQueue();
            QTRY_COMPARE_WITH_TIMEOUT(status(id), QStringLiteral("seeding"), 8000);

            // Resuming a seeding torrent while the schedule blocks must resume once the block clears.
            const QString outsideWindow =
                QTime::currentTime().hour() < 12 ? QStringLiteral("13:00-14:00") : QStringLiteral("01:00-02:00");
            backend.setSetting(QStringLiteral("scheduleDays"), QStringLiteral("1,2,3,4,5,6,7"));
            backend.setSetting(QStringLiteral("scheduleWindows"), outsideWindow);
            backend.pauseDownload(id);
            QTRY_COMPARE_WITH_TIMEOUT(status(id), QStringLiteral("paused"), 5000);
            backend.setSetting(QStringLiteral("scheduleEnabled"), true);
            backend.resumeDownload(id);
            QCOMPARE(status(id), QStringLiteral("paused"));
            backend.setSetting(QStringLiteral("scheduleEnabled"), false);
            QTRY_COMPARE_WITH_TIMEOUT(status(id), QStringLiteral("seeding"), 8000);

            // Resuming the queue while the schedule blocks must also resume later.
            backend.pauseQueue();
            QTRY_COMPARE_WITH_TIMEOUT(status(id), QStringLiteral("paused"), 5000);
            backend.setSetting(QStringLiteral("scheduleEnabled"), true);
            backend.resumeQueue();
            QCOMPARE(status(id), QStringLiteral("paused"));
            backend.setSetting(QStringLiteral("scheduleEnabled"), false);
            QTRY_COMPARE_WITH_TIMEOUT(status(id), QStringLiteral("seeding"), 8000);

            backend.stopSeeding(id);
            QTRY_COMPARE_WITH_TIMEOUT(status(id), QStringLiteral("completed"), 8000);

            const QString saveDir2 = data.path() + QStringLiteral("/seed2-save");
            const QVariantMap added2 = backend.addDownloadChecked({
                {QStringLiteral("url"), fixture2b.torrentPath}, {QStringLiteral("saveDir"), saveDir2},
                {QStringLiteral("source"), QStringLiteral("manual")}});
            restoredId = added2.value(QStringLiteral("id")).toString();
            QVERIFY(!restoredId.isEmpty());
            QTRY_COMPARE_WITH_TIMEOUT(status(restoredId), QStringLiteral("seeding"), 15000);
            backend.selectDownload(restoredId);
            backend.setDownloadSpeedLimit(restoredId, 4096);
            QCOMPARE(backend.detail().value(QStringLiteral("speedLimit")).toLongLong(), 4096);
        }
        {
            Backend reopened;
            reopened.selectDownload(restoredId);
            QCOMPARE(reopened.detail().value(QStringLiteral("speedLimit")).toLongLong(), 4096);
            QTRY_COMPARE_WITH_TIMEOUT(
                reopened.data(reopened.index(reopened.rowForDownload(restoredId)), Backend::StatusRole).toString(),
                QStringLiteral("seeding"), 12000);
            QVERIFY(QFileInfo::exists(TorrentEngine::privateDirectory() + QLatin1Char('/') + restoredId
                                      + QStringLiteral(".torrent")));
            QVERIFY(QFileInfo::exists(TorrentEngine::privateDirectory() + QLatin1Char('/') + restoredId
                                      + QStringLiteral(".fastresume")));
            reopened.setSetting(QStringLiteral("torrentSeedMode"), QStringLiteral("off"));
            QTRY_COMPARE_WITH_TIMEOUT(
                reopened.data(reopened.index(reopened.rowForDownload(restoredId)), Backend::StatusRole).toString(),
                QStringLiteral("completed"), 8000);

            QSignalSpy portFailSpy(&reopened, &Backend::torrentPortChangeFailed);
            const int previousPort = reopened.settings().value(QStringLiteral("torrentListenPort")).toInt();
            reopened.setSetting(QStringLiteral("torrentListenPort"), 80);
            QCOMPARE(reopened.settings().value(QStringLiteral("torrentListenPort")).toInt(), previousPort);
            QVERIFY(portFailSpy.count() >= 1);
            QTcpServer occupied;
            QVERIFY(occupied.listen(QHostAddress::LocalHost, 0));
            const int occupiedPort = occupied.serverPort();
            reopened.setSetting(QStringLiteral("torrentListenPort"), occupiedPort);
            QTRY_VERIFY_WITH_TIMEOUT(portFailSpy.count() >= 2, 5000);
            QCOMPARE(reopened.settings().value(QStringLiteral("torrentListenPort")).toInt(), previousPort);
            QTcpServer probe;
            QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
            const int freePort = probe.serverPort();
            probe.close();
            reopened.setSetting(QStringLiteral("torrentListenPort"), freePort);
            QTRY_COMPARE_WITH_TIMEOUT(reopened.settings().value(QStringLiteral("torrentListenPort")).toInt(),
                                      freePort, 5000);
        }
        {
            Backend reopenedCompleted;
            const int row = reopenedCompleted.rowForDownload(restoredId);
            QVERIFY(row >= 0);
            QCOMPARE(reopenedCompleted.data(reopenedCompleted.index(row), Backend::StatusRole).toString(),
                     QStringLiteral("completed"));
            reopenedCompleted.selectDownload(restoredId);
            const QVariantList files = reopenedCompleted.detail().value(QStringLiteral("torrentFiles")).toList();
            QVERIFY(!files.isEmpty());
            QCOMPARE(files.first().toMap().value(QStringLiteral("progress")).toDouble(), 1.0);
        }
        {
            QTemporaryDir data3, config3;
            qputenv("CASCADE_DATA_DIR", data3.path().toUtf8());
            qputenv("CASCADE_CONFIG_DIR", config3.path().toUtf8());
            QString pausedSeedId;
            {
                Backend backend;
                backend.setSetting(QStringLiteral("autoResume"), false);
                backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
                backend.setSetting(QStringLiteral("torrentDht"), false);
                backend.setSetting(QStringLiteral("torrentPeX"), false);
                backend.setSetting(QStringLiteral("torrentSeedMode"), QStringLiteral("manual"));
                const QVariantMap added = backend.addDownloadChecked({
                    {QStringLiteral("url"), fixture2b.torrentPath},
                    {QStringLiteral("saveDir"), data3.path() + QStringLiteral("/paused-seed")},
                    {QStringLiteral("source"), QStringLiteral("manual")}});
                pausedSeedId = added.value(QStringLiteral("id")).toString();
                QVERIFY2(!pausedSeedId.isEmpty(), qPrintable(added.value(QStringLiteral("errorMessage")).toString()));
                const int row = backend.rowForDownload(pausedSeedId);
                QTRY_COMPARE_WITH_TIMEOUT(
                    backend.data(backend.index(row), Backend::StatusRole).toString(),
                    QStringLiteral("seeding"), 15000);
            }
            {
                Backend reopened;
                const int row = reopened.rowForDownload(pausedSeedId);
                QVERIFY(row >= 0);
                QCOMPARE(reopened.data(reopened.index(row), Backend::StatusRole).toString(),
                         QStringLiteral("paused"));
                reopened.selectDownload(pausedSeedId);
                QCOMPARE(reopened.detail().value(QStringLiteral("torrentPrevStatus")).toString(),
                         QStringLiteral("seeding"));
                reopened.resumeDownload(pausedSeedId);
                QTRY_COMPARE_WITH_TIMEOUT(
                    reopened.data(reopened.index(reopened.rowForDownload(pausedSeedId)), Backend::StatusRole).toString(),
                    QStringLiteral("seeding"), 8000);
            }
        }
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
#else
        QSKIP("built without libtorrent-rasterbar");
#endif
    }

    void torrentSeedingTargetsOnRestore() {
#ifdef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir data, config, work;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        QTcpServer tracker;
        auto trackerPort = startLocalTracker(&tracker);
        QVERIFY(trackerPort);
        const QString announce = QStringLiteral("http://127.0.0.1:%1/announce").arg(tracker.serverPort());
        const TorrentFixture fixture = makeTorrentFixture(work.path(), QStringLiteral("target.bin"),
            {{QStringLiteral("target.bin"), QByteArray(16 * 1024, 'T')}}, announce);
        quint16 seederPort = 0;
        auto seeder = startTorrentSeeder(fixture.torrentPath, fixture.seedDir, &seederPort);
        *trackerPort = seederPort;
        QString targetId;
        {
            Backend backend;
            backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
            backend.setSetting(QStringLiteral("torrentDht"), false);
            backend.setSetting(QStringLiteral("torrentPeX"), false);
            backend.setSetting(QStringLiteral("torrentSeedMode"), QStringLiteral("time"));
            backend.setSetting(QStringLiteral("torrentSeedMinutes"), 1);
            const QVariantMap added = backend.addDownloadChecked({
                {QStringLiteral("url"), fixture.torrentPath},
                {QStringLiteral("saveDir"), data.path() + QStringLiteral("/time-save")},
                {QStringLiteral("source"), QStringLiteral("manual")}});
            targetId = added.value(QStringLiteral("id")).toString();
            QVERIFY(!targetId.isEmpty());
            QTRY_COMPARE_WITH_TIMEOUT(
                backend.rowForDownload(targetId) < 0 ? QString() : backend.data(backend.index(backend.rowForDownload(targetId)), Backend::StatusRole).toString(),
                QStringLiteral("seeding"), 15000);
        }
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("torrent-target-time"));
            db.setDatabaseName(data.path() + QStringLiteral("/cascade.db"));
            QVERIFY(db.open());
            QSqlQuery query(db);
            query.prepare(QStringLiteral("UPDATE downloads SET torrent_seed_seconds=120 WHERE id=?"));
            query.addBindValue(targetId);
            QVERIFY(query.exec());
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("torrent-target-time"));
        {
            Backend reopened;
            QTRY_COMPARE_WITH_TIMEOUT(
                reopened.data(reopened.index(reopened.rowForDownload(targetId)), Backend::StatusRole).toString(),
                QStringLiteral("completed"), 10000);
            QVERIFY(reopened.data(reopened.index(reopened.rowForDownload(targetId)), Backend::TorrentSeedSecondsRole).toLongLong() >= 120);
        }

        QTemporaryDir data2, config2;
        qputenv("CASCADE_DATA_DIR", data2.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config2.path().toUtf8());
        QString ratioId;
        {
            Backend backend;
            backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
            backend.setSetting(QStringLiteral("torrentDht"), false);
            backend.setSetting(QStringLiteral("torrentPeX"), false);
            backend.setSetting(QStringLiteral("torrentSeedMode"), QStringLiteral("ratio"));
            backend.setSetting(QStringLiteral("torrentSeedRatio"), 1.0);
            const QVariantMap added = backend.addDownloadChecked({
                {QStringLiteral("url"), fixture.torrentPath},
                {QStringLiteral("saveDir"), data2.path() + QStringLiteral("/ratio-save")},
                {QStringLiteral("source"), QStringLiteral("manual")}});
            ratioId = added.value(QStringLiteral("id")).toString();
            QVERIFY(!ratioId.isEmpty());
            QTRY_COMPARE_WITH_TIMEOUT(
                backend.data(backend.index(backend.rowForDownload(ratioId)), Backend::StatusRole).toString(),
                QStringLiteral("seeding"), 15000);
        }
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("torrent-target-ratio"));
            db.setDatabaseName(data2.path() + QStringLiteral("/cascade.db"));
            QVERIFY(db.open());
            QSqlQuery query(db);
            query.prepare(QStringLiteral("UPDATE downloads SET torrent_uploaded=2000, torrent_downloaded=1000 WHERE id=?"));
            query.addBindValue(ratioId);
            QVERIFY(query.exec());
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("torrent-target-ratio"));
        {
            Backend reopened;
            QTRY_COMPARE_WITH_TIMEOUT(
                reopened.data(reopened.index(reopened.rowForDownload(ratioId)), Backend::StatusRole).toString(),
                QStringLiteral("completed"), 10000);
            QVERIFY(reopened.data(reopened.index(reopened.rowForDownload(ratioId)), Backend::TorrentRatioRole).toDouble() >= 1.0);
        }
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
#else
        QSKIP("built without libtorrent-rasterbar");
#endif
    }

    void torrentSessionConfigurationMapping() {
#ifdef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir data;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        TorrentEngine engine;
        engine.start();
        const QVariantMap config{
            {QStringLiteral("listenPort"), 0},
            {QStringLiteral("dht"), false},
            {QStringLiteral("pex"), false},
            {QStringLiteral("lsd"), false},
            {QStringLiteral("upnp"), false},
            {QStringLiteral("natpmp"), false},
            {QStringLiteral("uploadLimit"), 12345},
            {QStringLiteral("downloadLimit"), 54321},
            {QStringLiteral("seedMode"), QStringLiteral("ratio")},
            {QStringLiteral("seedRatio"), 2.5},
            {QStringLiteral("seedMinutes"), 90},
            {QStringLiteral("proxy"),
             QVariantMap{{QStringLiteral("type"), QStringLiteral("socks5")},
                         {QStringLiteral("host"), QStringLiteral("127.0.0.1")},
                         {QStringLiteral("port"), 1080},
                         {QStringLiteral("username"), QStringLiteral("alice")},
                         {QStringLiteral("password"), QStringLiteral("secret")}}}};
        engine.configure(config);
        const QVariantMap snapshot = engine.sessionSnapshot();
        QCOMPARE(snapshot.value(QStringLiteral("dht")).toBool(), false);
        QCOMPARE(snapshot.value(QStringLiteral("pex")).toBool(), false);
        QCOMPARE(snapshot.value(QStringLiteral("lsd")).toBool(), false);
        QCOMPARE(snapshot.value(QStringLiteral("upnp")).toBool(), false);
        QCOMPARE(snapshot.value(QStringLiteral("natpmp")).toBool(), false);
        QCOMPARE(snapshot.value(QStringLiteral("sessionDht")).toBool(), false);
        QCOMPARE(snapshot.value(QStringLiteral("sessionLsd")).toBool(), false);
        QCOMPARE(snapshot.value(QStringLiteral("sessionUpnp")).toBool(), false);
        QCOMPARE(snapshot.value(QStringLiteral("sessionNatpmp")).toBool(), false);
        QCOMPARE(snapshot.value(QStringLiteral("sessionUploadLimit")).toInt(), 12345);
        QCOMPARE(snapshot.value(QStringLiteral("sessionDownloadLimit")).toInt(), 54321);
        QCOMPARE(snapshot.value(QStringLiteral("proxyType")).toInt(),
                 static_cast<int>(lt::settings_pack::socks5_pw));
        QCOMPARE(snapshot.value(QStringLiteral("proxyHost")).toString(), QStringLiteral("127.0.0.1"));
        QCOMPARE(snapshot.value(QStringLiteral("proxyPort")).toInt(), 1080);
        QCOMPARE(snapshot.value(QStringLiteral("proxyUsername")).toString(), QStringLiteral("alice"));
        QCOMPARE(snapshot.value(QStringLiteral("seedMode")).toString(), QStringLiteral("ratio"));
        QCOMPARE(snapshot.value(QStringLiteral("seedRatio")).toDouble(), 2.5);
        QCOMPARE(snapshot.value(QStringLiteral("seedMinutes")).toInt(), 90);
        engine.setProxy(QVariantMap{{QStringLiteral("type"), QStringLiteral("http")},
                                    {QStringLiteral("host"), QStringLiteral("proxy.local")},
                                    {QStringLiteral("port"), 8080}});
        const QVariantMap httpSnap = engine.sessionSnapshot();
        QCOMPARE(httpSnap.value(QStringLiteral("proxyType")).toInt(),
                 static_cast<int>(lt::settings_pack::http));
        QCOMPARE(httpSnap.value(QStringLiteral("proxyHost")).toString(), QStringLiteral("proxy.local"));
        QTcpServer freeProbe;
        QVERIFY(freeProbe.listen(QHostAddress::LocalHost, 0));
        const int freePort = freeProbe.serverPort();
        freeProbe.close();
        QSignalSpy portSpy(&engine, &TorrentEngine::listenPortResult);
        engine.changeListenPort(freePort, 11);
        QCOMPARE(portSpy.count(), 1);
        QCOMPARE(portSpy.at(0).at(2).toBool(), true);
        QVERIFY(engine.sessionSnapshot().value(QStringLiteral("listenInterfaces")).toString()
                    .contains(QString::number(freePort)));
        QTcpServer occupied;
        QVERIFY(occupied.listen(QHostAddress::LocalHost, 0));
        const int occupiedPort = occupied.serverPort();
        engine.changeListenPort(occupiedPort, 12);
        QCOMPARE(portSpy.count(), 2);
        QCOMPARE(portSpy.at(1).at(2).toBool(), false);
        QVERIFY(engine.sessionSnapshot().value(QStringLiteral("listenInterfaces")).toString()
                    .contains(QString::number(freePort)));
        occupied.close();
        engine.setProxy(QVariantMap{{QStringLiteral("type"), QStringLiteral("none")}});
        QVERIFY(engine.sessionSnapshot().value(QStringLiteral("listenInterfaces")).toString()
                    .contains(QString::number(freePort)));
        engine.setGlobalDownloadLimit(0);
        engine.setUploadLimit(0);
        QCOMPARE(engine.sessionSnapshot().value(QStringLiteral("sessionDownloadLimit")).toInt(), 0);
        QCOMPARE(engine.sessionSnapshot().value(QStringLiteral("sessionUploadLimit")).toInt(), 0);
        engine.shutdown();
        qunsetenv("CASCADE_DATA_DIR");
#else
        QSKIP("built without libtorrent-rasterbar");
#endif
    }

    void torrentCliIpcErrorsAndUnsupported() {
        QTemporaryDir data, config, work;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
#ifdef CASCADE_HAVE_LIBTORRENT
        QTcpServer tracker;
        auto trackerPort = startLocalTracker(&tracker);
        QVERIFY(trackerPort);
        const QString announce = QStringLiteral("http://127.0.0.1:%1/announce").arg(tracker.serverPort());
        const TorrentFixture fixture = makeTorrentFixture(work.path(), QStringLiteral("cli.bin"),
            {{QStringLiteral("cli.bin"), QByteArray(4 * 1024, 'C')}}, announce);
        const TorrentFixture fixture2 = makeTorrentFixture(work.path() + QStringLiteral("/two"),
            QStringLiteral("cli2.bin"),
            {{QStringLiteral("cli2.bin"), QByteArray(4 * 1024, 'D')}}, announce);
        const TorrentFixture fixture3 = makeTorrentFixture(work.path() + QStringLiteral("/three"),
            QStringLiteral("cli3.bin"),
            {{QStringLiteral("cli3.bin"), QByteArray(4 * 1024, 'E')}}, announce);
        Backend backend;
        backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
        backend.setSetting(QStringLiteral("torrentDht"), false);

        const QVariantMap invalidMagnet = backend.addDownloadChecked({
            {QStringLiteral("url"), QStringLiteral("magnet:?dn=no-hash")},
            {QStringLiteral("source"), QStringLiteral("cli")}});
        QCOMPARE(invalidMagnet.value(QStringLiteral("errorCode")).toString(), QStringLiteral("invalid_magnet"));
        QCOMPARE(invalidMagnet.value(QStringLiteral("errorMessage")).toString(), QStringLiteral("Invalid torrent link."));

        const QJsonObject missingReply = QJsonDocument::fromJson(backend.handleCommand(
            QStringLiteral("add"),
            {{QStringLiteral("urls"), QVariantList{work.path() + QStringLiteral("/missing.torrent")}},
             {QStringLiteral("paused"), true}}).toUtf8()).object();
        QCOMPARE(missingReply.value(QStringLiteral("ok")).toBool(), false);
        QCOMPARE(missingReply.value(QStringLiteral("count")).toInt(), 0);
        QCOMPARE(missingReply.value(QStringLiteral("errors")).toArray().size(), 1);
        QCOMPARE(missingReply.value(QStringLiteral("errors")).toArray().first().toObject()
                     .value(QStringLiteral("code")).toString(), QStringLiteral("unreadable_torrent"));

        const QJsonObject cliReply = QJsonDocument::fromJson(backend.handleCommand(
            QStringLiteral("add"),
            {{QStringLiteral("urls"), QVariantList{fixture.torrentPath}},
             {QStringLiteral("paused"), true}}).toUtf8()).object();
        QVERIFY2(cliReply.value(QStringLiteral("ok")).toBool(), qPrintable(QJsonDocument(cliReply).toJson()));
        QCOMPARE(cliReply.value(QStringLiteral("count")).toInt(), 1);
        QCOMPARE(cliReply.value(QStringLiteral("errors")).toArray().size(), 0);
        const QString cliId = cliReply.value(QStringLiteral("ids")).toArray().first().toString();
        QVERIFY(!cliId.isEmpty());
        const QJsonObject status = QJsonDocument::fromJson(backend.handleCommand(QStringLiteral("status")).toUtf8()).object();
        bool sawCli = false;
        for (const QJsonValue &value : status.value(QStringLiteral("items")).toArray()) {
            const QJsonObject item = value.toObject();
            if (item.value(QStringLiteral("id")).toString() != cliId)
                continue;
            sawCli = true;
            QCOMPARE(item.value(QStringLiteral("kind")).toString(), QStringLiteral("torrent"));
            QCOMPARE(item.value(QStringLiteral("infoHash")).toString(), fixture.infoHash);
            QCOMPARE(item.value(QStringLiteral("ratio")).toDouble(), 0.0);
            QVERIFY(item.contains(QStringLiteral("uploaded")));
            QVERIFY(item.contains(QStringLiteral("peers")));
            QVERIFY(item.contains(QStringLiteral("seeds")));
            QVERIFY(item.contains(QStringLiteral("seedSeconds")));
        }
        QVERIFY(sawCli);

        const QJsonObject mixedReply = QJsonDocument::fromJson(backend.handleCommand(
            QStringLiteral("add"),
            {{QStringLiteral("urls"), QVariantList{fixture2.torrentPath, QStringLiteral("magnet:?bad")}},
             {QStringLiteral("paused"), true}}).toUtf8()).object();
        QCOMPARE(mixedReply.value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(mixedReply.value(QStringLiteral("count")).toInt(), 1);
        QCOMPARE(mixedReply.value(QStringLiteral("errors")).toArray().size(), 1);
        const QJsonObject mixedError = mixedReply.value(QStringLiteral("errors")).toArray().first().toObject();
        QCOMPARE(mixedError.value(QStringLiteral("code")).toString(), QStringLiteral("invalid_magnet"));
        QCOMPARE(mixedError.value(QStringLiteral("message")).toString(), QStringLiteral("Invalid torrent link."));

        const QJsonObject invalidIpc = askBackendIpc({
            {QStringLiteral("id"), QStringLiteral("i1")},
            {QStringLiteral("type"), QStringLiteral("download")},
            {QStringLiteral("url"), QStringLiteral("magnet:?bad")},
            {QStringLiteral("browser"), QStringLiteral("firefox")}});
        QCOMPARE(invalidIpc.value(QStringLiteral("accepted")).toBool(true), false);
        QCOMPARE(invalidIpc.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("invalid_magnet"));

        backend.setSetting(QStringLiteral("askWhereToSave"), false);
        const QJsonObject acceptedIpc = askBackendIpc({
            {QStringLiteral("id"), QStringLiteral("i2")},
            {QStringLiteral("type"), QStringLiteral("download")},
            {QStringLiteral("url"), fixture3.magnet},
            {QStringLiteral("browser"), QStringLiteral("firefox")}});
        QVERIFY2(acceptedIpc.value(QStringLiteral("accepted")).toBool(),
                 qPrintable(QJsonDocument(acceptedIpc).toJson()));
        QVERIFY(!acceptedIpc.value(QStringLiteral("downloadId")).toString().isEmpty());
        const QJsonObject duplicateIpc = askBackendIpc({
            {QStringLiteral("id"), QStringLiteral("i3")},
            {QStringLiteral("type"), QStringLiteral("download")},
            {QStringLiteral("url"), fixture3.magnet},
            {QStringLiteral("browser"), QStringLiteral("firefox")}});
        QCOMPARE(duplicateIpc.value(QStringLiteral("accepted")).toBool(true), false);
        QCOMPARE(duplicateIpc.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("duplicate_torrent"));
#else
        Backend backend;
        QVERIFY(!backend.torrentsAvailable());
        const QVariantMap result = backend.addDownloadChecked({{QStringLiteral("url"),
            QStringLiteral("magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567")}});
        QCOMPARE(result.value(QStringLiteral("errorCode")).toString(), QStringLiteral("unsupported"));
        QCOMPARE(result.value(QStringLiteral("errorMessage")).toString(),
                 QStringLiteral("Torrent support isn't available in this build."));
        const QJsonObject cliReply = QJsonDocument::fromJson(backend.handleCommand(
            QStringLiteral("add"),
            {{QStringLiteral("urls"), QVariantList{QStringLiteral("magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567")}}})
            .toUtf8()).object();
        QCOMPARE(cliReply.value(QStringLiteral("ok")).toBool(), false);
        QCOMPARE(cliReply.value(QStringLiteral("errors")).toArray().first().toObject()
                     .value(QStringLiteral("code")).toString(), QStringLiteral("unsupported"));
        const QJsonObject ipcReply = askBackendIpc({
            {QStringLiteral("id"), QStringLiteral("u1")},
            {QStringLiteral("type"), QStringLiteral("download")},
            {QStringLiteral("url"), QStringLiteral("magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567")},
            {QStringLiteral("browser"), QStringLiteral("firefox")}});
        QCOMPARE(ipcReply.value(QStringLiteral("accepted")).toBool(true), false);
        QCOMPARE(ipcReply.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("unsupported"));
        QCOMPARE(backend.totalCount(), 0);
#endif
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void torrentDialogsLoadCleanly() {
        QTemporaryDir data, config, themeDir;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        Translator translator(themeDir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(themeDir.path());
        Backend backend;
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("icon"), new IconImageProvider());
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("startHidden", false);
        engine.rootContext()->setContextProperty("trayAvailable", false);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QVERIFY(QMetaObject::invokeMethod(window, "openSettings", Q_ARG(QVariant, QStringLiteral("settings"))));
        QObject *settings = nullptr;
        QTRY_VERIFY((settings = window->findChild<QObject *>("settingsDialog")) != nullptr);
        QTRY_VERIFY(settings->property("visible").toBool());
        QCOMPARE(settings->property("tab").toInt(), 0);
        QCOMPARE(settings->property("pageTabs").toList().size(), 6);
        QVERIFY(QMetaObject::invokeMethod(settings, "openPage", Q_ARG(QVariant, QStringLiteral("browserIntegration"))));
        QTRY_COMPARE(settings->property("tab").toInt(), 4);
        QMetaObject::invokeMethod(settings, "openPage", Q_ARG(QVariant, QStringLiteral("settings")));
        QTRY_COMPARE(settings->property("tab").toInt(), 0);
        settings->setProperty("tab", 3);
        QTRY_COMPARE(settings->property("tab").toInt(), backend.torrentsAvailable() ? 3 : 0);
        if (backend.torrentsAvailable()) {
            QObject *torrentPage = settings->findChild<QObject *>("torrentPage");
            QVERIFY(torrentPage != nullptr);
            QVariant parsed;
            QVERIFY(QMetaObject::invokeMethod(settings, "parsePositiveDecimal",
                                              Q_RETURN_ARG(QVariant, parsed), Q_ARG(QVariant, QStringLiteral("1,5"))));
            QCOMPARE(parsed.toDouble(), 1.5);
            QVERIFY(QMetaObject::invokeMethod(settings, "parsePositiveDecimal",
                                              Q_RETURN_ARG(QVariant, parsed), Q_ARG(QVariant, QStringLiteral("1abc"))));
            QVERIFY(qIsNaN(parsed.toDouble()));
            QVERIFY(QMetaObject::invokeMethod(settings, "parseNonNegativeInt",
                                              Q_RETURN_ARG(QVariant, parsed), Q_ARG(QVariant, QStringLiteral("0"))));
            QCOMPARE(parsed.toInt(), 0);
            QVERIFY(QMetaObject::invokeMethod(settings, "parseNonNegativeInt",
                                              Q_RETURN_ARG(QVariant, parsed), Q_ARG(QVariant, QStringLiteral("-1"))));
            QVERIFY(qIsNaN(parsed.toDouble()));
            settings->setProperty("torrentRatioError", QStringLiteral("stale"));
            settings->setProperty("ratioDraft", QStringLiteral("bad"));
            QMetaObject::invokeMethod(settings, "openPage", Q_ARG(QVariant, QStringLiteral("settings")));
            QTRY_COMPARE(settings->property("torrentRatioError").toString(), QString());
            QCOMPARE(settings->property("ratioDraft").toString(), QStringLiteral("1"));
        }
        QMetaObject::invokeMethod(settings, "close");

        auto *add = window->findChild<QObject *>("addDialog");
        QVERIFY(add);
        QMetaObject::invokeMethod(add, "openManual");
        QTRY_VERIFY(add->property("visible").toBool());
        QObject *choose = nullptr;
        for (QObject *child : add->findChildren<QObject *>())
            if (child->objectName() == QStringLiteral("chooseTorrentButton"))
                choose = child;
        QVERIFY(choose != nullptr);
        QCOMPARE(choose->property("visible").toBool(), backend.torrentsAvailable());
        QMetaObject::invokeMethod(add, "close");
        QTRY_VERIFY(!add->property("visible").toBool());

        const QVariant filters = PortalDirectoryPicker::torrentFileFilters();
        QVERIFY(filters.isValid());
        QCOMPARE(QByteArray(QDBusMetaType::typeToSignature(filters.metaType())),
                 QByteArray("a(sa(us))"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void torrentMagnetCollisionSkipPreservesExisting() {
#ifdef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir data, config, work;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        QTcpServer tracker;
        auto trackerPort = startLocalTracker(&tracker);
        QVERIFY(trackerPort);
        const QString announce = QStringLiteral("http://127.0.0.1:%1/announce").arg(tracker.serverPort());
        const TorrentFixture fixture = makeTorrentFixture(work.path(), QStringLiteral("collide.bin"),
            {{QStringLiteral("collide.bin"), QByteArray(4 * 1024, 'K')}}, announce);
        quint16 seederPort = 0;
        auto seeder = startTorrentSeeder(fixture.torrentPath, fixture.seedDir, &seederPort);
        *trackerPort = seederPort;
        Backend backend;
        backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
        backend.setSetting(QStringLiteral("torrentDht"), false);
        backend.setSetting(QStringLiteral("torrentPeX"), false);
        const QString saveDir = data.path() + QStringLiteral("/collide-save");
        QVERIFY(QDir().mkpath(saveDir));
        QVERIFY(write(saveDir + QStringLiteral("/collide.bin"), "keep-me"));
        const QVariantMap fields{{QStringLiteral("url"), fixture.magnet},
                                 {QStringLiteral("saveDir"), saveDir},
                                 {QStringLiteral("source"), QStringLiteral("manual")}};
        backend.setSetting(QStringLiteral("duplicateAction"), QStringLiteral("skip"));
        const QVariantMap first = backend.addDownloadChecked(fields);
        const QString firstId = first.value(QStringLiteral("id")).toString();
        QVERIFY(!firstId.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(backend.rowForDownload(firstId) < 0, 8000);
        QCOMPARE(backend.totalCount(), 0);
        QFile kept(saveDir + QStringLiteral("/collide.bin"));
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QCOMPARE(kept.readAll(), QByteArray("keep-me"));

        backend.setSetting(QStringLiteral("duplicateAction"), QStringLiteral("ask"));
        QSignalSpy dupSpy(&backend, &Backend::duplicateDetected);
        const QVariantMap second = backend.addDownloadChecked(fields);
        const QString secondId = second.value(QStringLiteral("id")).toString();
        QVERIFY(!secondId.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(dupSpy.count(), 1, 12000);
        QVERIFY(backend.resolveDuplicate(QStringLiteral("skip"), {}).isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(backend.rowForDownload(secondId) < 0, 8000);
        QCOMPARE(backend.totalCount(), 0);
        QFile keptAgain(saveDir + QStringLiteral("/collide.bin"));
        QVERIFY(keptAgain.open(QIODevice::ReadOnly));
        QCOMPARE(keptAgain.readAll(), QByteArray("keep-me"));
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
#else
        QSKIP("built without libtorrent-rasterbar");
#endif
    }

    void torrentSchemaMigrationFromV2() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        const QString recordId = QStringLiteral("migration-record");
        {
            Backend backend;
            const QString id = backend.addDownload({
                {QStringLiteral("url"), QStringLiteral("https://example.com/legacy.zip")},
                {QStringLiteral("saveDir"), data.path()},
                {QStringLiteral("fileName"), QStringLiteral("legacy.zip")},
                {QStringLiteral("source"), QStringLiteral("batch")},
                {QStringLiteral("start"), false}});
            QVERIFY(!id.isEmpty());
        }
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                        QStringLiteral("migration-v2"));
            db.setDatabaseName(data.path() + QStringLiteral("/cascade.db"));
            QVERIFY(db.open());
            QSqlQuery query(db);
            for (const QString &column : {QStringLiteral("info_hash"), QStringLiteral("torrent_path"),
                                          QStringLiteral("torrent_files"), QStringLiteral("torrent_uploaded"),
                                          QStringLiteral("torrent_downloaded"), QStringLiteral("torrent_seed_seconds"),
                                          QStringLiteral("torrent_prev_status"),
                                          QStringLiteral("torrent_payload_complete"),
                                          QStringLiteral("info_hash_v1"), QStringLiteral("info_hash_v2")}) {
                QVERIFY2(query.exec(QStringLiteral("ALTER TABLE downloads DROP COLUMN %1").arg(column)),
                         qPrintable(query.lastError().text()));
            }
            QVERIFY(query.exec(QStringLiteral("PRAGMA user_version = 2")));
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("migration-v2"));
        {
            Backend reopened;
            QCOMPARE(reopened.totalCount(), 1);
            const int row = reopened.rowForDownload(reopened.idAtRow(0));
            QVERIFY(row >= 0);
            QCOMPARE(reopened.data(reopened.index(row), Backend::FileNameRole).toString(), QStringLiteral("legacy.zip"));
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                        QStringLiteral("migration-check"));
            db.setDatabaseName(data.path() + QStringLiteral("/cascade.db"));
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec(QStringLiteral("PRAGMA user_version")));
            QVERIFY(query.next());
            QCOMPARE(query.value(0).toInt(), 3);
            QStringList columns;
            QVERIFY(query.exec(QStringLiteral("PRAGMA table_info(downloads)")));
            while (query.next())
                columns << query.value(1).toString();
            QVERIFY(columns.contains(QStringLiteral("info_hash")));
            QVERIFY(columns.contains(QStringLiteral("torrent_hash_v1")) || columns.contains(QStringLiteral("info_hash_v1")));
            QVERIFY(columns.contains(QStringLiteral("torrent_payload_complete")));
            db.close();
            Q_UNUSED(recordId);
        }
        QSqlDatabase::removeDatabase(QStringLiteral("migration-check"));
        {
            Backend reopenedAgain;
            QCOMPARE(reopenedAgain.totalCount(), 1);
        }
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void cliValidationRejectsInvalidInputsBeforeSpawn() {
        QTemporaryDir work;
        const QString missing = work.path() + QStringLiteral("/missing.torrent");
        const CliValidation::Result missingResult = CliValidation::validateAddUrls({missing});
        QCOMPARE(missingResult.ok, false);
        QCOMPARE(missingResult.errors.size(), 1);
        QCOMPARE(missingResult.errors.first().toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("unreadable_torrent"));
        const QString notTorrent = work.path() + QStringLiteral("/archive.zip");
        QVERIFY(write(notTorrent, "not a torrent"));
        const CliValidation::Result wrongFile = CliValidation::validateAddUrls({notTorrent});
        QCOMPARE(wrongFile.ok, false);
        QCOMPARE(wrongFile.errors.first().toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("invalid_link"));
        const CliValidation::Result badLink = CliValidation::validateAddUrls({QStringLiteral("not-a-link")});
        QCOMPARE(badLink.ok, false);
        const CliValidation::Result good = CliValidation::validateAddUrls(
            {QStringLiteral("https://example.com/file.zip")});
        QCOMPARE(good.ok, true);
        QVERIFY(good.hasValid);
        const CliValidation::Result batchBad = CliValidation::validateBatchText(notTorrent);
        QCOMPARE(batchBad.ok, false);
        QCOMPARE(batchBad.errors.first().toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("invalid_link"));
        const CliValidation::Result batchMagnet = CliValidation::validateBatchText(
            QStringLiteral("magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567"));
#ifdef CASCADE_HAVE_LIBTORRENT
        QCOMPARE(batchMagnet.ok, true);
        const CliValidation::Result badMagnet = CliValidation::validateAddUrls({QStringLiteral("magnet:?bad")});
        QCOMPARE(badMagnet.ok, false);
        QCOMPARE(badMagnet.errors.first().toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("invalid_magnet"));
        const QString torrentPath = work.path() + QStringLiteral("/valid.torrent");
        QVERIFY(write(torrentPath, makeRawTorrent(QStringLiteral("valid"), {QStringLiteral("file.bin")}, 4)));
        const CliValidation::Result localTorrent = CliValidation::validateAddUrls({torrentPath});
        QCOMPARE(localTorrent.ok, true);
        const CliValidation::Result batchTorrent = CliValidation::validateBatchText(torrentPath);
        QCOMPARE(batchTorrent.ok, false);
        QCOMPARE(batchTorrent.errors.first().toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("invalid_link"));
#else
        QCOMPARE(batchMagnet.ok, false);
        QCOMPARE(batchMagnet.errors.first().toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("unsupported"));
#endif
    }

    void torrentRestoreRejectsSymlinkedSaveDir() {
#ifdef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir data, config, work, outside;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        QTcpServer tracker;
        auto trackerPort = startLocalTracker(&tracker);
        QVERIFY(trackerPort);
        const QString announce = QStringLiteral("http://127.0.0.1:%1/announce").arg(tracker.serverPort());
        const TorrentFixture fixture = makeTorrentFixture(work.path(), QStringLiteral("restore.bin"),
            {{QStringLiteral("restore.bin"), QByteArray(8 * 1024, 'R')}}, announce);
        const QString saveDir = data.path() + QStringLiteral("/restore-save");
        QVERIFY(QDir().mkpath(saveDir));
        QString id;
        {
            Backend backend;
            backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
            backend.setSetting(QStringLiteral("torrentDht"), false);
            backend.setSetting(QStringLiteral("torrentPeX"), false);
            const QVariantMap added = backend.addDownloadChecked({
                {QStringLiteral("url"), fixture.torrentPath},
                {QStringLiteral("saveDir"), saveDir},
                {QStringLiteral("source"), QStringLiteral("manual")},
                {QStringLiteral("start"), false}});
            id = added.value(QStringLiteral("id")).toString();
            QVERIFY2(!id.isEmpty(), qPrintable(added.value(QStringLiteral("errorMessage")).toString()));
        }
        QVERIFY(QDir(saveDir).removeRecursively());
        QVERIFY(QFile::link(outside.path(), saveDir));
        {
            Backend reopened;
            reopened.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
            reopened.setSetting(QStringLiteral("torrentDht"), false);
            reopened.setSetting(QStringLiteral("torrentPeX"), false);
            reopened.resumeDownload(id);
            QTRY_COMPARE_WITH_TIMEOUT(
                reopened.data(reopened.index(reopened.rowForDownload(id)), Backend::StatusRole).toString(),
                QStringLiteral("failed"), 5000);
            reopened.selectDownload(id);
            QCOMPARE(reopened.detail().value(QStringLiteral("errorCode")).toString(),
                     QStringLiteral("invalid_torrent_path"));
            QVERIFY(!QFileInfo::exists(outside.path() + QStringLiteral("/restore.bin")));
        }
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
#else
        QSKIP("built without libtorrent-rasterbar");
#endif
    }

    void torrentTrailingSlashSymlinkSaveDirRejected() {
#ifdef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir data, config, work;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        const TorrentFixture fixture = makeTorrentFixture(work.path(), QStringLiteral("probe.bin"),
            {{QStringLiteral("probe.bin"), QByteArray(4096, 'P')}},
            QStringLiteral("http://127.0.0.1:9/announce"));
        const QString realDir = data.path() + QStringLiteral("/real");
        QVERIFY(QDir().mkpath(realDir));
        QVERIFY(write(realDir + QStringLiteral("/probe.bin"), "outside"));
        const QString linkPath = data.path() + QStringLiteral("/link");
        QVERIFY(QFile::link(realDir, linkPath));
        QString id;
        {
            Backend backend;
            backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
            for (const QString &suffix : {QStringLiteral("/"), QStringLiteral("/.")}) {
                const QVariantMap result = backend.addDownloadChecked({
                    {QStringLiteral("url"), fixture.torrentPath},
                    {QStringLiteral("saveDir"), linkPath + suffix},
                    {QStringLiteral("source"), QStringLiteral("manual")},
                    {QStringLiteral("start"), false}});
                QCOMPARE(result.value(QStringLiteral("errorCode")).toString(),
                         QStringLiteral("invalid_torrent_path"));
                QVERIFY(result.value(QStringLiteral("id")).toString().isEmpty());
                QVERIFY(QFileInfo::exists(realDir + QStringLiteral("/probe.bin")));
                QCOMPARE(backend.totalCount(), 0);
            }
            const QVariantMap added = backend.addDownloadChecked({
                {QStringLiteral("url"), fixture.torrentPath},
                {QStringLiteral("saveDir"), data.path() + QStringLiteral("/safe-save")},
                {QStringLiteral("source"), QStringLiteral("manual")},
                {QStringLiteral("start"), false}});
            id = added.value(QStringLiteral("id")).toString();
            QVERIFY2(!id.isEmpty(), qPrintable(added.value(QStringLiteral("errorMessage")).toString()));
        }
        for (const QString &suffix : {QStringLiteral("/"), QStringLiteral("/.")}) {
            {
                QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                            QStringLiteral("trailing-slash-symlink-db"));
                db.setDatabaseName(data.path() + QStringLiteral("/cascade.db"));
                QVERIFY(db.open());
                QSqlQuery query(db);
                query.prepare(QStringLiteral("UPDATE downloads SET save_dir=? WHERE id=?"));
                query.addBindValue(linkPath + suffix);
                query.addBindValue(id);
                QVERIFY(query.exec());
                db.close();
            }
            QSqlDatabase::removeDatabase(QStringLiteral("trailing-slash-symlink-db"));
            Backend reopened;
            reopened.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
            QSignalSpy toastSpy(&reopened, &Backend::toast);
            reopened.removeDownload(id, true);
            QTRY_VERIFY_WITH_TIMEOUT(toastSpy.count() >= 1, 5000);
            QVERIFY(reopened.rowForDownload(id) >= 0);
            QVERIFY(QFileInfo::exists(realDir + QStringLiteral("/probe.bin")));
        }
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
#else
        QSKIP("built without libtorrent-rasterbar");
#endif
    }

    void torrentImportQueueItemResolvesFileUrl() {
#ifdef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir data, config, work;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        const QString torrentPath = work.path() + QStringLiteral("/import.torrent");
        QVERIFY(write(torrentPath, makeRawTorrent(QStringLiteral("imported"), {QStringLiteral("file.bin")}, 4)));
        Backend backend;
        const QVariantMap imported = backend.addDownloadChecked({
            {QStringLiteral("url"), QUrl::fromLocalFile(torrentPath).toString()},
            {QStringLiteral("kind"), QStringLiteral("torrent")},
            {QStringLiteral("saveDir"), data.path() + QStringLiteral("/import-save")},
            {QStringLiteral("source"), QStringLiteral("import")},
            {QStringLiteral("start"), false}});
        QVERIFY2(!imported.value(QStringLiteral("id")).toString().isEmpty(),
                 qPrintable(imported.value(QStringLiteral("errorMessage")).toString()));
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
#else
        QSKIP("built without libtorrent-rasterbar");
#endif
    }

    void torrentPendingCollisionRestoreDoesNotStart() {
#ifdef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir data, config, work;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        const QString torrentPath = work.path() + QStringLiteral("/pending.torrent");
        QVERIFY(write(torrentPath, makeRawTorrent(QStringLiteral("pending"), {QStringLiteral("file.bin")}, 4)));
        QString id;
        {
            Backend backend;
            const QVariantMap added = backend.addDownloadChecked({
                {QStringLiteral("url"), torrentPath},
                {QStringLiteral("saveDir"), data.path() + QStringLiteral("/pending-save")},
                {QStringLiteral("source"), QStringLiteral("manual")},
                {QStringLiteral("start"), false}});
            id = added.value(QStringLiteral("id")).toString();
            QVERIFY2(!id.isEmpty(), qPrintable(added.value(QStringLiteral("errorMessage")).toString()));
        }
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                        QStringLiteral("pending-collision-restore"));
            db.setDatabaseName(data.path() + QStringLiteral("/cascade.db"));
            QVERIFY(db.open());
            QSqlQuery query(db);
            query.prepare(QStringLiteral(
                "UPDATE downloads SET status='queued', error_code='path_conflict', error='' WHERE id=?"));
            query.addBindValue(id);
            QVERIFY(query.exec());
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("pending-collision-restore"));
        {
            Backend reopened;
            const int row = reopened.rowForDownload(id);
            QVERIFY(row >= 0);
            QCOMPARE(reopened.data(reopened.index(row), Backend::StatusRole).toString(),
                     QStringLiteral("failed"));
            reopened.selectDownload(id);
            QCOMPARE(reopened.detail().value(QStringLiteral("errorCode")).toString(),
                     QStringLiteral("path_conflict"));
            QVERIFY(!reopened.detail().value(QStringLiteral("error")).toString().isEmpty());
        }
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
#else
        QSKIP("built without libtorrent-rasterbar");
#endif
    }

    void torrentRecordsHiddenWithoutLibtorrent() {
#ifndef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        QString id;
        {
            Backend backend;
            id = backend.addDownload({
                {QStringLiteral("url"), QStringLiteral("https://example.com/hidden.zip")},
                {QStringLiteral("saveDir"), data.path()},
                {QStringLiteral("fileName"), QStringLiteral("hidden.zip")},
                {QStringLiteral("source"), QStringLiteral("batch")},
                {QStringLiteral("start"), false}});
            QVERIFY(!id.isEmpty());
        }
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                        QStringLiteral("hidden-torrent-db"));
            db.setDatabaseName(data.path() + QStringLiteral("/cascade.db"));
            QVERIFY(db.open());
            QSqlQuery query(db);
            query.prepare(QStringLiteral("UPDATE downloads SET kind='torrent', info_hash='deadbeef' WHERE id=?"));
            query.addBindValue(id);
            QVERIFY(query.exec());
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("hidden-torrent-db"));
        {
            Backend reopened;
            QCOMPARE(reopened.totalCount(), 0);
            QCOMPARE(reopened.rowForDownload(id), -1);
        }
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
#else
        QSKIP("only relevant without libtorrent-rasterbar");
#endif
    }

    void torrentIpcDuplicateMatchesAnyHash() {
#ifdef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir data, config, work;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        const TorrentFixture fixture = makeTorrentFixture(work.path(), QStringLiteral("ipcdup.bin"),
            {{QStringLiteral("ipcdup.bin"), QByteArray(2048, 'I')}},
            QStringLiteral("http://127.0.0.1:9/announce"));
        const QString v2Hash = QStringLiteral("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
        QString id;
        {
            Backend backend;
            backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
            const QVariantMap added = backend.addDownloadChecked({
                {QStringLiteral("url"), fixture.torrentPath},
                {QStringLiteral("saveDir"), data.path() + QStringLiteral("/ipcdup-save")},
                {QStringLiteral("source"), QStringLiteral("manual")},
                {QStringLiteral("start"), false}});
            id = added.value(QStringLiteral("id")).toString();
            QVERIFY2(!id.isEmpty(), qPrintable(added.value(QStringLiteral("errorMessage")).toString()));
        }
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                        QStringLiteral("ipcdup-v2-db"));
            db.setDatabaseName(data.path() + QStringLiteral("/cascade.db"));
            QVERIFY(db.open());
            QSqlQuery query(db);
            query.prepare(QStringLiteral("UPDATE downloads SET info_hash_v2=? WHERE id=?"));
            query.addBindValue(v2Hash);
            query.addBindValue(id);
            QVERIFY(query.exec());
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("ipcdup-v2-db"));
        {
            Backend reopened;
            reopened.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
            reopened.setSetting(QStringLiteral("askWhereToSave"), true);
            QSignalSpy requested(&reopened, &Backend::downloadRequested);
            const QJsonObject reply = askBackendIpc({
                {QStringLiteral("id"), QStringLiteral("ipc-dup-v2")},
                {QStringLiteral("type"), QStringLiteral("download")},
                {QStringLiteral("url"),
                 QStringLiteral("magnet:?xt=urn:btmh:1220") + v2Hash + QStringLiteral("&dn=ipcdup.bin")},
                {QStringLiteral("browser"), QStringLiteral("firefox")}});
            QCOMPARE(reply.value(QStringLiteral("accepted")).toBool(true), false);
            QCOMPARE(reply.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                     QStringLiteral("duplicate_torrent"));
            QCOMPARE(requested.count(), 0);
        }
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
#else
        QSKIP("built without libtorrent-rasterbar");
#endif
    }

    void openLinksDesktopTorrentPopupFlow() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
#ifdef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir work;
        const TorrentFixture fixture = makeTorrentFixture(work.path(), QStringLiteral("desktop.bin"),
            {{QStringLiteral("desktop.bin"), QByteArray(2048, 'D')}},
            QStringLiteral("http://127.0.0.1:9/announce"));
        Backend backend;
        backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
        backend.setSetting(QStringLiteral("askWhereToSave"), false);
        QSignalSpy requested(&backend, &Backend::downloadRequested);
        QSignalSpy shown(&backend, &Backend::showRequested);
        const QJsonObject reply = QJsonDocument::fromJson(backend.handleCommand(
            QStringLiteral("open-links"),
            {{QStringLiteral("urls"), QVariantList{fixture.magnet}}}).toUtf8()).object();
        QCOMPARE(reply.value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(reply.value(QStringLiteral("count")).toInt(), 1);
        QCOMPARE(shown.count(), 0);
        QCOMPARE(requested.count(), 1);
        const QVariantMap payload = requested.first().at(0).toMap();
        QCOMPARE(payload.value(QStringLiteral("kind")).toString(), QStringLiteral("torrent"));
        QCOMPARE(payload.value(QStringLiteral("url")).toString(), fixture.magnet);
        QCOMPARE(payload.value(QStringLiteral("fileName")).toString(), QStringLiteral("desktop.bin"));
        QCOMPARE(payload.value(QStringLiteral("source")).toString(), QStringLiteral("desktop"));
        QCOMPARE(backend.pendingDownload().value(QStringLiteral("url")).toString(), fixture.magnet);
        QCOMPARE(backend.totalCount(), 0);

        const QString id = backend.acceptDownload({
            {QStringLiteral("start"), false},
            {QStringLiteral("saveDir"), data.path() + QStringLiteral("/desktop-save")}});
        QVERIFY(!id.isEmpty());
        QVERIFY(backend.pendingDownload().isEmpty());
        QCOMPARE(backend.totalCount(), 1);
        const int row = backend.rowForDownload(id);
        QCOMPARE(backend.data(backend.index(row), Backend::KindRole).toString(), QStringLiteral("torrent"));
        QCOMPARE(backend.data(backend.index(row), Backend::StatusRole).toString(), QStringLiteral("paused"));

        const QJsonObject duplicate = QJsonDocument::fromJson(backend.handleCommand(
            QStringLiteral("open-links"),
            {{QStringLiteral("urls"), QVariantList{fixture.magnet}}}).toUtf8()).object();
        QCOMPARE(duplicate.value(QStringLiteral("ok")).toBool(), false);
        QCOMPARE(duplicate.value(QStringLiteral("error")).toString(),
                 QStringLiteral("This torrent is already in your list."));
        QCOMPARE(requested.count(), 1);
        QCOMPARE(backend.totalCount(), 1);

        const QJsonObject invalid = QJsonDocument::fromJson(backend.handleCommand(
            QStringLiteral("open-links"),
            {{QStringLiteral("urls"), QVariantList{QStringLiteral("not a link")}}}).toUtf8()).object();
        QCOMPARE(invalid.value(QStringLiteral("ok")).toBool(), false);
        QCOMPARE(invalid.value(QStringLiteral("error")).toString(),
                 QStringLiteral("That is not a downloadable link."));
        QCOMPARE(requested.count(), 1);

        backend.removeDownload(id, false);
        QTRY_VERIFY_WITH_TIMEOUT(backend.rowForDownload(id) < 0, 5000);
#else
        Backend backend;
        QSignalSpy requested(&backend, &Backend::downloadRequested);
        QSignalSpy shown(&backend, &Backend::showRequested);
        const QJsonObject reply = QJsonDocument::fromJson(backend.handleCommand(
            QStringLiteral("open-links"),
            {{QStringLiteral("urls"), QVariantList{
                QStringLiteral("magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567")}}})
            .toUtf8()).object();
        QCOMPARE(reply.value(QStringLiteral("ok")).toBool(), false);
        QCOMPARE(reply.value(QStringLiteral("error")).toString(),
                 QStringLiteral("Torrent support isn't available in this build."));
        QCOMPARE(requested.count(), 0);
        QCOMPARE(shown.count(), 0);
#endif
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void addLinkIpcTorrentAndQueue() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        Backend backend;
        backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
        QSignalSpy requested(&backend, &Backend::downloadRequested);
        QSignalSpy shown(&backend, &Backend::showRequested);
        const QJsonObject hello = askBackendIpc({{QStringLiteral("id"), QStringLiteral("hl")},
                                                  {QStringLiteral("type"), QStringLiteral("hello")},
                                                  {QStringLiteral("protocol"), 1},
                                                  {QStringLiteral("browser"), QStringLiteral("brave")}});
        QVERIFY(hello.value(QStringLiteral("capabilities")).toArray().contains(QStringLiteral("addLink")));
        const QJsonObject status = askBackendIpc({{QStringLiteral("id"), QStringLiteral("st")},
                                                   {QStringLiteral("type"), QStringLiteral("status")}});
        QVERIFY(status.value(QStringLiteral("capabilities")).toArray().contains(QStringLiteral("addLink")));
#ifdef CASCADE_HAVE_LIBTORRENT
        QTemporaryDir work;
        const TorrentFixture fixture = makeTorrentFixture(work.path(), QStringLiteral("addlink.bin"),
            {{QStringLiteral("addlink.bin"), QByteArray(2048, 'A')}},
            QStringLiteral("http://127.0.0.1:9/announce"));
        const QJsonObject reply = askBackendIpc({
            {QStringLiteral("id"), QStringLiteral("a1")},
            {QStringLiteral("type"), QStringLiteral("addLink")},
            {QStringLiteral("url"), fixture.magnet},
            {QStringLiteral("pageUrl"), QStringLiteral("https://example.com/page")},
            {QStringLiteral("referrer"), QStringLiteral("https://example.com/")},
            {QStringLiteral("userAgent"), QStringLiteral("TestBrowser/1.0")},
            {QStringLiteral("incognito"), true},
            {QStringLiteral("browser"), QStringLiteral("brave")}});
        QCOMPARE(reply.value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(reply.value(QStringLiteral("accepted")).toBool(), true);
        QCOMPARE(reply.value(QStringLiteral("kind")).toString(), QStringLiteral("torrent"));
        QCOMPARE(reply.value(QStringLiteral("fileName")).toString(), QStringLiteral("addlink.bin"));
        QCOMPARE(shown.count(), 0);
        QCOMPARE(requested.count(), 1);
        const QVariantMap payload = requested.first().at(0).toMap();
        QCOMPARE(payload.value(QStringLiteral("kind")).toString(), QStringLiteral("torrent"));
        QCOMPARE(payload.value(QStringLiteral("url")).toString(), fixture.magnet);
        QCOMPARE(payload.value(QStringLiteral("fileName")).toString(), QStringLiteral("addlink.bin"));
        QCOMPARE(payload.value(QStringLiteral("source")).toString(), QStringLiteral("browser"));
        QCOMPARE(payload.value(QStringLiteral("pageUrl")).toString(), QStringLiteral("https://example.com/page"));
        QCOMPARE(payload.value(QStringLiteral("referrer")).toString(), QStringLiteral("https://example.com/"));
        QCOMPARE(payload.value(QStringLiteral("userAgent")).toString(), QStringLiteral("TestBrowser/1.0"));
        QCOMPARE(payload.value(QStringLiteral("incognito")).toBool(), true);
        QCOMPARE(backend.pendingDownload().value(QStringLiteral("url")).toString(), fixture.magnet);
        QCOMPARE(backend.totalCount(), 0);

        const QString torrentId = backend.acceptDownload({
            {QStringLiteral("start"), false},
            {QStringLiteral("saveDir"), data.path() + QStringLiteral("/addlink-save")}});
        QVERIFY(!torrentId.isEmpty());
        QCOMPARE(backend.totalCount(), 1);
        QVERIFY(backend.pendingDownload().isEmpty());

        const QJsonObject duplicate = askBackendIpc({
            {QStringLiteral("id"), QStringLiteral("a2")},
            {QStringLiteral("type"), QStringLiteral("addLink")},
            {QStringLiteral("url"), fixture.magnet},
            {QStringLiteral("browser"), QStringLiteral("brave")}});
        QCOMPARE(duplicate.value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(duplicate.value(QStringLiteral("accepted")).toBool(), false);
        QCOMPARE(duplicate.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("duplicate_torrent"));
        QCOMPARE(requested.count(), 1);

        const QJsonObject invalid = askBackendIpc({
            {QStringLiteral("id"), QStringLiteral("a3")},
            {QStringLiteral("type"), QStringLiteral("addLink")},
            {QStringLiteral("url"), QStringLiteral("magnet:?bad")},
            {QStringLiteral("browser"), QStringLiteral("brave")}});
        QCOMPARE(invalid.value(QStringLiteral("accepted")).toBool(true), false);
        QCOMPARE(invalid.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("invalid_magnet"));
        QCOMPARE(requested.count(), 1);

        const QString magnetA = QStringLiteral(
            "magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567&dn=QueuedA");
        const QString magnetB = QStringLiteral(
            "magnet:?xt=urn:btih:fedcba9876543210fedcba9876543210fedcba98&dn=QueuedB");
        const QJsonObject queuedA = askBackendIpc({
            {QStringLiteral("id"), QStringLiteral("q1")},
            {QStringLiteral("type"), QStringLiteral("addLink")},
            {QStringLiteral("url"), magnetA},
            {QStringLiteral("browser"), QStringLiteral("brave")}});
        QCOMPARE(queuedA.value(QStringLiteral("accepted")).toBool(), true);
        QCOMPARE(queuedA.value(QStringLiteral("fileName")).toString(), QStringLiteral("QueuedA"));
        QCOMPARE(requested.count(), 2);
        const QJsonObject queuedB = askBackendIpc({
            {QStringLiteral("id"), QStringLiteral("q2")},
            {QStringLiteral("type"), QStringLiteral("addLink")},
            {QStringLiteral("url"), magnetB},
            {QStringLiteral("browser"), QStringLiteral("brave")}});
        QCOMPARE(queuedB.value(QStringLiteral("accepted")).toBool(), true);
        QCOMPARE(queuedB.value(QStringLiteral("fileName")).toString(), QStringLiteral("QueuedB"));
        QCOMPARE(requested.count(), 2);
        QCOMPARE(backend.pendingDownload().value(QStringLiteral("fileName")).toString(), QStringLiteral("QueuedA"));
        backend.dismissPendingDownload();
        QTRY_COMPARE_WITH_TIMEOUT(requested.count(), 3, 2000);
        QCOMPARE(backend.pendingDownload().value(QStringLiteral("fileName")).toString(), QStringLiteral("QueuedB"));
        backend.dismissPendingDownload();
        QTRY_VERIFY(backend.pendingDownload().isEmpty());

        backend.removeDownload(torrentId, false);
        QTRY_VERIFY_WITH_TIMEOUT(backend.rowForDownload(torrentId) < 0, 5000);
#else
        const QJsonObject reply = askBackendIpc({
            {QStringLiteral("id"), QStringLiteral("a1")},
            {QStringLiteral("type"), QStringLiteral("addLink")},
            {QStringLiteral("url"),
             QStringLiteral("magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567")},
            {QStringLiteral("browser"), QStringLiteral("brave")}});
        QCOMPARE(reply.value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(reply.value(QStringLiteral("accepted")).toBool(), false);
        QCOMPARE(reply.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("unsupported"));
        QCOMPARE(requested.count(), 0);
        QCOMPARE(shown.count(), 0);
#endif
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void addLinkIpcHttpMetadata() {
        QTemporaryDir data, config;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        Backend backend;
        backend.setSetting(QStringLiteral("proxyMode"), QStringLiteral("none"));
        QSignalSpy requested(&backend, &Backend::downloadRequested);
        QSignalSpy shown(&backend, &Backend::showRequested);
        QTcpServer headServer;
        QVERIFY(headServer.listen(QHostAddress::LocalHost));
        QByteArray headRequest;
        QHash<QTcpSocket *, QByteArray> buffers;
        QSet<QTcpSocket *> replied;
        connect(&headServer, &QTcpServer::newConnection, this, [&] {
            while (QTcpSocket *socket = headServer.nextPendingConnection()) {
                buffers.insert(socket, {});
                connect(socket, &QTcpSocket::readyRead, this, [&, socket] {
                    buffers[socket] += socket->readAll();
                    if (replied.contains(socket) || !buffers.value(socket).contains("\r\n\r\n"))
                        return;
                    const QByteArray req = buffers.value(socket);
                    if (!req.startsWith("HEAD /files/page ")) {
                        socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                        socket->flush();
                        socket->disconnectFromHost();
                        replied.insert(socket);
                        return;
                    }
                    headRequest = req;
                    replied.insert(socket);
                    const QByteArray response =
                        "HTTP/1.1 200 OK\r\n"
                        "Content-Type: application/pdf; charset=binary\r\n"
                        "Content-Length: 12345\r\n"
                        "Content-Disposition: attachment; filename=\"fallback.pdf\"; filename*=UTF-8'en'hello%20world.pdf\r\n"
                        "Connection: close\r\n\r\n";
                    socket->write(response);
                    socket->flush();
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        const QString url = QStringLiteral("http://127.0.0.1:%1/files/page").arg(headServer.serverPort());
        const QJsonObject reply = askBackendIpc({
            {QStringLiteral("id"), QStringLiteral("h1")},
            {QStringLiteral("type"), QStringLiteral("addLink")},
            {QStringLiteral("url"), url},
            {QStringLiteral("pageUrl"), QStringLiteral("https://origin.example/view")},
            {QStringLiteral("referrer"), QStringLiteral("https://origin.example/")},
            {QStringLiteral("cookies"), QStringLiteral("session=secret")},
            {QStringLiteral("userAgent"), QStringLiteral("TestUA/1.0")},
            {QStringLiteral("incognito"), false},
            {QStringLiteral("browser"), QStringLiteral("firefox")}});
        QCOMPARE(reply.value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(reply.value(QStringLiteral("accepted")).toBool(), true);
        QCOMPARE(reply.value(QStringLiteral("kind")).toString(), QStringLiteral("http"));
        QCOMPARE(reply.value(QStringLiteral("fileName")).toString(), QStringLiteral("hello world.pdf"));
        QCOMPARE(reply.value(QStringLiteral("size")).toDouble(), 12345.0);
        QCOMPARE(reply.value(QStringLiteral("mime")).toString(), QStringLiteral("application/pdf"));
        QCOMPARE(shown.count(), 0);
        QCOMPARE(requested.count(), 1);
        const QVariantMap payload = requested.first().at(0).toMap();
        QCOMPARE(payload.value(QStringLiteral("url")).toString(), url);
        QCOMPARE(payload.value(QStringLiteral("fileName")).toString(), QStringLiteral("hello world.pdf"));
        QCOMPARE(payload.value(QStringLiteral("filename")).toString(), QStringLiteral("hello world.pdf"));
        QCOMPARE(payload.value(QStringLiteral("size")).toLongLong(), 12345LL);
        QCOMPARE(payload.value(QStringLiteral("fileSize")).toLongLong(), 12345LL);
        QCOMPARE(payload.value(QStringLiteral("mime")).toString(), QStringLiteral("application/pdf"));
        QCOMPARE(payload.value(QStringLiteral("cookies")).toString(), QStringLiteral("session=secret"));
        QCOMPARE(payload.value(QStringLiteral("referrer")).toString(), QStringLiteral("https://origin.example/"));
        QCOMPARE(payload.value(QStringLiteral("pageUrl")).toString(), QStringLiteral("https://origin.example/view"));
        QCOMPARE(payload.value(QStringLiteral("userAgent")).toString(), QStringLiteral("TestUA/1.0"));
        QCOMPARE(payload.value(QStringLiteral("source")).toString(), QStringLiteral("browser"));
        QVERIFY(payload.contains(QStringLiteral("headers")));
        QVERIFY(!headRequest.isEmpty());
        const QByteArray lowerRequest = headRequest.toLower();
        QVERIFY(!lowerRequest.contains("\r\ncookie:"));
        QVERIFY(!lowerRequest.contains("session=secret"));
        QVERIFY(lowerRequest.contains("\r\nuser-agent: testua/1.0"));
        QVERIFY(lowerRequest.contains("\r\nreferer: https://origin.example/"));

        const QJsonObject invalid = askBackendIpc({
            {QStringLiteral("id"), QStringLiteral("h2")},
            {QStringLiteral("type"), QStringLiteral("addLink")},
            {QStringLiteral("url"), QStringLiteral("not a link")},
            {QStringLiteral("browser"), QStringLiteral("firefox")}});
        QCOMPARE(invalid.value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(invalid.value(QStringLiteral("accepted")).toBool(), false);
        QCOMPARE(invalid.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("invalid_link"));
        QCOMPARE(requested.count(), 1);

        backend.dismissPendingDownload();
        QTRY_VERIFY(backend.pendingDownload().isEmpty());

        const QString broken = QStringLiteral("http://127.0.0.1:1/fallback.bin");
        const QJsonObject fallback = askBackendIpc({
            {QStringLiteral("id"), QStringLiteral("h3")},
            {QStringLiteral("type"), QStringLiteral("addLink")},
            {QStringLiteral("url"), broken},
            {QStringLiteral("browser"), QStringLiteral("firefox")}});
        QCOMPARE(fallback.value(QStringLiteral("accepted")).toBool(), true);
        QCOMPARE(fallback.value(QStringLiteral("kind")).toString(), QStringLiteral("http"));
        QCOMPARE(fallback.value(QStringLiteral("fileName")).toString(), QStringLiteral("fallback.bin"));
        QCOMPARE(fallback.value(QStringLiteral("size")).toDouble(), -1.0);
        QCOMPARE(fallback.value(QStringLiteral("mime")).toString(), QString());
        QCOMPARE(requested.count(), 2);
        const QVariantMap fallbackPayload = requested.last().at(0).toMap();
        QCOMPARE(fallbackPayload.value(QStringLiteral("fileName")).toString(), QStringLiteral("fallback.bin"));
        QCOMPARE(fallbackPayload.value(QStringLiteral("size")).toLongLong(), -1LL);
        QCOMPARE(fallbackPayload.value(QStringLiteral("mime")).toString(), QString());

        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }

    void windowLoadsAndAnswersTheKeyboard() {
        QTemporaryDir data, config, themeDir;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        Translator translator(themeDir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(themeDir.path());
        Backend backend;

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("icon"), new IconImageProvider());
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("startHidden", false);
        engine.rootContext()->setContextProperty("trayAvailable", false);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *add = window->findChild<QObject *>("addDialog");
        QVERIFY(add);
        QTest::keyClick(window, 'N');
        QTRY_VERIFY(add->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!add->property("visible").toBool());

        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        const QVariant filters = PortalDirectoryPicker::torrentFileFilters();
        QVERIFY(filters.isValid());
        QCOMPARE(QByteArray(QDBusMetaType::typeToSignature(filters.metaType())),
                 QByteArray("a(sa(us))"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }
};

QTEST_MAIN(CascadeTests)
#include "cascade_tests.moc"
