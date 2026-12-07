// cascade — a fast, native download manager with a browser, not a framework.
#include <QGuiApplication>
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

#include "backend.h"
#include "theme.h"
#include "translator.h"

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

    // QGuiApplication aborts without a display, before it has seen a single
    // argument; a version or help question needs no window.
    if (version || help)
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QGuiApplication app(argc, argv);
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
    Backend backend;

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("startHidden", background);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    if (QQuickWindow *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
        QObject::connect(&backend, &Backend::showRequested, window, [window] {
            window->show();
            window->raise();
            window->requestActivate();
        });
    }

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
            window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(900 + i * 350, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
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
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
                window->grabWindow().save(shot);
                // The window asks before it quits while downloads run; a
                // screenshot run has no user to answer that.
                window->setProperty("quitConfirmed", true);
            }
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
