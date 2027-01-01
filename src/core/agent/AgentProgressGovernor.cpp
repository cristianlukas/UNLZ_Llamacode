#include "AgentProgressGovernor.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>

AgentProgressGovernor::AgentProgressGovernor()
    : AgentProgressGovernor(Policy{})
{
}

AgentProgressGovernor::AgentProgressGovernor(const Policy &policy)
{
    setPolicy(policy);
}

void AgentProgressGovernor::setPolicy(const Policy &policy)
{
    m_policy.initialCredits = qMax(2, policy.initialCredits);
    m_policy.maxCredits = qMax(m_policy.initialCredits, policy.maxCredits);
    m_policy.replanAfter = qMax(2, policy.replanAfter);
    m_policy.stopAfterReplan = qMax(2, policy.stopAfterReplan);
    reset();
}

void AgentProgressGovernor::reset(const QString &objective)
{
    m_credits = m_policy.initialCredits;
    m_stagnant = 0;
    m_replans = 0;
    m_wroteSinceReplan = false;
    m_thrashWarned = false;
    m_inBatch = false;
    m_batchReadCounted = false;
    m_lostRereads.clear();
    m_evidence.clear();
    m_semanticSuccess.clear();
    m_exactWriteSuccess.clear();
    m_createdFiles.clear();
    m_contentFirstPath.clear();
    m_lastWriteContentHash.clear();
    m_failedSignatures.clear();
    m_shellSignatures.clear();
    m_measurements.clear();
    m_shellFamily.clear();
    m_lastShellCommand.clear();
    m_commandVariants = 0;
    m_expectedArtifacts.clear();
    m_completedArtifacts.clear();
    const QString lower = objective.toLower();
    m_multiLanguageRequested = lower.contains(QStringLiteral("multilenguaje"))
        || lower.contains(QStringLiteral("multi-language"))
        || lower.contains(QStringLiteral("multiple languages"))
        || lower.contains(QStringLiteral("cada lenguaje"))
        || lower.contains(QStringLiteral("all languages"));
    static const QRegularExpression artifact(
        QStringLiteral(R"((?:^|[\s`'\"])([\w./\\-]+\.[a-z0-9]{1,8})(?=$|[\s`'\",:;)]))"),
        QRegularExpression::CaseInsensitiveOption);
    auto it = artifact.globalMatch(objective);
    while (it.hasNext())
        m_expectedArtifacts.insert(QDir::cleanPath(it.next().captured(1).toLower()));
}

void AgentProgressGovernor::grantRescue()
{
    m_stagnant = 0;
    m_wroteSinceReplan = false;
    m_credits = qMax(2, m_policy.initialCredits / 2);
}

static QString normalizedTarget(QString path)
{
    path = QDir::cleanPath(path.trimmed()).toLower();
    const QFileInfo fi(path);
    QString name = fi.fileName();
    // Variantes multilenguaje del mismo experimento son una sola intención.
    static const QRegularExpression disposableExt(
        QStringLiteral(R"(\.(?:py|cpp|c|cc|h|hpp|go|java|js|ts|rs|rb|php|pl|lua|sh|bat|cmd|ps1|md|txt)$)"),
        QRegularExpression::CaseInsensitiveOption);
    if (name.startsWith(QStringLiteral("run_test"))
        || name.startsWith(QStringLiteral("test_run"))
        || name.startsWith(QStringLiteral("tmp_test")))
        name.replace(disposableExt, QStringLiteral(".*"));
    const QString dir = fi.path() == QLatin1String(".") ? QString() : fi.path() + QLatin1Char('/');
    return dir + name;
}

// Espacios y repeticiones largas de un mismo signo no cambian la intención.
static QString collapseRuns(const QString &text)
{
    static const QRegularExpression run(QStringLiteral(R"(([^\w\s])\1{3,})"),
                                        QRegularExpression::UseUnicodePropertiesOption);
    QString out = text.simplified();
    out.replace(run, QStringLiteral("\\1\\1\\1"));
    return out;
}

