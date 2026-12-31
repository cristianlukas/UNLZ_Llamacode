#include "MemoryStore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonObject>
#include <QRegularExpression>
#include <QCryptographicHash>
#include <QLockFile>
#include <QSaveFile>
#include <QSet>
#include <QPair>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <cmath>

namespace {

QString normScope(const QString &s)
{
    const QString v = s.trimmed().toLower();
    if (v == QLatin1String("session") || v == QLatin1String("project")
        || v == QLatin1String("personal"))
        return v;
    return QStringLiteral("project");   // default: lo más útil para coding
}

QString normType(const QString &t)
{
    const QString v = t.trimmed().toLower();
    static const QSet<QString> ok{QStringLiteral("preference"), QStringLiteral("decision"),
                                  QStringLiteral("fact"), QStringLiteral("bug"),
                                  QStringLiteral("skill"),
                                  QStringLiteral("other")};
    return ok.contains(v) ? v : QStringLiteral("fact");
}

// Tokens útiles (lowercase, >=2 chars, únicos) para scoring de keywords.
QStringList terms(const QString &s)
{
    QStringList out;
    const auto parts = s.toLower().split(
        QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}_]+")), Qt::SkipEmptyParts);
    for (const QString &t : parts)
        if (t.size() >= 2 && !out.contains(t)) out << t;
    return out;
}

int estimatedTokens(const QByteArray &utf8)
{
    return qMax(1, (utf8.size() + 1) / 2);
}

int boundedRecallTokenBudget(int requested)
{
    return requested <= 0 ? 4096 : qBound(1, requested, 4096);
}

QString truncateToRecallBudget(const QString &text, int tokenBudget)
{
    const int maxBytes = boundedRecallTokenBudget(tokenBudget) * 2;
    const QByteArray utf8 = text.toUtf8();
    if (utf8.size() <= maxBytes) return text;
    QString result = QString::fromUtf8(utf8.left(maxBytes));
    while (result.toUtf8().size() > maxBytes && !result.isEmpty()) result.chop(1);
    return result;
}

// id corto y estable a partir de content+ts (suficiente para 'forget'/dedupe).
QString makeId(const QString &content, const QString &ts)
{
    const QByteArray h = QCryptographicHash::hash(
        (content + QLatin1Char('|') + ts).toUtf8(), QCryptographicHash::Sha1);
    return QString::fromLatin1(h.toHex().left(8));
}

bool ignoredDir(const QString &name)
{
    static const QSet<QString> ignored{
        QStringLiteral("node_modules"), QStringLiteral(".git"), QStringLiteral("build"),
        QStringLiteral("build2"), QStringLiteral("dist"), QStringLiteral(".venv"),
        QStringLiteral("venv"), QStringLiteral("__pycache__"), QStringLiteral(".next"),
        QStringLiteral(".turbo"), QStringLiteral("coverage"), QStringLiteral("target"),
        QStringLiteral(".cache"), QStringLiteral(".llamacode"), QStringLiteral(".idea"),
        QStringLiteral(".vs"),
        QStringLiteral(".gradle"), QStringLiteral("bin"), QStringLiteral("obj")};
    return ignored.contains(name);
}

QVector<QPair<QString, QString>> textCorpus(const QString &root, int maxFiles)
{
    QVector<QPair<QString, QString>> out;
    QStringList stack{root};
    const QDir base(root);
    while (!stack.isEmpty() && out.size() < maxFiles) {
        const QDir dir(stack.takeLast());
        const QFileInfoList entries = dir.entryInfoList(
            QDir::NoDotAndDotDot | QDir::Files | QDir::Dirs, QDir::Name);
        for (const QFileInfo &info : entries) {
            if (info.isDir()) {
                if (!ignoredDir(info.fileName())) stack << info.absoluteFilePath();
                continue;
            }
            if (info.size() > 1024 * 1024) continue;
            QFile file(info.absoluteFilePath());
            if (!file.open(QIODevice::ReadOnly)) continue;
            const QByteArray raw = file.read(1024 * 1024);
            if (raw.contains('\0')) continue;
            out.append({base.relativeFilePath(info.absoluteFilePath()),
                        QString::fromUtf8(raw)});
        }
    }
    return out;
}

}  // namespace

namespace MemoryStore {

QString jsonlPath(const QString &cwd)
{
    return QDir::cleanPath(cwd + QStringLiteral("/.llamacode/memory.jsonl"));
}

QString personalJsonlPath()
{
    QString root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (root.isEmpty()) root = QDir::homePath() + QStringLiteral("/.llamacode");
    return QDir::cleanPath(root + QStringLiteral("/memory/personal.jsonl"));
}

QString episodeKeyForSession(const QString &sessionId)
{
    const QString id = sessionId.trimmed();
    if (id.isEmpty() || id.size() > 128) return {};
    return QString::fromLatin1(QCryptographicHash::hash(
        id.toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
}

static QString pathForScope(const QString &cwd, const QString &scope)
{
    return normScope(scope) == QLatin1String("personal")
        ? personalJsonlPath() : jsonlPath(cwd);
}

static QString legacyPathForProject(const QString &cwd)
{
    return QDir::cleanPath(cwd + QStringLiteral("/.llamacode/memory.md"));
}

int redactExpired(const QString &cwd, qint64 nowMs, const QString &scope)
{
    if (cwd.trimmed().isEmpty()) return -1;
    const QString path = pathForScope(cwd, scope);
    if (!QFile::exists(path)) return 0;
    QLockFile lock(path + QStringLiteral(".lock"));
    lock.setStaleLockTime(10 * 60 * 1000);
    if (!lock.tryLock(5000)) return -1;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return -1;
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    const QString scopeFilter = scope.trimmed().toLower();
    QVector<QJsonObject> rows;
    int redacted = 0;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.isEmpty()) continue;
        QJsonParseError parseError{};
        const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) return -1;
        QJsonObject row = document.object();
        const qint64 expiresAt = static_cast<qint64>(
            row.value(QStringLiteral("expiresAt")).toDouble(0));
        const bool inScope = scopeFilter.isEmpty()
            || row.value(QStringLiteral("scope")).toString() == scopeFilter;
        if (inScope && expiresAt > 0 && expiresAt <= now
            && !row.contains(QStringLiteral("retentionExpiredAt"))) {
            const QString oldId = row.value(QStringLiteral("id")).toString();
            row = QJsonObject{
                {QStringLiteral("id"), QUuid::createUuid().toString(QUuid::WithoutBraces)},
                {QStringLiteral("scope"), row.value(QStringLiteral("scope"))},
                {QStringLiteral("content"), QStringLiteral("[Contenido redactado por retención]")},
                {QStringLiteral("stale"), true},
                {QStringLiteral("retentionExpiredAt"), static_cast<double>(now)},
                {QStringLiteral("retentionExpiredIdHash"), QString::fromLatin1(
                    QCryptographicHash::hash(oldId.toUtf8(), QCryptographicHash::Sha256)
                        .toHex().left(16))}};
            ++redacted;
        }
        rows.append(row);
    }
    file.close();
    if (redacted == 0) return 0;

    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) return -1;
    for (const QJsonObject &row : std::as_const(rows)) {
        out.write(QJsonDocument(row).toJson(QJsonDocument::Compact));
        out.write("\n");
    }
    return out.commit() ? redacted : -1;
}

