#include "ProactiveDigest.h"

#include "GoogleWorkspaceApi.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QList>
#include <QStringList>
#include <algorithm>

namespace ProactiveDigest {
namespace {

struct Event {
    QString title;
    QDateTime start;
    QDateTime end;
    bool allDay = false;
};

QDateTime parseInstant(const QJsonObject &slot, const QDateTime &now, bool *allDay)
{
    const QString dt = slot.value(QStringLiteral("dateTime")).toString();
    if (!dt.isEmpty()) {
        QDateTime parsed = QDateTime::fromString(dt, Qt::ISODateWithMs);
        if (!parsed.isValid()) parsed = QDateTime::fromString(dt, Qt::ISODate);
        if (allDay) *allDay = false;
        return parsed.isValid() ? parsed.toTimeZone(now.timeZone()) : QDateTime();
    }
    const QDate d = QDate::fromString(slot.value(QStringLiteral("date")).toString(), Qt::ISODate);
    if (!d.isValid()) return {};
    if (allDay) *allDay = true;
    return QDateTime(d, QTime(0, 0), now.timeZone());
}

// RFC3339 con offset explícito (local_reminder_create lo exige).
QString rfc3339(const QDateTime &dt)
{
    const int off = dt.offsetFromUtc();
    const int absMin = qAbs(off) / 60;
    return dt.toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss"))
        + (off < 0 ? QLatin1Char('-') : QLatin1Char('+'))
        + QStringLiteral("%1:%2").arg(absMin / 60, 2, 10, QLatin1Char('0'))
                                 .arg(absMin % 60, 2, 10, QLatin1Char('0'));
}

QString clean(const QString &s, int max)
{
    QString t = s.simplified();
    if (t.size() > max) t = t.left(max - 1) + QChar(0x2026);
    return t;
}

QString minutesPhrase(qint64 minutes)
{
    if (minutes < 60) return QStringLiteral("en %1 min").arg(minutes);
    const qint64 h = minutes / 60, m = minutes % 60;
    return m == 0 ? QStringLiteral("en %1 h").arg(h) : QStringLiteral("en %1 h %2 min").arg(h).arg(m);
}

} // namespace

Result build(const QJsonArray &events, const QJsonArray &tasks,
             const QList<Mail> &mails, int unreadTotal, const QDateTime &now,
             const QSet<QString> &dismissed)
{
    Result r;
    QStringList lines;
    const QDateTime horizon = now.addSecs(24 * 3600);

    // ── Eventos: lo que sigue en las próximas 24 h ─────────────────────────
    QList<Event> upcoming;
    for (const QJsonValue &v : events) {
        const QJsonObject e = v.toObject();
        if (e.value(QStringLiteral("status")).toString() == QLatin1String("cancelled")) continue;
        Event ev;
        ev.title = clean(e.value(QStringLiteral("summary")).toString(QStringLiteral("(sin título)")), 80);
        ev.start = parseInstant(e.value(QStringLiteral("start")).toObject(), now, &ev.allDay);
        bool endAllDay = false;
        ev.end = parseInstant(e.value(QStringLiteral("end")).toObject(), now, &endAllDay);
        if (!ev.start.isValid()) continue;
        if (!ev.end.isValid() || ev.end <= ev.start)
            ev.end = ev.allDay ? ev.start.addDays(1) : ev.start.addSecs(3600);
        if (ev.end <= now || ev.start >= horizon) continue;
        upcoming << ev;
    }
    std::sort(upcoming.begin(), upcoming.end(),
              [](const Event &a, const Event &b) { return a.start < b.start; });
    r.upcomingEvents = upcoming.size();

    if (!upcoming.isEmpty()) {
        lines << QStringLiteral("Agenda (próximas 24 h):");
        for (const Event &ev : std::as_const(upcoming)) {
            if (ev.allDay) {
                lines << QStringLiteral("- Todo el día: %1").arg(ev.title);
            } else if (ev.start <= now) {
                lines << QStringLiteral("- En curso hasta las %1: %2")
                             .arg(ev.end.toString(QStringLiteral("HH:mm")), ev.title);
            } else {
                lines << QStringLiteral("- %1 %2 (%3)")
                             .arg(ev.start.toString(QStringLiteral("HH:mm")), ev.title,
                                  minutesPhrase(now.secsTo(ev.start) / 60));
            }
        }
        // Superposiciones entre eventos con horario.
        QList<Event> timed;
        for (const Event &ev : std::as_const(upcoming)) if (!ev.allDay) timed << ev;
        for (int i = 1; i < timed.size(); ++i) {
            if (timed[i].start < timed[i - 1].end) {
                r.suggestions.append(QJsonObject{
                    {QStringLiteral("kind"), QStringLiteral("conflict")},
                    {QStringLiteral("text"), QStringLiteral("\"%1\" y \"%2\" se superponen a las %3.")
                         .arg(timed[i - 1].title, timed[i].title,
                              timed[i].start.toString(QStringLiteral("HH:mm")))}});
            }
        }
        // Aviso 10 min antes del próximo evento con horario si falta entre
        // 15 min y 4 h (antes no tiene sentido; después, conviene más tarde).
        for (const Event &ev : std::as_const(timed)) {
            if (ev.start <= now) continue;
            const qint64 mins = now.secsTo(ev.start) / 60;
            if (mins >= 15 && mins <= 240) {
                r.suggestions.append(QJsonObject{
                    {QStringLiteral("kind"), QStringLiteral("reminder")},
                    {QStringLiteral("text"), QStringLiteral("Avisarte 10 minutos antes de \"%1\".").arg(ev.title)},
                    {QStringLiteral("tool"), QStringLiteral("local_reminder_create")},
                    {QStringLiteral("args"), QJsonObject{
                        {QStringLiteral("due_at"), rfc3339(ev.start.addSecs(-600))},
                        {QStringLiteral("title"), QStringLiteral("En 10 min: %1").arg(ev.title)}}}});
            }
            break;
        }
    }

    // ── Tareas: vencidas y de hoy ─────────────────────────────────────────
    QStringList overdue, today;
    const QDate todayDate = now.date();
    for (const QJsonValue &v : tasks) {
        const QJsonObject t = v.toObject();
        if (t.value(QStringLiteral("status")).toString() == QLatin1String("completed")) continue;
        const QString due = t.value(QStringLiteral("due")).toString();
        if (due.size() < 10) continue;
        const QDate d = QDate::fromString(due.left(10), Qt::ISODate);   // Tasks guarda sólo el día
        if (!d.isValid()) continue;
        const QString title = clean(t.value(QStringLiteral("title")).toString(QStringLiteral("(sin título)")), 80);
        if (d < todayDate) {
            overdue << QStringLiteral("- %1 (vencía el %2)").arg(title, d.toString(QStringLiteral("dd/MM")));
            const QString listId = t.value(QStringLiteral("_list_id")).toString();
            const QString taskId = t.value(QStringLiteral("id")).toString();
            if (!listId.isEmpty() && !taskId.isEmpty() && r.suggestions.size() < 8) {
                r.suggestions.append(QJsonObject{
                    {QStringLiteral("kind"), QStringLiteral("reschedule")},
                    {QStringLiteral("text"), QStringLiteral("Pasar \"%1\" a mañana.").arg(title)},
                    {QStringLiteral("tool"), QStringLiteral("google_tasks_update")},
                    {QStringLiteral("args"), QJsonObject{
                        {QStringLiteral("task_list_id"), listId},
                        {QStringLiteral("task_id"), taskId},
                        {QStringLiteral("due_date"), todayDate.addDays(1).toString(Qt::ISODate)}}}});
            }
        } else if (d == todayDate) {
            today << QStringLiteral("- %1").arg(title);
        }
    }
    r.overdueTasks = overdue.size();
    r.dueTodayTasks = today.size();
    if (!overdue.isEmpty()) lines << QStringLiteral("Tareas vencidas:") << overdue;
    if (!today.isEmpty()) lines << QStringLiteral("Tareas para hoy:") << today;

    // ── Correo ────────────────────────────────────────────────────────────
    r.unreadMails = qMax(unreadTotal, int(mails.size()));
    if (r.unreadMails > 0) {
        lines << QStringLiteral("Correos sin leer: %1").arg(r.unreadMails);
        for (const Mail &m : mails)
            lines << QStringLiteral("- %1 — %2").arg(clean(m.from, 60), clean(m.subject, 90));
    }

    if (lines.isEmpty())
        lines << QStringLiteral("No hay eventos, tareas pendientes ni correos sin leer para las próximas 24 horas.");

    if (!dismissed.isEmpty()) {
        QJsonArray kept;
        for (const QJsonValue &v : std::as_const(r.suggestions)) {
            const QString key = suggestionKey(v.toObject());
            if (!key.isEmpty() && dismissed.contains(key)) ++r.omittedSuggestions;
            else kept.append(v);
        }
        r.suggestions = kept;
    }

    if (!r.suggestions.isEmpty()) {
        lines << QString() << QStringLiteral("Sugerencias (ninguna se ejecuta sin que el usuario la apruebe):");
        int i = 1;
        for (const QJsonValue &v : std::as_const(r.suggestions)) {
            const QJsonObject s = v.toObject();
            QString line = QStringLiteral("%1. %2").arg(i++).arg(s.value(QStringLiteral("text")).toString());
            if (s.contains(QStringLiteral("tool")))
                line += QStringLiteral(" → %1 %2").arg(
                    s.value(QStringLiteral("tool")).toString(),
                    QString::fromUtf8(QJsonDocument(s.value(QStringLiteral("args")).toObject())
                                          .toJson(QJsonDocument::Compact)));
            lines << line;
        }
    }
    if (r.omittedSuggestions > 0)
        lines << QStringLiteral("(%1 sugerencia(s) omitida(s): el usuario las rechazó en los últimos %2 días; "
                                "no las vuelvas a proponer.)").arg(r.omittedSuggestions).arg(kDismissDays);
    r.text = lines.join(QLatin1Char('\n'));
    return r;
}

QString suggestionKey(const QJsonObject &suggestion)
{
    const QString kind = suggestion.value(QStringLiteral("kind")).toString();
    const QJsonObject args = suggestion.value(QStringLiteral("args")).toObject();
    if (kind == QLatin1String("reschedule"))
        return suggestionKeyForCall(QStringLiteral("google_tasks_update"), args);
    if (kind == QLatin1String("reminder"))
        return suggestionKeyForCall(QStringLiteral("local_reminder_create"), args);
    return {};
}

QString suggestionKeyForCall(const QString &tool, const QJsonObject &args)
{
    if (tool == QLatin1String("google_tasks_update")) {
        const QString taskId = args.value(QStringLiteral("task_id")).toString().trimmed();
        if (taskId.isEmpty() || !args.contains(QStringLiteral("due_date"))) return {};
        return QStringLiteral("task:") + taskId;
    }
    if (tool == QLatin1String("local_reminder_create")) {
        const QString title = args.value(QStringLiteral("title")).toString().trimmed();
        if (title.isEmpty()) return {};
        return QStringLiteral("reminder:") + title;
    }
    return {};
}

QString dismissedStorePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
           + QStringLiteral("/ingi/digest_dismissed.json");
}

