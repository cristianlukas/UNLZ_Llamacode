#include "ProactiveCoordinator.h"
#include "ProactiveActions.h"
#include "ProactiveAlertPolicy.h"

#include "core/tasks/CronSchedule.h"
#include "ProactiveLocalSources.h"

#include <QDateTime>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QMap>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTimeZone>
#include <QUrl>
#include <QSet>
#include <QTimer>
#include <QtMath>
#include <QUuid>
#include <algorithm>
#include <cmath>

namespace {
constexpr int kMaxWaitingJobs = 256;
constexpr int kDefaultRetentionDays = 90;
constexpr int kDefaultMaxEventAgeDays = 30;
constexpr qint64 kDayMs = 24LL * 60 * 60 * 1000;
constexpr qint64 kSourcePollIntervalMs = 5LL * 60 * 1000;
constexpr qint64 kSourceFreshnessThresholdMs = 15LL * 60 * 1000;
constexpr qint64 kTechnicalWatchPollIntervalMs = 6LL * 60 * 60 * 1000;
constexpr qint64 kTechnicalWatchFreshnessThresholdMs = 12LL * 60 * 60 * 1000;

QString sqlError(const QSqlQuery &query)
{
    return query.lastError().text().left(512);
}

bool run(QSqlDatabase db, const QString &sql, QString *error = nullptr)
{
    QSqlQuery query(db);
    if (query.exec(sql)) return true;
    if (error) *error = sqlError(query);
    return false;
}

int triggerMaxCatchUpMinutes(const QJsonObject &trigger, const QString &type)
{
    if (!trigger.contains(QStringLiteral("maxCatchUpMinutes")))
        return type == QLatin1String("daily") ? 24 * 60 : 5;
    const QJsonValue value = trigger.value(QStringLiteral("maxCatchUpMinutes"));
    if (!value.isDouble()) return -1;
    const double minutes = value.toDouble();
    if (minutes < 1 || minutes > 24 * 60) return -1;
    const int integralMinutes = static_cast<int>(minutes);
    return minutes == integralMinutes ? integralMinutes : -1;
}

QString compactJson(const QJsonValue &value)
{
    if (value.isObject())
        return QString::fromUtf8(QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact));
    if (value.isArray())
        return QString::fromUtf8(QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact));
    return QStringLiteral("{}");
}

QString sha256Hex(const QString &value)
{
    return QString::fromLatin1(QCryptographicHash::hash(value.toUtf8(), QCryptographicHash::Sha256)
                                   .toHex());
}

QString normalizedActionClass(const QString &raw)
{
    const QString value = raw.trimmed().toLower();
    static const QStringList accepted{
        QStringLiteral("read_only"), QStringLiteral("local_analysis"),
        QStringLiteral("local_write"), QStringLiteral("external_write"),
        QStringLiteral("desktop"), QStringLiteral("shell"),
        QStringLiteral("payment"), QStringLiteral("legal")};
    return accepted.contains(value) ? value : QStringLiteral("unknown");
}

bool isReadOnlyAction(const QString &value)
{
    return value == QLatin1String("read_only")
        || value == QLatin1String("local_analysis");
}

bool normalizedResponsePreferences(const QVariantMap &input, QJsonObject *output)
{
    static const QSet<QString> allowed{
        QStringLiteral("language"), QStringLiteral("detailLevel"),
        QStringLiteral("includeNextSteps")};
    for (auto it = input.cbegin(); it != input.cend(); ++it)
        if (!allowed.contains(it.key())) return false;

    const QString language = input.value(QStringLiteral("language"),
                                         QStringLiteral("app")).toString().trimmed();
    const QString detailLevel = input.value(QStringLiteral("detailLevel"),
                                            QStringLiteral("standard")).toString().trimmed();
    static const QSet<QString> languages{
        QStringLiteral("app"), QStringLiteral("es"), QStringLiteral("en")};
    static const QSet<QString> detailLevels{
        QStringLiteral("concise"), QStringLiteral("standard"), QStringLiteral("detailed")};
    if (!languages.contains(language) || !detailLevels.contains(detailLevel)) return false;
    if (input.contains(QStringLiteral("includeNextSteps"))
        && input.value(QStringLiteral("includeNextSteps")).metaType().id() != QMetaType::Bool)
        return false;
    if (output) {
        *output = QJsonObject{{QStringLiteral("language"), language},
                              {QStringLiteral("detailLevel"), detailLevel},
                              {QStringLiteral("includeNextSteps"),
                               input.value(QStringLiteral("includeNextSteps"), true).toBool()}};
    }
    return true;
}

bool normalizedContextGraph(const QVariantMap &input, QJsonObject *output)
{
    static const QRegularExpression unsafeText(QStringLiteral("[\\x00-\\x08\\x0b\\x0c\\x0e-\\x1f\\x7f]"));
    for (auto it = input.cbegin(); it != input.cend(); ++it)
        if (it.key() != QLatin1String("relations")) return false;
    if (input.contains(QStringLiteral("relations"))
        && input.value(QStringLiteral("relations")).metaType().id() != QMetaType::QVariantList)
        return false;
    const QVariantList rawRelations = input.value(QStringLiteral("relations")).toList();
    if (rawRelations.size() > 12) return false;

    QMap<QString, QJsonObject> entities;
    QSet<QString> relationKeys;
    QJsonArray relations;
    for (const QVariant &raw : rawRelations) {
        const QVariantMap relation = raw.toMap();
        static const QSet<QString> allowedFields{
            QStringLiteral("subjectScope"), QStringLiteral("subject"),
            QStringLiteral("predicate"), QStringLiteral("objectScope"),
            QStringLiteral("object")};
        if (relation.size() != allowedFields.size()) return false;
        for (auto it = relation.cbegin(); it != relation.cend(); ++it)
            if (!allowedFields.contains(it.key())
                || it.value().metaType().id() != QMetaType::QString) return false;

        const QString subjectScope = relation.value(QStringLiteral("subjectScope")).toString()
                                         .trimmed().toLower();
        const QString subject = relation.value(QStringLiteral("subject")).toString().trimmed();
        const QString predicate = relation.value(QStringLiteral("predicate")).toString().trimmed();
        const QString objectScope = relation.value(QStringLiteral("objectScope")).toString()
                                        .trimmed().toLower();
        const QString object = relation.value(QStringLiteral("object")).toString().trimmed();
        const QSet<QString> validScopes{QStringLiteral("personal"), QStringLiteral("project")};
        if (!validScopes.contains(subjectScope) || !validScopes.contains(objectScope)
            || subject.isEmpty() || subject.size() > 96 || predicate.isEmpty()
            || predicate.size() > 64 || object.isEmpty() || object.size() > 96
            || unsafeText.match(subject).hasMatch() || unsafeText.match(predicate).hasMatch()
            || unsafeText.match(object).hasMatch())
            return false;

        const QString subjectKey = subjectScope + QLatin1Char('\n') + subject.toCaseFolded();
        const QString objectKey = objectScope + QLatin1Char('\n') + object.toCaseFolded();
        if (subjectKey == objectKey) return false;
        const QString relationKey = subjectKey + QLatin1Char('\n')
            + predicate.toCaseFolded() + QLatin1Char('\n') + objectKey;
        if (relationKeys.contains(relationKey)) return false;
        relationKeys.insert(relationKey);

        entities.insert(subjectKey, QJsonObject{
            {QStringLiteral("id"), sha256Hex(subjectKey).left(24)},
            {QStringLiteral("name"), subject},
            {QStringLiteral("scope"), subjectScope},
            {QStringLiteral("attribution"), QStringLiteral("user_declared")}});
        entities.insert(objectKey, QJsonObject{
            {QStringLiteral("id"), sha256Hex(objectKey).left(24)},
            {QStringLiteral("name"), object},
            {QStringLiteral("scope"), objectScope},
            {QStringLiteral("attribution"), QStringLiteral("user_declared")}});
        relations.append(QJsonObject{
            {QStringLiteral("subjectScope"), subjectScope},
            {QStringLiteral("subject"), subject},
            {QStringLiteral("predicate"), predicate},
            {QStringLiteral("objectScope"), objectScope},
            {QStringLiteral("object"), object},
            {QStringLiteral("attribution"), QStringLiteral("user_declared")}});
    }
    if (entities.size() > 24) return false;

    QJsonArray entityArray;
    for (auto it = entities.cbegin(); it != entities.cend(); ++it)
        entityArray.append(it.value());
    QJsonObject graph{{QStringLiteral("version"), 1},
                      {QStringLiteral("entities"), entityArray},
                      {QStringLiteral("relations"), relations}};
    if (QJsonDocument(graph).toJson(QJsonDocument::Compact).size() > 8192) return false;
    if (output) *output = graph;
    return true;
}

QJsonObject sanitizedEvidence(const QJsonObject &input)
{
    static const QSet<QString> allowed{
        QStringLiteral("title"), QStringLiteral("uri"), QStringLiteral("sourceLabel"),
        QStringLiteral("occurredAt"), QStringLiteral("version"), QStringLiteral("sha256"),
        QStringLiteral("contentHash"), QStringLiteral("summary"),
        QStringLiteral("matchedTerms"), QStringLiteral("calendarId"),
        QStringLiteral("eventId"), QStringLiteral("eventIds"), QStringLiteral("taskId"),
        QStringLiteral("messageId"), QStringLiteral("path"),
        QStringLiteral("confidence"), QStringLiteral("dueAt"),
        QStringLiteral("startAt"), QStringLiteral("endAt"),
        QStringLiteral("location"), QStringLiteral("sender"),
        QStringLiteral("contentTrust"), QStringLiteral("sourceLabelStatus"),
        QStringLiteral("tag"),
        QStringLiteral("suggestedSlots")};
    QJsonObject result;
    for (auto it = input.begin(); it != input.end(); ++it) {
        if (!allowed.contains(it.key())) continue;
        const QJsonValue value = it.value();
        if (value.isString()) {
            const int limit = it.key() == QLatin1String("summary")
                    || it.key() == QLatin1String("location")
                ? 512 : 1024;
            QString text = value.toString().trimmed().left(limit);
            if (it.key() == QLatin1String("uri")) {
                const QUrl url(text, QUrl::StrictMode);
                const int port = url.port(-1);
                if (!url.isValid() || url.scheme() != QLatin1String("https")
                    || url.host().isEmpty() || !url.userInfo().isEmpty()
                    || (port != -1 && port != 443))
                    continue;
                text = url.adjusted(QUrl::RemoveQuery | QUrl::RemoveFragment)
                           .toString(QUrl::FullyEncoded);
            }
            result.insert(it.key(), text);
        } else if (value.isBool() || value.isDouble()) {
            result.insert(it.key(), value);
        } else if (value.isArray()) {
            QJsonArray array;
            const QJsonArray source = value.toArray();
            for (int i = 0; i < qMin(source.size(), 32); ++i) {
                if (source.at(i).isString()) array.append(source.at(i).toString().left(128));
            }
            result.insert(it.key(), array);
        }
    }
    return result;
}

qint64 parseUtcMs(const QString &value)
{
    QDateTime parsed = QDateTime::fromString(value.trimmed(), Qt::ISODateWithMs);
    if (!parsed.isValid()) parsed = QDateTime::fromString(value.trimmed(), Qt::ISODate);
    if (!parsed.isValid()) return -1;
    return parsed.toUTC().toMSecsSinceEpoch();
}

QJsonObject triageEvent(const QString &sourceId, const QString &kind,
                        const QJsonObject &evidence, qint64 nowMs)
{
    double value = 0.5;
    double confidence = 0.5;
    QString valueReason = QStringLiteral("valor neutro por tipo de evento");
    QString sourceLabel = QStringLiteral("fuente no clasificada");
    if (kind == QLatin1String("google.calendar_conflict")) {
        value = 0.95;
        valueReason = QStringLiteral("valor alto por conflicto de agenda");
    } else if (kind == QLatin1String("google.task_due")) {
        value = 0.8;
        valueReason = QStringLiteral("valor alto por vencimiento de tarea");
    } else if (kind == QLatin1String("local.reminder_due")) {
        value = 0.85;
        valueReason = QStringLiteral("valor alto por recordatorio confirmado");
    } else if (kind.startsWith(QLatin1String("google.calendar_event_"))) {
        value = 0.65;
        valueReason = QStringLiteral("valor medio por cambio de calendario");
    } else if (kind == QLatin1String("google.gmail_unread")) {
        value = 0.55;
        valueReason = QStringLiteral("valor medio por correo no leído");
    }

    if (sourceId == QLatin1String("google-tasks-default")) {
        confidence = 0.85;
        sourceLabel = QStringLiteral("Google Tasks");
    } else if (sourceId == QLatin1String("google-calendar-events")) {
        confidence = 0.8;
        sourceLabel = QStringLiteral("Google Calendar");
    } else if (sourceId == QLatin1String("google-gmail-inbox")) {
        confidence = 0.65;
        sourceLabel = QStringLiteral("Gmail metadata");
    } else if (sourceId == QLatin1String("local-reminders")
               || sourceId == QLatin1String("local-schedule")) {
        confidence = 0.9;
        sourceLabel = QStringLiteral("fuente local autorizada");
    }

    QString urgencyLabel = QStringLiteral("sin vencimiento explícito");
    double urgency = 0.25;
    QString dueAt = evidence.value(QStringLiteral("dueAt")).toString().trimmed();
    if (dueAt.isEmpty()) dueAt = evidence.value(QStringLiteral("startAt")).toString().trimmed();
    const qint64 dueAtMs = parseUtcMs(dueAt);
    if (dueAtMs >= 0) {
        const qint64 remainingMs = dueAtMs - nowMs;
        if (remainingMs <= 0) {
            urgency = 1.0;
            urgencyLabel = QStringLiteral("vencido");
        } else if (remainingMs <= 2LL * 60 * 60 * 1000) {
            urgency = 0.95;
            urgencyLabel = QStringLiteral("vence en 2 h o menos");
        } else if (remainingMs <= 24LL * 60 * 60 * 1000) {
            urgency = 0.8;
            urgencyLabel = QStringLiteral("vence en 24 h o menos");
        } else if (remainingMs <= 7LL * kDayMs) {
            urgency = 0.6;
            urgencyLabel = QStringLiteral("vence en 7 días o menos");
        } else {
            urgency = 0.25;
            urgencyLabel = QStringLiteral("sin vencimiento cercano");
        }
    }

    // Regla orientativa, versionada y sin calibración sobre resultados reales.
    const int score = qBound(0, qRound(100.0
        * (0.35 * value + 0.5 * urgency + 0.15 * confidence)), 100);
    const QString explanation = QStringLiteral(
        "Prioridad sugerida %1/100: %2; %3; confianza de origen %4% (%5). Heurística no calibrada.")
        .arg(score).arg(valueReason, urgencyLabel).arg(qRound(confidence * 100.0))
        .arg(sourceLabel);
    return {{QStringLiteral("score"), score},
            {QStringLiteral("value"), value},
            {QStringLiteral("urgency"), urgency},
            {QStringLiteral("confidence"), confidence},
            {QStringLiteral("explanation"), explanation},
            {QStringLiteral("calibration"), QStringLiteral("uncalibrated-heuristic-v1")},
            {QStringLiteral("assessedAtMs"), nowMs}};
}

QVariantMap sourceHealthFields(const QVariantMap &source, const QString &lastSuccessUtc,
                               const QString &lastError, qint64 nowMs)
{
    const QString sourceId = source.value(QStringLiteral("sourceId")).toString();
    const bool localSchedule = sourceId == QLatin1String("local-schedule");
    const bool localFileWatch = sourceId.startsWith(QLatin1String("local-files:"));
    const bool technicalWatch = sourceId.startsWith(QLatin1String("github-release:"));
    const QString expiresAtUtc = source.value(QStringLiteral("expiresAtUtc")).toString().trimmed();
    const qint64 expiresAtMs = expiresAtUtc.isEmpty() ? -1 : parseUtcMs(expiresAtUtc);
    const bool grantExpired = !expiresAtUtc.isEmpty()
        && (expiresAtMs < 0 || expiresAtMs <= nowMs);
    const qint64 pollIntervalMs = localSchedule ? 0
        : localFileWatch ? 5LL * 60 * 1000
        : technicalWatch ? kTechnicalWatchPollIntervalMs : kSourcePollIntervalMs;
    const qint64 freshnessThresholdMs = localSchedule ? 0
        : localFileWatch ? 15LL * 60 * 1000
        : technicalWatch ? kTechnicalWatchFreshnessThresholdMs : kSourceFreshnessThresholdMs;
    const qint64 successAtMs = lastSuccessUtc.trimmed().isEmpty()
        ? -1 : parseUtcMs(lastSuccessUtc);
    const qint64 ageMs = successAtMs >= 0 && successAtMs <= nowMs
        ? nowMs - successAtMs : -1;

    QString healthState = QStringLiteral("unknown");
    if (source.isEmpty() || !source.value(QStringLiteral("enabled")).toBool()
        || !source.value(QStringLiteral("authorized")).toBool()) {
        healthState = QStringLiteral("revoked");
    } else if (grantExpired) {
        healthState = QStringLiteral("expired");
    } else if (localSchedule) {
        healthState = QStringLiteral("not_monitored");
    } else if (!lastError.trimmed().isEmpty()) {
        healthState = QStringLiteral("error");
    } else if (lastSuccessUtc.trimmed().isEmpty()) {
        healthState = QStringLiteral("never_checked");
    } else if (successAtMs < 0 || successAtMs > nowMs) {
        healthState = QStringLiteral("unknown");
    } else {
        healthState = ageMs > freshnessThresholdMs
            ? QStringLiteral("stale") : QStringLiteral("fresh");
    }

    return {{QStringLiteral("grantExpired"), grantExpired},
            {QStringLiteral("sourcePollIntervalMs"), pollIntervalMs},
            {QStringLiteral("freshnessThresholdMs"), freshnessThresholdMs},
            {QStringLiteral("lastSuccessAgeMs"), ageMs},
            {QStringLiteral("sourceHealthState"), healthState}};
}

} // namespace

ProactiveCoordinator::ProactiveCoordinator(QObject *parent)
    : ProactiveCoordinator(QString(), parent)
{}

ProactiveCoordinator::ProactiveCoordinator(const QString &databasePath, QObject *parent)
    : QObject(parent)
{
    open(databasePath.isEmpty() ? defaultDatabasePath() : databasePath);
}

ProactiveCoordinator::~ProactiveCoordinator()
{
    if (m_db.isValid()) {
        const QString name = m_connectionName;
        m_db.close();
        m_db = QSqlDatabase();
        QSqlDatabase::removeDatabase(name);
    }
}

QString ProactiveCoordinator::defaultDatabasePath()
{
    QString root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (root.isEmpty()) root = QDir::homePath() + QStringLiteral("/.llamacode");
    return QDir(root).filePath(QStringLiteral("ingi/proactive.sqlite"));
}

QVariantMap ProactiveCoordinator::allocateTokenBudget(const QString &prompt,
                                                       int requestedOutputTokens,
                                                       int totalTokenBudget)
{
    if (requestedOutputTokens < 1 || requestedOutputTokens > 1000000
        || totalTokenBudget < 1024 || totalTokenBudget > 1000000)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("invalid_token_budget")}};
    const QByteArray promptBytes = prompt.left(65536).toUtf8();
    const qint64 inputEstimate = (promptBytes.size() + 1) / 2;
    const qint64 remaining = static_cast<qint64>(totalTokenBudget) - inputEstimate;
    if (remaining < 1)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("total_token_budget_exceeded")},
                {QStringLiteral("inputTokenEstimate"), inputEstimate},
                {QStringLiteral("totalTokenBudget"), totalTokenBudget}};
    const int outputLimit = qMin(requestedOutputTokens, static_cast<int>(remaining));
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("inputTokenEstimate"), inputEstimate},
            {QStringLiteral("outputTokenLimit"), outputLimit},
            {QStringLiteral("totalTokenBudget"), totalTokenBudget},
            {QStringLiteral("reservedTokenEstimate"), inputEstimate + outputLimit}};
}

void ProactiveCoordinator::setError(const QString &error)
{
    m_storageError = error.left(512);
    emit storageFailed(m_storageError);
    emit changed();
}

