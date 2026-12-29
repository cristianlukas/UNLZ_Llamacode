#include "ProactiveGoogleSources.h"

#include "core/google/GoogleWorkspaceApi.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>
#include <QUrl>
#include <algorithm>
#include <utility>

namespace ProactiveGoogleSources {
namespace {

constexpr auto kGmailSource = "google-gmail-inbox";
constexpr auto kCalendarSource = "google-calendar-events";
constexpr auto kTasksSource = "google-tasks-default";

QString headerValue(const QJsonObject &payload, const QString &wanted)
{
    for (const QJsonValue &value : payload.value(QStringLiteral("headers")).toArray()) {
        const QJsonObject header = value.toObject();
        if (header.value(QStringLiteral("name")).toString().compare(
                wanted, Qt::CaseInsensitive) == 0)
            return header.value(QStringLiteral("value")).toString().trimmed().left(1000);
    }
    return {};
}

QString stableKey(const QString &raw)
{
    return QString::fromLatin1(QCryptographicHash::hash(raw.toUtf8(), QCryptographicHash::Sha256)
                                   .toHex().left(32));
}

QString dateTimeValue(const QJsonObject &object)
{
    const QString dateTime = object.value(QStringLiteral("dateTime")).toString();
    if (!dateTime.isEmpty()) return dateTime;
    const QDate date = QDate::fromString(object.value(QStringLiteral("date")).toString(),
                                          Qt::ISODate);
    if (!date.isValid()) return {};
    return QDateTime(date, QTime(0, 0), QTimeZone::utc()).toString(Qt::ISODateWithMs);
}

QDateTime parseGoogleTime(const QString &value)
{
    QDateTime result = QDateTime::fromString(value, Qt::ISODateWithMs);
    if (!result.isValid()) result = QDateTime::fromString(value, Qt::ISODate);
    return result.isValid() ? result.toUTC() : QDateTime();
}

QString normalizedEventTime(const QJsonObject &event, const QString &key)
{
    return dateTimeValue(event.value(key).toObject());
}

QString safePollError(const QString &error)
{
    const QString value = error.trimmed().toLower();
    if (value.endsWith(QLatin1String("_scope_missing"))) return QStringLiteral("scope_missing");
    if (value.contains(QStringLiteral("autorización de google venció")))
        return QStringLiteral("authorization_expired");
    if (value.contains(QStringLiteral("denegó el acceso")))
        return QStringLiteral("permission_denied");
    if (value.contains(QStringLiteral("no encontró el elemento")))
        return QStringLiteral("resource_not_found");
    if (value.contains(QStringLiteral("temporalmente no disponible")))
        return QStringLiteral("service_unavailable");
    if (value.contains(QStringLiteral("venció por tiempo")))
        return QStringLiteral("request_timeout");
    if (value.contains(QStringLiteral("no se pudo conectar")))
        return QStringLiteral("network_unavailable");
    if (value.contains(QStringLiteral("json inválida")))
        return QStringLiteral("invalid_response");
    if (value == QLatin1String("gmail_read_scope_missing")
        || value == QLatin1String("calendar_read_scope_missing"))
        return QStringLiteral("scope_missing");
    if (value == QLatin1String("gmail_history_expired"))
        return QStringLiteral("history_cursor_expired");
    return error.isEmpty() ? QStringLiteral("source_unavailable")
                           : QStringLiteral("request_failed");
}

QVariantMap pollRecord(const QString &sourceId, const QString &resourceId,
                       const QString &accountId, bool ok, const QString &cursor,
                       const QString &error, const QDateTime &nowUtc)
{
    return {{QStringLiteral("sourceId"), sourceId},
            {QStringLiteral("resourceId"), resourceId},
            {QStringLiteral("accountId"), accountId},
            {QStringLiteral("ok"), ok},
            {QStringLiteral("cursor"), cursor},
            {QStringLiteral("error"), ok ? QString() : safePollError(error)},
            {QStringLiteral("lastSuccessUtc"), ok
                 ? nowUtc.toUTC().toString(Qt::ISODateWithMs) : QString()}};
}

bool validHistoryId(const QString &value)
{
    static const QRegularExpression pattern(QStringLiteral("^[0-9]{1,40}$"));
    return pattern.match(value).hasMatch();
}

QString earlierHistoryId(const QString &left, const QString &right)
{
    QString a = left;
    QString b = right;
    while (a.size() > 1 && a.startsWith(QLatin1Char('0'))) a.remove(0, 1);
    while (b.size() > 1 && b.startsWith(QLatin1Char('0'))) b.remove(0, 1);
    if (a.size() != b.size()) return a.size() < b.size() ? left : right;
    return a < b ? left : right;
}

QString gmailCursorForGrants(const QVariantList &sourceGrants, const QString &accountId,
                             bool *needsBootstrap)
{
    bool found = false;
    QString cursor;
    bool bootstrap = false;
    for (const QVariant &value : sourceGrants) {
        const QVariantMap source = value.toMap();
        if (!source.value(QStringLiteral("enabled")).toBool()
            || !source.value(QStringLiteral("authorized")).toBool()
            || source.value(QStringLiteral("accountId")).toString() != accountId
            || source.value(QStringLiteral("sourceId")).toString() != QLatin1String(kGmailSource)
            || source.value(QStringLiteral("resourceId")).toString() != QLatin1String("inbox"))
            continue;
        found = true;
        const QString candidate = source.value(QStringLiteral("cursor")).toString().trimmed();
        if (!validHistoryId(candidate)) {
            bootstrap = true;
            continue;
        }
        cursor = cursor.isEmpty() ? candidate : earlierHistoryId(cursor, candidate);
    }
    if (!found || cursor.isEmpty()) bootstrap = true;
    if (needsBootstrap) *needsBootstrap = bootstrap;
    return bootstrap ? QString() : cursor;
}

QVariantMap gmailUnreadEvent(const QJsonObject &data, const QString &messageId,
                             const QString &accountId, const QDateTime &nowUtc)
{
    const QJsonArray labelIds = data.value(QStringLiteral("labelIds")).toArray();
    if (!labelIds.contains(QStringLiteral("INBOX"))
        || !labelIds.contains(QStringLiteral("UNREAD")))
        return {};
    const QJsonObject payload = data.value(QStringLiteral("payload")).toObject();
    const QString subject = headerValue(payload, QStringLiteral("Subject"));
    const QString from = headerValue(payload, QStringLiteral("From"));
    const QString snippet = data.value(QStringLiteral("snippet")).toString().trimmed().left(512);
    const qint64 internalDate = data.value(QStringLiteral("internalDate")).toString().toLongLong();
    const QDateTime occurredAt = internalDate > 0
        ? QDateTime::fromMSecsSinceEpoch(internalDate, QTimeZone::utc()) : nowUtc.toUTC();
    return {{QStringLiteral("sourceId"), QString::fromLatin1(kGmailSource)},
            {QStringLiteral("accountId"), accountId},
            {QStringLiteral("resourceId"), QStringLiteral("inbox")},
            {QStringLiteral("sourceVersion"), data.value(QStringLiteral("historyId")).toString()},
            {QStringLiteral("dedupeKey"), QStringLiteral("gmail:%1").arg(messageId)},
            {QStringLiteral("occurredAtUtc"), occurredAt.toUTC().toString(Qt::ISODateWithMs)},
            {QStringLiteral("kind"), QStringLiteral("google.gmail_unread")},
            {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
            {QStringLiteral("evidence"), QVariantMap{
                {QStringLiteral("title"), subject.isEmpty() ? QStringLiteral("Correo sin asunto") : subject},
                {QStringLiteral("summary"), snippet},
                {QStringLiteral("sourceLabel"), QStringLiteral("Gmail · %1").arg(from)},
                {QStringLiteral("sender"), from},
                {QStringLiteral("messageId"), messageId},
                {QStringLiteral("uri"), QStringLiteral("https://mail.google.com/mail/u/0/#all/%1").arg(messageId)},
                {QStringLiteral("occurredAt"), occurredAt.toUTC().toString(Qt::ISODateWithMs)},
                {QStringLiteral("version"), data.value(QStringLiteral("historyId")).toString()}}}};
}

QVariantMap calendarEvent(const QJsonObject &raw, const QString &accountId,
                          const QString &calendarId, const QDateTime &nowUtc)
{
    const QString id = raw.value(QStringLiteral("id")).toString().trimmed();
    const QString title = raw.value(QStringLiteral("summary")).toString().trimmed();
    const QString updated = raw.value(QStringLiteral("updated")).toString().trimmed();
    const QString startAt = normalizedEventTime(raw, QStringLiteral("start"));
    const QString endAt = normalizedEventTime(raw, QStringLiteral("end"));
    const QDateTime start = parseGoogleTime(startAt);
    if (id.isEmpty() || !start.isValid()) return {};
    const QDateTime updatedAt = parseGoogleTime(updated);
    const bool changedRecently = updatedAt.isValid() && updatedAt >= nowUtc.addDays(-3);
    const bool startsSoon = start >= nowUtc && start <= nowUtc.addSecs(2 * 3600);
    if (!changedRecently && !startsSoon) return {};
    const QString version = updated.isEmpty()
        ? startAt + QLatin1Char('/') + endAt : updated;
    const QString kind = changedRecently ? QStringLiteral("google.calendar_event_changed")
                                         : QStringLiteral("google.calendar_event_upcoming");
    QString link = raw.value(QStringLiteral("htmlLink")).toString().trimmed();
    const QUrl url(link);
    if (!url.isValid() || (url.scheme() != QLatin1String("https")
                           && url.scheme() != QLatin1String("http")))
        link.clear();
    return {{QStringLiteral("sourceId"), QString::fromLatin1(kCalendarSource)},
            {QStringLiteral("accountId"), accountId},
            {QStringLiteral("resourceId"), calendarId},
            {QStringLiteral("sourceVersion"), version},
            {QStringLiteral("dedupeKey"), QStringLiteral("calendar:%1:%2")
                 .arg(calendarId, stableKey(id + QLatin1Char('|') + version))},
            {QStringLiteral("occurredAtUtc"), nowUtc.toUTC().toString(Qt::ISODateWithMs)},
            {QStringLiteral("kind"), kind},
            {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
            {QStringLiteral("evidence"), QVariantMap{
                 {QStringLiteral("title"), title.isEmpty() ? QStringLiteral("Evento de Calendar") : title},
                 {QStringLiteral("summary"), raw.value(QStringLiteral("description")).toString().left(512)},
                 {QStringLiteral("uri"), link},
                 {QStringLiteral("sourceLabel"), QStringLiteral("Google Calendar")},
                 {QStringLiteral("eventId"), id},
                 {QStringLiteral("occurredAt"), updated},
                 {QStringLiteral("version"), version},
                 {QStringLiteral("startAt"), startAt},
                 {QStringLiteral("endAt"), endAt},
                 {QStringLiteral("location"), raw.value(QStringLiteral("location")).toString().left(512)},
                 {QStringLiteral("dueAt"), startAt}}}};
}

QVariantList calendarResolutionSuggestions(const QVariantMap &left,
                                           const QVariantMap &right,
                                           const QVariantList &intervals,
                                           const QDateTime &nowUtc)
{
    QVariantList suggestions;
    QSet<QString> seen;
    const auto addForMove = [&](const QVariantMap &moving,
                                const QDateTime &movingStart,
                                const QDateTime &movingEnd,
                                const QVariantMap &blocker,
                                const QDateTime &blockerStart,
                                const QDateTime &blockerEnd) {
        const QVariantMap raw = moving.value(QStringLiteral("raw")).toMap();
        const QVariantMap blockerRaw = blocker.value(QStringLiteral("raw")).toMap();
        const QString movingId = raw.value(QStringLiteral("id")).toString();
        const QString title = raw.value(QStringLiteral("summary")).toString().trimmed();
        const qint64 durationMs = movingStart.msecsTo(movingEnd);
        if (movingId.isEmpty() || title.isEmpty() || durationMs <= 0) return;

        for (int direction = 0; direction < 2 && suggestions.size() < 3; ++direction) {
            for (int day = 0; day < 7 && suggestions.size() < 3; ++day) {
                const bool before = direction == 0;
                const QDateTime candidateStart = before
                    ? blockerStart.addDays(day).addMSecs(-durationMs)
                    : blockerEnd.addDays(day);
                const QDateTime candidateEnd = candidateStart.addMSecs(durationMs);
                if (candidateStart < nowUtc) continue;
                bool free = true;
                for (const QVariant &intervalValue : intervals) {
                    const QVariantMap interval = intervalValue.toMap();
                    const QVariantMap intervalRaw = interval.value(QStringLiteral("raw")).toMap();
                    if (intervalRaw.value(QStringLiteral("id")).toString() == movingId)
                        continue;
                    const QDateTime occupiedStart = interval.value(QStringLiteral("start")).toDateTime();
                    const QDateTime occupiedEnd = interval.value(QStringLiteral("end")).toDateTime();
                    if (candidateStart < occupiedEnd && candidateEnd > occupiedStart) {
                        free = false;
                        break;
                    }
                }
                if (!free) continue;
                const QString blockerTitle = blockerRaw.value(QStringLiteral("summary")).toString()
                                                 .trimmed().left(48);
                const QString slot = QStringLiteral("Mover \"%1\" %2 de \"%3\" a %4–%5 UTC")
                    .arg(title.left(48), before ? QStringLiteral("antes") : QStringLiteral("después"),
                         blockerTitle,
                         candidateStart.toUTC().toString(QStringLiteral("yyyy-MM-dd HH:mm")),
                         candidateEnd.toUTC().toString(QStringLiteral("yyyy-MM-dd HH:mm")));
                if (!seen.contains(slot)) {
                    seen.insert(slot);
                    suggestions.append(slot.left(128));
                }
            }
        }
    };

    const QDateTime leftStart = left.value(QStringLiteral("start")).toDateTime();
    const QDateTime leftEnd = left.value(QStringLiteral("end")).toDateTime();
    const QDateTime rightStart = right.value(QStringLiteral("start")).toDateTime();
    const QDateTime rightEnd = right.value(QStringLiteral("end")).toDateTime();
    addForMove(left, leftStart, leftEnd, right, rightStart, rightEnd);
    addForMove(right, rightStart, rightEnd, left, leftStart, leftEnd);
    return suggestions;
}

QVariantMap calendarConflict(const QVariantMap &left, const QVariantMap &right,
                             const QString &accountId, const QString &calendarId,
                             const QDateTime &overlapStart, const QDateTime &overlapEnd,
                             const QDateTime &nowUtc,
                             const QVariantList &suggestions)
{
    const QVariantMap a = left.value(QStringLiteral("raw")).toMap();
    const QVariantMap b = right.value(QStringLiteral("raw")).toMap();
    const QString aId = a.value(QStringLiteral("id")).toString();
    const QString bId = b.value(QStringLiteral("id")).toString();
    const QString aUpdated = a.value(QStringLiteral("updated")).toString();
    const QString bUpdated = b.value(QStringLiteral("updated")).toString();
    const QString aTitle = a.value(QStringLiteral("summary")).toString().trimmed();
    const QString bTitle = b.value(QStringLiteral("summary")).toString().trimmed();
    QStringList identities{aId + QLatin1Char('|') + aUpdated,
                           bId + QLatin1Char('|') + bUpdated};
    std::sort(identities.begin(), identities.end());
    const QString identity = identities.join(QLatin1Char('|'));
    const QString startText = overlapStart.toString(Qt::ISODateWithMs);
    const QString endText = overlapEnd.toString(Qt::ISODateWithMs);
    QString link = a.value(QStringLiteral("htmlLink")).toString();
    const QUrl url(link);
    if (!url.isValid() || (url.scheme() != QLatin1String("https")
                           && url.scheme() != QLatin1String("http")))
        link.clear();
    QString summary = QStringLiteral("Dos eventos se superponen de %1 a %2 UTC.")
                          .arg(startText, endText);
    if (suggestions.isEmpty()) {
        summary += QStringLiteral(" No se encontró un espacio libre próximo en los próximos 7 días.");
    } else {
        QStringList suggestionText;
        for (const QVariant &value : suggestions) suggestionText.append(value.toString());
        summary += QStringLiteral(" Alternativas tentativas sin modificar Calendar (UTC; sin horario laboral): %1")
                       .arg(suggestionText.join(QStringLiteral("; ")));
    }
    return {{QStringLiteral("sourceId"), QString::fromLatin1(kCalendarSource)},
            {QStringLiteral("accountId"), accountId},
            {QStringLiteral("resourceId"), calendarId},
            {QStringLiteral("sourceVersion"), aUpdated + QLatin1Char('|') + bUpdated},
            {QStringLiteral("dedupeKey"), QStringLiteral("calendar-conflict:%1")
                 .arg(stableKey(identity))},
            {QStringLiteral("occurredAtUtc"), nowUtc.toUTC().toString(Qt::ISODateWithMs)},
            {QStringLiteral("kind"), QStringLiteral("google.calendar_conflict")},
            {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
            {QStringLiteral("evidence"), QVariantMap{
                 {QStringLiteral("title"), QStringLiteral("Conflicto: %1 / %2")
                      .arg(aTitle.isEmpty() ? QStringLiteral("Evento") : aTitle,
                           bTitle.isEmpty() ? QStringLiteral("Evento") : bTitle)},
                 {QStringLiteral("summary"), summary.left(512)},
                 {QStringLiteral("suggestedSlots"), suggestions},
                 {QStringLiteral("uri"), link},
                 {QStringLiteral("sourceLabel"), QStringLiteral("Google Calendar")},
                 {QStringLiteral("eventId"), aId + QLatin1Char('|') + bId},
                 {QStringLiteral("version"), aUpdated + QLatin1Char('|') + bUpdated},
                 {QStringLiteral("startAt"), startText},
                 {QStringLiteral("endAt"), endText}}}};
}

} // namespace

QVariantList calendarConflicts(const QVariantList &events, const QString &accountId,
                               const QString &calendarId, const QDateTime &nowUtc)
{
    QVariantList intervals;
    for (const QVariant &value : events) {
        const QJsonObject raw = QJsonObject::fromVariantMap(value.toMap());
        if (raw.value(QStringLiteral("status")).toString() == QLatin1String("cancelled"))
            continue;
        const QDateTime start = parseGoogleTime(normalizedEventTime(raw, QStringLiteral("start")));
        const QDateTime end = parseGoogleTime(normalizedEventTime(raw, QStringLiteral("end")));
        if (!start.isValid() || !end.isValid() || start >= end) continue;
        intervals.append(QVariantMap{{QStringLiteral("raw"), raw.toVariantMap()},
                                     {QStringLiteral("start"), start},
                                     {QStringLiteral("end"), end}});
    }
    std::stable_sort(intervals.begin(), intervals.end(), [](const QVariant &left,
                                                             const QVariant &right) {
        const QVariantMap a = left.toMap();
        const QVariantMap b = right.toMap();
        const QDateTime aStart = a.value(QStringLiteral("start")).toDateTime();
        const QDateTime bStart = b.value(QStringLiteral("start")).toDateTime();
        if (aStart != bStart) return aStart < bStart;
        return a.value(QStringLiteral("raw")).toMap().value(QStringLiteral("id")).toString()
            < b.value(QStringLiteral("raw")).toMap().value(QStringLiteral("id")).toString();
    });
    QVariantList conflicts;
    for (int i = 0; i < intervals.size() && conflicts.size() < 20; ++i) {
        const QVariantMap a = intervals.at(i).toMap();
        for (int j = i + 1; j < intervals.size() && conflicts.size() < 20; ++j) {
            const QVariantMap b = intervals.at(j).toMap();
            const QDateTime start = qMax(a.value(QStringLiteral("start")).toDateTime(),
                                         b.value(QStringLiteral("start")).toDateTime());
            const QDateTime end = qMin(a.value(QStringLiteral("end")).toDateTime(),
                                       b.value(QStringLiteral("end")).toDateTime());
            if (start < end && end > nowUtc)
                conflicts.append(calendarConflict(
                    a, b, accountId, calendarId, start, end, nowUtc,
                    calendarResolutionSuggestions(a, b, intervals, nowUtc)));
        }
    }
    return conflicts;
}

QVariantList dueTaskEvents(const QVariantList &tasks, const QString &accountId,
                           const QString &taskListId, const QDateTime &nowUtc)
{
    QVariantList events;
    if (accountId.trimmed().isEmpty() || taskListId.trimmed().isEmpty() || !nowUtc.isValid())
        return events;
    for (const QVariant &value : tasks) {
        if (events.size() >= 20) break;
        const QJsonObject task = QJsonObject::fromVariantMap(value.toMap());
        if (task.value(QStringLiteral("status")).toString() == QLatin1String("completed"))
            continue;
        const QString id = task.value(QStringLiteral("id")).toString().trimmed();
        const QString dueText = task.value(QStringLiteral("due")).toString().trimmed();
        const QDateTime due = parseGoogleTime(dueText);
        if (id.isEmpty() || !due.isValid() || due > nowUtc.addDays(7)) continue;
        const QString updated = task.value(QStringLiteral("updated")).toString().trimmed();
        const QString version = updated.isEmpty() ? dueText : updated;
        events.append(QVariantMap{
            {QStringLiteral("sourceId"), QString::fromLatin1(kTasksSource)},
            {QStringLiteral("accountId"), accountId},
            {QStringLiteral("resourceId"), taskListId},
            {QStringLiteral("sourceVersion"), version},
            {QStringLiteral("dedupeKey"), QStringLiteral("task:%1:%2").arg(id, stableKey(version))},
            {QStringLiteral("occurredAtUtc"), due.toString(Qt::ISODateWithMs)},
            {QStringLiteral("kind"), QStringLiteral("google.task_due")},
            {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
            {QStringLiteral("evidence"), QVariantMap{
                {QStringLiteral("title"), task.value(QStringLiteral("title")).toString().trimmed()
                     .left(512)},
                {QStringLiteral("summary"), task.value(QStringLiteral("notes")).toString()
                     .trimmed().left(512)},
                {QStringLiteral("sourceLabel"), QStringLiteral("Google Tasks")},
                {QStringLiteral("taskId"), id},
                {QStringLiteral("dueAt"), due.toUTC().toString(Qt::ISODateWithMs)},
                {QStringLiteral("occurredAt"), updated},
                {QStringLiteral("version"), version}}}});
    }
    return events;
}

QVariantMap poll(const QString &accessToken, const QStringList &grantedScopes,
                 const QString &accountId, const QVariantList &sourceGrants,
                 const QDateTime &nowUtc)
{
    GoogleWorkspaceSecurity::GoogleWorkspaceApi api;
    return pollUsingApi(accessToken, grantedScopes, accountId, sourceGrants, nowUtc, api);
}

QVariantMap pollUsingApi(const QString &accessToken, const QStringList &grantedScopes,
                         const QString &accountId, const QVariantList &sourceGrants,
                         const QDateTime &nowUtc,
                         GoogleWorkspaceSecurity::GoogleWorkspaceApi &api)
{
    QVariantList events;
    QVariantList polls;
    if (accessToken.trimmed().isEmpty() || accountId.trimmed().isEmpty() || !nowUtc.isValid())
        return {{QStringLiteral("events"), events}, {QStringLiteral("polls"), polls}};

    QSet<QString> calendars;
    bool pollInbox = false;
    bool pollTasks = false;
    for (const QVariant &value : sourceGrants) {
        const QVariantMap source = value.toMap();
        if (!source.value(QStringLiteral("enabled")).toBool()
            || !source.value(QStringLiteral("authorized")).toBool()
            || source.value(QStringLiteral("accountId")).toString() != accountId)
            continue;
        const QString sourceId = source.value(QStringLiteral("sourceId")).toString();
        const QString resourceId = source.value(QStringLiteral("resourceId")).toString();
        if (sourceId == QLatin1String(kGmailSource)
            && resourceId == QLatin1String("inbox"))
            pollInbox = true;
        else if (sourceId == QLatin1String(kCalendarSource) && !resourceId.isEmpty())
            calendars.insert(resourceId);
        else if (sourceId == QLatin1String(kTasksSource)
                 && resourceId == QLatin1String("@default"))
            pollTasks = true;
    }

    if (pollInbox) {
        if (!GoogleWorkspaceSecurity::grantsCapability(
                GoogleWorkspaceSecurity::Capability::GmailRead, grantedScopes)) {
            polls.append(pollRecord(QString::fromLatin1(kGmailSource), QStringLiteral("inbox"),
                                    accountId, false, {}, QStringLiteral("gmail_read_scope_missing"),
                                    nowUtc));
        } else {
            bool needsBootstrap = false;
            const QString startHistoryId = gmailCursorForGrants(sourceGrants, accountId,
                                                                 &needsBootstrap);
            QString nextCursor;
            QString error;
            bool ok = false;
            const auto bootstrapInbox = [&]() {
                const auto profile = api.gmailProfile(accessToken, grantedScopes);
                if (!profile.ok) { error = profile.error; return false; }
                const QString profileHistoryId = profile.data.value(QStringLiteral("historyId"))
                                                    .toString();
                if (!validHistoryId(profileHistoryId)) {
                    error = QStringLiteral("invalid gmail profile history id");
                    return false;
                }
                const auto search = api.searchGmail(accessToken, grantedScopes,
                    QStringLiteral("is:unread in:inbox newer_than:7d"), {}, 10);
                if (!search.ok) { error = search.error; return false; }
                const QJsonArray ids = search.data.value(QStringLiteral("messages")).toArray();
                for (int i = 0; i < ids.size() && i < 8; ++i) {
                    const QString messageId = ids.at(i).toObject().value(QStringLiteral("id")).toString();
                    if (messageId.isEmpty()) continue;
                    const auto message = api.readGmailMessageMetadata(accessToken, grantedScopes,
                                                                       messageId);
                    if (!message.ok) {
                        if (message.httpStatus == 404) continue;
                        error = message.error;
                        return false;
                    }
                    const QVariantMap event = gmailUnreadEvent(message.data, messageId,
                                                                accountId, nowUtc);
                    if (!event.isEmpty()) events.append(event);
                }
                nextCursor = profileHistoryId;
                return true;
            };

            if (needsBootstrap) {
                ok = bootstrapInbox();
            } else {
                QString cursor = startHistoryId;
                QString pageToken;
                QString responseHistoryId;
                bool staleCursor = false;
                bool failed = false;
                QSet<QString> processedMessageIds;
                constexpr int maxHistoryPagesPerPoll = 5;
                for (int page = 0; page < maxHistoryPagesPerPoll; ++page) {
                    const auto historyResult = api.listGmailHistory(accessToken, grantedScopes,
                                                                    startHistoryId, pageToken, 100);
                    if (!historyResult.ok) {
                        if (historyResult.httpStatus == 404) staleCursor = true;
                        else { error = historyResult.error; failed = true; }
                        break;
                    }
                    responseHistoryId = historyResult.data.value(QStringLiteral("historyId")).toString();
                    if (!validHistoryId(responseHistoryId)) {
                        error = QStringLiteral("invalid gmail history response");
                        failed = true;
                        break;
                    }
                    const QJsonArray history = historyResult.data.value(QStringLiteral("history")).toArray();
                    for (const QJsonValue &recordValue : history) {
                        const QJsonObject record = recordValue.toObject();
                        const QString recordId = record.value(QStringLiteral("id")).toString();
                        if (!validHistoryId(recordId)) {
                            error = QStringLiteral("invalid gmail history record");
                            failed = true;
                            break;
                        }
                        QStringList messageIds;
                        const auto addId = [&messageIds, &processedMessageIds](const QJsonObject &message) {
                            const QString id = message.value(QStringLiteral("id")).toString().trimmed();
                            if (!id.isEmpty() && !processedMessageIds.contains(id)) {
                                processedMessageIds.insert(id);
                                messageIds.append(id);
                            }
                        };
                        for (const QJsonValue &added : record.value(QStringLiteral("messagesAdded")).toArray())
                            addId(added.toObject().value(QStringLiteral("message")).toObject());
                        for (const QJsonValue &label : record.value(QStringLiteral("labelsAdded")).toArray()) {
                            const QJsonObject change = label.toObject();
                            if (change.value(QStringLiteral("labelIds")).toArray()
                                    .contains(QStringLiteral("UNREAD")))
                                addId(change.value(QStringLiteral("message")).toObject());
                        }
                        for (const QString &messageId : std::as_const(messageIds)) {
                            const auto message = api.readGmailMessageMetadata(accessToken,
                                                                              grantedScopes,
                                                                              messageId);
                            if (!message.ok) {
                                if (message.httpStatus == 404) continue;
                                error = message.error;
                                failed = true;
                                break;
                            }
                            const QVariantMap event = gmailUnreadEvent(message.data, messageId,
                                                                        accountId, nowUtc);
                            if (!event.isEmpty()) events.append(event);
                        }
                        if (failed) break;
                        cursor = recordId;
                    }
                    if (failed) break;
                    pageToken = historyResult.data.value(QStringLiteral("nextPageToken")).toString();
                    if (pageToken.isEmpty()) {
                        nextCursor = responseHistoryId;
                        break;
                    }
                    if (page == maxHistoryPagesPerPoll - 1) {
                        // Cursor al último registro completo: la siguiente consulta
                        // continúa desde ahí sin perder páginas ni guardar tokens.
                        nextCursor = cursor;
                        break;
                    }
                }
                if (staleCursor) {
                    error.clear();
                    ok = bootstrapInbox();
                    if (!ok && error.isEmpty()) error = QStringLiteral("gmail_history_expired");
                } else if (!failed) {
                    if (nextCursor.isEmpty()) nextCursor = cursor;
                    ok = validHistoryId(nextCursor);
                    if (!ok) error = QStringLiteral("invalid gmail history cursor");
                }
            }
            polls.append(pollRecord(QString::fromLatin1(kGmailSource), QStringLiteral("inbox"),
                                    accountId, ok, ok ? nextCursor : QString(), error, nowUtc));
        }
    }

    if (pollTasks) {
        if (!GoogleWorkspaceSecurity::grantsCapability(
                GoogleWorkspaceSecurity::Capability::TasksRead, grantedScopes)) {
            polls.append(pollRecord(QString::fromLatin1(kTasksSource), QStringLiteral("@default"),
                                    accountId, false, {}, QStringLiteral("tasks_read_scope_missing"),
                                    nowUtc));
        } else {
            const auto result = api.listTasks(accessToken, grantedScopes,
                                               QStringLiteral("@default"), 100);
            if (!result.ok) {
                polls.append(pollRecord(QString::fromLatin1(kTasksSource),
                                        QStringLiteral("@default"), accountId, false, {},
                                        result.error, nowUtc));
            } else {
                const QJsonArray items = result.data.value(QStringLiteral("items")).toArray();
                QVariantList tasks;
                for (const QJsonValue &item : items) tasks.append(item.toObject().toVariantMap());
                const QVariantList dueEvents = dueTaskEvents(tasks, accountId,
                                                              QStringLiteral("@default"), nowUtc);
                for (const QVariant &event : dueEvents) events.append(event);
                polls.append(pollRecord(QString::fromLatin1(kTasksSource),
                                        QStringLiteral("@default"), accountId, true,
                                        nowUtc.toUTC().toString(Qt::ISODateWithMs), {}, nowUtc));
            }
        }
    }

    for (const QString &calendarId : std::as_const(calendars)) {
        if (!GoogleWorkspaceSecurity::grantsCapability(
                GoogleWorkspaceSecurity::Capability::CalendarEventsRead, grantedScopes)) {
            polls.append(pollRecord(QString::fromLatin1(kCalendarSource), calendarId,
                                    accountId, false, {}, QStringLiteral("calendar_read_scope_missing"),
                                    nowUtc));
            continue;
        }
        const auto result = api.listCalendarEvents(accessToken, grantedScopes, calendarId,
            GoogleWorkspaceSecurity::rfc3339(nowUtc.addSecs(-3600)),
            GoogleWorkspaceSecurity::rfc3339(nowUtc.addDays(7)), 100);
        if (!result.ok) {
            polls.append(pollRecord(QString::fromLatin1(kCalendarSource), calendarId,
                                    accountId, false, {}, result.error, nowUtc));
            continue;
        }
        QVariantList calendarItems;
        QString cursor = nowUtc.toUTC().toString(Qt::ISODateWithMs);
        for (const QJsonValue &value : result.data.value(QStringLiteral("items")).toArray()) {
            const QJsonObject raw = value.toObject();
            if (raw.value(QStringLiteral("status")).toString() == QLatin1String("cancelled"))
                continue;
            QVariantMap change = calendarEvent(raw, accountId, calendarId, nowUtc);
            if (!change.isEmpty()) events.append(change);
            calendarItems.append(raw.toVariantMap());
            const QString updated = raw.value(QStringLiteral("updated")).toString();
            if (!updated.isEmpty() && updated > cursor) cursor = updated;
        }
        const QVariantList conflicts = calendarConflicts(calendarItems, accountId, calendarId,
                                                         nowUtc);
        for (const QVariant &value : conflicts) events.append(value);
        polls.append(pollRecord(QString::fromLatin1(kCalendarSource), calendarId,
                                accountId, true, cursor, {}, nowUtc));
    }
    return {{QStringLiteral("events"), events}, {QStringLiteral("polls"), polls}};
}

} // namespace ProactiveGoogleSources