QString save(const QString &cwd, const QString &content, const QString &scope,
             const QString &type, double confidence, const QString &source,
             double importance, double surprise, const QString &verification,
             const QString &supersedes, int retentionDays, bool mirrorLegacy,
             bool *legacyMirrorFailed, const QString &idempotencyKey,
             qint64 retentionExpiresAtMs, const QString &episodeSessionId)
{
    if (legacyMirrorFailed) *legacyMirrorFailed = false;
    if (cwd.trimmed().isEmpty()) return QStringLiteral("[memory save: cwd vacío]");
    const QString text = content.trimmed();
    if (text.isEmpty()) return QStringLiteral("[memory save: 'content' vacío]");
    if (retentionDays < 0 || retentionDays > 3650)
        return QStringLiteral("[memory save: retention_days debe ser 0 o estar entre 1 y 3650]");
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (retentionExpiresAtMs > 0
        && (retentionDays < 1 || retentionExpiresAtMs <= nowMs
            || retentionExpiresAtMs > nowMs + retentionDays * 24LL * 60 * 60 * 1000))
        return QStringLiteral("[memory save: fecha absoluta de retención inválida]");
    const QString normalizedScope = normScope(scope);
    const QString normalizedIdempotencyKey = idempotencyKey.trimmed();
    if (normalizedIdempotencyKey.size() > 1024
        || (!idempotencyKey.isEmpty() && normalizedIdempotencyKey.isEmpty()))
        return QStringLiteral("[memory save: clave de idempotencia inválida]");
    if (redactExpired(cwd, 0, normScope(scope)) < 0)
        return QStringLiteral("[memory save: no se pudo aplicar la retención vencida]");

    const QString path = pathForScope(cwd, scope);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QLockFile lock(path + QStringLiteral(".lock"));
    lock.setStaleLockTime(10 * 60 * 1000);
    if (!lock.tryLock(5000))
        return QStringLiteral("[memory save: memoria ocupada por otra sesión]");

    QString idempotencyHash;
    if (!normalizedIdempotencyKey.isEmpty()) {
        const QByteArray key = (normalizedScope + QLatin1Char('|')
                                + normalizedIdempotencyKey).toUtf8();
        idempotencyHash = QString::fromLatin1(
            QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex());
        QFile existing(path);
        if (existing.exists() && !existing.open(QIODevice::ReadOnly | QIODevice::Text))
            return QStringLiteral("[memory save: no se pudo revisar la clave de idempotencia]");
        while (existing.isOpen() && !existing.atEnd()) {
            const QByteArray line = existing.readLine().trimmed();
            if (line.isEmpty()) continue;
            QJsonParseError parseError{};
            const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
            if (parseError.error != QJsonParseError::NoError || !document.isObject())
                return QStringLiteral("[memory save: JSONL inválido al revisar idempotencia]");
            const QJsonObject row = document.object();
            if (row.value(QStringLiteral("idempotencyKeyHash")).toString() == idempotencyHash
                && !row.value(QStringLiteral("stale")).toBool()) {
                const QString savedId = row.value(QStringLiteral("id")).toString();
                return QStringLiteral("[memoria guardada · id=%1 scope=%2 type=%3]")
                    .arg(savedId, normalizedScope, normType(type));
            }
        }
    }

    const QString ts = QDateTime::currentDateTime().toString(Qt::ISODate);
    const QString id = makeId(text, ts);
    QJsonObject fact{
        {QStringLiteral("id"), id},
        {QStringLiteral("content"), text},
        {QStringLiteral("scope"), normScope(scope)},
        {QStringLiteral("type"), normType(type)},
        {QStringLiteral("confidence"), qBound(0.0, confidence <= 0.0 ? 0.8 : confidence, 1.0)},
        {QStringLiteral("source"), source.trimmed().isEmpty() ? QStringLiteral("agent")
                                                              : source.trimmed()},
        {QStringLiteral("importance"), qBound(0.0, importance, 1.0)},
        {QStringLiteral("surprise"), qBound(0.0, surprise, 1.0)},
        {QStringLiteral("verification"), verification.trimmed().isEmpty()
             ? QStringLiteral("inferred") : verification.trimmed().toLower()},
        {QStringLiteral("useCount"), 0},
        {QStringLiteral("ts"), ts}};
    if (retentionDays > 0) {
        fact.insert(QStringLiteral("retentionDays"), retentionDays);
        fact.insert(QStringLiteral("expiresAt"), static_cast<double>(retentionExpiresAtMs > 0
            ? retentionExpiresAtMs : nowMs + retentionDays * 24LL * 60 * 60 * 1000));
    }
    if (!idempotencyHash.isEmpty())
        fact.insert(QStringLiteral("idempotencyKeyHash"), idempotencyHash);
    if (!supersedes.trimmed().isEmpty())
        fact.insert(QStringLiteral("supersedes"), supersedes.trimmed());
    if (normalizedScope == QLatin1String("project")) {
        const QString episodeKey = episodeKeyForSession(episodeSessionId);
        if (!episodeKey.isEmpty()) fact.insert(QStringLiteral("episodeKey"), episodeKey);
    }

    QFile f(path);
    // Supersesión explícita: conservar audit trail, pero impedir que la versión
    // reemplazada vuelva a recuperarse junto con la corrección.
    if (!supersedes.trimmed().isEmpty() && f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QVector<QJsonObject> rows;
        bool changed = false;
        while (!f.atEnd()) {
            const QJsonObject row = QJsonDocument::fromJson(f.readLine().trimmed()).object();
            if (row.isEmpty()) continue;
            QJsonObject updated = row;
            if (row.value(QStringLiteral("id")).toString() == supersedes.trimmed()
                && !row.value(QStringLiteral("stale")).toBool(false)) {
                updated.insert(QStringLiteral("stale"), true);
                updated.insert(QStringLiteral("supersededBy"), id);
                changed = true;
            }
            rows.append(updated);
        }
        f.close();
        if (changed) {
            QSaveFile rewritten(path);
            if (!rewritten.open(QIODevice::WriteOnly | QIODevice::Text))
                return QStringLiteral("[no se pudo reescribir la memoria: %1]").arg(path);
            for (const QJsonObject &row : std::as_const(rows)) {
                rewritten.write(QJsonDocument(row).toJson(QJsonDocument::Compact));
                rewritten.write("\n");
            }
            if (!rewritten.commit())
                return QStringLiteral("[no se pudo confirmar la memoria: %1]").arg(path);
        }
    }
    if (!f.open(QIODevice::Append | QIODevice::Text))
        return QStringLiteral("[no se pudo escribir la memoria: %1]").arg(path);
    f.write(QJsonDocument(fact).toJson(QJsonDocument::Compact));
    f.write("\n");
    f.close();
    const QString saved = QStringLiteral("[memoria guardada · id=%1 scope=%2 type=%3]")
        .arg(id, fact.value(QStringLiteral("scope")).toString(),
             fact.value(QStringLiteral("type")).toString());
    if (mirrorLegacy && retentionDays == 0
        && normScope(scope) == QLatin1String("project")
        && !appendLegacy(cwd, text, QDateTime::currentDateTime().toString(Qt::ISODate), scope)) {
        if (legacyMirrorFailed) *legacyMirrorFailed = true;
        return saved + QStringLiteral(" [aviso: el espejo legacy no se pudo actualizar]");
    }
    return saved;
}

