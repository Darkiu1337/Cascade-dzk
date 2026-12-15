#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "extractor.h"
#include "metalink.h"
#include "theme.h"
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
        QCOMPARE(theme.accent(), QColor("#38BDF8"));
        QVERIFY(!theme.light());
        QVERIFY(theme.radius() >= 8);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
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

    void windowLoadsAndAnswersTheKeyboard() {
        QTemporaryDir data, config, themeDir;
        qputenv("CASCADE_DATA_DIR", data.path().toUtf8());
        qputenv("CASCADE_CONFIG_DIR", config.path().toUtf8());
        Translator translator(themeDir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(themeDir.path());
        Backend backend;

        QQmlApplicationEngine engine;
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

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
        qunsetenv("CASCADE_DATA_DIR");
        qunsetenv("CASCADE_CONFIG_DIR");
    }
};

QTEST_MAIN(CascadeTests)
#include "cascade_tests.moc"