bool ProactiveCoordinator::open(const QString &databasePath)
{
    m_databasePath = QFileInfo(databasePath).absoluteFilePath();
    if (!QDir().mkpath(QFileInfo(m_databasePath).absolutePath())) {
        setError(QStringLiteral("No se pudo crear el directorio del ledger proactivo."));
        return false;
    }
    m_connectionName = QStringLiteral("ingi_proactive_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    m_db.setDatabaseName(m_databasePath);
    m_db.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=5000"));
    if (!m_db.open()) {
        setError(m_db.lastError().text());
        return false;
    }
    QString error;
    if (!run(m_db, QStringLiteral("PRAGMA foreign_keys=ON"), &error)
        || !run(m_db, QStringLiteral("PRAGMA journal_mode=WAL"), &error)
        || !run(m_db, QStringLiteral("PRAGMA synchronous=FULL"), &error)
        || !run(m_db, QStringLiteral("PRAGMA busy_timeout=5000"), &error)
        || !initializeSchema()) {
        if (error.isEmpty()) error = m_storageError;
        setError(error.isEmpty() ? QStringLiteral("No se pudo inicializar el ledger proactivo.")
                                  : error);
        m_db.close();
        return false;
    }
    QFile::setPermissions(m_databasePath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QSqlQuery global(m_db);
    if (!global.exec(QStringLiteral("SELECT enabled,privacy_suppressed FROM coordinator_state WHERE id=1"))
        || !global.next()) {
        setError(sqlError(global));
        m_db.close();
        return false;
    }
    m_globalEnabled = global.value(0).toBool();
    const bool persistedPrivacySuppression = global.value(1).toBool();
    global.finish();
    m_ready = true;
    m_storageError.clear();
    if (recoverExpiredLeases() < 0) {
        const QString error = m_storageError.isEmpty()
            ? QStringLiteral("No se pudieron reconciliar leases vencidos al abrir el ledger.")
            : m_storageError;
        m_ready = false;
        setError(error);
        m_db.close();
        return false;
    }
    if (redactExpiredDetails() < 0) {
        const QString error = m_storageError.isEmpty()
            ? QStringLiteral("No se pudo aplicar la retención del ledger proactivo.")
            : m_storageError;
        m_ready = false;
        setError(error);
        m_db.close();
        return false;
    }
    m_retentionTimer = new QTimer(this);
    m_retentionTimer->setInterval(6 * 60 * 60 * 1000);
    connect(m_retentionTimer, &QTimer::timeout, this, [this]() {
        if (redactExpiredDetails() < 0)
            setError(QStringLiteral("No se pudo aplicar la retención del ledger proactivo."));
    });
    m_retentionTimer->start();
    if (persistedPrivacySuppression) {
        m_privacySuppressed = false;
        setPrivacySuppressed(true);
    }
    emit changed();
    return true;
}

bool ProactiveCoordinator::initializeSchema()
{
    QSqlQuery version(m_db);
    if (!version.exec(QStringLiteral("PRAGMA user_version")) || !version.next()) {
        m_storageError = sqlError(version);
        return false;
    }
    const int schemaVersion = version.value(0).toInt();
    if (schemaVersion > 5) {
        m_storageError = QStringLiteral("El ledger tiene una versión más nueva; no se modificó.");
        return false;
    }
    if (!m_db.transaction()) {
        m_storageError = m_db.lastError().text();
        return false;
    }
    const QStringList schema{
        QStringLiteral("CREATE TABLE IF NOT EXISTS responsibilities ("
                       "id TEXT PRIMARY KEY, spec_json TEXT NOT NULL, state TEXT NOT NULL, "
                       "mode TEXT NOT NULL, version INTEGER NOT NULL, created_at_ms INTEGER NOT NULL, "
                       "updated_at_ms INTEGER NOT NULL)"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS events ("
                       "id TEXT PRIMARY KEY, responsibility_id TEXT NOT NULL REFERENCES responsibilities(id), "
                       "source_id TEXT NOT NULL, account_id TEXT NOT NULL, resource_id TEXT NOT NULL, "
                       "source_version TEXT NOT NULL, dedupe_key TEXT NOT NULL, event_json TEXT NOT NULL, "
                       "created_at_ms INTEGER NOT NULL, UNIQUE(responsibility_id, source_id, account_id, dedupe_key))"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS decisions ("
                       "id TEXT PRIMARY KEY, responsibility_id TEXT NOT NULL REFERENCES responsibilities(id), "
                       "event_id TEXT NOT NULL REFERENCES events(id), action TEXT NOT NULL, reason TEXT NOT NULL, "
                       "evidence_json TEXT NOT NULL, policy_version INTEGER NOT NULL, created_at_ms INTEGER NOT NULL)"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS jobs ("
                       "id TEXT PRIMARY KEY, responsibility_id TEXT NOT NULL REFERENCES responsibilities(id), "
                       "event_id TEXT NOT NULL REFERENCES events(id), state TEXT NOT NULL, action_class TEXT NOT NULL, "
                       "attempt INTEGER NOT NULL DEFAULT 0, lease_owner TEXT NOT NULL DEFAULT '', "
                       "lease_token TEXT NOT NULL DEFAULT '', lease_expires_at_ms INTEGER NOT NULL DEFAULT 0, "
                       "checkpoint_json TEXT NOT NULL DEFAULT '{}', detail TEXT NOT NULL DEFAULT '', "
                       "not_before_ms INTEGER NOT NULL DEFAULT 0, "
                       "created_at_ms INTEGER NOT NULL, updated_at_ms INTEGER NOT NULL, "
                       "UNIQUE(responsibility_id, event_id))"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS job_feedback ("
                       "job_id TEXT PRIMARY KEY REFERENCES jobs(id) ON DELETE CASCADE, "
                       "rating TEXT NOT NULL CHECK(rating IN ('helpful','not_helpful')), "
                       "created_at_ms INTEGER NOT NULL)"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS approvals ("
                       "id TEXT PRIMARY KEY, responsibility_id TEXT NOT NULL REFERENCES responsibilities(id), "
                       "action TEXT NOT NULL, account_id TEXT NOT NULL, payload_hash TEXT NOT NULL, "
                       "expires_at_ms INTEGER NOT NULL, state TEXT NOT NULL, created_at_ms INTEGER NOT NULL, "
                       "updated_at_ms INTEGER NOT NULL)"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS proactive_actions ("
                       "id TEXT PRIMARY KEY, job_id TEXT NOT NULL UNIQUE REFERENCES jobs(id) ON DELETE CASCADE, "
                       "responsibility_id TEXT NOT NULL REFERENCES responsibilities(id), "
                       "tool TEXT NOT NULL, args_json TEXT NOT NULL, args_hash TEXT NOT NULL, "
                       "approval_id TEXT NOT NULL DEFAULT '', state TEXT NOT NULL, detail TEXT NOT NULL DEFAULT '', "
                       "created_at_ms INTEGER NOT NULL, updated_at_ms INTEGER NOT NULL)"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS source_cursors ("
                       "responsibility_id TEXT NOT NULL REFERENCES responsibilities(id), source_id TEXT NOT NULL, "
                       "cursor TEXT NOT NULL, last_success_utc TEXT NOT NULL, error TEXT NOT NULL DEFAULT '', "
                       "PRIMARY KEY(responsibility_id, source_id))"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS deliveries ("
                       "id TEXT PRIMARY KEY, responsibility_id TEXT NOT NULL REFERENCES responsibilities(id), "
                       "event_id TEXT NOT NULL REFERENCES events(id), channel TEXT NOT NULL, dedupe_key TEXT NOT NULL, "
                       "payload_json TEXT NOT NULL, state TEXT NOT NULL, created_at_ms INTEGER NOT NULL, "
                       "UNIQUE(channel, dedupe_key))"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS coordinator_state ("
                       "id INTEGER PRIMARY KEY CHECK(id=1), enabled INTEGER NOT NULL, "
                       "privacy_suppressed INTEGER NOT NULL DEFAULT 0)"),
        QStringLiteral("INSERT OR IGNORE INTO coordinator_state(id,enabled) VALUES(1,0)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_events_responsibility_created "
                       "ON events(responsibility_id, created_at_ms DESC)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_jobs_state_created "
                       "ON jobs(state, created_at_ms)")
    };
    for (const QString &statement : schema) {
        QSqlQuery query(m_db);
        if (!query.exec(statement)) {
            m_storageError = sqlError(query);
            m_db.rollback();
            return false;
        }
    }
    if (schemaVersion == 1
        && !run(m_db, QStringLiteral("ALTER TABLE coordinator_state ADD COLUMN privacy_suppressed INTEGER NOT NULL DEFAULT 0"),
                &m_storageError)) {
        m_db.rollback();
        return false;
    }
    bool hasNotBefore = false;
    QSqlQuery jobColumns(m_db);
    if (!jobColumns.exec(QStringLiteral("PRAGMA table_info(jobs)"))) {
        m_storageError = sqlError(jobColumns);
        m_db.rollback();
        return false;
    }
    while (jobColumns.next()) {
        if (jobColumns.value(1).toString() == QLatin1String("not_before_ms")) {
            hasNotBefore = true;
            break;
        }
    }
    jobColumns.finish();
    if (!hasNotBefore
        && !run(m_db, QStringLiteral("ALTER TABLE jobs ADD COLUMN not_before_ms INTEGER NOT NULL DEFAULT 0"),
                &m_storageError)) {
        m_db.rollback();
        return false;
    }
    if (schemaVersion < 3) {
        struct EventRow { QString id; QString dedupeKey; QString eventJson; };
        QList<EventRow> oldEvents;
        QSqlQuery events(m_db);
        if (!events.exec(QStringLiteral("SELECT id,dedupe_key,event_json FROM events"))) {
            m_storageError = sqlError(events);
            m_db.rollback();
            return false;
        }
        while (events.next())
            oldEvents.append({events.value(0).toString(), events.value(1).toString(),
                              events.value(2).toString()});
        events.finish();
        for (const EventRow &row : oldEvents) {
            bool parsed = false;
            QJsonObject event = parseObject(row.eventJson, &parsed);
            if (!parsed) {
                m_storageError = QStringLiteral("El ledger contiene un evento JSON inválido; se rechazó la migración.");
                m_db.rollback();
                return false;
            }
            const QString dedupeHash = sha256Hex(row.dedupeKey);
            event.insert(QStringLiteral("dedupeKey"), dedupeHash);
            QSqlQuery update(m_db);
            update.prepare(QStringLiteral("UPDATE events SET dedupe_key=:dedupe,event_json=:json WHERE id=:id"));
            update.bindValue(QStringLiteral(":dedupe"), dedupeHash);
            update.bindValue(QStringLiteral(":json"), jsonText(event));
            update.bindValue(QStringLiteral(":id"), row.id);
            if (!update.exec()) {
                m_storageError = sqlError(update);
                m_db.rollback();
                return false;
            }
        }

        struct DeliveryRow { QString id; QString dedupeKey; };
        QList<DeliveryRow> oldDeliveries;
        QSqlQuery deliveries(m_db);
        if (!deliveries.exec(QStringLiteral("SELECT id,dedupe_key FROM deliveries"))) {
            m_storageError = sqlError(deliveries);
            m_db.rollback();
            return false;
        }
        while (deliveries.next())
            oldDeliveries.append({deliveries.value(0).toString(), deliveries.value(1).toString()});
        deliveries.finish();
        for (const DeliveryRow &row : oldDeliveries) {
            QSqlQuery update(m_db);
            update.prepare(QStringLiteral("UPDATE deliveries SET dedupe_key=:dedupe WHERE id=:id"));
            update.bindValue(QStringLiteral(":dedupe"), sha256Hex(row.dedupeKey));
            update.bindValue(QStringLiteral(":id"), row.id);
            if (!update.exec()) {
                m_storageError = sqlError(update);
                m_db.rollback();
                return false;
            }
        }

        struct ResponsibilityRow { QString id; QString specJson; };
        QList<ResponsibilityRow> oldResponsibilities;
        QSqlQuery responsibilities(m_db);
        if (!responsibilities.exec(QStringLiteral("SELECT id,spec_json FROM responsibilities"))) {
            m_storageError = sqlError(responsibilities);
            m_db.rollback();
            return false;
        }
        while (responsibilities.next())
            oldResponsibilities.append({responsibilities.value(0).toString(),
                                         responsibilities.value(1).toString()});
        responsibilities.finish();
        for (const ResponsibilityRow &row : oldResponsibilities) {
            bool parsed = false;
            QJsonObject spec = parseObject(row.specJson, &parsed);
            if (!parsed) {
                m_storageError = QStringLiteral("El ledger contiene una responsabilidad JSON inválida; se rechazó la migración.");
                m_db.rollback();
                return false;
            }
            if (!spec.contains(QStringLiteral("retentionDays")))
                spec.insert(QStringLiteral("retentionDays"), kDefaultRetentionDays);
            QSqlQuery update(m_db);
            update.prepare(QStringLiteral("UPDATE responsibilities SET spec_json=:spec WHERE id=:id"));
            update.bindValue(QStringLiteral(":spec"), jsonText(spec));
            update.bindValue(QStringLiteral(":id"), row.id);
            if (!update.exec()) {
                m_storageError = sqlError(update);
                m_db.rollback();
                return false;
            }
        }
    }
    if (!run(m_db, QStringLiteral("PRAGMA user_version=5"), &m_storageError)
        || !m_db.commit()) {
        if (m_storageError.isEmpty()) m_storageError = m_db.lastError().text();
        m_db.rollback();
        return false;
    }
    return true;
}

bool ProactiveCoordinator::execute(const QString &sql, QString *error) const
{
    return run(m_db, sql, error);
}

QString ProactiveCoordinator::jsonText(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QJsonObject ProactiveCoordinator::parseObject(const QString &text, bool *ok)
{
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(text.toUtf8(), &error);
    const bool valid = error.error == QJsonParseError::NoError && document.isObject();
    if (ok) *ok = valid;
    return valid ? document.object() : QJsonObject();
}

QString ProactiveCoordinator::newId(const QString &prefix)
{
    return prefix + QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString ProactiveCoordinator::utcNow()
{
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

bool ProactiveCoordinator::validMode(const QString &mode)
{
    return mode == QLatin1String("off") || mode == QLatin1String("observe")
        || mode == QLatin1String("propose") || mode == QLatin1String("bounded");
}

bool ProactiveCoordinator::safeEvidence(const QJsonObject &input, QJsonObject *output)
{
    if (!output) return false;
    *output = sanitizedEvidence(input);
    return QJsonDocument(*output).toJson(QJsonDocument::Compact).size() <= 16 * 1024;
}

bool ProactiveCoordinator::authorizedSource(const QJsonObject &spec,
                                             const QString &sourceId,
                                             const QString &accountId,
                                             const QString &resourceId) const
{
    const QJsonArray sources = spec.value(QStringLiteral("sources")).toArray();
    for (const QJsonValue &value : sources) {
        const QJsonObject source = value.toObject();
        if (source.value(QStringLiteral("sourceId")).toString() != sourceId
            || !source.value(QStringLiteral("enabled")).toBool()
            || !source.value(QStringLiteral("authorized")).toBool())
            continue;
        const QString grantedAccount = source.value(QStringLiteral("accountId")).toString();
        const QString grantedResource = source.value(QStringLiteral("resourceId")).toString();
        const QString expiresAtUtc = source.value(QStringLiteral("expiresAtUtc")).toString().trimmed();
        if (!expiresAtUtc.isEmpty()) {
            const qint64 expiresAtMs = parseUtcMs(expiresAtUtc);
            if (expiresAtMs < 0 || expiresAtMs <= QDateTime::currentMSecsSinceEpoch()) continue;
        }
        if (grantedAccount == accountId && grantedResource == resourceId) return true;
    }
    return false;
}

QVariantList ProactiveCoordinator::responsibilities() const
{
    QVariantList result;
    if (!m_ready) return result;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT spec_json FROM responsibilities ORDER BY updated_at_ms DESC"));
    if (!query.exec()) return result;
    while (query.next()) {
        bool ok = false;
        const QJsonObject object = parseObject(query.value(0).toString(), &ok);
        if (!ok) continue;
        QVariantMap responsibility = object.toVariantMap();
        if (!responsibility.contains(QStringLiteral("contextGraph")))
            responsibility.insert(QStringLiteral("contextGraph"),
                QVariantMap{{QStringLiteral("version"), 1},
                            {QStringLiteral("entities"), QVariantList{}},
                            {QStringLiteral("relations"), QVariantList{}}});
        QVariantList sources = responsibility.value(QStringLiteral("sources")).toList();
        for (QVariant &sourceValue : sources) {
            QVariantMap source = sourceValue.toMap();
            QString cursor;
            QString lastSuccessUtc;
            QString lastError;
            QSqlQuery status(m_db);
            status.prepare(QStringLiteral("SELECT cursor,last_success_utc,error FROM source_cursors "
                                          "WHERE responsibility_id=:responsibility AND source_id=:source"));
            status.bindValue(QStringLiteral(":responsibility"), responsibility.value(QStringLiteral("id")));
            status.bindValue(QStringLiteral(":source"), source.value(QStringLiteral("sourceId")));
            if (status.exec() && status.next()) {
                cursor = status.value(0).toString();
                lastSuccessUtc = status.value(1).toString();
                lastError = status.value(2).toString();
            }
            source.insert(QStringLiteral("cursor"), cursor);
            source.insert(QStringLiteral("lastSuccessUtc"), lastSuccessUtc);
            source.insert(QStringLiteral("lastError"), lastError);
            const QVariantMap health = sourceHealthFields(
                source, lastSuccessUtc, lastError, QDateTime::currentMSecsSinceEpoch());
            for (auto it = health.cbegin(); it != health.cend(); ++it)
                source.insert(it.key(), it.value());
            sourceValue = source;
        }
        responsibility.insert(QStringLiteral("sources"), sources);
        result.append(responsibility);
    }
    return result;
}

QVariantMap ProactiveCoordinator::localFileGrantForPath(const QString &rawDirectory) const
{
    const QFileInfo directory(rawDirectory.trimmed());
    const QString canonicalPath = directory.canonicalFilePath();
    if (!directory.isDir() || !directory.isReadable() || canonicalPath.isEmpty()
        || QDir::cleanPath(rawDirectory.trimmed()) != QDir::cleanPath(canonicalPath)
        || QDir(canonicalPath).isRoot()) {
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("local_directory_invalid")}};
    }
    const QVariantMap grant{
        {QStringLiteral("sourceId"), ProactiveLocalSources::sourceIdForDirectory(canonicalPath)},
        {QStringLiteral("type"), QStringLiteral("local_files")},
        {QStringLiteral("accountId"), QStringLiteral("local")},
        {QStringLiteral("resourceId"), canonicalPath},
        {QStringLiteral("enabled"), true},
        {QStringLiteral("authorized"), true}};
    return {{QStringLiteral("ok"), true}, {QStringLiteral("grant"), grant}};
}

QVariantList ProactiveCoordinator::sourceGrantCatalog() const
{
    QVariantList catalog;
    for (const QVariant &responsibilityValue : responsibilities()) {
        const QVariantMap responsibility = responsibilityValue.toMap();
        const QVariantList sources = responsibility.value(QStringLiteral("sources")).toList();
        for (const QVariant &sourceValue : sources) {
            const QVariantMap source = sourceValue.toMap();
            const QVariantMap entry{
                {QStringLiteral("responsibilityId"), responsibility.value(QStringLiteral("id"))},
                {QStringLiteral("responsibilityTitle"), responsibility.value(QStringLiteral("title"))},
                {QStringLiteral("responsibilityState"), responsibility.value(QStringLiteral("state"))},
                {QStringLiteral("sourceId"), source.value(QStringLiteral("sourceId"))},
                {QStringLiteral("type"), source.value(QStringLiteral("type"))},
                {QStringLiteral("accountId"), source.value(QStringLiteral("accountId"))},
                {QStringLiteral("resourceId"), source.value(QStringLiteral("resourceId"))},
                {QStringLiteral("enabled"), source.value(QStringLiteral("enabled"))},
                {QStringLiteral("authorized"), source.value(QStringLiteral("authorized"))},
                {QStringLiteral("expiresAtUtc"), source.value(QStringLiteral("expiresAtUtc"))},
                {QStringLiteral("revokedAtUtc"), source.value(QStringLiteral("revokedAtUtc"))},
                {QStringLiteral("sourceHealthState"), source.value(QStringLiteral("sourceHealthState"))},
                {QStringLiteral("lastSuccessUtc"), source.value(QStringLiteral("lastSuccessUtc"))},
                {QStringLiteral("lastError"), source.value(QStringLiteral("lastError"))}};
            catalog.append(entry);
        }
    }
    return catalog;
}

QVariantList ProactiveCoordinator::jobs(int limit) const
{
    QVariantList result;
    if (!m_ready) return result;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT j.id,j.responsibility_id,j.event_id,j.state,j.action_class,"
                                  "j.attempt,j.detail,j.created_at_ms,j.updated_at_ms,"
                                  "r.spec_json,e.event_json,j.not_before_ms,COALESCE(f.rating,'') "
                                  "FROM jobs j "
                                  "JOIN responsibilities r ON r.id=j.responsibility_id "
                                  "JOIN events e ON e.id=j.event_id "
                                  "LEFT JOIN job_feedback f ON f.job_id=j.id "
                                  "ORDER BY j.created_at_ms DESC LIMIT :limit"));
    query.bindValue(QStringLiteral(":limit"), qBound(1, limit, 500));
    if (!query.exec()) return result;
    while (query.next()) {
        const QJsonObject responsibility = parseObject(query.value(9).toString());
        const QJsonObject event = parseObject(query.value(10).toString());
        const QJsonObject evidence = event.value(QStringLiteral("evidence")).toObject();
        const QString sourceId = event.value(QStringLiteral("sourceId")).toString();
        const QString accountId = event.value(QStringLiteral("accountId")).toString();
        const QString resourceId = event.value(QStringLiteral("resourceId")).toString();
        const QJsonObject triage = triageEvent(
            sourceId, event.value(QStringLiteral("kind")).toString(), evidence,
            QDateTime::currentMSecsSinceEpoch());
        QVariantMap sourceGrant;
        const QJsonArray sourceGrants = responsibility.value(QStringLiteral("sources")).toArray();
        for (const QJsonValue &sourceValue : sourceGrants) {
            const QJsonObject candidate = sourceValue.toObject();
            if (candidate.value(QStringLiteral("sourceId")).toString() == sourceId
                && candidate.value(QStringLiteral("accountId")).toString() == accountId
                && candidate.value(QStringLiteral("resourceId")).toString() == resourceId) {
                sourceGrant = candidate.toVariantMap();
                break;
            }
        }
        QString lastSuccessUtc;
        QString lastError;
        if (!sourceGrant.isEmpty()) {
            QSqlQuery sourceStatus(m_db);
            sourceStatus.prepare(QStringLiteral("SELECT last_success_utc,error FROM source_cursors "
                                                "WHERE responsibility_id=:responsibility "
                                                "AND source_id=:source"));
            sourceStatus.bindValue(QStringLiteral(":responsibility"), query.value(1).toString());
            sourceStatus.bindValue(QStringLiteral(":source"), sourceId);
            if (sourceStatus.exec() && sourceStatus.next()) {
                lastSuccessUtc = sourceStatus.value(0).toString();
                lastError = sourceStatus.value(1).toString();
            }
        }
        QVariantMap job{
            {QStringLiteral("id"), query.value(0).toString()},
            {QStringLiteral("responsibilityId"), query.value(1).toString()},
            {QStringLiteral("eventId"), query.value(2).toString()},
            {QStringLiteral("state"), query.value(3).toString()},
            {QStringLiteral("actionClass"), query.value(4).toString()},
            {QStringLiteral("attempt"), query.value(5).toInt()},
            {QStringLiteral("detail"), query.value(6).toString()},
            {QStringLiteral("createdAtMs"), query.value(7).toLongLong()},
            {QStringLiteral("updatedAtMs"), query.value(8).toLongLong()},
            {QStringLiteral("notBeforeMs"), query.value(11).toLongLong()},
            {QStringLiteral("responsibilityTitle"), responsibility.value(QStringLiteral("title")).toString()},
            {QStringLiteral("eventKind"), event.value(QStringLiteral("kind")).toString()},
            {QStringLiteral("occurredAtUtc"), event.value(QStringLiteral("occurredAtUtc")).toString()},
            {QStringLiteral("contentTrust"),
             evidence.value(QStringLiteral("contentTrust")).toString()
                 == QLatin1String("external_untrusted")
                 ? QStringLiteral("external_untrusted") : QString()},
            {QStringLiteral("evidenceTitle"), evidence.value(QStringLiteral("title")).toString()},
            {QStringLiteral("evidenceSummary"), evidence.value(QStringLiteral("summary")).toString()},
            {QStringLiteral("evidenceSourceLabel"), evidence.value(QStringLiteral("sourceLabel")).toString()},
            {QStringLiteral("evidenceSourceLabelStatus"), evidence.value(QStringLiteral("sourceLabelStatus")).toString()},
            {QStringLiteral("suggestedSlots"), evidence.value(QStringLiteral("suggestedSlots")).toArray().toVariantList()},
            {QStringLiteral("eventUri"), evidence.value(QStringLiteral("uri")).toString()},
            {QStringLiteral("priorityScore"), triage.value(QStringLiteral("score")).toInt()},
            {QStringLiteral("priorityValue"), triage.value(QStringLiteral("value")).toDouble()},
            {QStringLiteral("priorityUrgency"), triage.value(QStringLiteral("urgency")).toDouble()},
            {QStringLiteral("priorityConfidence"), triage.value(QStringLiteral("confidence")).toDouble()},
            {QStringLiteral("priorityExplanation"), triage.value(QStringLiteral("explanation")).toString()},
            {QStringLiteral("priorityCalibration"), triage.value(QStringLiteral("calibration")).toString()},
            {QStringLiteral("sourceId"), sourceId},
            {QStringLiteral("feedbackRating"), query.value(12).toString()},
            {QStringLiteral("lastSuccessUtc"), lastSuccessUtc},
            {QStringLiteral("lastError"), lastError}};
        const QString dateEvidenceState = evidence.value(QStringLiteral("dateEvidenceState")).toString();
        const QString explicitDueAt = evidence.value(QStringLiteral("dueAt")).toString();
        const qint64 explicitDueAtMs = parseUtcMs(explicitDueAt);
        if (dateEvidenceState == QLatin1String("explicit_source_date")
            && explicitDueAtMs >= 0) {
            job.insert(QStringLiteral("dateEvidenceState"), dateEvidenceState);
            job.insert(QStringLiteral("explicitDateUtc"),
                       QDateTime::fromMSecsSinceEpoch(explicitDueAtMs, QTimeZone::utc())
                           .toString(Qt::ISODateWithMs));
            job.insert(QStringLiteral("dateProvenance"),
                       evidence.value(QStringLiteral("dateProvenance")).toString());
        }
        const QVariantMap health = sourceHealthFields(
            sourceGrant, lastSuccessUtc, lastError, QDateTime::currentMSecsSinceEpoch());
        for (auto it = health.cbegin(); it != health.cend(); ++it)
            job.insert(it.key(), it.value());
        result.append(job);
    }
    std::stable_sort(result.begin(), result.end(), [](const QVariant &left, const QVariant &right) {
        const QVariantMap a = left.toMap();
        const QVariantMap b = right.toMap();
        const int aScore = a.value(QStringLiteral("priorityScore")).toInt();
        const int bScore = b.value(QStringLiteral("priorityScore")).toInt();
        if (aScore != bScore) return aScore > bScore;
        return a.value(QStringLiteral("createdAtMs")).toLongLong()
            > b.value(QStringLiteral("createdAtMs")).toLongLong();
    });
    return result;
}

int ProactiveCoordinator::pendingAnalysisCount() const
{
    if (!m_ready) return 0;
    QSqlQuery query(m_db);
    if (!query.exec(QStringLiteral(
            "SELECT COUNT(*) FROM jobs j JOIN responsibilities r ON r.id=j.responsibility_id "
            "WHERE j.state IN ('queued','running') AND r.state='active' AND r.mode='bounded' "
            "AND j.action_class IN ('read_only','local_analysis')"))
        || !query.next())
        return 0;
    return query.value(0).toInt();
}

QVariantMap ProactiveCoordinator::personalMemoryEvidence(const QString &rawJobId) const
{
    const auto denied = [](const QString &reason) {
        return QVariantMap{{QStringLiteral("ok"), false},
                           {QStringLiteral("error"), reason}};
    };
    const QString jobId = rawJobId.trimmed();
    if (!m_ready || jobId.isEmpty())
        return denied(QStringLiteral("proactive_ledger_unavailable"));
    if (!m_globalEnabled || m_privacySuppressed)
        return denied(m_privacySuppressed ? QStringLiteral("privacy_mode")
                                          : QStringLiteral("global_agent_disabled"));

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT j.state,j.action_class,j.created_at_ms,e.event_json,e.id,"
        "r.spec_json,r.state,r.mode,c.enabled,c.privacy_suppressed "
        "FROM jobs j JOIN events e ON e.id=j.event_id "
        "JOIN responsibilities r ON r.id=j.responsibility_id "
        "JOIN coordinator_state c ON c.id=1 WHERE j.id=:id"));
    query.bindValue(QStringLiteral(":id"), jobId);
    if (!query.exec() || !query.next())
        return denied(QStringLiteral("proactive_job_not_found"));
    const QString jobState = query.value(0).toString();
    const QString actionClass = query.value(1).toString();
    const qint64 createdAtMs = query.value(2).toLongLong();
    bool eventOk = false;
    bool responsibilityOk = false;
    const QJsonObject event = parseObject(query.value(3).toString(), &eventOk);
    const QString eventId = query.value(4).toString();
    const QJsonObject responsibility = parseObject(query.value(5).toString(),
                                                    &responsibilityOk);
    const QString responsibilityState = query.value(6).toString();
    const QString responsibilityMode = query.value(7).toString();
    const bool persistedGlobalEnabled = query.value(8).toBool();
    const bool persistedPrivacySuppressed = query.value(9).toBool();
    query.finish();

    if (!persistedGlobalEnabled || !m_globalEnabled)
        return denied(QStringLiteral("global_agent_disabled"));
    if (persistedPrivacySuppressed || m_privacySuppressed)
        return denied(QStringLiteral("privacy_mode"));
    if (jobState != QLatin1String("completed")
        || (actionClass != QLatin1String("read_only")
            && actionClass != QLatin1String("local_analysis")))
        return denied(QStringLiteral("job_not_completed_read_only"));
    if (!eventOk || !responsibilityOk || eventId.isEmpty())
        return denied(QStringLiteral("proactive_evidence_unavailable"));
    if (responsibilityState != QLatin1String("active")
        || responsibility.value(QStringLiteral("state")).toString() != QLatin1String("active")
        || responsibilityMode != QLatin1String("bounded")
        || responsibility.value(QStringLiteral("mode")).toString() != QLatin1String("bounded"))
        return denied(QStringLiteral("responsibility_inactive"));

    const QString sourceId = event.value(QStringLiteral("sourceId")).toString().trimmed();
    const QString accountId = event.value(QStringLiteral("accountId")).toString();
    const QString resourceId = event.value(QStringLiteral("resourceId")).toString();
    const QString occurredAtUtc = event.value(QStringLiteral("occurredAtUtc")).toString();
    const QDateTime occurredAt = QDateTime::fromString(occurredAtUtc, Qt::ISODateWithMs);
    if (sourceId.isEmpty() || !occurredAt.isValid()
        || !authorizedSource(responsibility, sourceId, accountId, resourceId))
        return denied(QStringLiteral("source_grant_not_current"));

    const int retentionDays = qBound(1,
        responsibility.value(QStringLiteral("retentionDays")).toInt(kDefaultRetentionDays),
        3650);
    const qint64 retentionExpiresAtMs = createdAtMs
        + static_cast<qint64>(retentionDays) * kDayMs;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (createdAtMs <= 0 || retentionExpiresAtMs <= nowMs)
        return denied(QStringLiteral("responsibility_retention_expired"));

    const QJsonObject evidence = event.value(QStringLiteral("evidence")).toObject();
    const QString title = evidence.value(QStringLiteral("title")).toString().trimmed().left(160);
    const QString summary = evidence.value(QStringLiteral("summary")).toString().trimmed().left(4096);
    if (title.isEmpty() || summary.isEmpty())
        return denied(QStringLiteral("source_evidence_missing"));

    return {{QStringLiteral("ok"), true},
            {QStringLiteral("jobId"), jobId},
            {QStringLiteral("eventId"), eventId},
            {QStringLiteral("responsibilityId"), event.value(QStringLiteral("responsibilityId"))},
            {QStringLiteral("title"), title},
            {QStringLiteral("summary"), summary},
            {QStringLiteral("sourceId"), sourceId},
            {QStringLiteral("occurredAtUtc"), occurredAt.toUTC().toString(Qt::ISODateWithMs)},
            {QStringLiteral("retentionDays"), retentionDays},
            {QStringLiteral("retentionExpiresAtMs"), retentionExpiresAtMs}};
}

QVariantList ProactiveCoordinator::decisions(const QString &responsibilityId, int limit) const
{
    QVariantList result;
    if (!m_ready || responsibilityId.trimmed().isEmpty()) return result;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT id,event_id,action,reason,evidence_json,policy_version,created_at_ms "
                                  "FROM decisions WHERE responsibility_id=:id "
                                  "ORDER BY created_at_ms DESC LIMIT :limit"));
    query.bindValue(QStringLiteral(":id"), responsibilityId.trimmed());
    query.bindValue(QStringLiteral(":limit"), qBound(1, limit, 500));
    if (!query.exec()) return result;
    while (query.next()) {
        bool ok = false;
        const QJsonObject evidence = parseObject(query.value(4).toString(), &ok);
        result.append(QVariantMap{
            {QStringLiteral("id"), query.value(0).toString()},
            {QStringLiteral("eventId"), query.value(1).toString()},
            {QStringLiteral("action"), query.value(2).toString()},
            {QStringLiteral("reason"), query.value(3).toString()},
            {QStringLiteral("evidence"), ok ? evidence.toVariantMap() : QVariantMap{}},
            {QStringLiteral("policyVersion"), query.value(5).toInt()},
            {QStringLiteral("createdAtMs"), query.value(6).toLongLong()}});
    }
    return result;
}

QJsonObject ProactiveCoordinator::responsibilityJson(const QString &id) const
{
    if (!m_ready) return {};
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT spec_json FROM responsibilities WHERE id=:id"));
    query.bindValue(QStringLiteral(":id"), id);
    if (!query.exec() || !query.next()) return {};
    return parseObject(query.value(0).toString());
}

bool ProactiveCoordinator::updateResponsibilityJson(const QString &id, QJsonObject spec,
                                                     const QString &status,
                                                     const QString &mode)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    spec.insert(QStringLiteral("state"), status);
    spec.insert(QStringLiteral("mode"), mode);
    spec.insert(QStringLiteral("updatedAtUtc"), utcNow());
    spec.insert(QStringLiteral("version"), spec.value(QStringLiteral("version")).toInt() + 1);
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("UPDATE responsibilities SET spec_json=:spec,state=:state,mode=:mode,"
                                  "version=:version,updated_at_ms=:updated WHERE id=:id"));
    query.bindValue(QStringLiteral(":spec"), jsonText(spec));
    query.bindValue(QStringLiteral(":state"), status);
    query.bindValue(QStringLiteral(":mode"), mode);
    query.bindValue(QStringLiteral(":version"), spec.value(QStringLiteral("version")).toInt());
    query.bindValue(QStringLiteral(":updated"), now);
    query.bindValue(QStringLiteral(":id"), id);
    return query.exec() && query.numRowsAffected() == 1;
}

QVariantMap ProactiveCoordinator::createResponsibility(const QVariantMap &input)
{
    if (!m_ready) return {{QStringLiteral("ok"), false},
                          {QStringLiteral("error"), m_storageError}};
    const QString title = input.value(QStringLiteral("title")).toString().trimmed();
    const QString objective = input.value(QStringLiteral("objective")).toString().trimmed();
    QString mode = input.value(QStringLiteral("mode"), QStringLiteral("observe")).toString().trimmed();
    if (title.isEmpty() || title.size() > 160 || objective.isEmpty() || objective.size() > 4096
        || !validMode(mode))
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("invalid_title_objective_or_mode")}};

    QTimeZone zone = input.value(QStringLiteral("timeZone")).toString().trimmed().isEmpty()
        ? QTimeZone::systemTimeZone()
        : QTimeZone(input.value(QStringLiteral("timeZone")).toString().trimmed().toUtf8());
    if (!zone.isValid())
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("invalid_time_zone")}};

    QJsonArray sources = QJsonArray::fromVariantList(input.value(QStringLiteral("sources")).toList());
    if (sources.size() > 64)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("too_many_sources")}};
    QSet<QString> sourceIds;
    QSet<QString> localScheduleResources;
    for (const QJsonValue &value : sources) {
        const QJsonObject source = value.toObject();
        const QString sourceId = source.value(QStringLiteral("sourceId")).toString().trimmed();
        const QString type = source.value(QStringLiteral("type")).toString().trimmed();
        const QString accountId = source.value(QStringLiteral("accountId")).toString().trimmed();
        const QString resourceId = source.value(QStringLiteral("resourceId")).toString().trimmed();
        const QString expiresAtUtc = source.value(QStringLiteral("expiresAtUtc")).toString().trimmed();
        const bool githubRelease = sourceId.startsWith(QLatin1String("github-release:"))
            && type == QLatin1String("public_readonly")
            && accountId == QLatin1String("public-github")
            && sourceId == QStringLiteral("github-release:") + resourceId.toLower();
        const QFileInfo localDirectory(resourceId);
        const QString canonicalLocalDirectory = localDirectory.canonicalFilePath();
        const bool localFiles = sourceId.startsWith(QLatin1String("local-files:"))
            && type == QLatin1String("local_files") && accountId == QLatin1String("local")
            && localDirectory.isDir() && localDirectory.isReadable()
            && !canonicalLocalDirectory.isEmpty()
            && QDir::cleanPath(resourceId) == QDir::cleanPath(canonicalLocalDirectory)
            && !QDir(canonicalLocalDirectory).isRoot()
            && sourceId == ProactiveLocalSources::sourceIdForDirectory(canonicalLocalDirectory);
        static const QRegularExpression githubRepositoryPattern(
            QStringLiteral("^[A-Za-z0-9_.-]{1,39}/[A-Za-z0-9_.-]{1,100}$"));
        const bool localSchedule = sourceId == QLatin1String("local-schedule")
            && type == QLatin1String("local") && accountId == QLatin1String("local")
            && !resourceId.isEmpty();
        const bool repeatedLocalSchedule = sourceId == QLatin1String("local-schedule")
            && localSchedule && sourceIds.contains(sourceId)
            && !localScheduleResources.contains(resourceId);
        if (sourceId.isEmpty() || sourceId.size() > 128 || type.isEmpty() || type.size() > 64
            || !source.value(QStringLiteral("enabled")).toBool()
            || !source.value(QStringLiteral("authorized")).toBool()
            || (sourceIds.contains(sourceId) && !repeatedLocalSchedule)
            || ((sourceId.startsWith(QLatin1String("local-files:"))
                 || type == QLatin1String("local_files")) && !localFiles)
            || (sourceId == QLatin1String("local-schedule") && !localSchedule)
            || (sourceId.startsWith(QLatin1String("github-release:"))
                && (!githubRelease || !githubRepositoryPattern.match(resourceId).hasMatch()
                    || resourceId.contains(QStringLiteral(".."))))
            || (githubRelease && resourceId != resourceId.toLower())
            || (!expiresAtUtc.isEmpty()
                && parseUtcMs(expiresAtUtc) <= QDateTime::currentMSecsSinceEpoch()))
            return {{QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("source_grant_invalid")}};
        sourceIds.insert(sourceId);
        if (localSchedule) localScheduleResources.insert(resourceId);
    }
    int technicalRepositoryCount = 0;
    for (const QJsonValue &value : sources) {
        if (value.toObject().value(QStringLiteral("sourceId")).toString()
                .startsWith(QLatin1String("github-release:")))
            ++technicalRepositoryCount;
    }
    if (technicalRepositoryCount > 10)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("too_many_technical_watch_repositories")}};

    const QVariantList triggerInput = input.value(QStringLiteral("triggers")).toList();
    if (triggerInput.size() > 32)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("too_many_triggers")}};
    QJsonArray triggers;
    QSet<QString> triggerIds;
    const QJsonObject sourceSpec{{QStringLiteral("sources"), sources}};
    for (const QVariant &raw : triggerInput) {
        const QVariantMap trigger = raw.toMap();
        const QString triggerId = trigger.value(QStringLiteral("triggerId")).toString().trimmed();
        const QString type = trigger.value(QStringLiteral("type")).toString().trimmed();
        const QString timeText = trigger.value(QStringLiteral("time")).toString().trimmed();
        const bool enabled = trigger.value(QStringLiteral("enabled")).toBool();
        const QString expression = trigger.value(QStringLiteral("expression")).toString().trimmed();
        const QTime time = QTime::fromString(timeText, QStringLiteral("HH:mm"));
        const bool dailyValid = type == QLatin1String("daily") && time.isValid()
            && time.toString(QStringLiteral("HH:mm")) == timeText;
        const bool cronValid = type == QLatin1String("cron")
            && CronSchedule::parse(expression).isValid();
        const int maxCatchUpMinutes = triggerMaxCatchUpMinutes(
            QJsonObject::fromVariantMap(trigger), type);
        if (triggerId.isEmpty() || triggerId.size() > 64 || (!dailyValid && !cronValid)
            || triggerIds.contains(triggerId) || maxCatchUpMinutes < 1)
            return {{QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("trigger_invalid")}};
        if (enabled && !authorizedSource(sourceSpec, QStringLiteral("local-schedule"),
                                         QStringLiteral("local"), triggerId))
            return {{QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("schedule_source_not_authorized")}};
        triggerIds.insert(triggerId);
        QJsonObject normalizedTrigger{{QStringLiteral("triggerId"), triggerId},
                                      {QStringLiteral("type"), type},
                                      {QStringLiteral("enabled"), enabled},
                                      {QStringLiteral("maxCatchUpMinutes"), maxCatchUpMinutes}};
        if (dailyValid)
            normalizedTrigger.insert(QStringLiteral("time"), timeText);
        else
            normalizedTrigger.insert(QStringLiteral("expression"), expression);
        triggers.append(normalizedTrigger);
    }

    int maxEventAgeDays = kDefaultMaxEventAgeDays;
    if (input.contains(QStringLiteral("maxEventAgeDays"))) {
        const QJsonValue ageValue = QJsonValue::fromVariant(
            input.value(QStringLiteral("maxEventAgeDays")));
        if (!ageValue.isDouble() || !std::isfinite(ageValue.toDouble())
            || ageValue.toDouble() < 1 || ageValue.toDouble() > 3650
            || std::floor(ageValue.toDouble()) != ageValue.toDouble())
            return {{QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("event_age_policy_invalid")}};
        maxEventAgeDays = static_cast<int>(ageValue.toDouble());
    }

    const QVariantMap rawBudgets = input.value(QStringLiteral("budgets")).toMap();
    const int wallSeconds = qBound(1, rawBudgets.value(QStringLiteral("wallSeconds"), 300).toInt(), 86400);
    const int tokenBudget = qBound(0, rawBudgets.value(QStringLiteral("tokens"), 0).toInt(), 1000000);
    const int toolBudget = qBound(0, rawBudgets.value(QStringLiteral("tools"), 0).toInt(), 1000);
    const int storageMb = qBound(0, rawBudgets.value(QStringLiteral("storageMb"), 0).toInt(), 4096);
    const QVariant rawTotalTokens = rawBudgets.value(QStringLiteral("totalTokens"), 65536);
    bool totalTokensOk = false;
    const double totalTokensNumber = rawTotalTokens.toDouble(&totalTokensOk);
    const int totalTokensType = rawTotalTokens.metaType().id();
    const bool numericTotalTokens = totalTokensType == QMetaType::Int
        || totalTokensType == QMetaType::UInt || totalTokensType == QMetaType::LongLong
        || totalTokensType == QMetaType::ULongLong || totalTokensType == QMetaType::Double
        || totalTokensType == QMetaType::Float;
    if (!numericTotalTokens || !totalTokensOk || !std::isfinite(totalTokensNumber)
        || std::floor(totalTokensNumber) != totalTokensNumber
        || totalTokensNumber < 1024 || totalTokensNumber > 1000000)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("invalid_total_token_budget")}};
    const int totalTokenBudget = static_cast<int>(totalTokensNumber);
    const QVariant rawMemoryTokens = rawBudgets.value(QStringLiteral("memoryTokens"), 0);
    bool memoryTokensOk = false;
    const double memoryTokensNumber = rawMemoryTokens.toDouble(&memoryTokensOk);
    const int memoryTokensType = rawMemoryTokens.metaType().id();
    const bool numericMemoryTokens = memoryTokensType == QMetaType::Int
        || memoryTokensType == QMetaType::UInt || memoryTokensType == QMetaType::LongLong
        || memoryTokensType == QMetaType::ULongLong || memoryTokensType == QMetaType::Double
        || memoryTokensType == QMetaType::Float;
    if (!numericMemoryTokens || !memoryTokensOk || !std::isfinite(memoryTokensNumber)
        || std::floor(memoryTokensNumber) != memoryTokensNumber
        || memoryTokensNumber < 0 || memoryTokensNumber > 4096)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("invalid_memory_token_budget")}};
    const int memoryTokenBudget = static_cast<int>(memoryTokensNumber);
    const int retentionDays = qBound(1, input.value(QStringLiteral("retentionDays"),
                                                     kDefaultRetentionDays).toInt(), 3650);
    if (input.contains(QStringLiteral("deliveryChannels"))
        && input.value(QStringLiteral("deliveryChannels")).metaType().id() != QMetaType::QVariantMap)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("delivery_channels_invalid")}};
    if (input.contains(QStringLiteral("responsePreferences"))
        && input.value(QStringLiteral("responsePreferences")).metaType().id() != QMetaType::QVariantMap)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("response_preferences_invalid")}};
    QJsonObject responsePreferences;
    if (!normalizedResponsePreferences(
            input.value(QStringLiteral("responsePreferences")).toMap(), &responsePreferences))
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("response_preferences_invalid")}};
    if (input.contains(QStringLiteral("contextGraph"))
        && input.value(QStringLiteral("contextGraph")).metaType().id() != QMetaType::QVariantMap)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("context_graph_invalid")}};
    QJsonObject contextGraph;
    if (!normalizedContextGraph(input.value(QStringLiteral("contextGraph")).toMap(), &contextGraph))
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("context_graph_invalid")}};
    const QVariantMap rawDeliveryChannels = input.value(QStringLiteral("deliveryChannels")).toMap();
    static const QSet<QString> allowedDeliveryChannels{
        QStringLiteral("inApp"), QStringLiteral("push"), QStringLiteral("voice")};
    for (auto it = rawDeliveryChannels.cbegin(); it != rawDeliveryChannels.cend(); ++it) {
        if (!allowedDeliveryChannels.contains(it.key())
            || it.value().metaType().id() != QMetaType::Bool)
            return {{QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("delivery_channels_invalid")}};
    }
    const QJsonObject deliveryChannels{
        {QStringLiteral("inApp"), rawDeliveryChannels.value(QStringLiteral("inApp"), true).toBool()},
        {QStringLiteral("push"), rawDeliveryChannels.value(QStringLiteral("push"), false).toBool()},
        {QStringLiteral("voice"), rawDeliveryChannels.value(QStringLiteral("voice"), false).toBool()}};
    const QString preferred = input.value(QStringLiteral("computePolicy")).toMap()
                                  .value(QStringLiteral("preferred"), QStringLiteral("auto")).toString();
    static const QStringList placements{QStringLiteral("auto"), QStringLiteral("cpu"),
        QStringLiteral("gpu0"), QStringLiteral("gpu1"), QStringLiteral("split")};
    if (!placements.contains(preferred))
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("invalid_compute_policy")}};

    const QString id = newId(QStringLiteral("resp-"));
    const QString created = utcNow();
    const QString expiresAtUtc = input.value(QStringLiteral("expiresAtUtc")).toString().trimmed();
    if (!expiresAtUtc.isEmpty() && parseUtcMs(expiresAtUtc) <= QDateTime::currentMSecsSinceEpoch())
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("invalid_or_expired_responsibility_expiry")}};
    const QJsonObject spec{
        {QStringLiteral("id"), id},
        {QStringLiteral("title"), title},
        {QStringLiteral("objective"), objective},
        {QStringLiteral("successCriteria"), input.value(QStringLiteral("successCriteria")).toString().trimmed().left(2048)},
        {QStringLiteral("state"), QStringLiteral("active")},
        {QStringLiteral("mode"), mode},
        {QStringLiteral("timeZone"), QString::fromUtf8(zone.id())},
        {QStringLiteral("sources"), sources},
        {QStringLiteral("triggers"), triggers},
        {QStringLiteral("permissions"), QJsonObject::fromVariantMap(input.value(QStringLiteral("permissions")).toMap())},
        {QStringLiteral("budgets"), QJsonObject{{QStringLiteral("wallSeconds"), wallSeconds},
                                                  {QStringLiteral("tokens"), tokenBudget},
                                                  {QStringLiteral("totalTokens"), totalTokenBudget},
                                                  {QStringLiteral("tools"), toolBudget},
                                                  {QStringLiteral("storageMb"), storageMb},
                                                  {QStringLiteral("memoryTokens"), memoryTokenBudget}}},
        {QStringLiteral("computePolicy"), QJsonObject{{QStringLiteral("preferred"), preferred}}},
        {QStringLiteral("deliveryChannels"), deliveryChannels},
        {QStringLiteral("responsePreferences"), responsePreferences},
        {QStringLiteral("contextGraph"), contextGraph},
        {QStringLiteral("planStages"), QJsonArray{}},
        {QStringLiteral("retentionDays"), retentionDays},
        {QStringLiteral("maxEventAgeDays"), maxEventAgeDays},
        {QStringLiteral("quietHours"), QJsonObject::fromVariantMap(input.value(QStringLiteral("quietHours")).toMap())},
        {QStringLiteral("progress"), input.value(QStringLiteral("progress")).toString().trimmed().left(2048)},
        {QStringLiteral("nextAction"), input.value(QStringLiteral("nextAction")).toString().trimmed().left(1024)},
        {QStringLiteral("expiresAtUtc"), input.value(QStringLiteral("expiresAtUtc")).toString().trimmed()},
        {QStringLiteral("createdAtUtc"), created},
        {QStringLiteral("updatedAtUtc"), created},
        {QStringLiteral("version"), 1}};

    if (!m_db.transaction()) return {{QStringLiteral("ok"), false},
                                     {QStringLiteral("error"), m_db.lastError().text()}};
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("INSERT INTO responsibilities(id,spec_json,state,mode,version,created_at_ms,updated_at_ms) "
                                  "VALUES(:id,:spec,'active',:mode,1,:created,:updated)"));
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    query.bindValue(QStringLiteral(":id"), id);
    query.bindValue(QStringLiteral(":spec"), jsonText(spec));
    query.bindValue(QStringLiteral(":mode"), mode);
    query.bindValue(QStringLiteral(":created"), now);
    query.bindValue(QStringLiteral(":updated"), now);
    if (!query.exec() || !m_db.commit()) {
        const QString error = query.lastError().isValid() ? sqlError(query) : m_db.lastError().text();
        m_db.rollback();
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}};
    }
    emit changed();
    return {{QStringLiteral("ok"), true}, {QStringLiteral("id"), id},
            {QStringLiteral("responsibility"), spec.toVariantMap()}};
}

