#include "clivalidation.h"

#include "torrentengine.h"

#include <QFileInfo>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrl>

namespace CliValidation {

namespace {

QString torrentErrorMessage(const QString &code) {
    if (code == QStringLiteral("unsupported"))
        return QStringLiteral("Torrent support isn't available in this build.");
    if (code == QStringLiteral("invalid_magnet"))
        return QStringLiteral("Invalid torrent link.");
    if (code == QStringLiteral("unreadable_torrent"))
        return QStringLiteral("Could not read this torrent file. Try another file.");
    if (code == QStringLiteral("torrent_too_large"))
        return QStringLiteral("The torrent is too large. The limit is 10 MiB.");
    if (code == QStringLiteral("too_many_files"))
        return QStringLiteral("The torrent has too many files.");
    if (code == QStringLiteral("invalid_torrent_path"))
        return QStringLiteral("The torrent contains an unsafe file path.");
    return QStringLiteral("That is not a downloadable link.");
}

QJsonObject makeError(const QString &input, const QString &code) {
    return QJsonObject{{QStringLiteral("input"), input},
                       {QStringLiteral("code"), code},
                       {QStringLiteral("message"), torrentErrorMessage(code)}};
}

bool checkMagnet(const QString &input, QJsonObject *error) {
    if (!TorrentEngine::available()) {
        *error = makeError(input, QStringLiteral("unsupported"));
        return false;
    }
    const QVariantMap inspected = TorrentEngine::inspectMagnet(input);
    if (!inspected.value(QStringLiteral("ok")).toBool()) {
        *error = makeError(input, inspected.value(QStringLiteral("errorCode")).toString());
        return false;
    }
    return true;
}

bool checkTorrentPath(const QString &input, const QString &path, QJsonObject *error) {
    const QFileInfo file(path);
    if (!path.endsWith(QStringLiteral(".torrent"), Qt::CaseInsensitive) || !file.isFile()) {
        *error = makeError(input, QStringLiteral("unreadable_torrent"));
        return false;
    }
    const QVariantMap inspected = TorrentEngine::inspectTorrentFile(file.absoluteFilePath());
    if (!inspected.value(QStringLiteral("ok")).toBool()) {
        *error = makeError(input, inspected.value(QStringLiteral("errorCode")).toString());
        return false;
    }
    return true;
}

} // namespace

Result validateAddUrls(const QStringList &urls) {
    Result result;
    bool anyInput = false;
    for (const QString &rawUrl : urls) {
        if (!rawUrl.trimmed().isEmpty())
            anyInput = true;
    }
    if (!anyInput) {
        result.ok = false;
        result.error = QStringLiteral("No links were provided.");
        return result;
    }
    for (const QString &rawUrl : urls) {
        const QString input = rawUrl.trimmed();
        if (input.isEmpty()) {
            result.errors.append(makeError(rawUrl, QStringLiteral("invalid_link")));
            continue;
        }
        const QUrl parsed(input);
        const QString scheme = parsed.scheme().toLower();
        bool valid = false;
        QJsonObject error;
        if (scheme == QStringLiteral("magnet")) {
            valid = checkMagnet(input, &error);
        } else if (scheme == QStringLiteral("http") || scheme == QStringLiteral("https")
                   || scheme == QStringLiteral("ftp") || scheme == QStringLiteral("ftps")) {
            valid = parsed.isValid() && !parsed.host().isEmpty();
            if (!valid)
                error = makeError(rawUrl, QStringLiteral("invalid_link"));
        } else if (scheme == QStringLiteral("file")) {
            valid = checkTorrentPath(input, parsed.toLocalFile(), &error);
        } else if (scheme.isEmpty()) {
            if (input.endsWith(QStringLiteral(".torrent"), Qt::CaseInsensitive))
                valid = checkTorrentPath(input, input, &error);
            else
                error = makeError(rawUrl, QStringLiteral("invalid_link"));
        } else {
            error = makeError(rawUrl, QStringLiteral("invalid_link"));
        }
        if (!valid) {
            result.errors.append(error);
            continue;
        }
        result.hasValid = true;
    }
    if (!result.hasValid) {
        result.ok = false;
        result.error = result.errors.isEmpty()
                           ? QStringLiteral("No links were provided.")
                           : result.errors.first().toObject().value(QStringLiteral("message")).toString();
    }
    return result;
}

Result validateBatchText(const QString &text) {
    Result result;
    const QStringList tokens = text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (tokens.isEmpty()) {
        result.ok = false;
        result.error = QStringLiteral("No links were provided.");
        return result;
    }
    for (const QString &token : tokens) {
        const QString lower = token.toLower();
        bool valid = false;
        QJsonObject error;
        if (lower.startsWith(QStringLiteral("http://")) || lower.startsWith(QStringLiteral("https://"))
            || lower.startsWith(QStringLiteral("ftp://")) || lower.startsWith(QStringLiteral("ftps://"))) {
            const QUrl parsed(token);
            valid = parsed.isValid() && !parsed.host().isEmpty();
            if (!valid)
                error = makeError(token, QStringLiteral("invalid_link"));
        } else if (lower.startsWith(QStringLiteral("magnet:"))) {
            valid = checkMagnet(token, &error);
        } else {
            error = makeError(token, QStringLiteral("invalid_link"));
        }
        if (!valid) {
            result.errors.append(error);
            continue;
        }
        result.hasValid = true;
    }
    if (!result.hasValid) {
        result.ok = false;
        result.error = result.errors.isEmpty()
                           ? QStringLiteral("No links were provided.")
                           : result.errors.first().toObject().value(QStringLiteral("message")).toString();
    }
    return result;
}

} // namespace CliValidation
