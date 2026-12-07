// cascade — a fast, native download manager with Qt Quick and libcurl.
#include <QApplication>
#include <QFont>
#include <QIcon>
#include <QKeySequence>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTextStream>
#include <QTimer>
#include <QUrl>

#include <memory>

#include "backend.h"
#include "theme.h"
#include "translator.h"
#include "tray.h"

int main(int argc, char *argv[]) {
    const QStringList arguments = [&] {
        QStringList list;
        for (int i = 0; i < argc; ++i)
            list << QString::fromLocal8Bit(argv[i]);
        return list;
    }();
    const bool background = arguments.contains(QStringLiteral("--background"));
    const bool version = arguments.contains(QStringLiteral("--version")) || arguments.contains(QStringLiteral("-v"));
    const bool help = arguments.contains(QStringLiteral("--help")) || arguments.contains(QStringLiteral("-h"));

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
               "Usage: cascade [--background]\n\n"
               "  --background   start without showing the window (the browser may use it)\n"
               "  --version      print the version\n"
               "  --help         show this help\n";
        return 0;
    }

    app.setDesktopFileName("cascade");
    app.setWindowIcon(QIcon::fromTheme("cascade", QIcon(":/cascade.svg")));
    QQuickStyle::setStyle("Material");

    // A running copy takes over; hand it the message rather than starting a
    // second process over the same database, port and browser host.
    {
        QLocalSocket socket;
        socket.connectToServer(QStringLiteral("cascade"));
        if (socket.waitForConnected(250)) {
            socket.write("show");
            socket.flush();
            socket.waitForBytesWritten(250);
            return 0;
        }
    }

    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    if (!theme.uiFont().isEmpty()) {
        QFont uiFont(theme.uiFont());
        uiFont.setPixelSize(theme.textSize());
        app.setFont(uiFont);
    }

    Backend backend;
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
    QObject::connect(&backend, &Backend::settingsChanged, &theme, [&] {
        theme.setMode(backend.themeMode());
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