bool ProactiveCoordinator::setResponsibilityMode(const QString &id, const QString &mode)
{
    if (!m_ready || !validMode(mode)) return false;
    const QJsonObject current = responsibilityJson(id);
    if (current.isEmpty() || current.value(QStringLiteral("state")).toString() == QLatin1String("revoked"))
        return false;
    if (!m_db.transaction()) return false;
    if (!updateResponsibilityJson(id, current, current.value(QStringLiteral("state")).toString(), mode)) {
        m_db.rollback();
        return false;
    }
    if (mode == QLatin1String("off")) {
        QSqlQuery cancel(m_db);
        cancel.prepare(QStringLiteral("UPDATE jobs SET state='cancelled',detail='responsibility_mode_off',updated_at_ms=:now "
                                       "WHERE responsibility_id=:id AND state IN ('queued','proposed','deferred','awaiting_approval')"));
        cancel.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
        cancel.bindValue(QStringLiteral(":id"), id);
        if (!cancel.exec()) { m_db.rollback(); return false; }
        QSqlQuery uncertain(m_db);
        uncertain.prepare(QStringLiteral("UPDATE jobs SET state='uncertain',detail='mode_disabled_while_running',"
                                         "lease_owner='',lease_token='',lease_expires_at_ms=0,updated_at_ms=:now "
                                         "WHERE responsibility_id=:id AND state='running'"));
        uncertain.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
        uncertain.bindValue(QStringLiteral(":id"), id);
        if (!uncertain.exec()) { m_db.rollback(); return false; }
        QSqlQuery revoke(m_db);
        revoke.prepare(QStringLiteral("UPDATE approvals SET state='revoked',updated_at_ms=:now "
                                      "WHERE responsibility_id=:id AND state IN ('pending','approved')"));
        revoke.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
        revoke.bindValue(QStringLiteral(":id"), id);
        if (!revoke.exec()) { m_db.rollback(); return false; }
    } else if (mode != QLatin1String("bounded")) {
        const QString nextState = mode == QLatin1String("propose")
            ? QStringLiteral("proposed") : QStringLiteral("observed");
        QSqlQuery demote(m_db);
        demote.prepare(QStringLiteral("UPDATE jobs SET state=:state,detail='mode_changed_without_dispatch',"
                                       "updated_at_ms=:now WHERE responsibility_id=:id AND state='queued'"));
        demote.bindValue(QStringLiteral(":state"), nextState);
        demote.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
        demote.bindValue(QStringLiteral(":id"), id);
        if (!demote.exec()) { m_db.rollback(); return false; }
        QSqlQuery running(m_db);
        running.prepare(QStringLiteral("UPDATE jobs SET state='uncertain',detail='mode_changed_while_running',"
                                        "lease_owner='',lease_token='',lease_expires_at_ms=0,updated_at_ms=:now "
                                        "WHERE responsibility_id=:id AND state='running'"));
        running.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
        running.bindValue(QStringLiteral(":id"), id);
        if (!running.exec()) { m_db.rollback(); return false; }
    }
    if (!m_db.commit()) { m_db.rollback(); return false; }
    emit changed();
    return true;
}

