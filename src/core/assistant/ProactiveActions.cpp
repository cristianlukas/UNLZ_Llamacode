#include "ProactiveActions.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>

namespace ProactiveActions {

namespace {
QDateTime parseLocalOrZoned(QString value)
{
    value = value.trimmed();
    if (value.size() > 40) return {};
    static const QRegularExpression pattern(QStringLiteral(
        "^(\\d{4}-\\d{2}-\\d{2})[T ](\\d{2}:\\d{2})(:\\d{2})?(?:\\.\\d{1,3})?"
        "(Z|[+-]\\d{2}:\\d{2})?$"), QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = pattern.match(value);
    if (!match.hasMatch()) return {};
    const QString seconds = match.captured(3).isEmpty() ? QStringLiteral(":00") : match.captured(3);
    return QDateTime::fromString(match.captured(1) + QLatin1Char('T') + match.captured(2)
                                     + seconds + match.captured(4).toUpper(), Qt::ISODate);
}
} // namespace

QString proposalInstruction(const QDateTime &localNow, bool english)
{
    const QString stamp = localNow.toString(QStringLiteral("yyyy-MM-ddTHH:mm"));
    const QString day = QLocale(english ? QLocale::English : QLocale::Spanish)
                            .dayName(localNow.date().dayOfWeek());
    if (english)
        return QStringLiteral(
            "After the three headings, if the event states the future date and time of something the "
            "user has to attend, hand in, pick up or do (an appointment, a call, a deadline), add one "
            "last line in this exact format: \"Acción propuesta: recordatorio | YYYY-MM-DDTHH:MM | "
            "short title\". Copy the date and time of the event itself, in local time, not an "
            "earlier one. Now it is %1 (%2). If the event does not state the hour, do not write that "
            "line and do not pick one. It is only a proposal: nothing runs until the user approves "
            "it.").arg(stamp, day);
    return QStringLiteral(
        "Después de los tres encabezados, si el evento indica la fecha y la hora futuras de algo a lo "
        "que el usuario tiene que asistir, entregar, retirar o hacer (un turno, una llamada, un "
        "vencimiento), agregá una última línea con este formato exacto: «Acción propuesta: "
        "recordatorio | AAAA-MM-DDTHH:MM | título corto». Copiá la fecha y la hora del propio evento, "
        "en hora local, no una anterior. Ahora es %1 (%2). Si el evento no dice la hora, no escribas "
        "esa línea ni elijas una. Es sólo una propuesta: nada se ejecuta hasta que el usuario la "
        "apruebe.")
        .arg(stamp, day);
}

QVariantMap localizeEventTimes(const QVariantMap &evidence, const QString &kind)
{
    static const QRegularExpression stamp(QStringLiteral(
        "^\\d{4}-\\d{2}-\\d{2}T\\d{2}:\\d{2}(?::\\d{2}(?:\\.\\d+)?)?(?:Z|[+-]\\d{2}:?\\d{2})$"));
    QVariantMap result = evidence;
    for (auto it = result.begin(); it != result.end(); ++it) {
        if (it->typeId() == QMetaType::QVariantMap) {
            *it = localizeEventTimes(it->toMap(), kind);
            continue;
        }
        const QString text = it->toString();
        if (it->typeId() != QMetaType::QString || !stamp.match(text).hasMatch()) continue;
        const QDateTime when = QDateTime::fromString(text, Qt::ISODateWithMs);
        if (!when.isValid()) continue;
        if (kind == QLatin1String("google.task_due") && when.toUTC().time() == QTime(0, 0)) {
            *it = when.toUTC().date().toString(Qt::ISODate);
            continue;
        }
        const QDateTime local = when.toLocalTime();
        *it = local.toOffsetFromUtc(local.offsetFromUtc()).toString(Qt::ISODate);
    }
    return result;
}

QStringList statedTimes(const QVariantMap &evidence)
{
    QString text = QString::fromUtf8(QJsonDocument::fromVariant(evidence)
                                         .toJson(QJsonDocument::Compact)).toLower();
    QSet<QString> found;
    // "a las 5" puede ser de la tarde: valen las dos.
    const auto add = [&found](int hour, int minute) {
        for (const int h : {hour, hour + 12})
            if (h < 24) found.insert(QStringLiteral("%1:%2").arg(h, 2, 10, QLatin1Char('0'))
                                         .arg(minute, 2, 10, QLatin1Char('0')));
    };
    static const QRegularExpression iso(QStringLiteral(
        "\\d{4}-\\d{2}-\\d{2}t(\\d{2}:\\d{2})(?::\\d{2})?(?:\\.\\d+)?(?:z|[+-]\\d{2}:?\\d{2})?"));
    for (auto it = iso.globalMatch(text); it.hasNext();) found.insert(it.next().captured(1));
    text.remove(iso);
    static const QRegularExpression clock(QStringLiteral(
        "(?<!\\d)([01]?\\d|2[0-3])(?:[:.]|\\s?h\\s?)([0-5]\\d)(?!\\d)"));
    for (auto it = clock.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        add(match.captured(1).toInt(), match.captured(2).toInt());
    }
    static const QStringList words{
        QStringLiteral("una"), QStringLiteral("dos"), QStringLiteral("tres"), QStringLiteral("cuatro"),
        QStringLiteral("cinco"), QStringLiteral("seis"), QStringLiteral("siete"), QStringLiteral("ocho"),
        QStringLiteral("nueve"), QStringLiteral("diez"), QStringLiteral("once"), QStringLiteral("doce")};
    static const QRegularExpression spoken(QStringLiteral(
        "\\b(?:las?|at|by)\\s+(\\d{1,2}|%1)\\b(?![:.]\\d)(\\s+y\\s+(?:media|cuarto))?"
        "|(?<![\\d:.])(\\d{1,2})\\s*(?:hs?|horas|am|pm)\\b(?!\\s?\\d)").arg(words.join(QLatin1Char('|'))));
    for (auto it = spoken.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        const QString value = match.captured(1).isEmpty() ? match.captured(3) : match.captured(1);
        const int hour = words.contains(value) ? int(words.indexOf(value)) + 1 : value.toInt();
        add(hour, match.captured(2).contains(QLatin1String("media")) ? 30
                : match.captured(2).contains(QLatin1String("cuarto")) ? 15 : 0);
    }
    if (text.contains(QLatin1String("mediodía")) || text.contains(QLatin1String("noon")))
        found.insert(QStringLiteral("12:00"));
    QStringList times(found.cbegin(), found.cend());
    times.sort();
    return times.mid(0, 64);
}

QVariantMap takeProposal(QString *response, const QDateTime &now, const QStringList &times)
{
    static const QRegularExpression line(QStringLiteral(
        "^[ \\t]*[-*#>•«\"\\s]*acci[oó]n(?:es)?[ \\t]+propuestas?[ \\t]*\\**[ \\t]*:([^\\n]*)$"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption
            | QRegularExpression::UseUnicodePropertiesOption);
    QVariantMap proposal;
    for (auto it = line.globalMatch(*response); it.hasNext() && proposal.isEmpty();) {
        QString body = it.next().captured(1);
        body.remove(QRegularExpression(QStringLiteral("\\[E\\d+\\]")));
        body.remove(QRegularExpression(QStringLiteral("[*»\"]+")));
        const QStringList parts = body.split(QLatin1Char('|'));
        if (parts.size() != 3
            || parts.at(0).trimmed().compare(QLatin1String("recordatorio"), Qt::CaseInsensitive) != 0)
            continue;
        const QVariantMap arguments = normalizeArguments(
            QLatin1String(kReminderTool),
            {{QStringLiteral("dueAt"), parts.at(1).trimmed()},
             {QStringLiteral("title"), parts.at(2).trimmed()}}, now);
        const QDateTime due = QDateTime::fromString(
            arguments.value(QStringLiteral("dueAt")).toString(), Qt::ISODate);
        if (!arguments.isEmpty()
            && times.contains(due.toLocalTime().toString(QStringLiteral("HH:mm"))))
            proposal = {{QStringLiteral("tool"), QLatin1String(kReminderTool)},
                        {QStringLiteral("args"), arguments}};
    }
    response->remove(line);
    *response = response->trimmed();
    return proposal;
}

QVariantMap normalizeArguments(const QString &tool, const QVariantMap &arguments,
                               const QDateTime &now, QString *error)
{
    const auto fail = [error](const QString &message) {
        if (error) *error = message;
        return QVariantMap{};
    };
    if (tool != QLatin1String(kReminderTool))
        return fail(QStringLiteral("Acción no admitida."));
    for (auto it = arguments.cbegin(); it != arguments.cend(); ++it)
        if (it.key() != QLatin1String("dueAt") && it.key() != QLatin1String("title")
            && it.key() != QLatin1String("note"))
            return fail(QStringLiteral("La acción tiene un dato que no corresponde."));
    static const QRegularExpression unsafe(QStringLiteral("[\\x00-\\x1f\\x7f]"));
    const QString title = arguments.value(QStringLiteral("title")).toString().trimmed();
    const QString note = arguments.value(QStringLiteral("note")).toString().trimmed();
    if (title.isEmpty() || title.size() > 160 || unsafe.match(title).hasMatch())
        return fail(QStringLiteral("Falta el título o tiene más de 160 letras."));
    if (note.size() > 1000 || unsafe.match(note).hasMatch())
        return fail(QStringLiteral("La nota no es válida."));
    const QDateTime due = parseLocalOrZoned(arguments.value(QStringLiteral("dueAt")).toString());
    if (!due.isValid())
        return fail(QStringLiteral("Escribí la fecha y la hora así: 2027-01-15 09:30."));
    if (due.toUTC() <= now.toUTC().addSecs(60) || due.toUTC() > now.toUTC().addYears(5))
        return fail(QStringLiteral("La hora ya pasó o está demasiado lejos. Editala para usarla."));
    return {{QStringLiteral("dueAt"),
             due.toOffsetFromUtc(due.offsetFromUtc()).toString(Qt::ISODate)},
            {QStringLiteral("title"), title}, {QStringLiteral("note"), note}};
}

QString payloadHash(const QString &tool, const QVariantMap &arguments)
{
    // QJsonObject ordena las claves: mismos argumentos, mismo texto.
    const QJsonObject payload{{QStringLiteral("args"), QJsonObject::fromVariantMap(arguments)},
                              {QStringLiteral("tool"), tool}};
    return QString::fromLatin1(QCryptographicHash::hash(
        QJsonDocument(payload).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256).toHex());
}

QString idempotencyKey(const QString &actionId)
{
    return QString::fromLatin1(QCryptographicHash::hash(
        "proactive-action:" + actionId.toUtf8(), QCryptographicHash::Sha256).toHex());
}

} // namespace ProactiveActions
