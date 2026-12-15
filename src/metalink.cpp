#include "metalink.h"

#include <QHash>
#include <QRegularExpression>
#include <QUrl>
#include <QXmlStreamReader>

namespace {

QString normalizeAlgorithm(const QString &type) {
    const QString value = type.trimmed().toLower().remove('-');
    if (value == QStringLiteral("sha256"))
        return QStringLiteral("sha256");
    if (value == QStringLiteral("sha512"))
        return QStringLiteral("sha512");
    if (value == QStringLiteral("sha1"))
        return QStringLiteral("sha1");
    if (value == QStringLiteral("md5"))
        return QStringLiteral("md5");
    return {};
}

bool isSafeMirrorUrl(const QString &url) {
    const QUrl parsed(url.trimmed());
    if (!parsed.isValid() || parsed.host().isEmpty())
        return false;
    const QString scheme = parsed.scheme().toLower();
    return scheme == QStringLiteral("http") || scheme == QStringLiteral("https")
           || scheme == QStringLiteral("ftp");
}

} // namespace

namespace Metalink {

QString checksumFromHash(const QString &type, const QString &hex) {
    const QString algorithm = normalizeAlgorithm(type);
    const QString normalized = hex.trimmed().toLower();
    if (algorithm.isEmpty())
        return {};
    const int expectedLength = algorithm == QStringLiteral("sha512") ? 128
                               : algorithm == QStringLiteral("sha1") ? 40
                               : algorithm == QStringLiteral("md5") ? 32
                                                                     : 64;
    static const QRegularExpression hexRe(QStringLiteral("^[0-9a-f]+$"));
    if (normalized.size() != expectedLength || !hexRe.match(normalized).hasMatch())
        return {};
    return algorithm + QStringLiteral(":") + normalized;
}

bool parse(const QByteArray &xml, QList<MetalinkEntry> *entries, QString *error) {
    if (!entries)
        return false;
    entries->clear();
    QXmlStreamReader reader(xml);
    MetalinkEntry current;
    bool inFile = false;
    bool inHash = false;
    QString hashType;
    QString hashText;
    bool inUrl = false;
    QString urlText;
    int fileCount = 0;
    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        if (token == QXmlStreamReader::StartElement) {
            const QString name = reader.name().toString().toLower();
            if (name == QStringLiteral("file")) {
                if (++fileCount > 200) {
                    if (error)
                        *error = QStringLiteral("Too many files in the Metalink document.");
                    return false;
                }
                current = MetalinkEntry{};
                inFile = true;
                for (const QXmlStreamAttribute &attr : reader.attributes()) {
                    const QString attrName = attr.name().toString().toLower();
                    if (attrName == QStringLiteral("name"))
                        current.fileName = attr.value().toString().trimmed();
                    else if (attrName == QStringLiteral("identity"))
                        current.fileName = attr.value().toString().trimmed();
                }
            } else if (name == QStringLiteral("size") && inFile) {
                const QString text = reader.readElementText().trimmed();
                bool ok = false;
                const qint64 size = text.toLongLong(&ok);
                if (ok && size >= 0)
                    current.size = size;
            } else if (name == QStringLiteral("hash") && inFile) {
                inHash = true;
                hashType.clear();
                hashText.clear();
                for (const QXmlStreamAttribute &attr : reader.attributes()) {
                    if (attr.name().toString().toLower() == QStringLiteral("type"))
                        hashType = attr.value().toString();
                }
            } else if (name == QStringLiteral("url") && inFile) {
                inUrl = true;
                urlText.clear();
            }
        } else if (token == QXmlStreamReader::Characters) {
            if (inHash)
                hashText += reader.text().toString();
            if (inUrl)
                urlText += reader.text().toString();
        } else if (token == QXmlStreamReader::EndElement) {
            const QString name = reader.name().toString().toLower();
            if (name == QStringLiteral("hash")) {
                inHash = false;
                const QString parsed = checksumFromHash(hashType, hashText);
                if (!parsed.isEmpty()) {
                    static const QHash<QString, int> strength{
                        {QStringLiteral("md5"), 1}, {QStringLiteral("sha1"), 2},
                        {QStringLiteral("sha256"), 3}, {QStringLiteral("sha512"), 4}};
                    const QString algo = parsed.section(':', 0, 0);
                    const int currentStrength = strength.value(current.checksumAlgorithm, 0);
                    if (strength.value(algo, 0) > currentStrength) {
                        current.checksumAlgorithm = algo;
                        current.checksumExpected = parsed.section(':', 1);
                    }
                }
            } else if (name == QStringLiteral("url")) {
                inUrl = false;
                const QString trimmed = urlText.trimmed();
                if (isSafeMirrorUrl(trimmed) && !current.mirrors.contains(trimmed))
                    current.mirrors << trimmed;
                urlText.clear();
            } else if (name == QStringLiteral("file") && inFile) {
                inFile = false;
                if (current.fileName.isEmpty())
                    current.fileName = QStringLiteral("download");
                static const QRegularExpression unsafeNameRe(QStringLiteral("[/\\\\\\x00-\\x1f]"));
                current.fileName.replace(unsafeNameRe, QStringLiteral("_"));
                if (!current.mirrors.isEmpty())
                    entries->append(current);
                current = MetalinkEntry{};
            }
        }
    }
    if (reader.hasError()) {
        if (error)
            *error = reader.errorString();
        return false;
    }
    if (entries->isEmpty()) {
        if (error)
            *error = QStringLiteral("No downloadable files were found in the Metalink document.");
        return false;
    }
    return true;
}

} // namespace Metalink