bool ProactiveCoordinator::setResponsibilityPaused(const QString &id, bool paused)
{
    if (!m_ready) return false;
    const QJsonObject current = responsibilityJson(id);
    if (current.isEmpty()) return false;
    const QString state = current.value(QStringLiteral("state")).toString();
    if (state == QLatin1String("revoked")
        || (paused && state == QLatin1String("paused"))
        || (!paused && state == QLatin1String("active")))
        return false;
    if (!m_db.transaction()) return false;
    const QString next = paused ? QStringLiteral("paused") : QStringLiteral("active");
    if (!updateResponsibilityJson(id, current, next, current.value(QStringLiteral("mode")).toString())) {
        m_db.rollback();
        return false;
    }
    if (paused) {
        QSqlQuery q(m_db);
        q.prepare(QStringLiteral("UPDATE jobs SET state='deferred',updated_at_ms=:now "
                                 "WHERE responsibility_id=:id AND state='queued'"));
        q.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
        q.bindValue(QStringLiteral(":id"), id);
        if (!q.exec()) { m_db.rollback(); return false; }
        QSqlQuery uncertain(m_db);
        uncertain.prepare(QStringLiteral("UPDATE jobs SET state='uncertain',detail='paused_while_running',"
                                         "lease_owner='',lease_token='',lease_expires_at_ms=0,updated_at_ms=:now "
                                         "WHERE responsibility_id=:id AND state='running'"));
        uncertain.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
        uncertain.bindValue(QStringLiteral(":id"), id);
        if (!uncertain.exec()) { m_db.rollback(); return false; }
    } else if (current.value(QStringLiteral("mode")).toString() == QLatin1String("bounded")) {
        QSqlQuery q(m_db);
        q.prepare(QStringLiteral("UPDATE jobs SET state='queued',updated_at_ms=:now "
                                 "WHERE responsibility_id=:id AND state='deferred' AND not_before_ms=0 "
                                 "AND action_class IN ('read_only','local_analysis')"));
        q.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
        q.bindValue(QStringLiteral(":id"), id);
        if (!q.exec()) { m_db.rollback(); return false; }
    }
    if (!m_db.commit()) { m_db.rollback(); return false; }
    emit changed();
    return true;
}

bool ProactiveCoordinator::setResponsibilityDeliveryChannels(const QString &id,
                                                               const QVariantMap &channels)
{
    if (!m_ready || id.trimmed().isEmpty()) return false;
    static const QSet<QString> allowed{
        QStringLiteral("inApp"), QStringLiteral("push"), QStringLiteral("voice")};
    for (auto it = channels.cbegin(); it != channels.cend(); ++it) {
        if (!allowed.contains(it.key()) || it.value().metaType().id() != QMetaType::Bool)
            return false;
    }
    const QJsonObject current = responsibilityJson(id);
    if (current.isEmpty() || current.value(QStringLiteral("state")).toString() == QLatin1String("revoked"))
        return false;
    QJsonObject normalized = current.value(QStringLiteral("deliveryChannels")).toObject();
    if (!normalized.contains(QStringLiteral("inApp"))) normalized.insert(QStringLiteral("inApp"), true);
    if (!normalized.contains(QStringLiteral("push"))) normalized.insert(QStringLiteral("push"), false);
    if (!normalized.contains(QStringLiteral("voice"))) normalized.insert(QStringLiteral("voice"), false);
    for (auto it = channels.cbegin(); it != channels.cend(); ++it)
        normalized.insert(it.key(), it.value().toBool());
    if (current.value(QStringLiteral("deliveryChannels")).toObject() == normalized) return true;
    if (!m_db.transaction()) return false;
    QJsonObject updated = current;
    updated.insert(QStringLiteral("deliveryChannels"), normalized);
    if (!updateResponsibilityJson(id, updated, current.value(QStringLiteral("state")).toString(),
                                  current.value(QStringLiteral("mode")).toString())
        || !m_db.commit()) {
        m_db.rollback();
        return false;
    }
    emit changed();
    return true;
}

bool ProactiveCoordinator::deferPendingJob(const QString &jobId, int delaySeconds)
{
    if (!m_ready || jobId.trimmed().isEmpty()) return false;
    const qint64 delayMs = qBound<qint64>(5LL * 60 * 1000,
                                         qint64(delaySeconds) * 1000,
                                         30LL * 24 * 60 * 60 * 1000);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("UPDATE jobs SET state='deferred',not_before_ms=:until,updated_at_ms=:now "
                                  "WHERE id=:id AND state IN ('queued','proposed','deferred','awaiting_approval') "
                                  "AND EXISTS (SELECT 1 FROM responsibilities r WHERE r.id=jobs.responsibility_id "
                                  "AND r.state IN ('active','paused'))"));
    query.bindValue(QStringLiteral(":until"), now + delayMs);
    query.bindValue(QStringLiteral(":now"), now);
    query.bindValue(QStringLiteral(":id"), jobId.trimmed());
    const bool ok = query.exec() && query.numRowsAffected() == 1;
    if (ok) emit changed();
    return ok;
}

bool ProactiveCoordinator::cancelPendingJob(const QString &jobId)
{
    if (!m_ready || jobId.trimmed().isEmpty()) return false;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("UPDATE jobs SET state='cancelled',not_before_ms=0,"
                                  "detail='cancelled_by_user',updated_at_ms=:now "
                                  "WHERE id=:id AND state IN ('queued','proposed','deferred','awaiting_approval')"));
    query.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
    query.bindValue(QStringLiteral(":id"), jobId.trimmed());
    const bool ok = query.exec() && query.numRowsAffected() == 1;
    if (ok) emit changed();
    return ok;
}

bool ProactiveCoordinator::retryQuarantinedJob(const QString &rawJobId)
{
    const QString jobId = rawJobId.trimmed();
    if (!m_ready || !m_globalEnabled || m_privacySuppressed || jobId.isEmpty()) return false;
    if (!m_db.transaction()) return false;

    QSqlQuery global(m_db);
    if (!global.exec(QStringLiteral(
            "SELECT enabled,privacy_suppressed FROM coordinator_state WHERE id=1"))
        || !global.next() || !global.value(0).toBool() || global.value(1).toBool()) {
        m_db.rollback();
        return false;
    }
    global.finish();

    QSqlQuery current(m_db);
    current.prepare(QStringLiteral(
        "SELECT j.state,j.action_class,e.event_json,r.spec_json "
        "FROM jobs j JOIN events e ON e.id=j.event_id "
        "JOIN responsibilities r ON r.id=j.responsibility_id WHERE j.id=:id"));
    current.bindValue(QStringLiteral(":id"), jobId);
    if (!current.exec() || !current.next()) {
        m_db.rollback();
        return false;
    }
    const QString state = current.value(0).toString();
    const QString actionClass = current.value(1).toString();
    bool eventOk = false;
    const QJsonObject event = parseObject(current.value(2).toString(), &eventOk);
    bool responsibilityOk = false;
    const QJsonObject responsibility = parseObject(current.value(3).toString(), &responsibilityOk);
    current.finish();
    const QString responsibilityState = responsibility.value(QStringLiteral("state")).toString();
    if (state != QLatin1String("quarantined")
        || (actionClass != QLatin1String("read_only")
            && actionClass != QLatin1String("local_analysis"))
        || !eventOk || !responsibilityOk
        || responsibilityState != QLatin1String("active")
        || responsibility.value(QStringLiteral("mode")).toString() != QLatin1String("bounded")) {
        m_db.rollback();
        return false;
    }

    const QString sourceId = event.value(QStringLiteral("sourceId")).toString();
    const QString accountId = event.value(QStringLiteral("accountId")).toString();
    const QString resourceId = event.value(QStringLiteral("resourceId")).toString();
    const QDateTime occurredAt = QDateTime::fromString(
        event.value(QStringLiteral("occurredAtUtc")).toString(), Qt::ISODateWithMs);
    const int maxEventAgeDays = qBound(1,
        responsibility.value(QStringLiteral("maxEventAgeDays")).toInt(kDefaultMaxEventAgeDays),
        3650);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!authorizedSource(responsibility, sourceId, accountId, resourceId)
        || !occurredAt.isValid()
        || now - occurredAt.toMSecsSinceEpoch() > static_cast<qint64>(maxEventAgeDays) * kDayMs) {
        m_db.rollback();
        return false;
    }

    QSqlQuery update(m_db);
    update.prepare(QStringLiteral(
        "UPDATE jobs SET state='queued',attempt=0,detail='manual_retry_after_quarantine',"
        "not_before_ms=0,lease_owner='',lease_token='',lease_expires_at_ms=0,updated_at_ms=:now "
        "WHERE id=:id AND state='quarantined'"));
    update.bindValue(QStringLiteral(":now"), now);
    update.bindValue(QStringLiteral(":id"), jobId);
    if (!update.exec() || update.numRowsAffected() != 1 || !m_db.commit()) {
        m_db.rollback();
        return false;
    }
    emit changed();
    return true;
}

bool ProactiveCoordinator::updateProgress(const QString &id, const QString &progress,
                                           const QString &nextAction)
{
    if (!m_ready) return false;
    QJsonObject spec = responsibilityJson(id);
    if (spec.isEmpty() || spec.value(QStringLiteral("state")).toString() == QLatin1String("revoked"))
        return false;
    spec.insert(QStringLiteral("progress"), progress.trimmed().left(2048));
    spec.insert(QStringLiteral("nextAction"), nextAction.trimmed().left(1024));
    spec.insert(QStringLiteral("lastProgressAtUtc"), utcNow());
    if (!m_db.transaction()) return false;
    const bool ok = updateResponsibilityJson(id, spec, spec.value(QStringLiteral("state")).toString(),
                                             spec.value(QStringLiteral("mode")).toString())
        && m_db.commit();
    if (!ok) m_db.rollback();
    if (ok) emit changed();
    return ok;
}

bool ProactiveCoordinator::setResponsibilityPlanStages(const QString &id,
                                                        const QVariantList &stages,
                                                        int expectedVersion)
{
    static const QRegularExpression stageIdPattern(QStringLiteral("^[A-Za-z0-9_-]{1,64}$"));
    static const QSet<QString> allowedStates{
        QStringLiteral("pending"), QStringLiteral("in_progress"),
        QStringLiteral("completed"), QStringLiteral("blocked")};
    constexpr int maximumStages = 32;
    if (!m_ready || id.trimmed().isEmpty() || expectedVersion < 1
        || stages.size() > maximumStages)
        return false;

    QJsonArray normalizedStages;
    QSet<QString> stageIds;
    for (const QVariant &value : stages) {
        if (value.metaType().id() != QMetaType::QVariantMap) return false;
        const QVariantMap stage = value.toMap();
        if (stage.size() != 8 || !stage.contains(QStringLiteral("id"))
            || !stage.contains(QStringLiteral("title"))
            || !stage.contains(QStringLiteral("state"))
            || !stage.contains(QStringLiteral("preconditions"))
            || !stage.contains(QStringLiteral("verificationCriteria"))
            || !stage.contains(QStringLiteral("preconditionEvidence"))
            || !stage.contains(QStringLiteral("verificationEvidence"))
            || !stage.contains(QStringLiteral("checkpointNote"))
            || stage.value(QStringLiteral("id")).metaType().id() != QMetaType::QString
            || stage.value(QStringLiteral("title")).metaType().id() != QMetaType::QString
            || stage.value(QStringLiteral("state")).metaType().id() != QMetaType::QString
            || stage.value(QStringLiteral("preconditions")).metaType().id() != QMetaType::QString
            || stage.value(QStringLiteral("verificationCriteria")).metaType().id() != QMetaType::QString
            || stage.value(QStringLiteral("preconditionEvidence")).metaType().id() != QMetaType::QString
            || stage.value(QStringLiteral("verificationEvidence")).metaType().id() != QMetaType::QString
            || stage.value(QStringLiteral("checkpointNote")).metaType().id() != QMetaType::QString)
            return false;

        QString stageId = stage.value(QStringLiteral("id")).toString().trimmed();
        const QString title = stage.value(QStringLiteral("title")).toString().trimmed();
        const QString state = stage.value(QStringLiteral("state")).toString().trimmed();
        const QString preconditions = stage.value(QStringLiteral("preconditions")).toString().trimmed();
        const QString verificationCriteria = stage.value(QStringLiteral("verificationCriteria")).toString().trimmed();
        const QString preconditionEvidence = stage.value(QStringLiteral("preconditionEvidence")).toString().trimmed();
        const QString verificationEvidence = stage.value(QStringLiteral("verificationEvidence")).toString().trimmed();
        const QString checkpointNote = stage.value(QStringLiteral("checkpointNote")).toString().trimmed();
        if (stageId.isEmpty()) stageId = newId(QStringLiteral("stage-"));
        if (!stageIdPattern.match(stageId).hasMatch() || stageIds.contains(stageId)
            || title.isEmpty() || title.size() > 160 || !allowedStates.contains(state)
            || preconditions.size() > 1000 || verificationCriteria.size() > 1000
            || preconditionEvidence.size() > 2048 || verificationEvidence.size() > 2048
            || checkpointNote.size() > 2048)
            return false;
        stageIds.insert(stageId);
        normalizedStages.append(QJsonObject{
            {QStringLiteral("id"), stageId},
            {QStringLiteral("title"), title},
            {QStringLiteral("state"), state},
            {QStringLiteral("preconditions"), preconditions},
            {QStringLiteral("verificationCriteria"), verificationCriteria},
            {QStringLiteral("preconditionEvidence"), preconditionEvidence},
            {QStringLiteral("verificationEvidence"), verificationEvidence},
            {QStringLiteral("checkpointNote"), checkpointNote}});
    }

    if (!m_db.transaction()) return false;
    const QJsonObject current = responsibilityJson(id.trimmed());
    const int currentVersion = current.value(QStringLiteral("version")).toInt();
    if (current.isEmpty() || currentVersion != expectedVersion
        || current.value(QStringLiteral("state")).toString() == QLatin1String("revoked")) {
        m_db.rollback();
        return false;
    }

    const QJsonArray oldStages = current.value(QStringLiteral("planStages")).toArray();
    QSet<QString> retainedStageIds;
    const QString transitionTime = utcNow();
    for (int i = 0; i < normalizedStages.size(); ++i) {
        QJsonObject stage = normalizedStages.at(i).toObject();
        const QString stageId = stage.value(QStringLiteral("id")).toString();
        const QString state = stage.value(QStringLiteral("state")).toString();
        QJsonObject oldStage;
        for (const QJsonValue &oldValue : oldStages) {
            const QJsonObject candidate = oldValue.toObject();
            if (candidate.value(QStringLiteral("id")).toString() == stageId) {
                oldStage = candidate;
                break;
            }
        }
        const bool isNew = oldStage.isEmpty();
        const QString oldState = oldStage.value(QStringLiteral("state")).toString(QStringLiteral("pending"));
        const QString preconditions = stage.value(QStringLiteral("preconditions")).toString();
        const QString verificationCriteria = stage.value(QStringLiteral("verificationCriteria")).toString();
        const QString preconditionEvidence = stage.value(QStringLiteral("preconditionEvidence")).toString();
        const QString verificationEvidence = stage.value(QStringLiteral("verificationEvidence")).toString();
        const QString checkpointNote = stage.value(QStringLiteral("checkpointNote")).toString();

        if (state == QLatin1String("pending")) {
            const bool legacyCompletionWithoutGateEvidence = !isNew
                && oldState == QLatin1String("completed")
                && oldStage.value(QStringLiteral("verifiedAtUtc")).toString().isEmpty();
            if ((!isNew && oldState == QLatin1String("completed")
                 && !legacyCompletionWithoutGateEvidence)
                || !preconditionEvidence.isEmpty() || !verificationEvidence.isEmpty()
                || !checkpointNote.isEmpty()) {
                m_db.rollback();
                return false;
            }
            stage.insert(QStringLiteral("preconditionsReviewedAtUtc"), QString());
            stage.insert(QStringLiteral("verifiedAtUtc"), QString());
        } else if (state == QLatin1String("in_progress")) {
            const bool preconditionEvidenceChanged = isNew
                || oldStage.value(QStringLiteral("preconditionEvidence")).toString()
                    != preconditionEvidence;
            if ((isNew || (oldState != QLatin1String("pending")
                           && oldState != QLatin1String("in_progress")
                           && oldState != QLatin1String("blocked")))
                || preconditions.isEmpty() || preconditionEvidence.isEmpty()
                || !verificationEvidence.isEmpty()
                || (oldState == QLatin1String("in_progress")
                    && oldStage.value(QStringLiteral("preconditions")).toString() != preconditions
                    && !preconditionEvidenceChanged)
                || (oldState == QLatin1String("blocked") && !preconditionEvidenceChanged)) {
                m_db.rollback();
                return false;
            }
            const bool reviewChanged = isNew
                || oldState != QLatin1String("in_progress")
                || oldStage.value(QStringLiteral("preconditions")).toString() != preconditions
                || oldStage.value(QStringLiteral("preconditionEvidence")).toString() != preconditionEvidence;
            stage.insert(QStringLiteral("preconditionsReviewedAtUtc"), reviewChanged
                         ? transitionTime
                         : oldStage.value(QStringLiteral("preconditionsReviewedAtUtc")).toString());
            stage.insert(QStringLiteral("verifiedAtUtc"), QString());
        } else if (state == QLatin1String("blocked")) {
            const bool preconditionEvidenceChanged = oldStage.value(
                QStringLiteral("preconditionEvidence")).toString() != preconditionEvidence;
            if ((isNew || (oldState != QLatin1String("pending")
                           && oldState != QLatin1String("in_progress")
                           && oldState != QLatin1String("blocked")))
                || preconditions.isEmpty() || preconditionEvidence.isEmpty()
                || !verificationEvidence.isEmpty()
                || (oldState == QLatin1String("in_progress") && !preconditionEvidenceChanged)
                || (oldState == QLatin1String("blocked")
                    && oldStage.value(QStringLiteral("preconditions")).toString() != preconditions
                    && !preconditionEvidenceChanged)) {
                m_db.rollback();
                return false;
            }
            const bool reviewChanged = oldState != QLatin1String("blocked")
                || oldStage.value(QStringLiteral("preconditions")).toString() != preconditions
                || oldStage.value(QStringLiteral("preconditionEvidence")).toString() != preconditionEvidence;
            stage.insert(QStringLiteral("preconditionsReviewedAtUtc"), reviewChanged
                         ? transitionTime
                         : oldStage.value(QStringLiteral("preconditionsReviewedAtUtc")).toString());
            stage.insert(QStringLiteral("verifiedAtUtc"), QString());
        } else { // completed
            if (isNew || (oldState != QLatin1String("in_progress")
                          && oldState != QLatin1String("completed"))
                || preconditions.isEmpty() || preconditionEvidence.isEmpty()
                || verificationCriteria.isEmpty() || verificationEvidence.isEmpty()
                || oldStage.value(QStringLiteral("preconditionsReviewedAtUtc")).toString().isEmpty()) {
                m_db.rollback();
                return false;
            }
            const bool verificationChanged = oldState != QLatin1String("completed")
                || oldStage.value(QStringLiteral("verificationCriteria")).toString() != verificationCriteria
                || oldStage.value(QStringLiteral("verificationEvidence")).toString() != verificationEvidence;
            if (oldState == QLatin1String("completed")
                && (oldStage.value(QStringLiteral("title")).toString()
                        != stage.value(QStringLiteral("title")).toString()
                    || oldStage.value(QStringLiteral("preconditions")).toString() != preconditions)) {
                m_db.rollback();
                return false;
            }
            if (oldState == QLatin1String("completed")
                && oldStage.value(QStringLiteral("verificationCriteria")).toString()
                    != verificationCriteria
                && oldStage.value(QStringLiteral("verificationEvidence")).toString()
                    == verificationEvidence) {
                m_db.rollback();
                return false;
            }
            stage.insert(QStringLiteral("preconditionsReviewedAtUtc"),
                         oldStage.value(QStringLiteral("preconditionsReviewedAtUtc")).toString());
            stage.insert(QStringLiteral("verifiedAtUtc"), verificationChanged
                         ? transitionTime : oldStage.value(QStringLiteral("verifiedAtUtc")).toString());
        }
        const bool checkpointChanged = isNew
            || oldStage.value(QStringLiteral("checkpointNote")).toString() != checkpointNote;
        stage.insert(QStringLiteral("checkpointAtUtc"), checkpointNote.isEmpty()
                     ? QString()
                     : (checkpointChanged ? transitionTime
                                          : oldStage.value(QStringLiteral("checkpointAtUtc")).toString()));
        retainedStageIds.insert(stageId);
        normalizedStages.replace(i, stage);
    }
    for (const QJsonValue &oldValue : oldStages) {
        const QJsonObject oldStage = oldValue.toObject();
        if (!retainedStageIds.contains(oldStage.value(QStringLiteral("id")).toString())
            && oldStage.value(QStringLiteral("state")).toString() != QLatin1String("pending")) {
            m_db.rollback();
            return false;
        }
    }
    if (current.contains(QStringLiteral("planStages"))
        && current.value(QStringLiteral("planStages")).toArray() == normalizedStages) {
        const bool committed = m_db.commit();
        if (!committed) m_db.rollback();
        return committed;
    }

    QJsonObject updated = current;
    updated.insert(QStringLiteral("planStages"), normalizedStages);
    updated.insert(QStringLiteral("updatedAtUtc"), utcNow());
    updated.insert(QStringLiteral("version"), currentVersion + 1);
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE responsibilities SET spec_json=:spec,state=:state,mode=:mode,version=:version,"
        "updated_at_ms=:updated WHERE id=:id AND version=:expected"));
    query.bindValue(QStringLiteral(":spec"), jsonText(updated));
    query.bindValue(QStringLiteral(":state"), current.value(QStringLiteral("state")).toString());
    query.bindValue(QStringLiteral(":mode"), current.value(QStringLiteral("mode")).toString());
    query.bindValue(QStringLiteral(":version"), currentVersion + 1);
    query.bindValue(QStringLiteral(":updated"), QDateTime::currentMSecsSinceEpoch());
    query.bindValue(QStringLiteral(":id"), id.trimmed());
    query.bindValue(QStringLiteral(":expected"), expectedVersion);
    const bool ok = query.exec() && query.numRowsAffected() == 1 && m_db.commit();
    if (!ok) m_db.rollback();
    if (ok) emit changed();
    return ok;
}

