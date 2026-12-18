#pragma once

#include <QDBusServiceWatcher>
#include <QObject>
#include <QVariant>
#include <QUrl>

// The folder chooser through xdg-desktop-portal (FileChooser.OpenFile with
// directory=true), matching Omacut/Migaki so it always uses the desktop's
// native portal dialog and recovers if the portal restarts mid-dialog.
class PortalDirectoryPicker : public QObject {
    Q_OBJECT

public:
    explicit PortalDirectoryPicker(QObject *parent = nullptr);

    Q_INVOKABLE void chooseFolder(const QString &current = {});
    Q_INVOKABLE void chooseTorrentFile(const QString &current = {});
    static QVariant torrentFileFilters();

signals:
    void folderChosen(const QUrl &folder);
    void torrentFileChosen(const QUrl &file);
    void failed(const QString &message);

private slots:
    void handleResponse(uint response, const QVariantMap &results);

private:
    void disconnectPending();
    void closePending();

    enum class PendingKind { Folder, TorrentFile };
    void openChooser(bool directory, const QString &acceptLabel, const QString &title,
                     const QString &current, bool torrentFile);

    QDBusServiceWatcher m_portalWatcher;
    QString m_pendingPath;
    PendingKind m_pendingKind = PendingKind::Folder;
    int m_generation = 0;
};
