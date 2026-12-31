#include "ProactiveActions.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>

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
            "After the three headings, only if the event states a concrete future date and time the "
            "user must act on, add one last line in this exact format: \"Acción propuesta: "
            "recordatorio | YYYY-MM-DDTHH:MM | short title\". Use local time. Now it is %1 (%2). If "
            "the date or the time is not stated, do not write that line. It is only a proposal: "
            "nothing runs until the user approves it.").arg(stamp, day);
    return QStringLiteral(
        "Después de los tres encabezados, sólo si el evento indica una fecha y una hora futuras "
        "concretas en las que el usuario tiene que hacer algo, agregá una última línea con este "
        "formato exacto: «Acción propuesta: recordatorio | AAAA-MM-DDTHH:MM | título corto». Usá "
        "hora local. Ahora es %1 (%2). Si la fecha o la hora no están indicadas, no escribas esa "
        "línea. Es sólo una propuesta: nada se ejecuta hasta que el usuario la apruebe.")
        .arg(stamp, day);
}

QVariantMap takeProposal(QString *response, const QDateTime &now)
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
        if (!arguments.isEmpty())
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