bool ProactiveCoordinator::setResponsibilityResponsePreferences(
    const QString &id, const QVariantMap &preferences, int expectedVersion)
{
    if (!m_ready || id.trimmed().isEmpty() || expectedVersion < 1
        || preferences.size() != 3)
        return false;
    QJsonObject normalized;
    if (!normalizedResponsePreferences(preferences, &normalized)) return false;

    if (!m_db.transaction()) return false;
    const QJsonObject current = responsibilityJson(id);
    const int currentVersion = current.value(QStringLiteral("version")).toInt();
    if (current.isEmpty() || currentVersion != expectedVersion
        || current.value(QStringLiteral("state")).toString() == QLatin1String("revoked")) {
        m_db.rollback();
        return false;
    }
    if (current.value(QStringLiteral("responsePreferences")).toObject() == normalized) {
        const bool committed = m_db.commit();
        if (!committed) m_db.rollback();
        return committed;
    }

    QJsonObject updated = current;
    updated.insert(QStringLiteral("responsePreferences"), normalized);
    updated.insert(QStringLiteral("updatedAtUtc"), utcNow());
    updated.insert(QStringLiteral("version"), currentVersion + 1);
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE responsibilities SET spec_json=:spec,state=:state,mode=:mode,version=:version,"
        "updated_at_ms=:updated WHERE id=:id AND version=:expected"));
    query.bindValue(QStringLiteral(":spec"), jsonText(updated));
    query.bindValue(QStringLiteral(":state"), current.value(QStringLiteral("state")).toString());
    query.bindValue(QStringLiteral(":mode"), current.value(QStringLiteral("mode")).toString());
    query.bindValue(QStringLiteral(":version"), currentVersion + 1);
    query.bindValue(QStringLiteral(":updated"), QDateTime::currentMSecsSinceEpoch());
    query.bindValue(QStringLiteral(":id"), id.trimmed());
    query.bindValue(QStringLiteral(":expected"), expectedVersion);
    const bool ok = query.exec() && query.numRowsAffected() == 1 && m_db.commit();
    if (!ok) m_db.rollback();
    if (ok) emit changed();
    return ok;
}

bool ProactiveCoordinator::setResponsibilityContextGraph(
    const QString &rawId, const QVariantMap &graph, int expectedVersion)
{
    const QString id = rawId.trimmed();
    if (!m_ready || id.isEmpty() || expectedVersion < 1) return false;
    QJsonObject normalized;
    if (!normalizedContextGraph(graph, &normalized)) return false;
    QJsonObject current = responsibilityJson(id);
    if (current.isEmpty()
        || current.value(QStringLiteral("version")).toInt() != expectedVersion
        || current.value(QStringLiteral("state")).toString() == QLatin1String("revoked"))
        return false;

    const QString state = current.value(QStringLiteral("state")).toString();
    const QString mode = current.value(QStringLiteral("mode")).toString();
    current.insert(QStringLiteral("contextGraph"), normalized);
    current.insert(QStringLiteral("version"), expectedVersion + 1);
    current.insert(QStringLiteral("updatedAtUtc"), utcNow());
    if (!m_db.transaction()) return false;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE responsibilities SET spec_json=:spec,version=:next,updated_at_ms=:updated "
        "WHERE id=:id AND version=:expected AND state=:state AND mode=:mode"));
    query.bindValue(QStringLiteral(":spec"), jsonText(current));
    query.bindValue(QStringLiteral(":next"), expectedVersion + 1);
    query.bindValue(QStringLiteral(":updated"), QDateTime::currentMSecsSinceEpoch());
    query.bindValue(QStringLiteral(":id"), id);
    query.bindValue(QStringLiteral(":expected"), expectedVersion);
    query.bindValue(QStringLiteral(":state"), state);
    query.bindValue(QStringLiteral(":mode"), mode);
    const bool updated = query.exec() && query.numRowsAffected() == 1;
    if (!updated || !m_db.commit()) {
        m_db.rollback();
        return false;
    }
    emit changed();
    return true;
}

bool ProactiveCoordinator::revokeResponsibility(const QString &id, const QString &reason)
{
    if (!m_ready) return false;
    const QJsonObject current = responsibilityJson(id);
    if (current.isEmpty() || current.value(QStringLiteral("state")).toString() == QLatin1String("revoked"))
        return false;
    if (!m_db.transaction()) return false;
    if (!updateResponsibilityJson(id, current, QStringLiteral("revoked"), QStringLiteral("off"))) {
        m_db.rollback();
        return false;
    }
    QSqlQuery cancel(m_db);
    cancel.prepare(QStringLiteral("UPDATE jobs SET state='cancelled',detail=:reason,updated_at_ms=:now "
                                   "WHERE responsibility_id=:id AND state IN ('queued','proposed','deferred','awaiting_approval')"));
    cancel.bindValue(QStringLiteral(":reason"), reason.trimmed().left(512));
    cancel.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
    cancel.bindValue(QStringLiteral(":id"), id);
    if (!cancel.exec()) { m_db.rollback(); return false; }
    QSqlQuery uncertain(m_db);
    uncertain.prepare(QStringLiteral("UPDATE jobs SET state='uncertain',detail='revoked_while_running',"
                                     "lease_owner='',lease_token='',lease_expires_at_ms=0,updated_at_ms=:now "
                                     "WHERE responsibility_id=:id AND state='running'"));
    uncertain.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
    uncertain.bindValue(QStringLiteral(":id"), id);
    if (!uncertain.exec()) { m_db.rollback(); return false; }
    QSqlQuery approvals(m_db);
    approvals.prepare(QStringLiteral("UPDATE approvals SET state='revoked',updated_at_ms=:now "
                                      "WHERE responsibility_id=:id AND state IN ('pending','approved')"));
    approvals.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
    approvals.bindValue(QStringLiteral(":id"), id);
    if (!approvals.exec() || !m_db.commit()) { m_db.rollback(); return false; }
    emit changed();
    return true;
}

bool ProactiveCoordinator::revokeSourceGrant(const QString &responsibilityId,
                                              const QString &sourceId,
                                              const QString &accountId,
                                              const QString &resourceId)
{
    if (!m_ready || responsibilityId.isEmpty() || sourceId.isEmpty()) return false;
    QJsonObject spec = responsibilityJson(responsibilityId);
    if (spec.isEmpty() || spec.value(QStringLiteral("state")).toString() != QLatin1String("active")
        || !authorizedSource(spec, sourceId, accountId, resourceId))
        return false;
    QJsonArray sources = spec.value(QStringLiteral("sources")).toArray();
    bool revoked = false;
    for (int i = 0; i < sources.size(); ++i) {
        QJsonObject source = sources.at(i).toObject();
        if (source.value(QStringLiteral("sourceId")).toString() != sourceId
            || source.value(QStringLiteral("accountId")).toString() != accountId
            || source.value(QStringLiteral("resourceId")).toString() != resourceId
            || !source.value(QStringLiteral("enabled")).toBool()
            || !source.value(QStringLiteral("authorized")).toBool())
            continue;
        source.insert(QStringLiteral("enabled"), false);
        source.insert(QStringLiteral("authorized"), false);
        source.insert(QStringLiteral("revokedAtUtc"), utcNow());
        sources.replace(i, source);
        revoked = true;
        break;
    }
    if (!revoked || !m_db.transaction()) return false;
    spec.insert(QStringLiteral("sources"), sources);
    const QString state = spec.value(QStringLiteral("state")).toString();
    const QString mode = spec.value(QStringLiteral("mode")).toString();
    if (!updateResponsibilityJson(responsibilityId, spec, state, mode)) {
        m_db.rollback();
        return false;
    }
    QSqlQuery jobs(m_db);
    jobs.prepare(QStringLiteral("UPDATE jobs SET state=CASE WHEN state='running' THEN 'uncertain' "
                                  "ELSE 'cancelled' END, "
                                  "detail=CASE WHEN state='running' THEN 'source_grant_revoked_while_running' "
                                  "ELSE 'source_grant_revoked' END, lease_owner='',lease_token='',"
                                  "lease_expires_at_ms=0,updated_at_ms=:now WHERE responsibility_id=:responsibility "
                                  "AND state IN ('queued','proposed','deferred','awaiting_approval','running') "
                                  "AND event_id IN (SELECT id FROM events WHERE source_id=:source "
                                  "AND account_id=:account AND resource_id=:resource)"));
    jobs.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
    jobs.bindValue(QStringLiteral(":responsibility"), responsibilityId);
    jobs.bindValue(QStringLiteral(":source"), sourceId);
    jobs.bindValue(QStringLiteral(":account"), accountId);
    jobs.bindValue(QStringLiteral(":resource"), resourceId);
    if (!jobs.exec() || !m_db.commit()) {
        m_db.rollback();
        return false;
    }
    emit changed();
    return true;
}

bool ProactiveCoordinator::setGloballyEnabled(bool enabled)
{
    if (!m_ready || m_globalEnabled == enabled) return false;
    if (!m_db.transaction()) return false;
    QSqlQuery state(m_db);
    state.prepare(QStringLiteral("UPDATE coordinator_state SET enabled=:enabled WHERE id=1"));
    state.bindValue(QStringLiteral(":enabled"), enabled ? 1 : 0);
    if (!state.exec() || state.numRowsAffected() != 1) { m_db.rollback(); return false; }
    if (!enabled) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        QSqlQuery cancel(m_db);
        cancel.prepare(QStringLiteral("UPDATE jobs SET state='cancelled',detail='global_agent_disabled',updated_at_ms=:now "
                                       "WHERE state IN ('queued','proposed','deferred','awaiting_approval')"));
        cancel.bindValue(QStringLiteral(":now"), now);
        if (!cancel.exec()) { m_db.rollback(); return false; }
        QSqlQuery uncertain(m_db);
        uncertain.prepare(QStringLiteral("UPDATE jobs SET state='uncertain',detail='global_agent_disabled_while_running',"
                                         "lease_owner='',lease_token='',lease_expires_at_ms=0,updated_at_ms=:now "
                                         "WHERE state='running'"));
        uncertain.bindValue(QStringLiteral(":now"), now);
        if (!uncertain.exec()) { m_db.rollback(); return false; }
        QSqlQuery revoke(m_db);
        revoke.prepare(QStringLiteral("UPDATE approvals SET state='revoked',updated_at_ms=:now "
                                      "WHERE state IN ('pending','approved')"));
        revoke.bindValue(QStringLiteral(":now"), now);
        if (!revoke.exec()) { m_db.rollback(); return false; }
    }
    if (!m_db.commit()) { m_db.rollback(); return false; }
    m_globalEnabled = enabled;
    emit changed();
    return true;
}

void ProactiveCoordinator::setPrivacySuppressed(bool suppressed)
{
    if (m_privacySuppressed == suppressed) return;
    m_privacySuppressed = suppressed;
    if (m_ready) {
        if (!m_db.transaction()) {
            if (!suppressed) m_privacySuppressed = true;
            emit changed();
            return;
        }
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        QSqlQuery state(m_db);
        state.prepare(QStringLiteral("UPDATE coordinator_state SET privacy_suppressed=:value WHERE id=1"));
        state.bindValue(QStringLiteral(":value"), suppressed ? 1 : 0);
        bool ok = state.exec() && state.numRowsAffected() == 1;
        if (ok && suppressed) {
            QSqlQuery cancel(m_db);
            cancel.prepare(QStringLiteral("UPDATE jobs SET state='cancelled',detail='privacy_mode_enabled',updated_at_ms=:now "
                                           "WHERE state IN ('queued','proposed','deferred','awaiting_approval')"));
            cancel.bindValue(QStringLiteral(":now"), now);
            ok = cancel.exec();
            QSqlQuery uncertain(m_db);
            uncertain.prepare(QStringLiteral("UPDATE jobs SET state='uncertain',detail='privacy_mode_while_running',"
                                             "lease_owner='',lease_token='',lease_expires_at_ms=0,updated_at_ms=:now "
                                             "WHERE state='running'"));
            uncertain.bindValue(QStringLiteral(":now"), now);
            ok = ok && uncertain.exec();
            QSqlQuery revoke(m_db);
            revoke.prepare(QStringLiteral("UPDATE approvals SET state='revoked',updated_at_ms=:now "
                                          "WHERE state IN ('pending','approved')"));
            revoke.bindValue(QStringLiteral(":now"), now);
            ok = ok && revoke.exec();
        }
        if (!ok || !m_db.commit()) {
            m_db.rollback();
            if (!suppressed) m_privacySuppressed = true;
        }
    }
    emit changed();
}

QVariantMap ProactiveCoordinator::ingestEvent(const QVariantMap &input)
{
    if (!m_ready) return {{QStringLiteral("ok"), false},
                          {QStringLiteral("error"), m_storageError}};
    if (!m_globalEnabled || m_privacySuppressed)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), m_privacySuppressed ? QStringLiteral("privacy_mode")
                                                               : QStringLiteral("global_agent_disabled")}};
    const QString responsibilityId = input.value(QStringLiteral("responsibilityId")).toString().trimmed();
    const QString sourceId = input.value(QStringLiteral("sourceId")).toString().trimmed();
    QString accountId = input.value(QStringLiteral("accountId")).toString().trimmed();
    QString resourceId = input.value(QStringLiteral("resourceId")).toString().trimmed();
    if (accountId.isNull()) accountId = QStringLiteral("");
    if (resourceId.isNull()) resourceId = QStringLiteral("");
    const QString dedupeKey = input.value(QStringLiteral("dedupeKey")).toString().trimmed();
    const QString dedupeHash = sha256Hex(dedupeKey);
    QString sourceVersion = input.value(QStringLiteral("sourceVersion")).toString().trimmed().left(256);
    if (sourceVersion.isNull()) sourceVersion = QStringLiteral("");
    const QString actionClass = normalizedActionClass(input.value(QStringLiteral("actionClass"),
                                                 QStringLiteral("read_only")).toString());
    if (responsibilityId.isEmpty() || sourceId.isEmpty() || sourceId.size() > 128
        || dedupeKey.isEmpty() || dedupeKey.size() > 256 || actionClass == QLatin1String("unknown"))
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("event_invalid")}};
    QJsonObject evidence;
    if (!safeEvidence(QJsonObject::fromVariantMap(input.value(QStringLiteral("evidence")).toMap()), &evidence))
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("evidence_too_large")}};
    QString occurred = input.value(QStringLiteral("occurredAtUtc")).toString().trimmed();
    if (occurred.isEmpty()) occurred = utcNow();
    const QDateTime occurredAt = QDateTime::fromString(occurred, Qt::ISODateWithMs);
    if (!occurredAt.isValid())
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("invalid_event_time")}};
    occurred = occurredAt.toUTC().toString(Qt::ISODateWithMs);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    if (!m_db.transaction())
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), m_db.lastError().text()}};
    QSqlQuery global(m_db);
    if (!global.exec(QStringLiteral("SELECT enabled FROM coordinator_state WHERE id=1"))
        || !global.next() || !global.value(0).toBool() || m_privacySuppressed) {
        m_db.rollback();
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), m_privacySuppressed ? QStringLiteral("privacy_mode")
                                                               : QStringLiteral("global_agent_disabled")}};
    }
    const QJsonObject spec = responsibilityJson(responsibilityId);
    if (spec.isEmpty() || spec.value(QStringLiteral("state")).toString() == QLatin1String("revoked")
        || spec.value(QStringLiteral("mode")).toString() == QLatin1String("off")) {
        m_db.rollback();
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("responsibility_off")}};
    }
    if (!authorizedSource(spec, sourceId, accountId, resourceId)) {
        m_db.rollback();
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("source_not_authorized")}};
    }
    QSqlQuery duplicate(m_db);
    duplicate.prepare(QStringLiteral("SELECT id FROM events WHERE responsibility_id=:responsibility "
                                      "AND source_id=:source AND account_id=:account AND dedupe_key=:dedupe"));
    duplicate.bindValue(QStringLiteral(":responsibility"), responsibilityId);
    duplicate.bindValue(QStringLiteral(":source"), sourceId);
    duplicate.bindValue(QStringLiteral(":account"), accountId);
    duplicate.bindValue(QStringLiteral(":dedupe"), dedupeHash);
    if (!duplicate.exec()) { m_db.rollback(); return {{QStringLiteral("ok"), false},
                                                       {QStringLiteral("error"), sqlError(duplicate)}}; }
    if (duplicate.next()) {
        const QString existing = duplicate.value(0).toString();
        m_db.commit();
        return {{QStringLiteral("ok"), true}, {QStringLiteral("duplicate"), true},
                {QStringLiteral("eventId"), existing}};
    }

    const QString eventId = newId(QStringLiteral("event-"));
    const QString eventKind = input.value(QStringLiteral("kind")).toString().trimmed().left(64);
    const QString explicitDueAt = evidence.value(QStringLiteral("dueAt")).toString();
    const qint64 explicitDueAtMs = parseUtcMs(explicitDueAt);
    QString dateProvenance;
    if (sourceId == QLatin1String("google-tasks-default")
        && resourceId == QLatin1String("@default")
        && eventKind == QLatin1String("google.task_due")) {
        dateProvenance = QStringLiteral("Google Tasks · campo due");
    } else if (sourceId == QLatin1String("local-reminders")
               && accountId == QLatin1String("local") && resourceId.isEmpty()
               && eventKind == QLatin1String("local.reminder_due")) {
        dateProvenance = QStringLiteral("Recordatorio local · fecha ingresada");
    }
    if (!dateProvenance.isEmpty() && explicitDueAtMs >= 0) {
        evidence.insert(QStringLiteral("dateEvidenceState"),
                        QStringLiteral("explicit_source_date"));
        evidence.insert(QStringLiteral("dateProvenance"), dateProvenance);
    }
    const QJsonObject triage = triageEvent(sourceId, eventKind, evidence, now);
    QJsonObject eventJson{
        {QStringLiteral("id"), eventId}, {QStringLiteral("responsibilityId"), responsibilityId},
        {QStringLiteral("sourceId"), sourceId}, {QStringLiteral("accountId"), accountId},
        {QStringLiteral("resourceId"), resourceId}, {QStringLiteral("sourceVersion"), sourceVersion},
        {QStringLiteral("occurredAtUtc"), occurred}, {QStringLiteral("dedupeKey"), dedupeHash},
        {QStringLiteral("kind"), eventKind},
        {QStringLiteral("actionClass"), actionClass}, {QStringLiteral("evidence"), evidence},
        {QStringLiteral("triage"), triage}};
    const int storageMb = spec.value(QStringLiteral("budgets")).toObject()
                              .value(QStringLiteral("storageMb")).toInt(0);
    if (storageMb > 0) {
        static const QStringList usageQueries{
            QStringLiteral("SELECT COALESCE(SUM(LENGTH(CAST(event_json AS BLOB)) "
                           "+ LENGTH(CAST(source_version AS BLOB)) + LENGTH(CAST(dedupe_key AS BLOB))),0) "
                           "FROM events WHERE responsibility_id=:id"),
            QStringLiteral("SELECT COALESCE(SUM(LENGTH(CAST(action AS BLOB)) + LENGTH(CAST(reason AS BLOB)) "
                           "+ LENGTH(CAST(evidence_json AS BLOB))),0) FROM decisions WHERE responsibility_id=:id"),
            QStringLiteral("SELECT COALESCE(SUM(LENGTH(CAST(checkpoint_json AS BLOB)) "
                           "+ LENGTH(CAST(detail AS BLOB))),0) FROM jobs WHERE responsibility_id=:id"),
            QStringLiteral("SELECT COALESCE(SUM(LENGTH(CAST(payload_json AS BLOB)) "
                           "+ LENGTH(CAST(dedupe_key AS BLOB))),0) FROM deliveries WHERE responsibility_id=:id"),
            QStringLiteral("SELECT COALESCE(SUM(LENGTH(CAST(cursor AS BLOB)) + LENGTH(CAST(error AS BLOB))),0) "
                           "FROM source_cursors WHERE responsibility_id=:id"),
            QStringLiteral("SELECT COALESCE(SUM(LENGTH(CAST(action AS BLOB)) + LENGTH(CAST(account_id AS BLOB)) "
                           "+ LENGTH(CAST(payload_hash AS BLOB))),0) FROM approvals WHERE responsibility_id=:id"),
            QStringLiteral("SELECT COALESCE(SUM(LENGTH(CAST(args_json AS BLOB)) "
                           "+ LENGTH(CAST(detail AS BLOB))),0) FROM proactive_actions WHERE responsibility_id=:id")};
        qint64 storedBytes = QJsonDocument(spec).toJson(QJsonDocument::Compact).size();
        for (const QString &usageSql : usageQueries) {
            QSqlQuery usage(m_db);
            usage.prepare(usageSql);
            usage.bindValue(QStringLiteral(":id"), responsibilityId);
            if (!usage.exec() || !usage.next()) {
                m_db.rollback();
                return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), sqlError(usage)}};
            }
            storedBytes += usage.value(0).toLongLong();
        }
        const qint64 incomingBytes = QJsonDocument(eventJson).toJson(QJsonDocument::Compact).size()
            + sourceId.toUtf8().size() + accountId.toUtf8().size() + resourceId.toUtf8().size()
            + sourceVersion.toUtf8().size() + dedupeHash.toUtf8().size() + 256;
        const qint64 storageLimitBytes = static_cast<qint64>(storageMb) * 1024 * 1024;
        if (storedBytes + incomingBytes > storageLimitBytes) {
            m_db.rollback();
            return {{QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("responsibility_storage_budget_exceeded")}};
        }
    }

    QSqlQuery insert(m_db);
    insert.prepare(QStringLiteral("INSERT INTO events(id,responsibility_id,source_id,account_id,resource_id,"
                                   "source_version,dedupe_key,event_json,created_at_ms) "
                                   "VALUES(:id,:responsibility,:source,:account,:resource,:version,:dedupe,:json,:now)"));
    insert.bindValue(QStringLiteral(":id"), eventId);
    insert.bindValue(QStringLiteral(":responsibility"), responsibilityId);
    insert.bindValue(QStringLiteral(":source"), sourceId);
    insert.bindValue(QStringLiteral(":account"), accountId);
    insert.bindValue(QStringLiteral(":resource"), resourceId);
    insert.bindValue(QStringLiteral(":version"), sourceVersion);
    insert.bindValue(QStringLiteral(":dedupe"), dedupeHash);
    insert.bindValue(QStringLiteral(":json"), jsonText(eventJson));
    insert.bindValue(QStringLiteral(":now"), now);
    if (!insert.exec()) { m_db.rollback(); return {{QStringLiteral("ok"), false},
                                                   {QStringLiteral("error"), sqlError(insert)}}; }

    const QString state = spec.value(QStringLiteral("state")).toString();
    const QString mode = spec.value(QStringLiteral("mode")).toString();
    const qint64 expiresAt = parseUtcMs(spec.value(QStringLiteral("expiresAtUtc")).toString());
    const int maxEventAgeDays = qBound(1,
        spec.value(QStringLiteral("maxEventAgeDays")).toInt(kDefaultMaxEventAgeDays), 3650);
    const qint64 eventAgeMs = now - occurredAt.toMSecsSinceEpoch();
    const bool eventTooOld = eventAgeMs > static_cast<qint64>(maxEventAgeDays) * kDayMs;
    QString decision;
    QString reason;
    QString jobState;
    if (eventTooOld) {
        decision = QStringLiteral("discard"); reason = QStringLiteral("event_too_old");
        jobState = QStringLiteral("discarded");
    } else if (state == QLatin1String("revoked") || mode == QLatin1String("off")) {
        decision = QStringLiteral("discard"); reason = QStringLiteral("responsibility_off_or_revoked");
        jobState = QStringLiteral("discarded");
    } else if (state != QLatin1String("active")) {
        decision = QStringLiteral("defer"); reason = QStringLiteral("responsibility_paused");
        jobState = QStringLiteral("deferred");
    } else if (expiresAt >= 0 && expiresAt <= now) {
        decision = QStringLiteral("discard"); reason = QStringLiteral("responsibility_expired");
        jobState = QStringLiteral("discarded");
    } else if (mode == QLatin1String("observe")) {
        decision = QStringLiteral("observe"); reason = QStringLiteral("observation_mode_no_dispatch");
        jobState = QStringLiteral("observed");
    } else if (mode == QLatin1String("propose")) {
        decision = QStringLiteral("propose"); reason = QStringLiteral("proposal_requires_user_action");
        jobState = QStringLiteral("proposed");
    } else if (isReadOnlyAction(actionClass)
               && !input.value(QStringLiteral("requiresApproval")).toBool()) {
        decision = QStringLiteral("queue_bounded_read_only");
        reason = QStringLiteral("bounded_mode_read_only_within_existing_permissions");
        jobState = QStringLiteral("queued");
    } else {
        decision = QStringLiteral("approval_required");
        reason = QStringLiteral("bounded_mode_never_bypasses_tool_approval");
        jobState = QStringLiteral("awaiting_approval");
    }

    if (jobState == QLatin1String("queued") || jobState == QLatin1String("proposed")
        || jobState == QLatin1String("deferred")
        || jobState == QLatin1String("awaiting_approval")) {
        QSqlQuery backlog(m_db);
        if (!backlog.exec(QStringLiteral("SELECT COUNT(*) FROM jobs WHERE state IN "
                                          "('queued','proposed','deferred','awaiting_approval')"))
            || !backlog.next()) {
            m_db.rollback();
            return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), sqlError(backlog)}};
        }
        if (backlog.value(0).toInt() >= kMaxWaitingJobs) {
            m_db.rollback();
            return {{QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("proactive_queue_full")}};
        }
    }

    QSqlQuery decisionInsert(m_db);
    decisionInsert.prepare(QStringLiteral("INSERT INTO decisions(id,responsibility_id,event_id,action,reason,"
                                           "evidence_json,policy_version,created_at_ms) "
                                           "VALUES(:id,:responsibility,:event,:action,:reason,:evidence,:version,:now)"));
    decisionInsert.bindValue(QStringLiteral(":id"), newId(QStringLiteral("decision-")));
    decisionInsert.bindValue(QStringLiteral(":responsibility"), responsibilityId);
    decisionInsert.bindValue(QStringLiteral(":event"), eventId);
    decisionInsert.bindValue(QStringLiteral(":action"), decision);
    decisionInsert.bindValue(QStringLiteral(":reason"), reason);
    decisionInsert.bindValue(QStringLiteral(":evidence"), jsonText(evidence));
    decisionInsert.bindValue(QStringLiteral(":version"), spec.value(QStringLiteral("version")).toInt());
    decisionInsert.bindValue(QStringLiteral(":now"), now);
    if (!decisionInsert.exec()) { m_db.rollback(); return {{QStringLiteral("ok"), false},
                                                           {QStringLiteral("error"), sqlError(decisionInsert)}}; }

    const QString jobId = newId(QStringLiteral("job-"));
    QSqlQuery job(m_db);
    job.prepare(QStringLiteral("INSERT INTO jobs(id,responsibility_id,event_id,state,action_class,detail,created_at_ms,updated_at_ms) "
                               "VALUES(:id,:responsibility,:event,:state,:action,:detail,:now,:now)"));
    job.bindValue(QStringLiteral(":id"), jobId);
    job.bindValue(QStringLiteral(":responsibility"), responsibilityId);
    job.bindValue(QStringLiteral(":event"), eventId);
    job.bindValue(QStringLiteral(":state"), jobState);
    job.bindValue(QStringLiteral(":action"), actionClass);
    job.bindValue(QStringLiteral(":detail"), eventTooOld
        ? QStringLiteral("event_too_old") : QStringLiteral(""));
    job.bindValue(QStringLiteral(":now"), now);
    if (!job.exec()) { m_db.rollback(); return {{QStringLiteral("ok"), false},
                                                 {QStringLiteral("error"), sqlError(job)}}; }
    if (!m_db.commit()) { m_db.rollback(); return {{QStringLiteral("ok"), false},
                                                   {QStringLiteral("error"), m_db.lastError().text()}}; }
    emit changed();
    return {{QStringLiteral("ok"), true}, {QStringLiteral("duplicate"), false},
            {QStringLiteral("eventId"), eventId}, {QStringLiteral("jobId"), jobId},
            {QStringLiteral("decision"), decision}, {QStringLiteral("reason"), reason},
            {QStringLiteral("jobState"), jobState}};
}

