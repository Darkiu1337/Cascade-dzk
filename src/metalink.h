#pragma once

#include <QList>
#include <QString>
#include <QStringList>

struct MetalinkEntry {
    QString fileName;
    qint64 size = -1;
    QStringList mirrors;
    QString checksumAlgorithm;
    QString checksumExpected;
};

namespace Metalink {
// Parses Metalink v4/v3 XML into safe download entries. Only http/https/ftp
// mirror URLs are accepted; local paths and P2P URLs are ignored.
bool parse(const QByteArray &xml, QList<MetalinkEntry> *entries, QString *error = nullptr);
QString checksumFromHash(const QString &type, const QString &hex);
} // namespace Metalink
