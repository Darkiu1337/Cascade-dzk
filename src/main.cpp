// cascade — a fast, native download manager with Qt Quick and libcurl.
#include <QApplication>
#include <QFont>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QKeySequence>
#include <QLocalSocket>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <memory>

#include "backend.h"
#include "theme.h"
#include "translator.h"
#include "tray.h"
#include "torrentengine.h"

int main(int argc, char *argv[]) {
    const QStringList arguments = [&] {
        QStringList list;
        for (int i = 0; i < argc; ++i)
            list << QString::fromLocal8Bit(argv[i]);
        return list;
    }();
    bool background = arguments.contains(QStringLiteral("--background"));
    const bool version = arguments.contains(QStringLiteral("--version")) || arguments.contains(QStringLiteral("-v"));
    const bool help = arguments.contains(QStringLiteral("--help")) || arguments.contains(QStringLiteral("-h"));

    // Local CLI. Commands are forwarded to the running instance over the
    // per-user Unix socket; with no running instance, the app handles the
    // command itself after initialising.
    QString cliCommand;
    QVariantMap cliArgs;
    bool cliPresent = false;
    bool explicitAddCommand = false;
    bool showRequested = false;
    QStringList positionalUrls;
    for (int i = 1; i < arguments.size(); ++i) {
        const QString arg = arguments.at(i);
        if (arg == QStringLiteral("--background") || arg == QStringLiteral("--version") || arg == QStringLiteral("-v")
            || arg == QStringLiteral("--help") || arg == QStringLiteral("-h"))
            continue;
        if (arg == QStringLiteral("--show")) {
            showRequested = true;
            continue;
        }
        if (arg == QStringLiteral("--new-download")
            || arg == QStringLiteral("pause-all") || arg == QStringLiteral("--pause-all")
            || arg == QStringLiteral("resume-all") || arg == QStringLiteral("--resume-all")
            || arg == QStringLiteral("open-folder") || arg == QStringLiteral("--open-folder")) {
            cliCommand = arg;
            cliCommand.remove(QStringLiteral("--"));
            cliPresent = true;
            continue;
        }
        if (arg == QStringLiteral("add") || arg == QStringLiteral("batch")) {
            cliCommand = arg;
            cliPresent = true;
            explicitAddCommand = true;
            QStringList urls;
            for (++i; i < arguments.size(); ++i) {
                const QString token = arguments.at(i);
                if (token == QStringLiteral("--paused") || token == QStringLiteral("--no-start")) {
                    cliArgs.insert(QStringLiteral("paused"), true);
                } else if (token == QStringLiteral("--show")) {
                    cliArgs.insert(QStringLiteral("show"), true);
                } else if (token == QStringLiteral("--dir") && i + 1 < arguments.size()) {
                    cliArgs.insert(QStringLiteral("dir"), arguments.at(++i));
                } else if (token == QStringLiteral("--connections") && i + 1 < arguments.size()) {
                    bool ok = false;
                    const int connections = arguments.at(++i).toInt(&ok);
                    if (ok && connections > 0)
                        cliArgs.insert(QStringLiteral("connections"), connections);
                } else if (token == QStringLiteral("--json")) {
                    continue;
                } else if (!token.startsWith('-')) {
                    QString value = token;
                    if (!value.startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive)
                        && !value.contains(QStringLiteral("://"))) {
                        const QFileInfo info(value);
                        if (value.endsWith(QStringLiteral(".torrent"), Qt::CaseInsensitive) || info.exists())
                            value = info.absoluteFilePath();
                    }
                    urls << value;
                }
            }
            if (cliCommand == QStringLiteral("batch"))
                cliArgs.insert(QStringLiteral("text"), urls.join(' '));
            else
                cliArgs.insert(QStringLiteral("urls"), urls);
            positionalUrls.clear();
            continue;
        }
        if (arg == QStringLiteral("status") || arg == QStringLiteral("list") || arg == QStringLiteral("pause")
            || arg == QStringLiteral("resume") || arg == QStringLiteral("remove") || arg == QStringLiteral("open")
            || arg == QStringLiteral("extract") || arg == QStringLiteral("verify")) {
            cliCommand = arg;
            cliPresent = true;
            if (arg != QStringLiteral("status") && arg != QStringLiteral("list") && i + 1 < arguments.size()) {
                cliArgs.insert(QStringLiteral("id"), arguments.at(++i));
                if (i + 1 < arguments.size() && arguments.at(i + 1) == QStringLiteral("--delete-file")) {
                    ++i;
                    cliArgs.insert(QStringLiteral("deleteFile"), true);
                }
            }
            continue;
        }
        if (arg.startsWith('-'))
            continue;
        QString positional = arg;
        if (!positional.startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive)
            && !positional.contains(QStringLiteral("://"))) {
            const QFileInfo info(positional);
            if (positional.endsWith(QStringLiteral(".torrent"), Qt::CaseInsensitive) || info.exists())
                positional = info.absoluteFilePath();
        }
        positionalUrls << positional;
    }
    if (!positionalUrls.isEmpty()) {
        if (!cliPresent) {
            cliCommand = QStringLiteral("add");
            cliPresent = true;
        }
        if (cliCommand == QStringLiteral("add"))
            cliArgs.insert(QStringLiteral("urls"), positionalUrls);
        else if (cliCommand == QStringLiteral("batch"))
            cliArgs.insert(QStringLiteral("text"), positionalUrls.join(' '));
    }
    if (cliPresent && (cliCommand == QStringLiteral("add") || cliCommand == QStringLiteral("batch"))) {
        if (!cliArgs.contains(QStringLiteral("show")) && !explicitAddCommand
            && !arguments.contains(QStringLiteral("--background")))
            cliArgs.insert(QStringLiteral("show"), true);
        if (showRequested)
            cliArgs.insert(QStringLiteral("show"), true);
    } else if (!cliPresent && showRequested) {
        cliCommand = QStringLiteral("show");
        cliPresent = true;
    }
    if (showRequested && cliCommand == QStringLiteral("show"))
        cliArgs.insert(QStringLiteral("show"), true);
    if (cliPresent && (cliCommand == QStringLiteral("add") || cliCommand == QStringLiteral("batch"))
        && !cliArgs.value(QStringLiteral("show"), false).toBool())
        background = true;
    if (cliPresent) {
        QString validationError;
        if (cliCommand == QStringLiteral("add")) {
            const QVariant raw = cliArgs.value(QStringLiteral("urls"));
            const QStringList urls = raw.metaType().id() == QMetaType::QStringList
                                         ? raw.toStringList()
                                         : [&] {
                                               QStringList out;
                                               for (const QVariant &v : raw.toList())
                                                   out << v.toString();
                                               return out;
                                           }();
            if (urls.join(QString()).trimmed().isEmpty()) {
                validationError = QStringLiteral("No links were provided.");
            } else {
                QJsonArray errors;
                bool hasValid = false;
                for (const QString &rawUrl : urls) {
                    const QString url = rawUrl.trimmed();
                    const QUrl parsed(url);
                    const QString scheme = parsed.scheme().toLower();
                    const bool httpLike = (scheme == QStringLiteral("http") || scheme == QStringLiteral("https")
                                           || scheme == QStringLiteral("ftp") || scheme == QStringLiteral("ftps"))
                                          && !parsed.host().isEmpty();
                    const bool magnet = scheme == QStringLiteral("magnet");
                    const bool localTorrent = (scheme == QStringLiteral("file")
                                               && parsed.toLocalFile().endsWith(QStringLiteral(".torrent"),
                                                                                Qt::CaseInsensitive))
                                              || (scheme.isEmpty()
                                                  && (url.endsWith(QStringLiteral(".torrent"),
                                                                   Qt::CaseInsensitive)
                                                      || QFileInfo(url).exists()));
                    if (!httpLike && !magnet && !localTorrent) {
                        errors.append(QJsonObject{{QStringLiteral("input"), rawUrl},
                                                  {QStringLiteral("code"), QStringLiteral("invalid_link")},
                                                  {QStringLiteral("message"), QStringLiteral("That is not a downloadable link.")}});
                        continue;
                    }
                    if (magnet && !TorrentEngine::available()) {
                        errors.append(QJsonObject{{QStringLiteral("input"), rawUrl},
                                                  {QStringLiteral("code"), QStringLiteral("unsupported")},
                                                  {QStringLiteral("message"),
                                                   QStringLiteral("Torrent support isn't available in this build.")}});
                        continue;
                    }
                    hasValid = true;
                }
                if (!hasValid && !errors.isEmpty()) {
                    QJsonObject out{{QStringLiteral("ok"), false},
                                    {QStringLiteral("error"),
                                     errors.first().toObject().value(QStringLiteral("message")).toString()},
                                    {QStringLiteral("count"), 0},
                                    {QStringLiteral("ids"), QJsonArray()},
                                    {QStringLiteral("errors"), errors}};
                    QTextStream(stdout) << QJsonDocument(out).toJson(QJsonDocument::Compact) << "\n";
                    return 1;
                }
            }
        } else if (cliCommand == QStringLiteral("batch")) {
            const QString text = cliArgs.value(QStringLiteral("text")).toString().trimmed();
            if (text.isEmpty()) {
                validationError = QStringLiteral("No links were provided.");
            } else {
                for (const QString &token : text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts)) {
                    const QString lower = token.toLower();
                    if (!lower.startsWith(QStringLiteral("http://")) && !lower.startsWith(QStringLiteral("https://"))
                        && !lower.startsWith(QStringLiteral("ftp://")) && !lower.startsWith(QStringLiteral("ftps://"))
                        && !lower.startsWith(QStringLiteral("magnet:"))) {
                        validationError = QStringLiteral("That is not a downloadable link.");
                        break;
                    }
                }
            }
        } else if ((cliCommand == QStringLiteral("pause") || cliCommand == QStringLiteral("resume")
                    || cliCommand == QStringLiteral("remove") || cliCommand == QStringLiteral("open")
                    || cliCommand == QStringLiteral("extract") || cliCommand == QStringLiteral("verify"))
                   && cliArgs.value(QStringLiteral("id")).toString().trimmed().isEmpty()) {
            validationError = QStringLiteral("A download id is required.");
        }
        if (!validationError.isEmpty()) {
            QTextStream(stdout) << "{\"ok\":false,\"error\":\"" << validationError << "\"}\n";
            return 1;
        }
    }

    if (version || help)
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QApplication app(argc, argv);
    app.setApplicationName("cascade");
    app.setApplicationDisplayName("Cascade");
    app.setOrganizationName("Cascade");
    app.setApplicationVersion("1.0.0");

    if (version) {
        QTextStream(stdout) << "Cascade " << app.applicationVersion() << "\n";
        return 0;
    }
    if (help) {
        QTextStream(stdout)
            << "Cascade — a fast, native download manager.\n\n"
               "Usage: cascade [options]\n"
               "       cascade add [--paused|--no-start] [--dir DIR] [--connections N] [--show] [--json] URL|magnet|FILE.torrent...\n"
               "       cascade batch [same options] URL...\n"
               "       cascade status|list [--json]\n"
               "       cascade pause|resume|remove|open|extract|verify <id>\n"
               "       cascade pause-all | resume-all | open-folder | --new-download\n"
               "       cascade [--background] [--show] URL|magnet|FILE.torrent...\n\n"
               "  --delete-file  with remove, also delete the file from disk\n"
               "  --background   start without showing the window (the browser may use it)\n"
               "  --version      print the version\n"
               "  --help         show this help\n";
        return 0;
    }

    app.setDesktopFileName("cascade");
    app.setWindowIcon(QIcon::fromTheme("cascade", QIcon(":/cascade.svg")));
    QQuickStyle::setStyle("Material");

    const auto sendRequest = [&](QLocalSocket &socket, const QString &command,
                                 const QVariantMap &args) -> QByteArray {
        const QJsonObject request{
            {QStringLiteral("command"), command},
            {QStringLiteral("args"), QJsonObject::fromVariantMap(args)}};
        socket.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
        socket.flush();
        socket.waitForBytesWritten(1500);
        QByteArray response;
        QElapsedTimer timer;
        timer.start();
        while (!response.contains('\n') && timer.elapsed() < 4000) {
            if (socket.bytesAvailable() > 0) {
                response += socket.readAll();
                continue;
            }
            if (socket.state() == QLocalSocket::UnconnectedState)
                break;
            if (!socket.waitForReadyRead(200))
                continue;
            response += socket.readAll();
        }
        if (socket.bytesAvailable() > 0)
            response += socket.readAll();
        return response.trimmed();
    };

    // A running copy takes over; hand it the message rather than starting a
    // second process over the same database, port and browser host.
    const QString serverName = Backend::instanceServerName();
    {
        QLocalSocket socket;
        socket.connectToServer(serverName);
        if (socket.waitForConnected(250)) {
            if (cliPresent) {
                const QByteArray trimmed = sendRequest(socket, cliCommand, cliArgs);
                if (!trimmed.isEmpty()) {
                    QTextStream(stdout) << trimmed << "\n";
                    const QJsonObject object = QJsonDocument::fromJson(trimmed).object();
                    return object.value(QStringLiteral("ok")).toBool(true) ? 0 : 1;
                }
                return 0;
            }
            if (background) {
                // The browser/autostart asked for a background copy; never bring
                // an existing window to the front just because one exists.
                sendRequest(socket, QStringLiteral("noop"), {});
                return 0;
            }
            socket.write("show");
            socket.flush();
            socket.waitForBytesWritten(250);
            return 0;
        }
    }
    if (cliPresent) {
        if (cliCommand == QStringLiteral("status") || cliCommand == QStringLiteral("list")) {
            QTextStream(stdout) << "{\"ok\":false,\"error\":\"" << "Cascade is not running" << "\"}\n";
            return 1;
        }
        const bool canStartBackground = cliCommand == QStringLiteral("add")
            || cliCommand == QStringLiteral("batch") || cliCommand == QStringLiteral("open-folder");
        if (canStartBackground && (cliCommand == QStringLiteral("open-folder")
                                   || !cliArgs.value(QStringLiteral("show"), false).toBool())) {
            // Start a detached background instance, forward the command and let
            // the terminal command return while downloads keep running.
            QProcess::startDetached(QCoreApplication::applicationFilePath(), {QStringLiteral("--background")});
            QLocalSocket socket;
            QElapsedTimer timer;
            timer.start();
            bool connected = false;
            while (timer.elapsed() < 6000) {
                socket.connectToServer(serverName);
                if (socket.waitForConnected(150))
                    connected = true;
                if (connected)
                    break;
                QCoreApplication::processEvents();
                QThread::msleep(50);
            }
            if (!connected) {
                QTextStream(stdout) << "{\"ok\":false,\"error\":\"" << "Could not start Cascade" << "\"}\n";
                return 1;
            }
            const QByteArray trimmed = sendRequest(socket, cliCommand, cliArgs);
            if (!trimmed.isEmpty()) {
                QTextStream(stdout) << trimmed << "\n";
                const QJsonObject object = QJsonDocument::fromJson(trimmed).object();
                return object.value(QStringLiteral("ok")).toBool(true) ? 0 : 1;
            }
            return 0;
        }
        if (cliCommand == QStringLiteral("pause-all") || cliCommand == QStringLiteral("resume-all")) {
            QTextStream(stdout) << "{\"ok\":true,\"message\":\"" << "Cascade is not running" << "\"}\n";
            return 0;
        }
        if (cliCommand != QStringLiteral("add") && cliCommand != QStringLiteral("batch")
            && cliCommand != QStringLiteral("new-download") && cliCommand != QStringLiteral("show")) {
            QTextStream(stdout) << "{\"ok\":false,\"error\":\"" << "Cascade is not running" << "\"}\n";
            return 1;
        }
    }

    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;
    const auto applyThemeFont = [&] {
        if (theme.uiFont().isEmpty())
            return;
        QFont uiFont(theme.uiFont());
        uiFont.setPixelSize(theme.textSize());
        app.setFont(uiFont);
    };
    const auto syncThemeTokens = [&]() {
        QVariantMap tokens;
        tokens.insert(QStringLiteral("light"), theme.light());
        tokens.insert(QStringLiteral("bg"), theme.background().name());
        tokens.insert(QStringLiteral("sidebar"), theme.sidebar().name());
        tokens.insert(QStringLiteral("surface"), theme.surface().name());
        tokens.insert(QStringLiteral("surfaceRaised"), theme.surfaceRaised().name());
        tokens.insert(QStringLiteral("surfaceHover"), theme.surfaceHover().name());
        tokens.insert(QStringLiteral("border"), theme.border().name());
        tokens.insert(QStringLiteral("borderStrong"), theme.borderStrong().name());
        tokens.insert(QStringLiteral("text"), theme.foreground().name());
        tokens.insert(QStringLiteral("muted"), theme.muted().name());
        tokens.insert(QStringLiteral("accent"), theme.accent().name());
        tokens.insert(QStringLiteral("accentHover"), theme.accentHover().name());
        tokens.insert(QStringLiteral("accentText"), theme.accentForeground().name());
        tokens.insert(QStringLiteral("accentSecondary"), theme.accentSecondary().name());
        tokens.insert(QStringLiteral("ok"), theme.success().name());
        tokens.insert(QStringLiteral("warn"), theme.warning().name());
        tokens.insert(QStringLiteral("bad"), theme.danger().name());
        backend.setThemeTokens(tokens);
    };
    theme.setMode(backend.themeMode());
    syncThemeTokens();
    QObject::connect(&theme, &Theme::changed, &backend, syncThemeTokens);
    QObject::connect(&theme, &Theme::changed, &app, applyThemeFont);
    theme.setFontScale(backend.settings().value(QStringLiteral("fontScale"), 1.0).toReal());
    theme.setReducedMotion(backend.settings().value(QStringLiteral("reducedMotion"), false).toBool());
    applyThemeFont();
    QObject::connect(&backend, &Backend::settingsChanged, &theme, [&] {
        theme.setMode(backend.themeMode());
        theme.setFontScale(backend.settings().value(QStringLiteral("fontScale"), 1.0).toReal());
        theme.setReducedMotion(backend.settings().value(QStringLiteral("reducedMotion"), false).toBool());
        applyThemeFont();
    });

    const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT");
    const bool screenshotMode = !shot.isEmpty();
    const bool offscreenMode = QGuiApplication::platformName() == QStringLiteral("offscreen");

    // The window and its QML engine are built only when someone needs to see
    // them. A background instance that only serves the browser stays at the
    // cost of the manager and its network thread, not a renderer.
    std::unique_ptr<QQmlApplicationEngine> engine;
    QQuickWindow *window = nullptr;
    std::unique_ptr<QQmlApplicationEngine> promptEngine;
    QQuickWindow *promptWindow = nullptr;
    std::unique_ptr<QQmlApplicationEngine> duplicateEngine;
    QQuickWindow *duplicateWindow = nullptr;

    std::unique_ptr<Tray> tray;
    const bool hasTray = !screenshotMode && !offscreenMode;
    if (hasTray) {
        app.setQuitOnLastWindowClosed(false);
        tray = std::make_unique<Tray>(&backend, [&window]() {
            return window && window->isVisible();
        });
        QObject::connect(&translator, &Translator::changed, tray.get(), &Tray::retranslate);
    }

    const auto loadWindow = [&]() -> QQuickWindow * {
        if (engine)
            return window;
        engine = std::make_unique<QQmlApplicationEngine>();
        QObject::connect(&translator, &Translator::changed, engine.get(), &QQmlEngine::retranslate);
        engine->rootContext()->setContextProperty("translator", &translator);
        engine->rootContext()->setContextProperty("theme", &theme);
        engine->rootContext()->setContextProperty("backend", &backend);
        engine->rootContext()->setContextProperty("startHidden", false);
        engine->rootContext()->setContextProperty("trayAvailable", hasTray);
        engine->load(QUrl("qrc:/Main.qml"));
        if (!engine->rootObjects().isEmpty())
            window = qobject_cast<QQuickWindow *>(engine->rootObjects().constFirst());
        return window;
    };

    const auto showWindow = [&]() {
        if (QQuickWindow *view = loadWindow()) {
            view->show();
            view->raise();
            view->requestActivate();
        }
    };

    const auto loadPromptWindow = [&]() -> QQuickWindow * {
        if (promptEngine)
            return promptWindow;
        promptEngine = std::make_unique<QQmlApplicationEngine>();
        QObject::connect(&translator, &Translator::changed, promptEngine.get(), &QQmlEngine::retranslate);
        promptEngine->rootContext()->setContextProperty("translator", &translator);
        promptEngine->rootContext()->setContextProperty("theme", &theme);
        promptEngine->rootContext()->setContextProperty("backend", &backend);
        promptEngine->load(QUrl("qrc:/BrowserPromptWindow.qml"));
        if (!promptEngine->rootObjects().isEmpty()) {
            promptWindow = qobject_cast<QQuickWindow *>(promptEngine->rootObjects().constFirst());
            if (promptWindow) {
                QObject::connect(promptWindow, SIGNAL(openMainRequested()), &backend, SIGNAL(showRequested()));
            }
        }
        return promptWindow;
    };

    const auto loadDuplicateWindow = [&]() -> QQuickWindow * {
        if (duplicateEngine)
            return duplicateWindow;
        duplicateEngine = std::make_unique<QQmlApplicationEngine>();
        QObject::connect(&translator, &Translator::changed, duplicateEngine.get(), &QQmlEngine::retranslate);
        duplicateEngine->rootContext()->setContextProperty("translator", &translator);
        duplicateEngine->rootContext()->setContextProperty("theme", &theme);
        duplicateEngine->rootContext()->setContextProperty("backend", &backend);
        duplicateEngine->load(QUrl("qrc:/DuplicatePromptWindow.qml"));
        if (!duplicateEngine->rootObjects().isEmpty())
            duplicateWindow = qobject_cast<QQuickWindow *>(duplicateEngine->rootObjects().constFirst());
        return duplicateWindow;
    };

    QObject::connect(&backend, &Backend::showRequested, &app, showWindow);
    QObject::connect(&backend, &Backend::newDownloadRequested, &app, [&] {
        showWindow();
        if (window)
            QMetaObject::invokeMethod(window, "openAddDialog");
    });
    QObject::connect(&backend, &Backend::downloadRequested, &app, [&](const QVariantMap &payload) {
        if (QQuickWindow *prompt = loadPromptWindow()) {
            QMetaObject::invokeMethod(prompt, "openBrowser", Q_ARG(QVariant, QVariant::fromValue(payload)));
        }
    });
    QObject::connect(&backend, &Backend::duplicateDetected, &app, [&](const QVariantMap &info) {
        if (QQuickWindow *dup = loadDuplicateWindow()) {
            QMetaObject::invokeMethod(dup, "openDuplicate", Q_ARG(QVariant, QVariant::fromValue(info)));
        }
    });

    if (tray) {
        QObject::connect(tray.get(), &Tray::toggleRequested, &app, [&] {
            if (window && window->isVisible())
                window->hide();
            else
                showWindow();
        });
        QObject::connect(tray.get(), &Tray::newDownloadRequested, &app, [&] {
            showWindow();
            if (window)
                QMetaObject::invokeMethod(window, "openAddDialog");
        });
        QObject::connect(tray.get(), &Tray::quitRequested, &app, [&] {
            if (window)
                window->setProperty("quitConfirmed", true);
            QCoreApplication::quit();
        });
    }

    if (!background && !loadWindow())
        return 1;

    if (cliPresent) {
        const QString command = cliCommand;
        const QVariantMap args = cliArgs;
        QTimer::singleShot(0, &backend, [&backend, command, args] {
            const QString response = backend.handleCommand(command, args);
            if (command != QStringLiteral("show") && command != QStringLiteral("new-download")
                && command != QStringLiteral("pause-all") && command != QStringLiteral("resume-all")
                && command != QStringLiteral("open-folder") && !response.isEmpty()) {
                QTextStream(stdout) << response << "\n";
            }
        });
    }

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display.
    if (screenshotMode) {
        if (!loadWindow())
            return 1;
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(900 + i * 350, &app, [&engine, key = QKeySequence(keys[i])] {
                if (!engine || engine->rootObjects().isEmpty())
                    return;
                for (QObject *shortcut : engine->rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS")
                              ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS")
                              : 1600;
        QTimer::singleShot(900 + keys.size() * 350 + delay, &app, [&engine, shot] {
            if (engine && !engine->rootObjects().isEmpty()) {
                if (auto *view = qobject_cast<QQuickWindow *>(engine->rootObjects().constFirst())) {
                    view->grabWindow().save(shot);
                    // A screenshot run has no user to answer the quit prompt.
                    view->setProperty("quitConfirmed", true);
                }
            }
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