QString AgentProgressGovernor::semanticKey(const QString &tool, const QString &arguments)
{
    QJsonParseError error;
    const QJsonObject args = QJsonDocument::fromJson(arguments.toUtf8(), &error).object();
    QString target;
    for (const QString &key : {QStringLiteral("path"), QStringLiteral("file"),
                               QStringLiteral("pattern"), QStringLiteral("url")}) {
        target = args.value(key).toString();
        if (!target.isEmpty()) break;
    }
    QString family = tool.toLower();
    if (family == QLatin1String("write_file") || family == QLatin1String("edit_file"))
        family = QStringLiteral("write");
    else if (family == QLatin1String("read_file") || family == QLatin1String("list_dir")
             || family == QLatin1String("glob") || family == QLatin1String("grep"))
        family = QStringLiteral("inspect");
    else if (family == QLatin1String("run_shell"))
        family = QStringLiteral("execute");
    if (target.isEmpty() && error.error == QJsonParseError::NoError)
        target = args.value(QStringLiteral("command")).toString().left(160);
    return family + QLatin1Char('|') + normalizedTarget(target);
}

AgentProgressGovernor::Decision AgentProgressGovernor::record(
    const QString &tool, const QString &arguments, bool ok, const QString &result, bool isWrite,
    bool contextLost, bool createsFile, bool unchangedWrite)
{
    const bool batchable = !isWrite || unchangedWrite;
    Decision d;
    d.semanticKey = semanticKey(tool, arguments);
    const QJsonObject parsedArgs = QJsonDocument::fromJson(arguments.toUtf8()).object();
    const QString exactWriteTarget = isWrite
        ? QDir::cleanPath(parsedArgs.value(QStringLiteral("path")).toString().toLower())
        : QString();
    if (m_multiLanguageRequested && isWrite) {
        d.semanticKey = QStringLiteral("write|")
            + exactWriteTarget;
    }
    if (ok && isWrite) {
        if (m_expectedArtifacts.contains(exactWriteTarget))
            m_completedArtifacts.insert(exactWriteTarget);
    }
    QByteArray evidenceBytes = (d.semanticKey + QLatin1Char('|')
        + result.trimmed().left(4096)).toUtf8();
    if (ok && isWrite) {
        // "[editado 1 reemplazo(s) en x]" es igual para dos ediciones distintas: lo
        // que las distingue es el cambio pedido, no el aviso.
        QJsonObject change = parsedArgs;
        change.remove(QStringLiteral("expected_sha256"));
        evidenceBytes += '|' + QJsonDocument(change).toJson(QJsonDocument::Compact);
    }
    const QString evidence = QString::fromLatin1(
        QCryptographicHash::hash(evidenceBytes, QCryptographicHash::Sha256).toHex());
    const bool newEvidence = ok && !result.trimmed().isEmpty() && !m_evidence.contains(evidence);
    const bool newSemanticWrite = ok && isWrite && !m_semanticSuccess.contains(d.semanticKey);
    bool writeContentChanged = false;

    // Re-escribir lo MISMO con otro nombre no es progreso. La clave semántica de
    // una escritura incluye el path, así que sin este chequeo alcanzaba con
    // renombrar para que cada vuelta contara como evidencia nueva: el contador de
    // estancamiento se reseteaba y encima sumaba créditos. Medido en un benchmark
    // real: 1.436 archivos .py en una sola tarea (is_prime.py, prime_check.py,
    // prime_checker.py, prime_checker_v10.py…) y 704 en otra con nombres ya
    // degenerados (add.py, add_only.py, add_only_only.py).
    bool duplicateElsewhere = false;
    if (ok && isWrite) {
        const bool hasContentField = parsedArgs.contains(QStringLiteral("content"));
        const QString content = parsedArgs.value(QStringLiteral("content")).toString();
        if (!hasContentField) {
            // edit_file suele transportar un patch/diff en otros campos; en ese
            // protocolo el resultado cambia cuando realmente hubo una edición.
            writeContentChanged = m_exactWriteSuccess.contains(exactWriteTarget)
                && newEvidence;
        } else if (!content.trimmed().isEmpty()) {
            const QString contentHash = QString::fromLatin1(
                QCryptographicHash::hash(content.trimmed().toUtf8(),
                                         QCryptographicHash::Sha256).toHex());
            writeContentChanged = m_lastWriteContentHash.value(exactWriteTarget) != contentHash;
            m_lastWriteContentHash.insert(exactWriteTarget, contentHash);
            const QString firstPath = m_contentFirstPath.value(contentHash);
            if (firstPath.isEmpty())
                m_contentFirstPath.insert(contentHash, exactWriteTarget);
            else if (firstPath != exactWriteTarget)
                duplicateElsewhere = true;   // mismo contenido, archivo nuevo
        }
    }

    // Medido en benchmarks reales: 349 `sed` que agregaban un '>' por vuelta y 70
    // lecturas que corrían el rango una línea. Repetir el comando exacto no cuenta
    // como variante: es la forma normal de esperar a que algo termine.
    bool commandVariant = false;
    bool sameMeasurement = false;
    if (ok && !isWrite && tool == QLatin1String("run_shell")) {
        const QString command = parsedArgs.value(QStringLiteral("command")).toString();
        const QString collapsed = collapseRuns(command);
        QString family = collapsed;
        static const QRegularExpression digits(QStringLiteral(R"(\d+)"));
        family.replace(digits, QStringLiteral("#"));
        if (family != m_shellFamily)
            m_commandVariants = 1;
        else if (command != m_lastShellCommand)
            ++m_commandVariants;
        const QString signature = collapsed + QChar(0) + collapseRuns(result.left(4096));
        commandVariant = m_shellSignatures.contains(signature)
            || (command != m_lastShellCommand && m_commandVariants > kMaxCommandVariants);
        m_shellSignatures.insert(signature);
        // T53 v2: 279 vueltas de las mismas tres mediciones de tiempo (más de 5 horas).
        // Cada salida era "nueva" porque cambiaban las milésimas. Repetir seguido el
        // mismo comando, o con una espera, es mirar si algo terminó: no cuenta acá.
        static const QRegularExpression waits(QStringLiteral(R"(\bsleep\b)"));
        if (command != m_lastShellCommand && !command.contains(waits)) {
            static const QRegularExpression numbers(QStringLiteral(R"(\d+(?:[.,]\d+)*(?:e[+-]?\d+)?)"));
            const QString text = result.left(4096);
            const int body = text.startsWith(QLatin1String("exit=")) ? int(text.indexOf(QLatin1Char('\n'))) : 0;
            QString shape = text.mid(qMax(0, body));
            shape.replace(numbers, QStringLiteral("#"));
            const QString key = command + QChar(0) + text.left(qMax(0, body)) + QChar(0) + shape;
            sameMeasurement = ++m_measurements[key] > kMaxSameMeasurements;
        }
        m_shellFamily = family;
        m_lastShellCommand = command;
    }

    d.progress = newEvidence && !duplicateElsewhere && !commandVariant && !sameMeasurement
        && !unchangedWrite
        && (!isWrite || newSemanticWrite || writeContentChanged);

    if (d.progress) {
        m_evidence.insert(evidence);
        m_semanticSuccess.insert(d.semanticKey);
        if (isWrite) {
            m_exactWriteSuccess.insert(exactWriteTarget);
            if (createsFile) m_createdFiles.insert(exactWriteTarget);
            m_wroteSinceReplan = true;
            m_lostRereads.clear();
            // Hubo un cambio real: volver a medir o a probar es trabajo nuevo.
            m_shellSignatures.clear();
            m_measurements.clear();
            m_shellFamily.clear();
            m_commandVariants = 0;
        }
        m_stagnant = 0;
        m_credits = qMin(m_policy.maxCredits, m_credits + 2);
        d.reason = QStringLiteral("evidencia nueva");
    } else if (!ok && m_failedSignatures.contains(evidence)) {
        // Mismo fallo, misma acción: el modelo esta en bucle. Doble costo para
        // llegar al replanteo/corte sin gastar diez turnos.
        ++m_stagnant;
        m_credits -= 2;
        d.repeatedFailure = true;
        d.reason = QStringLiteral("acción fallida ya intentada (bucle)");
    } else if (ok && !isWrite && contextLost
               && m_lostRereads.value(d.semanticKey) < kMaxLostRereads) {
        ++m_lostRereads[d.semanticKey];
        d.credits = m_credits;
        d.stagnant = m_stagnant;
        d.reason = QStringLiteral("relectura: ya no estaba en la conversación");
        d.objectiveSatisfied = !m_expectedArtifacts.isEmpty()
            && m_completedArtifacts.size() == m_expectedArtifacts.size();
        return d;
    } else if (ok && batchable && m_inBatch && m_batchReadCounted) {
        // Otra lectura repetida (o escritura sin cambios) de la misma tanda: ya se contó.
        d.credits = m_credits;
        d.stagnant = m_stagnant;
        d.reason = QStringLiteral("repetición de la misma tanda");
        d.objectiveSatisfied = !m_expectedArtifacts.isEmpty()
            && m_completedArtifacts.size() == m_expectedArtifacts.size();
        return d;
    } else {
        if (ok && batchable) m_batchReadCounted = true;
        ++m_stagnant;
        --m_credits;
        if (!ok) m_failedSignatures.insert(evidence);
        d.reason = unchangedWrite ? QStringLiteral("escritura sin cambios")
                 : commandVariant ? QStringLiteral("variante del mismo comando")
                 : sameMeasurement ? QStringLiteral("misma medición repetida: sólo cambian los números")
                 : ok ? QStringLiteral("acción equivalente sin evidencia nueva")
                      : QStringLiteral("acción fallida");
    }

    const bool thrash = ok && !isWrite && contextLost;

    // Techo duro: da igual cuánto "progreso" declare el presupuesto elástico, si el
    // turno ya generó decenas de archivos distintos está en un bucle de renombres.
    if (m_policy.maxDistinctWrites > 0
        && m_createdFiles.size() > m_policy.maxDistinctWrites) {
        d.action = Stop;
        d.reason = QStringLiteral("demasiados archivos nuevos en un turno (%1): bucle de renombres")
                       .arg(m_createdFiles.size());
    } else if ((m_replans == 0 && (m_stagnant >= m_policy.replanAfter || m_credits <= 0))
               || (m_replans > 0 && m_replans < kMaxReplans
                   && (m_wroteSinceReplan || (thrash && !m_thrashWarned))
                   && m_stagnant >= m_policy.stopAfterReplan)) {
        ++m_replans;
        d.contextThrash = thrash;
        if (thrash) m_thrashWarned = true;
        m_wroteSinceReplan = false;
        m_stagnant = 0;
        m_credits = qMax(2, m_policy.initialCredits / 2);
        d.action = Replan;
        d.reason = QStringLiteral("presupuesto estancado; requiere estrategia distinta");
    } else if (m_replans > 0 && m_stagnant >= m_policy.stopAfterReplan) {
        d.action = Stop;
        d.reason = QStringLiteral("sin progreso después del replanteo");
    }
    d.credits = m_credits;
    d.stagnant = m_stagnant;
    d.objectiveSatisfied = !m_expectedArtifacts.isEmpty()
        && m_completedArtifacts.size() == m_expectedArtifacts.size();
    return d;
}
