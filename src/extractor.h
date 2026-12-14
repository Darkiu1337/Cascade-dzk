#pragma once

#include <QString>
#include <QStringList>

namespace Extractor {

// Safe, opt-in archive inspection and extraction. Refuses path traversal,
// absolute paths, symlinks/hardlinks, devices and other special entries.
bool isSupportedArchive(const QString &path);
QStringList listEntries(const QString &archivePath, const QString &password = {}, QString *error = nullptr);
bool extractToDirectory(const QString &archivePath, const QString &destination, const QString &password = {},
                        QString *error = nullptr);

} // namespace Extractor
