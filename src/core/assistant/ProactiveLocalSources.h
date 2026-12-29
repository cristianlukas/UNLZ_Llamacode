#pragma once

#include <QDateTime>
#include <QHash>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

namespace ProactiveLocalSources {

using DirectoryScanner = std::function<QVariantMap(const QString &canonicalDirectory)>;

QString sourceIdForDirectory(const QString &canonicalDirectory);
QVariantMap scanDirectorySnapshot(const QString &directory);
QVariantMap poll(const QVariantList &grants, const QHash<QString, QString> &cursors,
                 const QDateTime &nowUtc);
QVariantMap pollUsingScanner(const QVariantList &grants,
                             const QHash<QString, QString> &cursors,
                             const QDateTime &nowUtc,
                             const DirectoryScanner &scanner);

} // namespace ProactiveLocalSources