QJsonArray episodeFactsForGrouping(const QString &cwd, int maxRows)
{
    if (cwd.trimmed().isEmpty()) return {};
    maxRows = qBound(1, maxRows, 256);
    if (redactExpired(cwd, 0, QStringLiteral("project")) < 0) return {};
    QFile file(jsonlPath(cwd));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)
        || file.size() > 16 * 1024 * 1024)
        return {};

    static const QRegularExpression validEpisodeKey(QStringLiteral("^[a-f0-9]{16}$"));
    static const QSet<QString> allowedTypes{
        QStringLiteral("decision"), QStringLiteral("bug"),
        QStringLiteral("skill"), QStringLiteral("preference")};
    QJsonArray result;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine(64 * 1024 + 1);
        if (line.size() > 64 * 1024) return {};
        if (line.trimmed().isEmpty()) continue;
        QJsonParseError parseError{};
        const QJsonDocument document = QJsonDocument::fromJson(line.trimmed(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) return {};
        const QJsonObject row = document.object();
        const QString content = row.value(QStringLiteral("content")).toString().trimmed();
        const QString source = row.value(QStringLiteral("source")).toString();
        const QString type = row.value(QStringLiteral("type")).toString();
        const QString verification = row.value(QStringLiteral("verification")).toString();
        const QString episodeKey = row.value(QStringLiteral("episodeKey")).toString();
        if (row.value(QStringLiteral("stale")).toBool()
            || row.value(QStringLiteral("scope")).toString() != QLatin1String("project")
            || !source.startsWith(QLatin1String("consolidation+"))
            || !allowedTypes.contains(type)
            || (verification != QLatin1String("user") && verification != QLatin1String("tool"))
            || !validEpisodeKey.match(episodeKey).hasMatch()
            || !isSafeConsolidationText(content))
            continue;
        result.append(QJsonObject{{QStringLiteral("id"), row.value(QStringLiteral("id"))},
                                  {QStringLiteral("content"), content},
                                  {QStringLiteral("type"), type},
                                  {QStringLiteral("episodeKey"), episodeKey}});
        if (result.size() > maxRows) result.removeAt(0);
    }
    return result;
}

bool appendLegacy(const QString &cwd, const QString &content, const QString &timestamp,
                  const QString &scope)
{
    if (cwd.trimmed().isEmpty() || content.trimmed().isEmpty()) return false;
    // memory.md no representa scopes globales ni efímeros. Guardarlos ahí
    // filtraría hechos personales o de sesión al contexto del proyecto.
    if (normScope(scope) != QLatin1String("project")) return true;
    const QString path = legacyPathForProject(cwd);
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QLockFile lock(path + QStringLiteral(".lock"));
    lock.setStaleLockTime(10 * 60 * 1000);
    if (!lock.tryLock(5000)) return false;
    QFile file(path);
    if (!file.open(QIODevice::Append | QIODevice::Text)) return false;
    const QByteArray line = QStringLiteral("- (%1) %2\n")
        .arg(timestamp.trimmed(), content.trimmed()).toUtf8();
    return file.write(line) == line.size() && file.flush();
}