namespace {
QJsonObject readStore(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}
} // namespace

QSet<QString> loadDismissed(const QString &path, const QDateTime &now, int days)
{
    QSet<QString> out;
    const QJsonObject store = readStore(path);
    for (auto it = store.begin(); it != store.end(); ++it) {
        const QDateTime at = QDateTime::fromString(it.value().toString(), Qt::ISODate);
        if (at.isValid() && at.secsTo(now) <= qint64(days) * 86400) out.insert(it.key());
    }
    return out;
}

void recordDismissed(const QString &path, const QString &key, const QDateTime &now)
{
    if (key.isEmpty() || path.isEmpty()) return;
    QJsonObject store = readStore(path);
    for (const QString &k : store.keys()) {
        const QDateTime at = QDateTime::fromString(store.value(k).toString(), Qt::ISODate);
        if (!at.isValid() || at.secsTo(now) > qint64(kDismissDays) * 86400) store.remove(k);
    }
    store.insert(key, now.toUTC().toString(Qt::ISODate));
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(store).toJson(QJsonDocument::Compact));
    f.commit();
}


namespace {
QString headerValue(const QJsonObject &payload, const QString &wanted)
{
    for (const QJsonValue &value : payload.value(QStringLiteral("headers")).toArray()) {
        const QJsonObject header = value.toObject();
        if (header.value(QStringLiteral("name")).toString().compare(wanted, Qt::CaseInsensitive) == 0)
            return header.value(QStringLiteral("value")).toString().left(1000);
    }
    return {};
}
} // namespace

