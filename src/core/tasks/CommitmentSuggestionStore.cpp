#include "CommitmentSuggestionStore.h"

#include "LocalReminderStore.h"
#include "core/assistant/ProactiveActions.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QLockFile>
#include <QMutex>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

namespace {
constexpr int kMaxRows = 200;
constexpr int kMaxPending = 20;
constexpr qint64 kKeepMs = 60LL * 24 * 60 * 60 * 1000;
QMutex g_mutex;
QString g_testPath;

QString storePath()
{
    if (!g_testPath.isEmpty()) return g_testPath;
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
        .filePath(QStringLiteral("reminders/commitment-suggestions.json"));
}

QString folded(const QString &text)
{
    return text.simplified().toCaseFolded();
}

// Abre el archivo con candado entre procesos. Un archivo ilegible es un error:
// nunca se pisa.
class Session
{
public:
    explicit Session(QString *error) : m_lock(&g_mutex), m_file(storePath() + QStringLiteral(".lock"))
    {
        QDir().mkpath(QFileInfo(storePath()).absolutePath());
        m_file.setStaleLockTime(30000);
        if (!m_file.tryLock(2000)) {
            fail(error, QStringLiteral("El archivo de sugerencias está ocupado."));
            return;
        }
        QFile file(storePath());
        if (file.exists()) {
            QJsonParseError parse;
            const QJsonDocument document = file.open(QIODevice::ReadOnly)
                ? QJsonDocument::fromJson(file.readAll(), &parse) : QJsonDocument();
            if (!document.isArray()) {
                fail(error, QStringLiteral("El archivo de sugerencias no se puede leer."));
                return;
            }
            rows = document.array();
        }
        ok = true;
    }
    bool save(QString *error)
    {
        QSaveFile file(storePath());
        const QByteArray data = QJsonDocument(rows).toJson(QJsonDocument::Compact);
        if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit())
            return true;
        fail(error, QStringLiteral("No pude guardar la sugerencia."));
        return false;
    }
    QJsonArray rows;
    bool ok = false;

private:
    static void fail(QString *error, const QString &text) { if (error) *error = text; }
    QMutexLocker<QMutex> m_lock;
    QLockFile m_file;
};
} // namespace

bool CommitmentSuggestionStore::containsQuote(const QString &userText, const QString &quote)
{
    const QString wanted = folded(quote);
    return wanted.size() >= 8 && wanted.contains(QLatin1Char(' ')) && folded(userText).contains(wanted);
}

QString CommitmentSuggestionStore::suggest(const QString &quote, const QString &title,
                                           const QString &dueAt, const QString &userText,
                                           QString *error, const QDateTime &now)
{
    const auto fail = [error](const QString &text) { if (error) *error = text; return QString(); };
    static const QRegularExpression unsafe(QStringLiteral("[\\x00-\\x1f\\x7f]"));
    const QString cleanQuote = quote.simplified();
    const QString cleanTitle = title.simplified();
    if (!containsQuote(userText, cleanQuote) || cleanQuote.size() > 400)
        return fail(QStringLiteral("La cita tiene que ser una frase textual del usuario en esta conversación."));
    if (cleanTitle.isEmpty() || cleanTitle.size() > 160 || unsafe.match(cleanTitle).hasMatch())
        return fail(QStringLiteral("Falta un título de hasta 160 letras."));
    // La fecha es opcional: sin una clara, la elige el usuario al confirmar.
    QString due;
    if (!dueAt.trimmed().isEmpty()) {
        QString why;
        const QVariantMap args = ProactiveActions::normalizeArguments(
            QLatin1String(ProactiveActions::kReminderTool),
            {{QStringLiteral("dueAt"), dueAt}, {QStringLiteral("title"), cleanTitle}}, now, &why);
        if (args.isEmpty()) return fail(why);
        due = args.value(QStringLiteral("dueAt")).toString();
    }
    Session session(error);
    if (!session.ok) return {};
    const QString id = QString::fromLatin1(QCryptographicHash::hash(
        folded(cleanQuote).toUtf8(), QCryptographicHash::Sha256).toHex().left(24));
    const qint64 nowMs = now.toMSecsSinceEpoch();
    QJsonArray kept;
    int open = 0;
    for (const QJsonValue &value : std::as_const(session.rows)) {
        const QJsonObject row = value.toObject();
        if (row.value(QStringLiteral("id")).toString() == id) return id; // ya sugerida o ya resuelta
        if (nowMs - row.value(QStringLiteral("createdAtMs")).toInteger() > kKeepMs) continue;
        if (row.value(QStringLiteral("state")).toString() == QLatin1String("suggested")) ++open;
        kept.append(row);
    }
    if (open >= kMaxPending)
        return fail(QStringLiteral("Ya hay 20 sugerencias sin revisar."));
    while (kept.size() >= kMaxRows) kept.removeFirst();
    kept.append(QJsonObject{
        {QStringLiteral("id"), id}, {QStringLiteral("quote"), cleanQuote},
        {QStringLiteral("title"), cleanTitle}, {QStringLiteral("dueAt"), due},
        {QStringLiteral("state"), QStringLiteral("suggested")},
        {QStringLiteral("createdAtMs"), nowMs}});
    session.rows = kept;
    return session.save(error) ? id : QString();
}