QVariantList ProactiveCoordinator::ingestAuthorizedEvent(const QVariantMap &event)
{
    QVariantList results;
    if (!m_ready || !m_globalEnabled || m_privacySuppressed) return results;
    const QString sourceId = event.value(QStringLiteral("sourceId")).toString().trimmed();
    const QString accountId = event.value(QStringLiteral("accountId")).toString().trimmed();
    const QString resourceId = event.value(QStringLiteral("resourceId")).toString().trimmed();
    if (sourceId.isEmpty()) return results;

    for (const QVariant &value : responsibilities()) {
        const QVariantMap responsibility = value.toMap();
        const QString id = responsibility.value(QStringLiteral("id")).toString();
        if (id.isEmpty() || responsibility.value(QStringLiteral("mode")).toString()
                                == QLatin1String("off"))
            continue;
        if (!authorizedSource(QJsonObject::fromVariantMap(responsibility), sourceId,
                              accountId, resourceId))
            continue;
        QVariantMap scopedEvent = event;
        scopedEvent.insert(QStringLiteral("responsibilityId"), id);
        results.append(ingestEvent(scopedEvent));
    }
    return results;
}

int ProactiveCoordinator::evaluateScheduledTriggers(const QDateTime &rawNowUtc)
{
    if (!m_ready || !m_globalEnabled || m_privacySuppressed || !rawNowUtc.isValid()) return 0;
    const QDateTime nowUtc = rawNowUtc.toUTC();
    const qint64 nowMs = nowUtc.toMSecsSinceEpoch();
    int accepted = 0;
    for (const QVariant &value : responsibilities()) {
        const QVariantMap spec = value.toMap();
        if (spec.value(QStringLiteral("state")).toString() != QLatin1String("active")
            || spec.value(QStringLiteral("mode")).toString() == QLatin1String("off"))
            continue;
        const qint64 expires = parseUtcMs(spec.value(QStringLiteral("expiresAtUtc")).toString());
        if (expires >= 0 && expires <= nowMs) continue;
        const QByteArray zoneId = spec.value(QStringLiteral("timeZone")).toString().toUtf8();
        const QTimeZone zone(zoneId);
        if (!zone.isValid()) continue;
        const QDateTime localNow = nowUtc.toTimeZone(zone);
        const QJsonArray triggers = QJsonArray::fromVariantList(
            spec.value(QStringLiteral("triggers")).toList());
        for (const QJsonValue &value : triggers) {
            const QJsonObject trigger = value.toObject();
            if (!trigger.value(QStringLiteral("enabled")).toBool()) continue;
            const QString triggerId = trigger.value(QStringLiteral("triggerId")).toString();
            if (triggerId.isEmpty()) continue;
            const QString triggerType = trigger.value(QStringLiteral("type")).toString();
            const int maxCatchUpMinutes = triggerMaxCatchUpMinutes(trigger, triggerType);
            if (maxCatchUpMinutes < 1) continue;
            QDateTime dueLocal;
            QString dedupeKey;
            QString sourceVersion;
            QString summary;
            if (triggerType == QLatin1String("daily")) {
                const QTime time = QTime::fromString(
                    trigger.value(QStringLiteral("time")).toString(), QStringLiteral("HH:mm"));
                if (!time.isValid()) continue;
                dueLocal = QDateTime(localNow.date(), time, zone);
                if (dueLocal > localNow)
                    dueLocal = QDateTime(localNow.date().addDays(-1), time, zone);
                const qint64 ageMs = dueLocal.msecsTo(localNow);
                if (!dueLocal.isValid() || ageMs < 0
                    || ageMs > static_cast<qint64>(maxCatchUpMinutes) * 60000)
                    continue;
                const QDate dueDate = dueLocal.date();
                sourceVersion = dueDate.toString(Qt::ISODate);
                dedupeKey = QStringLiteral("daily:%1:%2")
                    .arg(triggerId, dueDate.toString(Qt::ISODate));
                summary = QStringLiteral("Revisión diaria programada.");
            } else if (triggerType == QLatin1String("cron")) {
                const CronSchedule schedule = CronSchedule::parse(
                    trigger.value(QStringLiteral("expression")).toString());
                if (!schedule.isValid()) continue;

                // The dispatch timer runs every 15 seconds. Examine the current UTC
                // minute and configured previous minutes to survive timer jitter
                // or a bounded application suspension. UTC instants keep the two
                // repeated wall clock minutes during a fall DST transition distinct.
                const qint64 currentMinuteMs = (nowMs / 60000) * 60000;
                for (int ageMinutes = 0; ageMinutes <= maxCatchUpMinutes; ++ageMinutes) {
                    const QDateTime candidateUtc = QDateTime::fromMSecsSinceEpoch(
                        currentMinuteMs - static_cast<qint64>(ageMinutes) * 60000,
                        QTimeZone::utc());
                    const QDateTime candidateLocal = candidateUtc.toTimeZone(zone);
                    if (schedule.matches(candidateLocal)) {
                        dueLocal = candidateLocal;
                        const QString dueMinute = candidateUtc.toString(QStringLiteral("yyyyMMddHHmm"));
                        sourceVersion = candidateUtc.toString(Qt::ISODateWithMs);
                        dedupeKey = QStringLiteral("cron:%1:%2").arg(triggerId, dueMinute);
                        summary = QStringLiteral("Revisión programada por cron: %1.")
                            .arg(trigger.value(QStringLiteral("expression")).toString());
                        break;
                    }
                }
                if (!dueLocal.isValid()) continue;
            } else {
                continue;
            }
            const QVariantMap result = ingestEvent({
                {QStringLiteral("responsibilityId"), spec.value(QStringLiteral("id"))},
                {QStringLiteral("sourceId"), QStringLiteral("local-schedule")},
                {QStringLiteral("accountId"), QStringLiteral("local")},
                {QStringLiteral("resourceId"), triggerId},
                {QStringLiteral("sourceVersion"), sourceVersion},
                {QStringLiteral("dedupeKey"), dedupeKey},
                {QStringLiteral("occurredAtUtc"), dueLocal.toUTC().toString(Qt::ISODateWithMs)},
                {QStringLiteral("kind"), QStringLiteral("local.schedule_due")},
                {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
                {QStringLiteral("evidence"), QVariantMap{
                    {QStringLiteral("title"), spec.value(QStringLiteral("title"))},
                    {QStringLiteral("sourceLabel"), QStringLiteral("Horario local de INGI")},
                    {QStringLiteral("occurredAt"), dueLocal.toUTC().toString(Qt::ISODateWithMs)},
                    {QStringLiteral("summary"), summary}}}});
            if (result.value(QStringLiteral("ok")).toBool()
                && !result.value(QStringLiteral("duplicate")).toBool())
                ++accepted;
        }
    }
    return accepted;
}

QVariantMap ProactiveCoordinator::claimNextJob(const QString &rawOwnerId, qint64 leaseMs,
                                               const QString &actualComputePlacement,
                                               const QString &preferredJobId)
{
    if (!m_ready) return {};
    recoverExpiredLeases();
    if (!m_globalEnabled || m_privacySuppressed) return {};
    const QString ownerId = rawOwnerId.trimmed().left(128);
    if (ownerId.isEmpty()) return {};
    leaseMs = qBound<qint64>(1000LL, leaseMs, 10LL * 60 * 1000);
    if (!m_db.transaction()) return {};
    QSqlQuery releaseDue(m_db);
    releaseDue.prepare(QStringLiteral("UPDATE jobs SET state=CASE "
                                        "WHEN action_class IN ('read_only','local_analysis') THEN 'queued' "
                                        "ELSE 'awaiting_approval' END,not_before_ms=0,updated_at_ms=:now "
                                        "WHERE state='deferred' AND not_before_ms>0 AND not_before_ms<=:now "
                                        "AND EXISTS (SELECT 1 FROM responsibilities r "
                                        "WHERE r.id=jobs.responsibility_id AND r.state='active' "
                                        "AND r.mode='bounded')"));
    const qint64 releaseNow = QDateTime::currentMSecsSinceEpoch();
    releaseDue.bindValue(QStringLiteral(":now"), releaseNow);
    if (!releaseDue.exec()) { m_db.rollback(); return {}; }
    QSqlQuery global(m_db);
    if (!global.exec(QStringLiteral("SELECT enabled,privacy_suppressed FROM coordinator_state WHERE id=1"))
        || !global.next() || !global.value(0).toBool() || global.value(1).toBool()) {
        m_db.rollback();
        return {};
    }

    // A queued event may have been fresh when accepted and become stale while
    // the app was suspended. Revalidate before handing it to any worker.
    struct ExpiredJob { QString id; QString responsibilityId; QString eventId; int version; };
    QList<ExpiredJob> expiredJobs;
    QSqlQuery pending(m_db);
    if (!pending.exec(QStringLiteral(
            "SELECT j.id,j.responsibility_id,j.event_id,e.event_json,r.spec_json,r.version "
            "FROM jobs j JOIN events e ON e.id=j.event_id "
            "JOIN responsibilities r ON r.id=j.responsibility_id "
            "WHERE j.state IN ('queued','proposed','deferred','awaiting_approval')"))) {
        m_storageError = sqlError(pending);
        m_db.rollback();
        return {};
    }
    while (pending.next()) {
        bool eventOk = false;
        bool responsibilityOk = false;
        const QJsonObject event = parseObject(pending.value(3).toString(), &eventOk);
        const QJsonObject responsibility = parseObject(pending.value(4).toString(),
                                                        &responsibilityOk);
        if (!eventOk || !responsibilityOk) {
            m_storageError = QStringLiteral("No se pudo revalidar la antigüedad de un trabajo persistente.");
            pending.finish();
            m_db.rollback();
            return {};
        }
        const QDateTime occurredAt = QDateTime::fromString(
            event.value(QStringLiteral("occurredAtUtc")).toString(), Qt::ISODateWithMs);
        if (!occurredAt.isValid()) {
            expiredJobs.append({pending.value(0).toString(), pending.value(1).toString(),
                                pending.value(2).toString(), pending.value(5).toInt()});
            continue;
        }
        const int maxEventAgeDays = qBound(1,
            responsibility.value(QStringLiteral("maxEventAgeDays")).toInt(kDefaultMaxEventAgeDays),
            3650);
        if (releaseNow - occurredAt.toMSecsSinceEpoch()
            > static_cast<qint64>(maxEventAgeDays) * kDayMs) {
            expiredJobs.append({pending.value(0).toString(), pending.value(1).toString(),
                                pending.value(2).toString(), pending.value(5).toInt()});
        }
    }
    pending.finish();
    for (const ExpiredJob &expired : expiredJobs) {
        const QString reason = QStringLiteral("event_too_old");
        QSqlQuery discard(m_db);
        discard.prepare(QStringLiteral(
            "UPDATE jobs SET state='discarded',detail=:reason,lease_owner='',lease_token='',"
            "lease_expires_at_ms=0,not_before_ms=0,updated_at_ms=:now "
            "WHERE id=:id AND state IN ('queued','proposed','deferred','awaiting_approval')"));
        discard.bindValue(QStringLiteral(":reason"), reason);
        discard.bindValue(QStringLiteral(":now"), releaseNow);
        discard.bindValue(QStringLiteral(":id"), expired.id);
        if (!discard.exec()) {
            m_storageError = sqlError(discard);
            m_db.rollback();
            return {};
        }
        if (discard.numRowsAffected() != 1) continue;
        QSqlQuery decision(m_db);
        decision.prepare(QStringLiteral(
            "INSERT INTO decisions(id,responsibility_id,event_id,action,reason,evidence_json,"
            "policy_version,created_at_ms) VALUES(:id,:responsibility,:event,'discard',:reason,'{}',:version,:now)"));
        decision.bindValue(QStringLiteral(":id"), newId(QStringLiteral("decision-")));
        decision.bindValue(QStringLiteral(":responsibility"), expired.responsibilityId);
        decision.bindValue(QStringLiteral(":event"), expired.eventId);
        decision.bindValue(QStringLiteral(":reason"), reason);
        decision.bindValue(QStringLiteral(":version"), expired.version);
        decision.bindValue(QStringLiteral(":now"), releaseNow);
        if (!decision.exec()) {
            m_storageError = sqlError(decision);
            m_db.rollback();
            return {};
        }
    }

    QSqlQuery candidate(m_db);
    candidate.prepare(QStringLiteral("SELECT j.id,j.responsibility_id,j.event_id,j.action_class,"
                                      "j.checkpoint_json,e.event_json,r.spec_json "
                                      "FROM jobs j JOIN responsibilities r ON r.id=j.responsibility_id "
                                      "JOIN events e ON e.id=j.event_id "
                                      "WHERE j.state='queued' AND r.state='active' AND r.mode='bounded' "
                                      "AND j.action_class IN ('read_only','local_analysis') "
                                      "AND (:preferred_job_id='' OR j.id=:preferred_job_id) "
                                      "ORDER BY j.created_at_ms LIMIT 1024"));
    const QString normalizedPreferredJobId = preferredJobId.trimmed();
    candidate.bindValue(QStringLiteral(":preferred_job_id"), normalizedPreferredJobId.isEmpty()
        ? QStringLiteral("") : normalizedPreferredJobId.left(256));
    if (!candidate.exec()) { m_db.rollback(); return {}; }
    QVariantList selected;
    int selectedRank = -1;
    while (candidate.next()) {
        bool responsibilityOk = false;
        const QJsonObject responsibility = parseObject(candidate.value(6).toString(),
                                                         &responsibilityOk);
        if (!responsibilityOk) continue;
        const QString preferred = responsibility.value(QStringLiteral("computePolicy")).toObject()
                                      .value(QStringLiteral("preferred")).toString(QStringLiteral("auto"));
        if (preferred != QLatin1String("auto") && preferred != QLatin1String("cpu")
            && preferred != QLatin1String("gpu0") && preferred != QLatin1String("gpu1")
            && preferred != QLatin1String("split"))
            continue;
        if (preferred != QLatin1String("auto") && preferred != actualComputePlacement)
            continue;
        // Lo que parece grave se analiza primero; a igual rango, por antigüedad.
        // El texto externo sólo puede cambiar el orden, nunca los permisos.
        const QJsonObject event = parseObject(candidate.value(5).toString());
        const QJsonObject evidence = event.value(QStringLiteral("evidence")).toObject();
        const int rank = triageEvent(event.value(QStringLiteral("sourceId")).toString(),
                                     event.value(QStringLiteral("kind")).toString(),
                                     evidence, releaseNow).value(QStringLiteral("score")).toInt()
            + (ProactiveAlertPolicy::looksSerious(
                   evidence.value(QStringLiteral("title")).toString() + QLatin1Char(' ')
                   + evidence.value(QStringLiteral("summary")).toString()) ? 100 : 0);
        if (rank <= selectedRank) continue;
        selectedRank = rank;
        selected.clear();
        for (int column = 0; column < 7; ++column) selected.append(candidate.value(column));
    }
    candidate.finish();
    if (selected.size() != 7) { m_db.commit(); return {}; }
    const QString id = selected.at(0).toString();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QString token = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QSqlQuery update(m_db);
    update.prepare(QStringLiteral("UPDATE jobs SET state='running',attempt=attempt+1,lease_owner=:owner,"
                                  "lease_token=:token,lease_expires_at_ms=:expires,updated_at_ms=:now "
                                  "WHERE id=:id AND state='queued'"));
    update.bindValue(QStringLiteral(":owner"), ownerId);
    update.bindValue(QStringLiteral(":token"), token);
    update.bindValue(QStringLiteral(":expires"), now + leaseMs);
    update.bindValue(QStringLiteral(":now"), now);
    update.bindValue(QStringLiteral(":id"), id);
    if (!update.exec() || update.numRowsAffected() != 1 || !m_db.commit()) {
        m_db.rollback();
        return {};
    }
    bool ok = false;
    const QJsonObject checkpoint = parseObject(selected.at(4).toString(), &ok);
    bool eventOk = false;
    const QJsonObject event = parseObject(selected.at(5).toString(), &eventOk);
    bool responsibilityOk = false;
    const QJsonObject responsibility = parseObject(selected.at(6).toString(), &responsibilityOk);
    emit changed();
    return {{QStringLiteral("id"), id},
            {QStringLiteral("responsibilityId"), selected.at(1).toString()},
            {QStringLiteral("eventId"), selected.at(2).toString()},
            {QStringLiteral("actionClass"), selected.at(3).toString()},
            {QStringLiteral("leaseOwner"), ownerId}, {QStringLiteral("leaseToken"), token},
            {QStringLiteral("leaseExpiresAtMs"), now + leaseMs},
            {QStringLiteral("checkpoint"), ok ? checkpoint.toVariantMap() : QVariantMap{}},
            {QStringLiteral("event"), eventOk ? event.toVariantMap() : QVariantMap{}},
            {QStringLiteral("responsibility"), responsibilityOk
                ? responsibility.toVariantMap() : QVariantMap{}}};
}

bool ProactiveCoordinator::heartbeatJob(const QString &jobId, const QString &leaseToken,
                                         qint64 leaseMs)
{
    if (!m_ready || jobId.isEmpty() || leaseToken.isEmpty()) return false;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("UPDATE jobs SET lease_expires_at_ms=:expires,updated_at_ms=:now "
                                  "WHERE id=:id AND lease_token=:token AND state='running' AND lease_expires_at_ms>:now"));
    query.bindValue(QStringLiteral(":expires"), now + qBound<qint64>(1000LL, leaseMs, 10LL * 60 * 1000));
    query.bindValue(QStringLiteral(":now"), now);
    query.bindValue(QStringLiteral(":id"), jobId);
    query.bindValue(QStringLiteral(":token"), leaseToken);
    const bool ok = query.exec() && query.numRowsAffected() == 1;
    if (ok) emit changed();
    return ok;
}

