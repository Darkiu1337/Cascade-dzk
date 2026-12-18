#pragma once

#include <QJsonArray>
#include <QString>
#include <QStringList>

// Pure CLI input validation shared by main.cpp and the test suite. It runs
// before any detached background instance is started so invalid input never
// leaves a daemon behind.
namespace CliValidation {

struct Result {
    bool ok = true;
    bool hasValid = false;
    QString error;
    QJsonArray errors;
};

Result validateAddUrls(const QStringList &urls);
Result validateBatchText(const QString &text);

} // namespace CliValidation