QJsonArray recallFacts(const QString &cwd, const QString &query,
                       const QString &scope, int k, int tokenBudget,
                       const QString &sourcePrefix)
{
    if (cwd.trimmed().isEmpty()) return {};
    if (k <= 0) k = 8;
    k = qBound(1, k, 30);
    if (redactExpired(cwd, 0, scope) < 0) return {};
    const QString path = pathForScope(cwd, scope);

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return {};

    const QString scopeFilter = scope.trimmed().toLower();
    const QString requiredSourcePrefix = sourcePrefix.trimmed();
    const QStringList qterms = terms(query);

    struct Row { QJsonObject obj; double score; };
    QVector<Row> rows;
    while (!f.atEnd()) {
        const QByteArray line = f.readLine().trimmed();
        if (line.isEmpty()) continue;
        const QJsonObject o = QJsonDocument::fromJson(line).object();
        if (o.isEmpty()) continue;
        if (o.value(QStringLiteral("stale")).toBool(false)) continue;   // olvidado
        if (!scopeFilter.isEmpty()
            && o.value(QStringLiteral("scope")).toString() != scopeFilter)
            continue;
        if (!requiredSourcePrefix.isEmpty()
            && !o.value(QStringLiteral("source")).toString().startsWith(requiredSourcePrefix))
            continue;

        // Score: solapamiento de keywords + sesgo por confianza y recencia.
        double score = 0.0;
        if (!qterms.isEmpty()) {
            const QString hay = o.value(QStringLiteral("content")).toString().toLower();
            int hits = 0;
            for (const QString &t : qterms)
                if (hay.contains(t)) ++hits;
            if (hits == 0) continue;                    // sin query-match → descartar
            score = double(hits) / qterms.size();
        }
        score += 0.08 * o.value(QStringLiteral("confidence")).toDouble(0.8);
        score += 0.14 * o.value(QStringLiteral("importance")).toDouble(0.0);
        score += 0.10 * o.value(QStringLiteral("surprise")).toDouble(0.0);
        const QString verification = o.value(QStringLiteral("verification")).toString();
        if (verification == QLatin1String("user") || verification == QLatin1String("test")
            || verification == QLatin1String("tool"))
            score += 0.08;
        // Recencia: decae con la antigüedad (media vida ~30 días).
        const QDateTime ts = QDateTime::fromString(
            o.value(QStringLiteral("ts")).toString(), Qt::ISODate);
        if (ts.isValid()) {
            const double days = ts.daysTo(QDateTime::currentDateTime());
            score += 0.10 * std::pow(0.5, qMax(0.0, days) / 30.0);
        }
        rows.append({o, score});
    }
    f.close();

    std::stable_sort(rows.begin(), rows.end(),
                     [](const Row &a, const Row &b) { return a.score > b.score; });

    QJsonArray out;
    const int budget = boundedRecallTokenBudget(tokenBudget);
    int usedTokens = 0;
    for (int i = 0; i < rows.size() && i < k; ++i) {
        QJsonObject o = rows[i].obj;
        o.remove(QStringLiteral("episodeKey"));
        o.insert(QStringLiteral("_score"), rows[i].score);
        const int itemTokens = estimatedTokens(
            QJsonDocument(o).toJson(QJsonDocument::Compact));
        if (usedTokens + itemTokens > budget) continue;
        usedTokens += itemTokens;
        out.append(o);
    }
    return out;
}

QString recall(const QString &cwd, const QString &query, const QString &scope, int k,
               int tokenBudget, const QString &sourcePrefix)
{
    const QJsonArray rows = recallFacts(cwd, query, scope, k, tokenBudget, sourcePrefix);
    const int budget = boundedRecallTokenBudget(tokenBudget);
    if (rows.isEmpty()) {
        const QString empty = query.isEmpty() ? QStringLiteral("[memoria estructurada vacía]")
            : QStringLiteral("[sin hechos para: %1]").arg(query.left(160));
        return truncateToRecallBudget(empty, budget);
    }

    QStringList out;
    int usedTokens = 0;
    for (const QJsonValue &value : rows) {
        const QJsonObject o = value.toObject();
        const QString src = o.value(QStringLiteral("source")).toString();
        const QString id = o.value(QStringLiteral("id")).toString();
        QString line = QStringLiteral("- [%1/%2] %3")
                   .arg(o.value(QStringLiteral("scope")).toString(),
                        o.value(QStringLiteral("type")).toString(),
                        o.value(QStringLiteral("content")).toString());
        // Provenance compacta para trazabilidad (id + fuente).
        QStringList meta;
        if (!id.isEmpty()) meta << QStringLiteral("id=%1").arg(id);
        if (!src.isEmpty()) meta << QStringLiteral("src=%1").arg(src);
        if (!meta.isEmpty()) line += QStringLiteral("  (%1)").arg(meta.join(QLatin1String(", ")));
        const int lineTokens = estimatedTokens(line.toUtf8() + QByteArray(1, '\n'));
        if (usedTokens + lineTokens > budget) continue;
        usedTokens += lineTokens;
        out << line;
    }
    if (out.isEmpty()) return QStringLiteral("[recall limitado por presupuesto]");
    return truncateToRecallBudget(out.join(QLatin1Char('\n')), budget);
}