Collected collect(const GoogleWorkspaceSecurity::GoogleWorkspaceApi &api,
                  const QString &accessToken, const QStringList &grantedScopes,
                  const QDateTime &now, const QSet<QString> &dismissed)
{
    QStringList notes;
    QJsonArray events, tasks;
    QList<Mail> mails;
    int unreadTotal = 0;
    const auto evRes = api.listCalendarEvents(
        accessToken, grantedScopes, QStringLiteral("primary"),
        GoogleWorkspaceSecurity::rfc3339(now.addSecs(-3600)),
        GoogleWorkspaceSecurity::rfc3339(now.addSecs(24 * 3600)), 50);
    if (evRes.ok) events = evRes.data.value(QStringLiteral("items")).toArray();
    else notes << QStringLiteral("Calendario no disponible: %1").arg(evRes.error);

    const auto listsRes = api.listTaskLists(accessToken, grantedScopes, 10);
    if (listsRes.ok) {
        int listsRead = 0;
        for (const QJsonValue &lv : listsRes.data.value(QStringLiteral("items")).toArray()) {
            if (++listsRead > 5) break;
            const QString listId = lv.toObject().value(QStringLiteral("id")).toString();
            const auto tRes = api.listTasks(accessToken, grantedScopes, listId, 100);
            if (!tRes.ok) continue;
            for (const QJsonValue &tv : tRes.data.value(QStringLiteral("items")).toArray()) {
                QJsonObject t = tv.toObject();
                t.insert(QStringLiteral("_list_id"), listId);
                tasks.append(t);
            }
        }
    } else {
        notes << QStringLiteral("Tareas no disponibles: %1").arg(listsRes.error);
    }

    const auto mailRes = api.searchGmail(accessToken, grantedScopes,
                                         QStringLiteral("is:unread in:inbox newer_than:2d"),
                                         QString(), 20);
    if (mailRes.ok) {
        const QJsonArray ids = mailRes.data.value(QStringLiteral("messages")).toArray();
        unreadTotal = mailRes.data.value(QStringLiteral("resultSizeEstimate")).toInt(int(ids.size()));
        for (int i = 0; i < ids.size() && i < 5; ++i) {
            const auto m = api.readGmailMessage(
                accessToken, grantedScopes, ids.at(i).toObject().value(QStringLiteral("id")).toString());
            if (!m.ok) continue;
            const QJsonObject payload = m.data.value(QStringLiteral("payload")).toObject();
            mails.append({headerValue(payload, QStringLiteral("From")),
                          headerValue(payload, QStringLiteral("Subject"))});
        }
    } else {
        notes << QStringLiteral("Gmail no disponible: %1").arg(mailRes.error);
    }

    Collected out;
    if (!evRes.ok && !listsRes.ok && !mailRes.ok) {
        out.output = evRes.error;   // nada se pudo leer: error real
        return out;
    }
    out.digest = build(events, tasks, mails, unreadTotal, now, dismissed);
    out.output = QStringLiteral("Resumen del día (%1):\n%2")
                     .arg(now.toString(QStringLiteral("dddd dd/MM HH:mm")), out.digest.text);
    if (!notes.isEmpty()) out.output += QStringLiteral("\n\n") + notes.join(QLatin1Char('\n'));
    out.ok = true;
    return out;
}

} // namespace ProactiveDigest
