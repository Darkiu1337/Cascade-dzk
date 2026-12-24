#pragma once

#include <QAction>
#include <QMenu>
#include <QObject>
#include <QSystemTrayIcon>
#include <functional>

class Backend;

// Native system tray controller (StatusNotifierItem on Wayland/Hyprland via Qt).
class Tray : public QObject {
    Q_OBJECT

public:
    explicit Tray(Backend *backend, std::function<bool()> isWindowVisible, QObject *parent = nullptr);
    ~Tray() override;

    bool active() const { return m_tray != nullptr; }
    void retranslate();

signals:
    void toggleRequested();
    void newDownloadRequested();
    void quitRequested();

private:
    void updateTooltip();
    void updateMenuState();

    Backend *m_backend = nullptr;
    std::function<bool()> m_isWindowVisible;
    QSystemTrayIcon *m_tray = nullptr;
    QMenu m_menu;
    QAction *m_toggleAction = nullptr;
    QAction *m_newAction = nullptr;
    QAction *m_pauseAllAction = nullptr;
    QAction *m_resumeAllAction = nullptr;
    QAction *m_openFolderAction = nullptr;
    QAction *m_caronaAction = nullptr;
    QAction *m_quitAction = nullptr;
    QString m_lastTooltip;
};