QVector<ClaimEvidence> verifyClaims(const QString &cwd, const QStringList &claims,
                                    const QString &root, int maxFiles,
                                    bool includeMemory)
{
    const QString rootAbs = root.trimmed().isEmpty() ? cwd : root;
    const QVector<QPair<QString, QString>> files = textCorpus(rootAbs, qBound(1, maxFiles, 20000));
    QVector<QPair<QString, QString>> corpus = files;
    if (includeMemory) {
        const QString memory = recall(cwd, QString(), QString(), 30);
        if (!memory.isEmpty() && !memory.startsWith(QLatin1String("[memoria estructurada vacía]")))
            corpus.prepend({QStringLiteral("memoria"), memory});
    }

    QVector<ClaimEvidence> out;
    out.reserve(claims.size());
    for (const QString &claim : claims) {
        ClaimEvidence evidence;
        evidence.claim = claim.trimmed();
        QStringList claimTerms;
        for (const QString &term : evidence.claim.toLower().split(
                 QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}_]+")), Qt::SkipEmptyParts)) {
            if (term.size() >= 3 && !claimTerms.contains(term)) claimTerms << term;
        }
        if (claimTerms.isEmpty()) {
            evidence.status = QStringLiteral("unaccredited");
            out.append(evidence);
            continue;
        }

        for (const auto &fragment : corpus) {
            const QString haystack = fragment.second.toLower();
            int hits = 0;
            for (const QString &term : claimTerms)
                if (haystack.contains(term)) ++hits;
            const double coverage = double(hits) / claimTerms.size();
            if (coverage > evidence.coverage) {
                evidence.coverage = coverage;
                evidence.where = fragment.first;
            }
            if (evidence.coverage >= 0.99) break;
        }
        if (evidence.coverage >= 0.8)
            evidence.status = QStringLiteral("accredited");
        else if (evidence.coverage >= 0.4)
            evidence.status = QStringLiteral("partial");
        else
            evidence.status = QStringLiteral("unaccredited");
        out.append(evidence);
    }
    return out;
}

bool isSafeConsolidationText(const QString &text)
{
    const QString candidate = text.trimmed();
    if (candidate.size() < 8 || candidate.size() > 512
        || candidate.contains(QRegularExpression(QStringLiteral("[\\x00-\\x1F\\x7F]"))))
        return false;

    static const QRegularExpression secretMarker(
        QStringLiteral("(?i)(?:\\b(password|passwd|secret|secreto|api[_ -]?key|authorization)\\b"
                       "|contraseña|contrasena)(?:\\s+(?:is|es)\\b|\\s*[:=])"
                       "|\\btoken\\b(?:\\s+(?:is|es)\\b|\\s*[:=])"));
    static const QRegularExpression bearerToken(
        QStringLiteral("(?i)\\bbearer\\s+[a-z0-9._~+/-]{12,}=?"));
    if (candidate.contains(secretMarker) || candidate.contains(bearerToken)
        || candidate.contains(QStringLiteral("-----BEGIN "), Qt::CaseInsensitive))
        return false;
    return true;
}

QString verifiedUserQuote(const QString &quote, const QStringList &userMessages)
{
    const QString candidate = quote.trimmed();
    if (!isSafeConsolidationText(candidate)) return {};

    for (const QString &message : userMessages) {
        if (message.contains(candidate)) return candidate;
    }
    return {};
}

QString forget(const QString &cwd, const QString &query, const QString &scope,
               const QString &mode, int *structuredChanged, int *legacyLinesChanged)
{
    if (structuredChanged) *structuredChanged = 0;
    if (legacyLinesChanged) *legacyLinesChanged = 0;
    if (cwd.trimmed().isEmpty()) return QStringLiteral("[forget: cwd vacío]");
    const QString normalizedMode = mode.trimmed().toLower();
    if (!normalizedMode.isEmpty() && normalizedMode != QLatin1String("stale")
        && normalizedMode != QLatin1String("delete"))
        return QStringLiteral("[forget: modo inválido]");
    const QString path = pathForScope(cwd, scope);
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return QStringLiteral("[forget: no se pudo preparar el almacén]");
    QLockFile lock(path + QStringLiteral(".lock"));
    lock.setStaleLockTime(10 * 60 * 1000);
    if (!lock.tryLock(5000))
        return QStringLiteral("[forget: memoria ocupada por otra sesión]");
    QFile f(path);
    const bool hasStructuredStore = QFileInfo::exists(path);
    if (hasStructuredStore && !f.open(QIODevice::ReadOnly | QIODevice::Text))
        return QStringLiteral("[forget: no se pudo leer la memoria estructurada]");

    const QString scopeFilter = scope.trimmed().toLower();
    const QStringList qterms = terms(query);
    if (qterms.isEmpty() && scopeFilter.isEmpty())
        return QStringLiteral("[forget: pasá 'query' y/o 'scope' para no borrar todo]");

    const bool del = normalizedMode == QLatin1String("delete");

    QVector<QJsonObject> kept;     // lo que sobrevive (para mode=delete)
    QVector<QJsonObject> all;      // todo (para mode=stale, reescribe con flag)
    int structuredRowsChanged = 0;
    while (hasStructuredStore && !f.atEnd()) {
        const QByteArray l = f.readLine().trimmed();
        if (l.isEmpty()) continue;
        QJsonParseError parseError{};
        const QJsonDocument document = QJsonDocument::fromJson(l, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject())
            return QStringLiteral("[forget: memoria estructurada ilegible; operación cancelada]");
        QJsonObject o = document.object();
        if (o.isEmpty())
            return QStringLiteral("[forget: memoria estructurada inválida; operación cancelada]");

        bool hit = true;
        if (!scopeFilter.isEmpty()
            && o.value(QStringLiteral("scope")).toString() != scopeFilter)
            hit = false;
        if (hit && !qterms.isEmpty()) {
            const QString hay = o.value(QStringLiteral("content")).toString().toLower();
            hit = std::any_of(qterms.cbegin(), qterms.cend(),
                              [&](const QString &t) { return hay.contains(t); });
        }
        if (hit) {
            if (del) {
                ++structuredRowsChanged;                  // delete también purga stale
                continue;
            }
            if (o.value(QStringLiteral("stale")).toBool(false)) {
                kept.append(o);
                all.append(o);
                continue;
            }
            ++structuredRowsChanged;
            o.insert(QStringLiteral("stale"), true);        // stale: lo marcamos
        }
        kept.append(o);
        all.append(o);
    }
    if (hasStructuredStore) f.close();

    int legacyLinesDeleted = 0;
    // memory.md sólo contiene memoria legacy del proyecto. No debe tocarse al
    // borrar hechos session/personal ni al operar sobre el almacén personal.
    const bool legacyScope = scopeFilter.isEmpty() || scopeFilter == QLatin1String("project");
    if (del && legacyScope) {
        const QString legacyPath = legacyPathForProject(cwd);
        if (QFileInfo::exists(legacyPath)) {
            QLockFile legacyLock(legacyPath + QStringLiteral(".lock"));
            legacyLock.setStaleLockTime(10 * 60 * 1000);
            if (!legacyLock.tryLock(5000))
                return QStringLiteral("[forget: memory.md está ocupada; se conservó sin modificar]");
            QFile legacy(legacyPath);
            if (!legacy.open(QIODevice::ReadOnly | QIODevice::Text))
                return QStringLiteral("[forget: no se pudo leer memory.md]");
            QStringList keptLines;
            while (!legacy.atEnd()) {
                const QString line = QString::fromUtf8(legacy.readLine());
                const QString lower = line.toLower();
                const bool hit = qterms.isEmpty()
                    || std::any_of(qterms.cbegin(), qterms.cend(),
                                   [&](const QString &term) { return lower.contains(term); });
                if (hit) ++legacyLinesDeleted;
                else keptLines.append(line);
            }
            legacy.close();
            if (legacyLinesDeleted > 0) {
                QSaveFile rewritten(legacyPath);
                if (!rewritten.open(QIODevice::WriteOnly | QIODevice::Text))
                    return QStringLiteral("[forget: no se pudo preparar memory.md para reescritura]");
                for (const QString &line : std::as_const(keptLines)) {
                    if (rewritten.write(line.toUtf8()) != line.toUtf8().size())
                        return QStringLiteral("[forget: escritura incompleta de memory.md]");
                }
                if (!rewritten.commit())
                    return QStringLiteral("[forget: no se pudo confirmar el borrado de memory.md]");
                if (legacyLinesChanged) *legacyLinesChanged = legacyLinesDeleted;
            }
        }
    }

    if (structuredRowsChanged == 0 && legacyLinesDeleted == 0)
        return hasStructuredStore ? QStringLiteral("[forget: nada coincide]")
                                  : QStringLiteral("[memoria estructurada vacía]");

    if (structuredRowsChanged > 0) {
        const QVector<QJsonObject> &outRows = del ? kept : all;
        QSaveFile outFile(path);
        if (!outFile.open(QIODevice::WriteOnly | QIODevice::Text))
            return QStringLiteral("[forget: no se pudo reescribir la memoria estructurada]");
        for (const QJsonObject &o : outRows) {
            outFile.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
            outFile.write("\n");
        }
        if (!outFile.commit())
            return QStringLiteral("[forget: no se pudo confirmar la memoria estructurada]");
    }
    if (structuredChanged) *structuredChanged = structuredRowsChanged;
    if (legacyLinesChanged) *legacyLinesChanged = legacyLinesDeleted;
    return QStringLiteral("[olvidados %1 hecho(s), %2 línea(s) legacy · modo=%3]")
        .arg(structuredRowsChanged).arg(legacyLinesDeleted)
        .arg(del ? QStringLiteral("delete") : QStringLiteral("stale"));
}

