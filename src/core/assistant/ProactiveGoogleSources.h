#pragma once

#include <QDateTime>
#include <QVariantList>
#include <QVariantMap>

namespace GoogleWorkspaceSecurity { class GoogleWorkspaceApi; }

namespace ProactiveGoogleSources {

// Fetches only explicitly granted resources. Network calls are synchronous;
// the caller must run this function on a worker thread and validate the account
// generation again before ingesting its result.
QVariantMap poll(const QString &accessToken, const QStringList &grantedScopes,
                 const QString &accountId, const QVariantList &sourceGrants,
                 const QDateTime &nowUtc);
// Explicit API injection keeps source synchronization tests deterministic.
QVariantMap pollUsingApi(const QString &accessToken, const QStringList &grantedScopes,
                         const QString &accountId, const QVariantList &sourceGrants,
                         const QDateTime &nowUtc,
                         GoogleWorkspaceSecurity::GoogleWorkspaceApi &api);

// Pure deterministic projections used by the poller and regression tests.
QVariantList calendarConflicts(const QVariantList &events, const QString &accountId,
                               const QString &calendarId, const QDateTime &nowUtc);
QVariantList dueTaskEvents(const QVariantList &tasks, const QString &accountId,
                           const QString &taskListId, const QDateTime &nowUtc);

} // namespace ProactiveGoogleSources
