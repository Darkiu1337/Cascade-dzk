#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "theme.h"
#include "translator.h"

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
    explicit RangeServer(QObject *parent = nullptr) : QTcpServer(parent) {
        m_payload.resize(2 * 1024 * 1024);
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
                    qint64 from = 0;
                    qint64 to = m_payload.size() - 1;
                    for (const QByteArray &line : lines) {
                        if (line.toLower().startsWith("range: bytes=")) {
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
                    const QByteArray body = m_payload.mid(from, to - from + 1);
                    QByteArray response = "HTTP/1.1 206 Partial Content\r\n";
                    response += "Content-Type: application/octet-stream\r\n";
                    response += "Accept-Ranges: bytes\r\n";
                    response += "Content-Range: bytes " + QByteArray::number(from) + "-"
                                + QByteArray::number(to) + "/" + QByteArray::number(m_payload.size()) + "\r\n";
                    response += "ETag: \"cascade-test\"\r\n";
                    response += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
                    response += "Connection: close\r\n\r\n";
                    response += body;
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
    QByteArray m_payload;
    QHash<QTcpSocket *, QByteArray> m_buffers;
};

class CascadeTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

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
        QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().first().toString()));

        QFile file(dir.path() + "/resume.bin");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.size(), qint64(payload.size()));
        QCOMPARE(file.readAll(), payload);

        QMetaObject::invokeMethod(&engine, &DownloadEngine::shutdown, Qt::BlockingQueuedConnection);
        thread.quit();
        thread.wait(3000);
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