namespace {

// Peso por tipo: las decisiones/preferencias valen más que un 'fact' suelto.
double typeWeight(const QString &t)
{
    if (t == QLatin1String("decision") || t == QLatin1String("preference")) return 1.0;
    if (t == QLatin1String("skill")) return 0.95;
    if (t == QLatin1String("bug")) return 0.9;
    if (t == QLatin1String("fact")) return 0.7;
    return 0.5;   // other
}

// VALOR de un hecho en [0..~1]: tipo · confianza · recencia. Sube con utilidad.
double factValue(const QJsonObject &o)
{
    const double conf = o.value(QStringLiteral("confidence")).toDouble(0.8);
    const double importance = o.value(QStringLiteral("importance")).toDouble(0.0);
    const double surprise = o.value(QStringLiteral("surprise")).toDouble(0.0);
    double rec = 0.5;
    const QDateTime ts = QDateTime::fromString(
        o.value(QStringLiteral("ts")).toString(), Qt::ISODate);
    if (ts.isValid()) {
        const double days = ts.daysTo(QDateTime::currentDateTime());
        rec = std::pow(0.5, qMax(0.0, days) / 30.0);   // media vida 30 días
    }
    const QString type = o.value(QStringLiteral("type")).toString();
    const QString verification = o.value(QStringLiteral("verification")).toString();
    if ((type == QLatin1String("preference") || type == QLatin1String("decision")
         || type == QLatin1String("skill"))
        && (verification == QLatin1String("user") || verification == QLatin1String("test")
            || verification == QLatin1String("tool")))
        rec = qMax(rec, 0.85);
    return typeWeight(type) * (0.4 + 0.6 * conf) * (0.4 + 0.6 * rec)
           + 0.25 * importance + 0.15 * surprise;
}

// COSTO MDL: largo del content normalizado a un "presupuesto" de ~240 chars.
// Texto corto ~0; un párrafo largo penaliza fuerte (paga sus bits).
double lenCost(const QJsonObject &o)
{
    const int len = o.value(QStringLiteral("content")).toString().size();
    return len / 240.0;
}

// Jaccard de keywords entre dos hechos (para detectar casi-duplicados).
double jaccard(const QSet<QString> &a, const QSet<QString> &b)
{
    if (a.isEmpty() || b.isEmpty()) return 0.0;
    int inter = 0;
    for (const QString &t : a) if (b.contains(t)) ++inter;
    const int uni = a.size() + b.size() - inter;
    return uni > 0 ? double(inter) / uni : 0.0;
}

}  // namespace