QVariantList CommitmentSuggestionStore::pending(QString *error)
{
    QVariantList result;
    // Se consulta desde la interfaz: sin archivo no hay nada que bloquear.
    if (!QFile::exists(storePath())) return result;
    Session session(error);
    for (const QJsonValue &value : std::as_const(session.rows)) {
        QVariantMap row = value.toObject().toVariantMap();
        if (row.value(QStringLiteral("state")).toString() != QLatin1String("suggested")) continue;
        const QDateTime due = QDateTime::fromString(row.value(QStringLiteral("dueAt")).toString(),
                                                    Qt::ISODate).toLocalTime();
        row.insert(QStringLiteral("dueLocal"),
                   due.isValid() ? due.toString(QStringLiteral("yyyy-MM-dd HH:mm")) : QString());
        row.insert(QStringLiteral("dueText"), due.isValid()
            ? QLocale(QLocale::Spanish).toString(due, QStringLiteral("dddd d 'de' MMMM, HH:mm"))
            : QString());
        result.append(row);
    }
    return result;
}

QString CommitmentSuggestionStore::confirm(const QString &id, const QString &dueAt,
                                           const QString &title, QString *error)
{
    const auto fail = [error](const QString &text) { if (error) *error = text; return QString(); };
    QString why;
    const QVariantMap args = ProactiveActions::normalizeArguments(
        QLatin1String(ProactiveActions::kReminderTool),
        {{QStringLiteral("dueAt"), dueAt}, {QStringLiteral("title"), title.simplified()}},
        QDateTime::currentDateTimeUtc(), &why);
    if (args.isEmpty()) return fail(why);
    Session session(error);
    if (!session.ok) return {};
    for (qsizetype i = 0; i < session.rows.size(); ++i) {
        QJsonObject row = session.rows.at(i).toObject();
        if (row.value(QStringLiteral("id")).toString() != id) continue;
        if (row.value(QStringLiteral("state")).toString() != QLatin1String("suggested"))
            return fail(QStringLiteral("Esta sugerencia ya se resolvió."));
        const QDateTime said = QDateTime::fromMSecsSinceEpoch(
            row.value(QStringLiteral("createdAtMs")).toInteger());
        // Clave estable: si se corta entre crear y anotar, no hay dos recordatorios.
        const QString reminder = LocalReminderStore::create(
            args.value(QStringLiteral("dueAt")).toString(),
            args.value(QStringLiteral("title")).toString(),
            QStringLiteral("Dijiste: «%1»").arg(row.value(QStringLiteral("quote")).toString()),
            ProactiveActions::idempotencyKey(QStringLiteral("commitment-") + id), nullptr, error,
            QStringLiteral("Conversación del %1").arg(said.toString(QStringLiteral("d/M/yyyy"))));
        if (reminder.isEmpty()) return {};
        row.insert(QStringLiteral("state"), QStringLiteral("confirmed"));
        row.insert(QStringLiteral("reminderId"), reminder);
        session.rows[i] = row;
        session.save(error);
        return reminder;
    }
    return fail(QStringLiteral("La sugerencia ya no existe."));
}

bool CommitmentSuggestionStore::dismiss(const QString &id, QString *error)
{
    Session session(error);
    if (!session.ok) return false;
    for (qsizetype i = 0; i < session.rows.size(); ++i) {
        QJsonObject row = session.rows.at(i).toObject();
        if (row.value(QStringLiteral("id")).toString() != id
            || row.value(QStringLiteral("state")).toString() != QLatin1String("suggested")) continue;
        row.insert(QStringLiteral("state"), QStringLiteral("dismissed"));
        session.rows[i] = row;
        return session.save(error);
    }
    if (error) *error = QStringLiteral("La sugerencia ya no existe.");
    return false;
}

void CommitmentSuggestionStore::setFilePathForTests(const QString &path)
{
    g_testPath = path;
}
