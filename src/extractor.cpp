#include "extractor.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#ifdef CASCADE_HAVE_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#endif

#include <cstring>

namespace {

constexpr int kMaxEntries = 20000;
constexpr qint64 kMaxExpandedBytes = 20LL * 1024 * 1024 * 1024;

QString archiveError(struct archive *a, const QString &fallback) {
#ifdef CASCADE_HAVE_LIBARCHIVE
    if (a) {
        const char *message = archive_error_string(a);
        if (message && *message)
            return QString::fromUtf8(message);
    }
#else
    Q_UNUSED(a);
#endif
    return fallback;
}

bool isUnsafeEntryName(const QString &raw) {
    if (raw.trimmed().isEmpty())
        return true;
    QString normalized = raw;
    // Many tar tools write ordinary relative entries as "./path" (or ".\\path"): strip leading
    // "." components before validating, while still rejecting bare "." / "./" entries.
    while (normalized.startsWith(QStringLiteral("./")) || normalized.startsWith(QStringLiteral(".\\")))
        normalized.remove(0, 2);
    if (normalized.isEmpty() || normalized == QStringLiteral("."))
        return true;
    if (normalized.startsWith('/') || normalized.startsWith('\\')
        || normalized.contains(QStringLiteral(":\\"))
        || (normalized.size() >= 2 && normalized.at(0).isLetter() && normalized.at(1) == QLatin1Char(':')))
        return true;
    static const QRegularExpression separators(QStringLiteral("[/\\\\]"));
    const QStringList parts = normalized.split(separators, Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return true;
    for (const QString &part : parts) {
        if (part == QStringLiteral("..") || part == QStringLiteral("."))
            return true;
        if (part.contains(QChar(0)))
            return true;
    }
    return false;
}

QString safeRelativePath(const QString &raw) {
    QString path = raw;
    path.replace('\\', '/');
    while (path.startsWith(QStringLiteral("./")))
        path.remove(0, 2);
    return path;
}

} // namespace

namespace Extractor {

bool isSupportedArchive(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QStringLiteral("zip") || suffix == QStringLiteral("7z") || suffix == QStringLiteral("rar")
           || suffix == QStringLiteral("tar") || suffix == QStringLiteral("gz")
           || suffix == QStringLiteral("tgz") || suffix == QStringLiteral("bz2")
           || suffix == QStringLiteral("xz") || suffix == QStringLiteral("txz")
           || suffix == QStringLiteral("zst") || suffix == QStringLiteral("tbz2");
}

#ifndef CASCADE_HAVE_LIBARCHIVE

QStringList listEntries(const QString &, const QString &, QString *error) {
    if (error)
        *error = QStringLiteral("Archive support is not available in this build (libarchive missing).");
    return {};
}

bool extractToDirectory(const QString &, const QString &, const QString &, QString *error) {
    if (error)
        *error = QStringLiteral("Archive support is not available in this build (libarchive missing).");
    return false;
}

#else

QStringList listEntries(const QString &archivePath, const QString &password, QString *error) {
    QStringList names;
    struct archive *a = archive_read_new();
    archive_read_support_filter_all(a);
    archive_read_support_format_all(a);
    if (!password.isEmpty())
        archive_read_add_passphrase(a, password.toUtf8().constData());
    if (archive_read_open_filename(a, QFile::encodeName(archivePath).constData(), 10240) != ARCHIVE_OK) {
        if (error)
            *error = archiveError(a, QStringLiteral("Could not open the archive."));
        archive_read_free(a);
        return names;
    }
    struct archive_entry *entry = nullptr;
    while (archive_read_next_header(a, &entry) == ARCHIVE_OK) {
        if (names.size() >= kMaxEntries) {
            if (error)
                *error = QStringLiteral("Too many entries in the archive.");
            break;
        }
        const QString name = QString::fromUtf8(archive_entry_pathname(entry));
        names << name;
        archive_read_data_skip(a);
    }
    archive_read_free(a);
    return names;
}

bool extractToDirectory(const QString &archivePath, const QString &destination, const QString &password,
                        QString *error) {
    const QFileInfo archiveInfo(archivePath);
    if (!archiveInfo.exists() || !archiveInfo.isFile()) {
        if (error)
            *error = QStringLiteral("The archive no longer exists.");
        return false;
    }
    const QString rootPath = QDir::cleanPath(QFileInfo(destination).absoluteFilePath());
    if (QFileInfo::exists(rootPath)) {
        if (error)
            *error = QStringLiteral("The destination folder already exists.");
        return false;
    }
    if (!QDir().mkpath(rootPath)) {
        if (error)
            *error = QStringLiteral("Could not create the extraction folder.");
        return false;
    }

    struct archive *a = archive_read_new();
    archive_read_support_filter_all(a);
    archive_read_support_format_all(a);
    if (!password.isEmpty())
        archive_read_add_passphrase(a, password.toUtf8().constData());
    const QByteArray archiveName = QFile::encodeName(archivePath);
    if (archive_read_open_filename(a, archiveName.constData(), 10240) != ARCHIVE_OK) {
        if (error)
            *error = archiveError(a, QStringLiteral("Could not open the archive."));
        archive_read_free(a);
        QDir(rootPath).removeRecursively();
        return false;
    }

    struct archive_entry *entry = nullptr;
    int count = 0;
    qint64 totalWritten = 0;
    bool ok = true;
    QByteArray buffer(64 * 1024, '\0');

    while (true) {
        const int next = archive_read_next_header(a, &entry);
        if (next == ARCHIVE_EOF)
            break;
        if (next < ARCHIVE_WARN) {
            if (error)
                *error = archiveError(a, QStringLiteral("Could not read the archive."));
            ok = false;
            break;
        }
        if (++count > kMaxEntries) {
            if (error)
                *error = QStringLiteral("Too many entries in the archive.");
            ok = false;
            break;
        }
        const QString rawName = QString::fromUtf8(archive_entry_pathname(entry));
        if (isUnsafeEntryName(rawName)) {
            if (error)
                *error = QStringLiteral("Unsafe path in archive: %1").arg(rawName);
            ok = false;
            break;
        }
        const auto type = archive_entry_filetype(entry);
        if (archive_entry_hardlink(entry) != nullptr || type == AE_IFLNK || type == AE_IFSOCK
            || type == AE_IFIFO || type == AE_IFBLK || type == AE_IFCHR) {
            if (error)
                *error = QStringLiteral("Links and special files are not allowed in archives: %1").arg(rawName);
            ok = false;
            break;
        }
        if (type != AE_IFREG && type != AE_IFDIR) {
            if (error)
                *error = QStringLiteral("Unsupported archive entry: %1").arg(rawName);
            ok = false;
            break;
        }
        const QString relative = safeRelativePath(rawName);
        const QString target = QDir::cleanPath(QDir(rootPath).filePath(relative));
        const QString prefix = rootPath.endsWith('/') ? rootPath : rootPath + '/';
        if (target != rootPath && !target.startsWith(prefix)) {
            if (error)
                *error = QStringLiteral("Archive entry escapes the destination folder: %1").arg(rawName);
            ok = false;
            break;
        }
        if (type == AE_IFDIR) {
            if (!QDir().mkpath(target)) {
                if (error)
                    *error = QStringLiteral("Could not create folder: %1").arg(relative);
                ok = false;
                break;
            }
            continue;
        }
        const qint64 declared = archive_entry_size_is_set(entry) ? archive_entry_size(entry) : -1;
        if (declared > 0 && declared > kMaxExpandedBytes - totalWritten) {
            if (error)
                *error = QStringLiteral("The archive expands beyond the safety limit.");
            ok = false;
            break;
        }
        if (!QDir().mkpath(QFileInfo(target).absolutePath())) {
            if (error)
                *error = QStringLiteral("Could not create folder for: %1").arg(relative);
            ok = false;
            break;
        }
        QFile output(target);
        if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            if (error)
                *error = QStringLiteral("Refusing to overwrite or create: %1").arg(relative);
            ok = false;
            break;
        }
        qint64 fileWritten = 0;
        while (true) {
            const la_ssize_t read = archive_read_data(a, buffer.data(), static_cast<size_t>(buffer.size()));
            if (read == 0)
                break;
            if (read < 0) {
                if (error)
                    *error = archiveError(a, QStringLiteral("Could not extract: %1").arg(relative));
                ok = false;
                break;
            }
            if (totalWritten + read > kMaxExpandedBytes) {
                if (error)
                    *error = QStringLiteral("The archive expands beyond the safety limit.");
                ok = false;
                break;
            }
            if (output.write(buffer.constData(), read) != read) {
                if (error)
                    *error = QStringLiteral("Could not write extracted file: %1").arg(relative);
                ok = false;
                break;
            }
            fileWritten += read;
            totalWritten += read;
        }
        output.close();
        if (!ok)
            break;
        // Keep extracted files non-executable by default.
        QFile::setPermissions(target, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                          | QFileDevice::ReadGroup | QFileDevice::ReadOther);
        Q_UNUSED(fileWritten);
    }
    archive_read_free(a);
    if (!ok) {
        QDir(rootPath).removeRecursively();
        return false;
    }
    return true;
}

#endif

} // namespace Extractor