QString prune(const QString &cwd, const QString &scope, int maxKeep,
              const QString &mode, bool dryRun)
{
    if (cwd.trimmed().isEmpty()) return QStringLiteral("[prune: cwd vacío]");
    if (maxKeep <= 0) maxKeep = 50;
    maxKeep = qBound(1, maxKeep, 1000);

    const QString path = pathForScope(cwd, scope);
    QLockFile lock(path + QStringLiteral(".lock"));
    lock.setStaleLockTime(10 * 60 * 1000);
    if (!lock.tryLock(5000))
        return QStringLiteral("[prune: memoria ocupada por otra sesión]");
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return QStringLiteral("[memoria estructurada vacía]");

    const QString scopeFilter = scope.trimmed().toLower();

    struct Row {
        QJsonObject obj;
        QSet<QString> kw;
        double net = 0.0;       // valor - costo - redundancia
        bool inScope = false;   // candidato a poda
        QString why;            // motivo si se evicta
        bool evict = false;
    };
    QVector<Row> rows;
    while (!f.atEnd()) {
        const QByteArray l = f.readLine().trimmed();
        if (l.isEmpty()) continue;
        QJsonObject o = QJsonDocument::fromJson(l).object();
        if (o.isEmpty()) continue;
        Row r;
        r.obj = o;
        const bool stale = o.value(QStringLiteral("stale")).toBool(false);
        r.inScope = !stale
            && (scopeFilter.isEmpty()
                || o.value(QStringLiteral("scope")).toString() == scopeFilter);
        if (r.inScope) {
            const auto ts = terms(o.value(QStringLiteral("content")).toString());
            r.kw = QSet<QString>(ts.cbegin(), ts.cend());
            r.net = factValue(o) - 0.15 * lenCost(o);
        }
        rows.append(r);
    }
    f.close();

    // Redundancia: entre casi-duplicados (jaccard alto) penalizamos al de menor
    // valor → conserva el que "comprime mejor" la misma info.
    for (int i = 0; i < rows.size(); ++i) {
        if (!rows[i].inScope) continue;
        for (int j = i + 1; j < rows.size(); ++j) {
            if (!rows[j].inScope) continue;
            if (jaccard(rows[i].kw, rows[j].kw) < 0.6) continue;
            Row &lo = rows[i].net <= rows[j].net ? rows[i] : rows[j];
            lo.evict = true;
            lo.why = QStringLiteral("redundante");
        }
    }

    // Orden por valor neto desc; lo que cae bajo el presupuesto maxKeep se evicta.
    QVector<int> idx;
    for (int i = 0; i < rows.size(); ++i) if (rows[i].inScope) idx.append(i);
    std::stable_sort(idx.begin(), idx.end(),
                     [&](int a, int b) { return rows[a].net > rows[b].net; });
    int kept = 0;
    for (int rank = 0; rank < idx.size(); ++rank) {
        Row &r = rows[idx[rank]];
        if (r.evict) continue;                    // ya marcado por redundancia
        if (kept < maxKeep) { ++kept; continue; }
        r.evict = true;
        r.why = QStringLiteral("excede presupuesto");
    }

    int evicted = 0;
    QStringList sample;
    for (const Row &r : rows) if (r.evict) {
        ++evicted;
        if (sample.size() < 5)
            sample << QStringLiteral("  ✗ %1 (%2)")
                .arg(r.obj.value(QStringLiteral("content")).toString().left(60), r.why);
    }

    if (evicted == 0)
        return QStringLiteral("[prune: nada que podar · %1 hecho(s) dentro del presupuesto]")
            .arg(kept);

    const QString report = QStringLiteral("[prune%1: %2 evicto(s), %3 conservado(s)]\n")
        .arg(dryRun ? QStringLiteral(" dry-run") : QString()).arg(evicted).arg(kept)
        + sample.join(QLatin1Char('\n'));
    if (dryRun) return report;

    // Aplicar: borrar o marcar stale los evictos, reescribiendo el JSONL.
    const bool del = mode.trimmed().toLower() == QLatin1String("delete");
    QSaveFile outFile(path);
    if (!outFile.open(QIODevice::WriteOnly | QIODevice::Text))
        return QStringLiteral("[prune: no se pudo reescribir %1]").arg(path);
    for (Row &r : rows) {
        if (r.evict) {
            if (del) continue;
            r.obj.insert(QStringLiteral("stale"), true);
        }
        outFile.write(QJsonDocument(r.obj).toJson(QJsonDocument::Compact));
        outFile.write("\n");
    }
    if (!outFile.commit())
        return QStringLiteral("[prune: no se pudo confirmar %1]").arg(path);
    return report + QStringLiteral("\n· modo=%1")
        .arg(del ? QStringLiteral("delete") : QStringLiteral("stale"));
}

