#pragma once

#include <QDateTime>
#include <QHash>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

namespace ProactiveTechnicalSources {

using ReleaseFetcher = std::function<QVariantMap(const QString &repository)>;

// Polls only explicitly authorized public GitHub repositories. The caller must
// run this function away from the UI thread. No authentication token is used.
QVariantMap poll(const QVariantList &grants, const QHash<QString, QString> &cursors,
                 const QDateTime &nowUtc);

// Deterministic core exposed for tests: an empty cursor establishes the current
// release as a baseline; subsequent tag changes generate one read-only event.
QVariantMap pollUsingFetcher(const QVariantList &grants,
                             const QHash<QString, QString> &cursors,
                             const QDateTime &nowUtc,
                             const ReleaseFetcher &fetcher);

QString normalizedRepository(const QString &repository);

} // namespace ProactiveTechnicalSources