bool ProactiveCoordinator::checkpointJob(const QString &jobId, const QString &leaseToken,
                                          const QVariantMap &checkpoint)
{
    if (!m_ready || checkpoint.size() > 64) return false;
    const QJsonObject value = QJsonObject::fromVariantMap(checkpoint);
    if (QJsonDocument(value).toJson(QJsonDocument::Compact).size() > 16 * 1024) return false;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("UPDATE jobs SET checkpoint_json=:checkpoint,updated_at_ms=:now "
                                  "WHERE id=:id AND lease_token=:token AND state='running' AND lease_expires_at_ms>:now"));
    query.bindValue(QStringLiteral(":checkpoint"), jsonText(value));
    query.bindValue(QStringLiteral(":now"), now);
    query.bindValue(QStringLiteral(":id"), jobId);
    query.bindValue(QStringLiteral(":token"), leaseToken);
    const bool ok = query.exec() && query.numRowsAffected() == 1;
    if (ok) emit changed();
    return ok;
}

bool ProactiveCoordinator::advanceJobCheckpoint(const QString &jobId,
                                                 const QString &leaseToken,
                                                 const QString &phase)
{
    static const QSet<QString> allowedPhases{
        QStringLiteral("inference_started"), QStringLiteral("result_persisted")};
    if (!m_ready || jobId.trimmed().isEmpty() || leaseToken.trimmed().isEmpty()
        || !allowedPhases.contains(phase))
        return false;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!m_db.transaction()) return false;

    QSqlQuery current(m_db);
    current.prepare(QStringLiteral("SELECT checkpoint_json,responsibility_id,event_id,action_class "
                                    "FROM jobs WHERE id=:id "
                                    "AND lease_token=:token AND state='running' "
                                    "AND lease_expires_at_ms>:now"));
    current.bindValue(QStringLiteral(":id"), jobId.trimmed());
    current.bindValue(QStringLiteral(":token"), leaseToken.trimmed());
    current.bindValue(QStringLiteral(":now"), now);
    if (!current.exec() || !current.next()) {
        m_db.rollback();
        return false;
    }
    bool parsed = false;
    QJsonObject checkpoint = parseObject(current.value(0).toString(), &parsed);
    const QString responsibilityId = current.value(1).toString();
    const QString eventId = current.value(2).toString();
    const QString actionClass = current.value(3).toString();
    current.finish();
    const QString previousPhase = checkpoint.value(QStringLiteral("phase")).toString();
    const bool validCheckpoint = parsed
        && checkpoint.value(QStringLiteral("schema")).toString()
            == QLatin1String("proactive-readonly-analysis-v1")
        && checkpoint.value(QStringLiteral("replaySafe")).toBool()
        && checkpoint.value(QStringLiteral("jobId")).toString() == jobId
        && checkpoint.value(QStringLiteral("responsibilityId")).toString() == responsibilityId
        && checkpoint.value(QStringLiteral("eventId")).toString() == eventId
        && checkpoint.value(QStringLiteral("actionClass")).toString() == actionClass
        && (phase == QLatin1String("inference_started")
            ? (previousPhase == QLatin1String("analysis_queued")
               || previousPhase == QLatin1String("inference_started"))
            : previousPhase == QLatin1String("inference_started"));
    if (!validCheckpoint) {
        m_db.rollback();
        return false;
    }
    checkpoint.insert(QStringLiteral("phase"), phase);
    checkpoint.insert(QStringLiteral("checkpointAtUtc"), utcNow());

    QSqlQuery update(m_db);
    update.prepare(QStringLiteral("UPDATE jobs SET checkpoint_json=:checkpoint,updated_at_ms=:now "
                                  "WHERE id=:id AND lease_token=:token AND state='running' "
                                  "AND lease_expires_at_ms>:now"));
    update.bindValue(QStringLiteral(":checkpoint"), jsonText(checkpoint));
    update.bindValue(QStringLiteral(":now"), now);
    update.bindValue(QStringLiteral(":id"), jobId.trimmed());
    update.bindValue(QStringLiteral(":token"), leaseToken.trimmed());
    const bool ok = update.exec() && update.numRowsAffected() == 1 && m_db.commit();
    if (!ok) m_db.rollback();
    if (ok) emit changed();
    return ok;
}

bool ProactiveCoordinator::finishJob(const QString &jobId, const QString &leaseToken,
                                      bool ok, const QString &detail)
{
    if (!m_ready || jobId.isEmpty() || leaseToken.isEmpty()) return false;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("UPDATE jobs SET state=:state,detail=:detail,lease_owner='',lease_token='',"
                                  "lease_expires_at_ms=0,updated_at_ms=:now "
                                  "WHERE id=:id AND lease_token=:token AND state='running' AND lease_expires_at_ms>:now"));
    query.bindValue(QStringLiteral(":state"), ok ? QStringLiteral("completed") : QStringLiteral("failed"));
    // Un QString nulo se guarda como NULL y la columna no lo admite.
    query.bindValue(QStringLiteral(":detail"), detail.isNull() ? QStringLiteral("")
                                                             : detail.trimmed().left(2048));
    query.bindValue(QStringLiteral(":now"), now);
    query.bindValue(QStringLiteral(":id"), jobId);
    query.bindValue(QStringLiteral(":token"), leaseToken);
    const bool success = query.exec() && query.numRowsAffected() == 1;
    if (success) emit changed();
    return success;
}

bool ProactiveCoordinator::retryQueueFullJob(const QString &jobId,
                                              const QString &leaseToken,
                                              qint64 nowMs)
{
    if (!m_ready || jobId.trimmed().isEmpty() || leaseToken.trimmed().isEmpty()) return false;
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    if (!m_db.transaction()) return false;

    QSqlQuery current(m_db);
    current.prepare(QStringLiteral(
        "SELECT attempt,action_class FROM jobs WHERE id=:id AND lease_token=:token "
        "AND state='running' AND lease_expires_at_ms>:now"));
    current.bindValue(QStringLiteral(":id"), jobId);
    current.bindValue(QStringLiteral(":token"), leaseToken);
    current.bindValue(QStringLiteral(":now"), now);
    if (!current.exec() || !current.next()) {
        m_db.rollback();
        return false;
    }
    const int attempt = current.value(0).toInt();
    const QString actionClass = current.value(1).toString();
    current.finish();
    if (actionClass != QLatin1String("read_only")
        && actionClass != QLatin1String("local_analysis")) {
        m_db.rollback();
        return false;
    }

    constexpr int kMaxQueueAdmissionAttempts = 3;
    const bool quarantine = attempt >= kMaxQueueAdmissionAttempts;
    const qint64 delaySeconds = qMin<qint64>(900, 60LL << qBound(0, attempt - 1, 4));
    const QString state = quarantine ? QStringLiteral("quarantined")
                                     : QStringLiteral("deferred");
    const QString detail = quarantine ? QStringLiteral("preflight_queue_full_quarantined")
                                      : QStringLiteral("preflight_queue_full_retry");
    QSqlQuery update(m_db);
    update.prepare(QStringLiteral(
        "UPDATE jobs SET state=:state,detail=:detail,not_before_ms=:not_before,lease_owner='',"
        "lease_token='',lease_expires_at_ms=0,updated_at_ms=:now "
        "WHERE id=:id AND lease_token=:token AND state='running' AND lease_expires_at_ms>:now"));
    update.bindValue(QStringLiteral(":state"), state);
    update.bindValue(QStringLiteral(":detail"), detail);
    update.bindValue(QStringLiteral(":not_before"), quarantine ? 0 : now + delaySeconds * 1000);
    update.bindValue(QStringLiteral(":now"), now);
    update.bindValue(QStringLiteral(":id"), jobId);
    update.bindValue(QStringLiteral(":token"), leaseToken);
    if (!update.exec() || update.numRowsAffected() != 1 || !m_db.commit()) {
        m_db.rollback();
        return false;
    }
    emit changed();
    return true;
}

bool ProactiveCoordinator::terminateJob(const QString &jobId, const QString &leaseToken,
                                         const QString &state, const QString &detail)
{
    if (!m_ready || jobId.isEmpty() || leaseToken.isEmpty()
        || (state != QLatin1String("cancelled") && state != QLatin1String("uncertain")))
        return false;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("UPDATE jobs SET state=:state,detail=:detail,lease_owner='',"
                                  "lease_token='',lease_expires_at_ms=0,updated_at_ms=:now "
                                  "WHERE id=:id AND lease_token=:token AND state='running' "
                                  "AND lease_expires_at_ms>:now"));
    query.bindValue(QStringLiteral(":state"), state);
    query.bindValue(QStringLiteral(":detail"), detail.trimmed().left(2048));
    query.bindValue(QStringLiteral(":now"), now);
    query.bindValue(QStringLiteral(":id"), jobId);
    query.bindValue(QStringLiteral(":token"), leaseToken);
    const bool ok = query.exec() && query.numRowsAffected() == 1;
    if (ok) emit changed();
    return ok;
}

int ProactiveCoordinator::recoverExpiredLeases(qint64 nowMs)
{
    if (!m_ready) return -1;
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    if (!m_db.transaction()) {
        m_storageError = m_db.lastError().text().left(512);
        return -1;
    }
    struct ExpiredLease {
        QString id;
        QString responsibilityId;
        QString eventId;
        QString actionClass;
        QString checkpointJson;
        int attempt = 0;
    };
    QList<ExpiredLease> expired;
    {
        QSqlQuery select(m_db);
        select.prepare(QStringLiteral("SELECT id,responsibility_id,event_id,action_class,"
                                      "checkpoint_json,attempt FROM jobs WHERE state='running' "
                                      "AND lease_expires_at_ms<=:now"));
        select.bindValue(QStringLiteral(":now"), now);
        if (!select.exec()) {
            m_storageError = sqlError(select);
            m_db.rollback();
            return -1;
        }
        while (select.next())
            expired.append({select.value(0).toString(), select.value(1).toString(),
                            select.value(2).toString(), select.value(3).toString(),
                            select.value(4).toString(), select.value(5).toInt()});
    }

    int count = 0;
    for (const ExpiredLease &lease : std::as_const(expired)) {
        bool parsed = false;
        const QJsonObject checkpoint = parseObject(lease.checkpointJson, &parsed);
        const QString phase = checkpoint.value(QStringLiteral("phase")).toString();
        const bool safeReplay = parsed && lease.attempt < 3
            && (lease.actionClass == QLatin1String("read_only")
                || lease.actionClass == QLatin1String("local_analysis"))
            && checkpoint.value(QStringLiteral("schema")).toString()
                == QLatin1String("proactive-readonly-analysis-v1")
            && checkpoint.value(QStringLiteral("replaySafe")).toBool()
            && checkpoint.value(QStringLiteral("jobId")).toString() == lease.id
            && checkpoint.value(QStringLiteral("responsibilityId")).toString()
                == lease.responsibilityId
            && checkpoint.value(QStringLiteral("eventId")).toString() == lease.eventId
            && checkpoint.value(QStringLiteral("actionClass")).toString() == lease.actionClass
            && (phase == QLatin1String("analysis_queued")
                || phase == QLatin1String("inference_started"));
        QSqlQuery update(m_db);
        update.prepare(QStringLiteral("UPDATE jobs SET state=:state,detail=:detail,"
                                      "lease_owner='',lease_token='',lease_expires_at_ms=0,"
                                      "not_before_ms=0,updated_at_ms=:now WHERE id=:id "
                                      "AND state='running' AND lease_expires_at_ms<=:now"));
        update.bindValue(QStringLiteral(":state"), safeReplay ? QStringLiteral("queued")
                                                              : QStringLiteral("uncertain"));
        update.bindValue(QStringLiteral(":detail"), safeReplay
            ? QStringLiteral("lease_expired_safe_readonly_replay")
            : QStringLiteral("lease_expired_requires_review"));
        update.bindValue(QStringLiteral(":now"), now);
        update.bindValue(QStringLiteral(":id"), lease.id);
        if (!update.exec()) {
            m_storageError = sqlError(update);
            m_db.rollback();
            return -1;
        }
        count += update.numRowsAffected();
    }
    if (!m_db.commit()) {
        m_storageError = m_db.lastError().text().left(512);
        m_db.rollback();
        return -1;
    }
    if (count > 0) emit changed();
    return count;
}

bool ProactiveCoordinator::resolveUncertainJob(const QString &jobId,
                                                const QString &resolution,
                                                const QString &evidence)
{
    if (!m_ready || (resolution != QLatin1String("completed")
                     && resolution != QLatin1String("failed")
                     && resolution != QLatin1String("cancelled")))
        return false;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("UPDATE jobs SET state=:state,detail=:detail,updated_at_ms=:now "
                                  "WHERE id=:id AND state='uncertain'"));
    query.bindValue(QStringLiteral(":state"), resolution);
    query.bindValue(QStringLiteral(":detail"), evidence.trimmed().left(2048));
    query.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
    query.bindValue(QStringLiteral(":id"), jobId);
    const bool ok = query.exec() && query.numRowsAffected() == 1;
    if (ok) emit changed();
    return ok;
}

QVariantMap ProactiveCoordinator::requestApproval(const QString &responsibilityId,
                                                  const QString &action,
                                                  const QString &accountId,
                                                  const QString &payloadHash,
                                                  const QString &expiresAtUtc)
{
    const QString normalizedHash = payloadHash.trimmed().toLower();
    static const QRegularExpression hashPattern(QStringLiteral("^[0-9a-f]{64}$"));
    const qint64 expires = parseUtcMs(expiresAtUtc);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!m_ready || responsibilityId.trimmed().isEmpty()
        || action.trimmed().isEmpty() || accountId.trimmed().isEmpty()
        || !hashPattern.match(normalizedHash).hasMatch() || expires <= now
        || expires > now + 24LL * 60 * 60 * 1000)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("approval_invalid")}};
    if (!m_db.transaction())
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), m_db.lastError().text()}};
    const QJsonObject spec = responsibilityJson(responsibilityId);
    QSqlQuery global(m_db);
    if (spec.isEmpty() || spec.value(QStringLiteral("state")).toString() != QLatin1String("active")
        || spec.value(QStringLiteral("mode")).toString() != QLatin1String("bounded")
        || !global.exec(QStringLiteral("SELECT enabled,privacy_suppressed FROM coordinator_state WHERE id=1"))
        || !global.next() || !global.value(0).toBool() || global.value(1).toBool()) {
        m_db.rollback();
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("approval_invalid")}};
    }
    const QString id = newId(QStringLiteral("approval-"));
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("INSERT INTO approvals(id,responsibility_id,action,account_id,payload_hash,"
                                  "expires_at_ms,state,created_at_ms,updated_at_ms) "
                                  "VALUES(:id,:responsibility,:action,:account,:hash,:expires,'pending',:now,:now)"));
    query.bindValue(QStringLiteral(":id"), id);
    query.bindValue(QStringLiteral(":responsibility"), responsibilityId);
    query.bindValue(QStringLiteral(":action"), action.trimmed().left(256));
    query.bindValue(QStringLiteral(":account"), accountId.trimmed().left(256));
    query.bindValue(QStringLiteral(":hash"), normalizedHash);
    query.bindValue(QStringLiteral(":expires"), expires);
    query.bindValue(QStringLiteral(":now"), now);
    if (!query.exec() || !m_db.commit()) {
        const QString error = query.lastError().isValid() ? sqlError(query) : m_db.lastError().text();
        m_db.rollback();
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}};
    }
    emit changed();
    return {{QStringLiteral("ok"), true}, {QStringLiteral("approvalId"), id},
            {QStringLiteral("expiresAtMs"), expires}};
}

bool ProactiveCoordinator::decideApproval(const QString &approvalId, bool approve)
{
    if (!m_ready || !m_globalEnabled || m_privacySuppressed || approvalId.trimmed().isEmpty()) return false;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("UPDATE approvals SET state=:state,updated_at_ms=:now "
                                  "WHERE id=:id AND state='pending' AND expires_at_ms>:now "
                                  "AND EXISTS (SELECT 1 FROM responsibilities r "
                                  "JOIN coordinator_state c ON c.id=1 "
                                   "WHERE r.id=approvals.responsibility_id AND r.state='active' AND r.mode='bounded' "
                                   "AND c.enabled=1 AND c.privacy_suppressed=0)"));
    query.bindValue(QStringLiteral(":state"), approve ? QStringLiteral("approved")
                                                       : QStringLiteral("rejected"));
    query.bindValue(QStringLiteral(":now"), now);
    query.bindValue(QStringLiteral(":id"), approvalId);
    const bool ok = query.exec() && query.numRowsAffected() == 1;
    if (ok) emit changed();
    return ok;
}

bool ProactiveCoordinator::consumeApproval(const QString &approvalId,
                                             const QString &responsibilityId,
                                             const QString &action,
                                             const QString &accountId,
                                             const QString &payloadHash,
                                             qint64 nowMs)
{
    if (!m_ready || !m_globalEnabled || m_privacySuppressed
        || approvalId.trimmed().isEmpty() || responsibilityId.trimmed().isEmpty()
        || action.trimmed().isEmpty() || accountId.trimmed().isEmpty()) return false;
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    const QString normalizedHash = payloadHash.trimmed().toLower();
    if (!m_db.transaction()) return false;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("UPDATE approvals SET state='consumed',updated_at_ms=:now "
                                  "WHERE id=:id AND responsibility_id=:responsibility "
                                  "AND action=:action AND state='approved' AND account_id=:account "
                                  "AND payload_hash=:hash AND expires_at_ms>:now "
                                  "AND EXISTS (SELECT 1 FROM responsibilities r "
                                  "JOIN coordinator_state c ON c.id=1 "
                                  "WHERE r.id=approvals.responsibility_id AND r.state='active' AND r.mode='bounded' "
                                  "AND c.enabled=1 AND c.privacy_suppressed=0)"));
    query.bindValue(QStringLiteral(":now"), now);
    query.bindValue(QStringLiteral(":id"), approvalId);
    query.bindValue(QStringLiteral(":responsibility"), responsibilityId.trimmed());
    query.bindValue(QStringLiteral(":action"), action.trimmed().left(256));
    query.bindValue(QStringLiteral(":account"), accountId.trimmed());
    query.bindValue(QStringLiteral(":hash"), normalizedHash);
    const bool ok = query.exec() && query.numRowsAffected() == 1 && m_db.commit();
    if (!ok) m_db.rollback();
    if (ok) emit changed();
    return ok;
}

QVariantMap ProactiveCoordinator::requestActionApproval(const QString &actionId,
                                                        const QString &responsibilityId,
                                                        const QString &tool,
                                                        const QVariantMap &arguments,
                                                        qint64 nowMs)
{
    const auto fail = [](const QString &error) {
        return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}};
    };
    const QString hash = ProactiveActions::payloadHash(tool, arguments);
    // Nunca aprobable después de la hora del propio recordatorio.
    const qint64 due = QDateTime::fromString(
        arguments.value(QStringLiteral("dueAt")).toString(), Qt::ISODate).toMSecsSinceEpoch();
    const qint64 expires = qMin(nowMs + kDayMs - 60 * 1000, due);
    const QVariantMap approval = requestApproval(
        responsibilityId, tool, QStringLiteral("local"), hash,
        QDateTime::fromMSecsSinceEpoch(expires, QTimeZone::utc()).toString(Qt::ISODateWithMs));
    if (!approval.value(QStringLiteral("ok")).toBool()) return approval;
    const QString approvalId = approval.value(QStringLiteral("approvalId")).toString();
    if (!m_db.transaction()) return fail(m_db.lastError().text());
    QSqlQuery old(m_db);
    old.prepare(QStringLiteral("UPDATE approvals SET state='revoked',updated_at_ms=:now "
                               "WHERE state IN ('pending','approved') AND id="
                               "(SELECT approval_id FROM proactive_actions WHERE id=:id)"));
    old.bindValue(QStringLiteral(":now"), nowMs);
    old.bindValue(QStringLiteral(":id"), actionId);
    QSqlQuery update(m_db);
    update.prepare(QStringLiteral(
        "UPDATE proactive_actions SET args_json=:args,args_hash=:hash,approval_id=:approval,"
        "state='pending',detail='',updated_at_ms=:now WHERE id=:id "
        "AND state IN ('pending','expired','rejected','failed')"));
    update.bindValue(QStringLiteral(":args"), jsonText(QJsonObject::fromVariantMap(arguments)));
    update.bindValue(QStringLiteral(":hash"), hash);
    update.bindValue(QStringLiteral(":approval"), approvalId);
    update.bindValue(QStringLiteral(":now"), nowMs);
    update.bindValue(QStringLiteral(":id"), actionId);
    if (!old.exec() || !update.exec() || update.numRowsAffected() != 1 || !m_db.commit()) {
        m_db.rollback();
        decideApproval(approvalId, false);
        return fail(QStringLiteral("action_not_editable"));
    }
    emit changed();
    return {{QStringLiteral("ok"), true}, {QStringLiteral("actionId"), actionId},
            {QStringLiteral("hash"), hash}, {QStringLiteral("args"), arguments}};
}

QVariantMap ProactiveCoordinator::proposeAction(const QString &jobId, const QString &tool,
                                                const QVariantMap &arguments, qint64 nowMs)
{
    const auto fail = [](const QString &error) {
        return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}};
    };
    if (!m_ready) return fail(QStringLiteral("proactive_ledger_unavailable"));
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    QString error;
    const QVariantMap canonical = ProactiveActions::normalizeArguments(
        tool, arguments, QDateTime::fromMSecsSinceEpoch(now, QTimeZone::utc()), &error);
    if (canonical.isEmpty()) return fail(error);
    QSqlQuery job(m_db);
    job.prepare(QStringLiteral("SELECT responsibility_id FROM jobs WHERE id=:id "
                               "AND state IN ('running','completed')"));
    job.bindValue(QStringLiteral(":id"), jobId.trimmed());
    if (!job.exec() || !job.next()) return fail(QStringLiteral("proactive_job_not_found"));
    const QString responsibilityId = job.value(0).toString();
    job.finish();
    const QString actionId = newId(QStringLiteral("action-"));
    QSqlQuery insert(m_db);
    // Un trabajo, una propuesta: repetir el análisis no agrega otra.
    insert.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO proactive_actions(id,job_id,responsibility_id,tool,args_json,args_hash,"
        "state,created_at_ms,updated_at_ms) VALUES(:id,:job,:responsibility,:tool,'{}','','pending',:now,:now)"));
    insert.bindValue(QStringLiteral(":id"), actionId);
    insert.bindValue(QStringLiteral(":job"), jobId.trimmed());
    insert.bindValue(QStringLiteral(":responsibility"), responsibilityId);
    insert.bindValue(QStringLiteral(":tool"), tool);
    insert.bindValue(QStringLiteral(":now"), now);
    if (!insert.exec()) return fail(sqlError(insert));
    if (insert.numRowsAffected() != 1) return fail(QStringLiteral("action_already_proposed"));
    const QVariantMap result = requestActionApproval(actionId, responsibilityId, tool, canonical, now);
    if (!result.value(QStringLiteral("ok")).toBool()) {
        QSqlQuery remove(m_db);
        remove.prepare(QStringLiteral("DELETE FROM proactive_actions WHERE id=:id"));
        remove.bindValue(QStringLiteral(":id"), actionId);
        remove.exec();
    }
    return result;
}

QVariantMap ProactiveCoordinator::editAction(const QString &actionId, const QVariantMap &arguments,
                                             qint64 nowMs)
{
    const auto fail = [](const QString &error) {
        return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}};
    };
    if (!m_ready) return fail(QStringLiteral("proactive_ledger_unavailable"));
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT responsibility_id,tool FROM proactive_actions WHERE id=:id"));
    query.bindValue(QStringLiteral(":id"), actionId.trimmed());
    if (!query.exec() || !query.next()) return fail(QStringLiteral("action_not_found"));
    const QString responsibilityId = query.value(0).toString();
    const QString tool = query.value(1).toString();
    query.finish();
    QString error;
    const QVariantMap canonical = ProactiveActions::normalizeArguments(
        tool, arguments, QDateTime::fromMSecsSinceEpoch(now, QTimeZone::utc()), &error);
    if (canonical.isEmpty()) return fail(error);
    return requestActionApproval(actionId.trimmed(), responsibilityId, tool, canonical, now);
}