QString decay(const QString &cwd, const QString &scope, int maxAgeDays,
              double minValue, bool dryRun)
{
    if (cwd.trimmed().isEmpty()) return QStringLiteral("[decay: cwd vacío]");
    maxAgeDays = qBound(30, maxAgeDays, 3650);
    minValue = qBound(0.05, minValue, 0.75);

    const QString path = pathForScope(cwd, scope);
    QLockFile lock(path + QStringLiteral(".lock"));
    lock.setStaleLockTime(10 * 60 * 1000);
    if (!lock.tryLock(5000))
        return QStringLiteral("[decay: memoria ocupada por otra sesión]");

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return QStringLiteral("[decay: memoria estructurada vacía]");

    const QString scopeFilter = scope.trimmed().toLower();
    const QDateTime now = QDateTime::currentDateTime();
    QVector<QJsonObject> rows;
    QStringList sample;
    int candidates = 0;
    int active = 0;
    while (!f.atEnd()) {
        const QByteArray line = f.readLine().trimmed();
        if (line.isEmpty()) continue;
        QJsonObject row = QJsonDocument::fromJson(line).object();
        if (row.isEmpty()) continue;
        const bool stale = row.value(QStringLiteral("stale")).toBool(false);
        const bool inScope = scopeFilter.isEmpty()
            || row.value(QStringLiteral("scope")).toString() == scopeFilter;
        const QString type = row.value(QStringLiteral("type")).toString().toLower();
        const QString verification = row.value(QStringLiteral("verification")).toString().toLower();
        const bool protectedFact = row.value(QStringLiteral("importance")).toDouble(0.0) >= 0.75
            || row.value(QStringLiteral("useCount")).toInt(0) >= 3
            || ((type == QLatin1String("decision") || type == QLatin1String("preference"))
                && (verification == QLatin1String("user")
                    || verification == QLatin1String("test")
                    || verification == QLatin1String("tool")));
        const QDateTime ts = QDateTime::fromString(
            row.value(QStringLiteral("ts")).toString(), Qt::ISODate);
        const double ageDays = ts.isValid()
            ? qMax(0.0, double(ts.daysTo(now)))
            : double(maxAgeDays + 1);
        const bool candidate = !stale && inScope && !protectedFact
            && ageDays >= maxAgeDays && factValue(row) <= minValue;
        if (!stale && inScope) ++active;
        if (candidate) {
            ++candidates;
            if (sample.size() < 5)
                sample << QStringLiteral("  ✗ %1 (%2d, value=%3)")
                    .arg(row.value(QStringLiteral("content")).toString().left(60))
                    .arg(qRound(ageDays)).arg(factValue(row), 0, 'f', 2);
            if (!dryRun) row.insert(QStringLiteral("stale"), true);
        }
        rows.append(row);
    }
    f.close();

    const QString report = QStringLiteral("[decay%1: %2 candidato(s), %3 activo(s)]\n")
        .arg(dryRun ? QStringLiteral(" dry-run") : QString())
        .arg(candidates).arg(active)
        + sample.join(QLatin1Char('\n'));
    if (dryRun || candidates == 0) return report;

    QSaveFile outFile(path);
    if (!outFile.open(QIODevice::WriteOnly | QIODevice::Text))
        return QStringLiteral("[decay: no se pudo reescribir %1]").arg(path);
    for (const QJsonObject &row : std::as_const(rows)) {
        outFile.write(QJsonDocument(row).toJson(QJsonDocument::Compact));
        outFile.write("\n");
    }
    if (!outFile.commit())
        return QStringLiteral("[decay: no se pudo confirmar %1]").arg(path);
    return report + QStringLiteral("· modo=stale");
}

QString maintain(const QString &cwd, const QString &scope, int intervalHours)
{
    if (cwd.trimmed().isEmpty()) return QStringLiteral("[memory maintenance: cwd vacío]");
    intervalHours = qBound(1, intervalHours, 24 * 30);
    const QString marker = QDir::cleanPath(
        cwd + QStringLiteral("/.llamacode/memory_maintenance.json"));
    QDir().mkpath(QFileInfo(marker).absolutePath());
    QLockFile gate(marker + QStringLiteral(".lock"));
    gate.setStaleLockTime(10 * 60 * 1000);
    if (!gate.tryLock(100))
        return QStringLiteral("[memory maintenance: otra sesión ya lo ejecuta]");

    QFile previous(marker);
    if (previous.open(QIODevice::ReadOnly | QIODevice::Text)) {
        const QJsonObject state = QJsonDocument::fromJson(previous.readAll()).object();
        previous.close();   // en Windows no se puede reemplazar un archivo abierto
        const QDateTime last = QDateTime::fromString(
            state.value(QStringLiteral("lastRun")).toString(), Qt::ISODate);
        if (last.isValid() && last.secsTo(QDateTime::currentDateTime())
                < intervalHours * 3600) {
            // Recibos de versiones anteriores podían incluir muestras de
            // contenido. Sanitizarlos incluso cuando el intervalo aún no venció
            // evita que una copia olvidada sobreviva fuera del JSONL principal.
            if (state.value(QStringLiteral("result")).toString()
                != QLatin1String("completed")) {
                QSaveFile sanitized(marker);
                if (!sanitized.open(QIODevice::WriteOnly | QIODevice::Text))
                    return QStringLiteral("[memory maintenance: error al sanear el recibo]");
                const QJsonObject safeState{
                    {QStringLiteral("lastRun"), last.toString(Qt::ISODate)},
                    {QStringLiteral("scope"), state.value(QStringLiteral("scope")).toString()
                         .trimmed().toLower()},
                    {QStringLiteral("result"), QStringLiteral("completed")}};
                sanitized.write(QJsonDocument(safeState).toJson(QJsonDocument::Compact));
                if (!sanitized.commit())
                    return QStringLiteral("[memory maintenance: error al sanear el recibo]");
            }
            return QStringLiteral("[memory maintenance: no requerido todavía]");
        }
    }

    const QString memoryPath = pathForScope(cwd, scope);
    const bool hasMemoryFile = QFileInfo::exists(memoryPath);
    const QString result = hasMemoryFile
        ? decay(cwd, scope, 90, 0.28, false)
        : QStringLiteral("[decay: memoria estructurada vacía]");
    const bool decayFailed = result.startsWith(QLatin1String("[decay: cwd vacío]"))
        || result.startsWith(QLatin1String("[decay: memoria ocupada"))
        || result.startsWith(QLatin1String("[decay: no se pudo"))
        || (hasMemoryFile
            && result == QLatin1String("[decay: memoria estructurada vacía]"));
    if (decayFailed)
        return QStringLiteral("[memory maintenance: error] ") + result;
    QSaveFile out(marker);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text))
        return QStringLiteral("[memory maintenance: error al escribir el recibo]");
    const QJsonObject state{
        {QStringLiteral("lastRun"), QDateTime::currentDateTime().toString(Qt::ISODate)},
        {QStringLiteral("scope"), scope.trimmed().toLower()},
        {QStringLiteral("result"), QStringLiteral("completed")}};
    out.write(QJsonDocument(state).toJson(QJsonDocument::Compact));
    if (!out.commit())
        return QStringLiteral("[memory maintenance: error al confirmar el recibo]");
    return QStringLiteral("[memory maintenance: ejecutado]");
}

}  // namespace MemoryStore
