#pragma once

#include <QDBusServiceWatcher>
#include <QObject>
#include <QUrl>

// The folder chooser through xdg-desktop-portal (FileChooser.OpenFile with
// directory=true), matching Omacut/Migaki so it always uses the desktop's
// native portal dialog and recovers if the portal restarts mid-dialog.
class PortalDirectoryPicker : public QObject {
    Q_OBJECT

public:
    explicit PortalDirectoryPicker(QObject *parent = nullptr);

    Q_INVOKABLE void chooseFolder(const QString &current = {});

signals:
    void folderChosen(const QUrl &folder);
    void failed(const QString &message);

private slots:
    void handleResponse(uint response, const QVariantMap &results);

private:
    void disconnectPending();
    void closePending();

    QDBusServiceWatcher m_portalWatcher;
    QString m_pendingPath;
    int m_generation = 0;
};
