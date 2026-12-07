#pragma once

#include <QObject>
#include <QUrl>

// The folder chooser through xdg-desktop-portal, so it is the desktop's own
// dialog and never a Qt one. The request path is predicted from the handle
// token and watched before the call, so an answer cannot slip past.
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
    void closePending();

    QString m_pendingPath;
    int m_generation = 0;
};