bool ProactiveCoordinator::rejectAction(const QString &actionId)
{
    if (!m_ready || !m_db.transaction()) return false;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery revoke(m_db);
    revoke.prepare(QStringLiteral("UPDATE approvals SET state='rejected',updated_at_ms=:now "
                                  "WHERE state IN ('pending','approved') AND id="
                                  "(SELECT approval_id FROM proactive_actions WHERE id=:id)"));
    revoke.bindValue(QStringLiteral(":now"), now);
    revoke.bindValue(QStringLiteral(":id"), actionId.trimmed());
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("UPDATE proactive_actions SET state='rejected',updated_at_ms=:now "
                                 "WHERE id=:id AND state='pending'"));
    query.bindValue(QStringLiteral(":now"), now);
    query.bindValue(QStringLiteral(":id"), actionId.trimmed());
    if (!revoke.exec() || !query.exec() || query.numRowsAffected() != 1 || !m_db.commit()) {
        m_db.rollback();
        return false;
    }
    emit changed();
    return true;
}

QVariantMap ProactiveCoordinator::claimAction(const QString &actionId, const QString &shownHash,
                                              qint64 nowMs)
{
    const auto fail = [](const QString &error) {
        return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}};
    };
    if (!m_ready || !m_globalEnabled || m_privacySuppressed)
        return fail(QStringLiteral("proactive_disabled"));
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT responsibility_id,tool,args_json,args_hash,approval_id,state "
                                 "FROM proactive_actions WHERE id=:id"));
    query.bindValue(QStringLiteral(":id"), actionId.trimmed());
    if (!query.exec() || !query.next()) return fail(QStringLiteral("action_not_found"));
    const QString responsibilityId = query.value(0).toString();
    const QString tool = query.value(1).toString();
    const QVariantMap stored = parseObject(query.value(2).toString()).toVariantMap();
    const QString storedHash = query.value(3).toString();
    const QString approvalId = query.value(4).toString();
    const QString state = query.value(5).toString();
    query.finish();
    if (state != QLatin1String("pending")) return fail(QStringLiteral("action_not_pending"));
    // El hash se recalcula sobre lo que se va a ejecutar, no se confía en el guardado.
    const QString hash = ProactiveActions::payloadHash(tool, stored);
    if (storedHash != hash || shownHash.trimmed().toLower() != hash)
        return fail(QStringLiteral("action_changed"));
    QString error;
    if (ProactiveActions::normalizeArguments(
            tool, stored, QDateTime::fromMSecsSinceEpoch(now, QTimeZone::utc()), &error) != stored)
        return fail(error.isEmpty() ? QStringLiteral("action_changed") : error);
    QSqlQuery approval(m_db);
    approval.prepare(QStringLiteral("SELECT expires_at_ms FROM approvals WHERE id=:id"));
    approval.bindValue(QStringLiteral(":id"), approvalId);
    if (!approval.exec() || !approval.next()) return fail(QStringLiteral("approval_not_valid"));
    if (approval.value(0).toLongLong() <= now) return fail(QStringLiteral("approval_expired"));
    approval.finish();
    // Un cierre entre aprobar y marcar deja la aprobación gastada: no se ejecuta.
    if (!decideApproval(approvalId, true)
        || !consumeApproval(approvalId, responsibilityId, tool, QStringLiteral("local"), hash, now))
        return fail(QStringLiteral("approval_not_valid"));
    QSqlQuery update(m_db);
    update.prepare(QStringLiteral("UPDATE proactive_actions SET state='executing',updated_at_ms=:now "
                                  "WHERE id=:id AND state='pending' AND approval_id=:approval "
                                  "AND args_hash=:hash"));
    update.bindValue(QStringLiteral(":now"), now);
    update.bindValue(QStringLiteral(":id"), actionId.trimmed());
    update.bindValue(QStringLiteral(":approval"), approvalId);
    update.bindValue(QStringLiteral(":hash"), hash);
    if (!update.exec() || update.numRowsAffected() != 1)
        return fail(QStringLiteral("action_changed"));
    emit changed();
    return {{QStringLiteral("ok"), true}, {QStringLiteral("tool"), tool},
            {QStringLiteral("args"), stored}};
}

bool ProactiveCoordinator::finishAction(const QString &actionId, bool ok, const QString &detail)
{
    if (!m_ready) return false;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("UPDATE proactive_actions SET state=:state,detail=:detail,"
                                 "updated_at_ms=:now WHERE id=:id AND state='executing'"));
    query.bindValue(QStringLiteral(":state"), ok ? QStringLiteral("executed")
                                                 : QStringLiteral("failed"));
    query.bindValue(QStringLiteral(":detail"), detail.left(300));
    query.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
    query.bindValue(QStringLiteral(":id"), actionId.trimmed());
    const bool done = query.exec() && query.numRowsAffected() == 1;
    if (done) emit changed();
    return done;
}

QVariantMap ProactiveCoordinator::actionForJob(const QString &jobId, qint64 nowMs) const
{
    if (!m_ready) return {};
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT a.id,a.tool,a.args_json,a.args_hash,a.state,a.detail,"
        "COALESCE(p.state,''),COALESCE(p.expires_at_ms,0) FROM proactive_actions a "
        "LEFT JOIN approvals p ON p.id=a.approval_id WHERE a.job_id=:job"));
    query.bindValue(QStringLiteral(":job"), jobId);
    if (!query.exec() || !query.next()) return {};
    QString state = query.value(4).toString();
    const QString approval = query.value(6).toString();
    const qint64 expires = query.value(7).toLongLong();
    if (state == QLatin1String("pending")) {
        if (approval == QLatin1String("expired")
            || (approval == QLatin1String("pending") && expires <= now))
            state = QStringLiteral("expired");
        else if (approval != QLatin1String("pending"))
            state = QStringLiteral("revoked");
    }
    return {{QStringLiteral("id"), query.value(0).toString()},
            {QStringLiteral("tool"), query.value(1).toString()},
            {QStringLiteral("args"), parseObject(query.value(2).toString()).toVariantMap()},
            {QStringLiteral("hash"), query.value(3).toString()},
            {QStringLiteral("state"), state},
            {QStringLiteral("detail"), query.value(5).toString()},
            {QStringLiteral("expiresAtMs"), expires}};
}

QStringList ProactiveCoordinator::interruptedActions(qint64 minAgeMs, qint64 nowMs) const
{
    QStringList ids;
    if (!m_ready) return ids;
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT id FROM proactive_actions WHERE state='executing' "
                                 "AND updated_at_ms<=:cutoff"));
    query.bindValue(QStringLiteral(":cutoff"), now - qMax<qint64>(0, minAgeMs));
    if (query.exec()) while (query.next()) ids.append(query.value(0).toString());
    return ids;
}

int ProactiveCoordinator::redactExpiredDetails(qint64 nowMs)
{
    if (!m_ready) return -1;
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    struct RetentionPolicy { QString responsibilityId; qint64 cutoffMs; };
    QList<RetentionPolicy> policies;
    QSqlQuery responsibilities(m_db);
    if (!responsibilities.exec(QStringLiteral("SELECT id,spec_json FROM responsibilities"))) {
        m_storageError = sqlError(responsibilities);
        return -1;
    }
    while (responsibilities.next()) {
        bool parsed = false;
        const QJsonObject spec = parseObject(responsibilities.value(1).toString(), &parsed);
        if (!parsed) {
            m_storageError = QStringLiteral("Una responsabilidad del ledger contiene JSON inválido.");
            return -1;
        }
        const int retentionDays = qBound(1, spec.value(QStringLiteral("retentionDays"))
                                             .toInt(kDefaultRetentionDays), 3650);
        policies.append({responsibilities.value(0).toString(), now - retentionDays * kDayMs});
    }
    responsibilities.finish();

    if (!m_db.transaction()) {
        m_storageError = m_db.lastError().text().left(512);
        return -1;
    }
    int redactedRows = 0;
    struct EventDetails { QString id; QString json; QString jobId; QString checkpoint; QString detail; };
    for (const RetentionPolicy &policy : policies) {
        QSqlQuery discardStale(m_db);
        discardStale.prepare(QStringLiteral(
            "UPDATE jobs SET state='discarded',detail='expired_by_retention',lease_owner='', "
            "lease_token='',lease_expires_at_ms=0,updated_at_ms=:now "
            "WHERE responsibility_id=:responsibility AND created_at_ms<=:cutoff "
            "AND state IN ('queued','proposed','deferred','awaiting_approval')"));
        discardStale.bindValue(QStringLiteral(":now"), now);
        discardStale.bindValue(QStringLiteral(":responsibility"), policy.responsibilityId);
        discardStale.bindValue(QStringLiteral(":cutoff"), policy.cutoffMs);
        if (!discardStale.exec()) {
            m_storageError = sqlError(discardStale);
            m_db.rollback();
            return -1;
        }
        redactedRows += discardStale.numRowsAffected();

        QSqlQuery expiredFeedback(m_db);
        expiredFeedback.prepare(QStringLiteral(
            "DELETE FROM job_feedback WHERE job_id IN (SELECT id FROM jobs "
            "WHERE responsibility_id=:responsibility AND created_at_ms<=:cutoff "
            "AND state IN ('completed','failed','discarded','observed','cancelled','uncertain'))"));
        expiredFeedback.bindValue(QStringLiteral(":responsibility"), policy.responsibilityId);
        expiredFeedback.bindValue(QStringLiteral(":cutoff"), policy.cutoffMs);
        if (!expiredFeedback.exec()) {
            m_storageError = sqlError(expiredFeedback);
            m_db.rollback();
            return -1;
        }
        redactedRows += expiredFeedback.numRowsAffected();

        QList<EventDetails> expired;
        QSqlQuery select(m_db);
        select.prepare(QStringLiteral(
            "SELECT e.id,e.event_json,j.id,j.checkpoint_json,j.detail FROM events e "
            "JOIN jobs j ON j.event_id=e.id WHERE e.responsibility_id=:responsibility "
            "AND e.created_at_ms<=:cutoff AND j.state IN "
            "('completed','failed','discarded','observed','cancelled','uncertain')"));
        select.bindValue(QStringLiteral(":responsibility"), policy.responsibilityId);
        select.bindValue(QStringLiteral(":cutoff"), policy.cutoffMs);
        if (!select.exec()) {
            m_storageError = sqlError(select);
            m_db.rollback();
            return -1;
        }
        while (select.next())
            expired.append({select.value(0).toString(), select.value(1).toString(),
                            select.value(2).toString(), select.value(3).toString(),
                            select.value(4).toString()});
        select.finish();

        for (const EventDetails &row : expired) {
            bool parsed = false;
            const QJsonObject oldEvent = parseObject(row.json, &parsed);
            if (!parsed) {
                m_storageError = QStringLiteral("Un evento del ledger contiene JSON inválido.");
                m_db.rollback();
                return -1;
            }
            QJsonObject metadata;
            static const QStringList retainedFields{
                QStringLiteral("id"), QStringLiteral("responsibilityId"),
                QStringLiteral("sourceId"), QStringLiteral("accountId"),
                QStringLiteral("resourceId"), QStringLiteral("sourceVersion"),
                QStringLiteral("occurredAtUtc"), QStringLiteral("dedupeKey"),
                QStringLiteral("kind"), QStringLiteral("actionClass")};
            for (const QString &field : retainedFields)
                if (oldEvent.contains(field)) metadata.insert(field, oldEvent.value(field));
            const QString reducedEvent = jsonText(metadata);
            if (reducedEvent != row.json) {
                QSqlQuery update(m_db);
                update.prepare(QStringLiteral("UPDATE events SET event_json=:json WHERE id=:id"));
                update.bindValue(QStringLiteral(":json"), reducedEvent);
                update.bindValue(QStringLiteral(":id"), row.id);
                if (!update.exec()) {
                    m_storageError = sqlError(update);
                    m_db.rollback();
                    return -1;
                }
                redactedRows += update.numRowsAffected();
            }

            QSqlQuery decisions(m_db);
            decisions.prepare(QStringLiteral("UPDATE decisions SET evidence_json='{}' "
                                              "WHERE event_id=:event AND evidence_json<>'{}'"));
            decisions.bindValue(QStringLiteral(":event"), row.id);
            if (!decisions.exec()) {
                m_storageError = sqlError(decisions);
                m_db.rollback();
                return -1;
            }
            redactedRows += decisions.numRowsAffected();

            QSqlQuery deliveries(m_db);
            deliveries.prepare(QStringLiteral("UPDATE deliveries SET payload_json='{}' "
                                               "WHERE event_id=:event AND payload_json<>'{}'"));
            deliveries.bindValue(QStringLiteral(":event"), row.id);
            if (!deliveries.exec()) {
                m_storageError = sqlError(deliveries);
                m_db.rollback();
                return -1;
            }
            redactedRows += deliveries.numRowsAffected();

            if (row.checkpoint != QLatin1String("{}")
                || (!row.detail.isEmpty()
                    && row.detail != QLatin1String("expired_by_retention"))) {
                QSqlQuery job(m_db);
                job.prepare(QStringLiteral("UPDATE jobs SET checkpoint_json='{}',detail=:detail "
                                            "WHERE id=:id AND (checkpoint_json<>'{}' "
                                            "OR (detail<>'' AND detail<>'expired_by_retention'))"));
                job.bindValue(QStringLiteral(":detail"), QStringLiteral("expired_by_retention"));
                job.bindValue(QStringLiteral(":id"), row.jobId);
                if (!job.exec()) {
                    m_storageError = sqlError(job);
                    m_db.rollback();
                    return -1;
                }
                redactedRows += job.numRowsAffected();
            }
        }

        QSqlQuery approvals(m_db);
        approvals.prepare(QStringLiteral(
            "UPDATE approvals SET state=CASE WHEN state='pending' THEN 'expired' ELSE state END, "
            "action='expired',account_id='',payload_hash='',updated_at_ms=:now "
            "WHERE responsibility_id=:responsibility AND (created_at_ms<=:cutoff OR expires_at_ms<=:now) "
            "AND (state='pending' OR action<>'expired' OR account_id<>'' OR payload_hash<>'')"));
        approvals.bindValue(QStringLiteral(":now"), now);
        approvals.bindValue(QStringLiteral(":responsibility"), policy.responsibilityId);
        approvals.bindValue(QStringLiteral(":cutoff"), policy.cutoffMs);
        if (!approvals.exec()) {
            m_storageError = sqlError(approvals);
            m_db.rollback();
            return -1;
        }
        redactedRows += approvals.numRowsAffected();

        QSqlQuery actions(m_db);
        actions.prepare(QStringLiteral(
            "UPDATE proactive_actions SET state=CASE WHEN state='pending' THEN 'expired' ELSE state END, "
            "args_json='{}',args_hash='',approval_id='',detail='expired_by_retention',updated_at_ms=:now "
            "WHERE responsibility_id=:responsibility AND created_at_ms<=:cutoff AND args_json<>'{}' "
            "AND state<>'executing'"));
        actions.bindValue(QStringLiteral(":now"), now);
        actions.bindValue(QStringLiteral(":responsibility"), policy.responsibilityId);
        actions.bindValue(QStringLiteral(":cutoff"), policy.cutoffMs);
        if (!actions.exec()) {
            m_storageError = sqlError(actions);
            m_db.rollback();
            return -1;
        }
        redactedRows += actions.numRowsAffected();
    }

    if (!m_db.commit()) {
        m_storageError = m_db.lastError().text().left(512);
        m_db.rollback();
        return -1;
    }
    m_storageError.clear();
    if (redactedRows > 0) emit changed();
    return redactedRows;
}

bool ProactiveCoordinator::setSourceCursor(const QString &responsibilityId,
                                            const QString &sourceId,
                                            const QString &cursor,
                                            const QString &lastSuccessUtc)
{
    if (!m_ready || responsibilityId.isEmpty() || sourceId.isEmpty() || cursor.size() > 4096)
        return false;
    const QDateTime lastSuccess = QDateTime::fromString(lastSuccessUtc, Qt::ISODateWithMs);
    if (!lastSuccess.isValid() || !m_db.transaction()) return false;
    const QJsonObject spec = responsibilityJson(responsibilityId);
    bool sourceEnabled = false;
    for (const QJsonValue &value : spec.value(QStringLiteral("sources")).toArray()) {
        const QJsonObject source = value.toObject();
        if (source.value(QStringLiteral("sourceId")).toString() == sourceId
            && source.value(QStringLiteral("enabled")).toBool()
            && source.value(QStringLiteral("authorized")).toBool()) {
            sourceEnabled = true;
            break;
        }
    }
    QSqlQuery global(m_db);
    if (spec.isEmpty() || spec.value(QStringLiteral("state")).toString() != QLatin1String("active")
        || !sourceEnabled || !global.exec(QStringLiteral("SELECT enabled,privacy_suppressed FROM coordinator_state WHERE id=1"))
        || !global.next() || !global.value(0).toBool() || global.value(1).toBool()) {
        m_db.rollback();
        return false;
    }
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("INSERT INTO source_cursors(responsibility_id,source_id,cursor,last_success_utc,error) "
                                  "VALUES(:responsibility,:source,:cursor,:last,'') "
                                  "ON CONFLICT(responsibility_id,source_id) DO UPDATE SET "
                                  "cursor=excluded.cursor,last_success_utc=excluded.last_success_utc,error=''"));
    query.bindValue(QStringLiteral(":responsibility"), responsibilityId);
    query.bindValue(QStringLiteral(":source"), sourceId);
    query.bindValue(QStringLiteral(":cursor"), cursor);
    query.bindValue(QStringLiteral(":last"), lastSuccessUtc);
    const bool ok = query.exec() && m_db.commit();
    if (!ok) m_db.rollback();
    return ok;
}

bool ProactiveCoordinator::setSourceStatus(const QString &responsibilityId,
                                            const QString &sourceId,
                                            const QString &accountId,
                                            const QString &resourceId,
                                            const QString &cursor,
                                            const QString &lastSuccessUtc,
                                            const QString &error)
{
    static const QRegularExpression safeError(QStringLiteral("^[a-z0-9_]{1,96}$"));
    if (!m_ready || responsibilityId.isEmpty() || sourceId.isEmpty()
        || cursor.size() > 4096 || (!error.isEmpty() && !safeError.match(error).hasMatch()))
        return false;
    if (!lastSuccessUtc.isEmpty()
        && !QDateTime::fromString(lastSuccessUtc, Qt::ISODateWithMs).isValid())
        return false;
    if (error.isEmpty() && lastSuccessUtc.isEmpty()) return false;
    const QJsonObject spec = responsibilityJson(responsibilityId);
    if (spec.isEmpty() || spec.value(QStringLiteral("state")).toString() != QLatin1String("active")
        || !authorizedSource(spec, sourceId, accountId, resourceId)
        || !m_globalEnabled || m_privacySuppressed)
        return false;

    if (!m_db.transaction()) return false;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("INSERT INTO source_cursors(responsibility_id,source_id,cursor,last_success_utc,error) "
                                  "VALUES(:responsibility,:source,:cursor,:last,:error) "
                                  "ON CONFLICT(responsibility_id,source_id) DO UPDATE SET "
                                  "cursor=CASE WHEN excluded.cursor<>'' THEN excluded.cursor ELSE source_cursors.cursor END, "
                                  "last_success_utc=CASE WHEN excluded.last_success_utc<>'' "
                                  "THEN excluded.last_success_utc ELSE source_cursors.last_success_utc END, "
                                  "error=excluded.error"));
    query.bindValue(QStringLiteral(":responsibility"), responsibilityId);
    query.bindValue(QStringLiteral(":source"), sourceId);
    query.bindValue(QStringLiteral(":cursor"), cursor.isNull() ? QStringLiteral("") : cursor);
    query.bindValue(QStringLiteral(":last"), lastSuccessUtc.isNull()
                        ? QStringLiteral("") : lastSuccessUtc);
    query.bindValue(QStringLiteral(":error"), error.isNull() ? QStringLiteral("") : error);
    const bool ok = query.exec() && m_db.commit();
    if (!ok) m_db.rollback();
    if (ok) emit changed();
    return ok;
}

QVariantMap ProactiveCoordinator::sourceCursor(const QString &responsibilityId,
                                                const QString &sourceId) const
{
    if (!m_ready) return {};
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT cursor,last_success_utc,error FROM source_cursors "
                                  "WHERE responsibility_id=:responsibility AND source_id=:source"));
    query.bindValue(QStringLiteral(":responsibility"), responsibilityId);
    query.bindValue(QStringLiteral(":source"), sourceId);
    if (!query.exec() || !query.next()) return {};
    return {{QStringLiteral("cursor"), query.value(0).toString()},
            {QStringLiteral("lastSuccessUtc"), query.value(1).toString()},
            {QStringLiteral("error"), query.value(2).toString()}};
}

bool ProactiveCoordinator::recordDelivery(const QString &responsibilityId,
                                           const QString &eventId,
                                           const QString &channel,
                                           const QString &dedupeKey,
                                           const QVariantMap &payload,
                                           bool *duplicateResult)
{
    if (duplicateResult) *duplicateResult = false;
    if (!m_ready || responsibilityId.isEmpty() || eventId.isEmpty()
        || channel.trimmed().isEmpty() || dedupeKey.trimmed().isEmpty())
        return false;
    QSqlQuery ownership(m_db);
    ownership.prepare(QStringLiteral("SELECT 1 FROM events WHERE id=:event AND responsibility_id=:responsibility"));
    ownership.bindValue(QStringLiteral(":event"), eventId);
    ownership.bindValue(QStringLiteral(":responsibility"), responsibilityId);
    if (!ownership.exec() || !ownership.next()) return false;
    QJsonObject safePayload;
    if (!safeEvidence(QJsonObject::fromVariantMap(payload), &safePayload)) return false;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("INSERT OR IGNORE INTO deliveries(id,responsibility_id,event_id,channel,"
                                  "dedupe_key,payload_json,state,created_at_ms) "
                                  "VALUES(:id,:responsibility,:event,:channel,:dedupe,:payload,'queued',:now)"));
    query.bindValue(QStringLiteral(":id"), newId(QStringLiteral("delivery-")));
    query.bindValue(QStringLiteral(":responsibility"), responsibilityId);
    query.bindValue(QStringLiteral(":event"), eventId);
    query.bindValue(QStringLiteral(":channel"), channel.trimmed().left(64));
    query.bindValue(QStringLiteral(":dedupe"), sha256Hex(dedupeKey.trimmed().left(256)));
    query.bindValue(QStringLiteral(":payload"), jsonText(safePayload));
    query.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
    if (!query.exec()) return false;
    const bool duplicate = query.numRowsAffected() == 0;
    if (duplicateResult) *duplicateResult = duplicate;
    emit changed();
    return true;
}

bool ProactiveCoordinator::recordJobFeedback(const QString &jobId, const QString &rating)
{
    const QString normalized = rating.trimmed();
    if (!m_ready || jobId.trimmed().isEmpty()
        || (normalized != QLatin1String("helpful")
            && normalized != QLatin1String("not_helpful")))
        return false;
    QSqlQuery exists(m_db);
    exists.prepare(QStringLiteral("SELECT 1 FROM jobs WHERE id=:id AND state='completed'"));
    exists.bindValue(QStringLiteral(":id"), jobId.trimmed());
    if (!exists.exec() || !exists.next()) return false;

    QSqlQuery upsert(m_db);
    upsert.prepare(QStringLiteral(
        "INSERT INTO job_feedback(job_id,rating,created_at_ms) VALUES(:job,:rating,:now) "
        "ON CONFLICT(job_id) DO UPDATE SET rating=excluded.rating,created_at_ms=excluded.created_at_ms"));
    upsert.bindValue(QStringLiteral(":job"), jobId.trimmed());
    upsert.bindValue(QStringLiteral(":rating"), normalized);
    upsert.bindValue(QStringLiteral(":now"), QDateTime::currentMSecsSinceEpoch());
    if (!upsert.exec()) {
        m_storageError = sqlError(upsert);
        emit storageFailed(m_storageError);
        return false;
    }
    emit changed();
    return true;
}

