#include "SubAgentRunner.h"
#include "OutboundGuard.h"
#include "StandingRuleGuard.h"
#include "ShellNetwork.h"
#include "AgentToolRunner.h"
#include "LlamaAgentBackend.h"   // toolSchemas() (built-in)
#include "ReasoningWire.h"

#include <QJsonDocument>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <algorithm>

static QString subArgsToString(const QJsonValue &v)
{
    if (v.isString()) return v.toString();
    if (v.isObject()) return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
    return {};
}

static bool subAgentReadOnlyBlocked(const QString &name, const QJsonObject &args,
                                    bool allowShell)
{
    if (name == QLatin1String("run_shell")) return !allowShell;
    if (name == QLatin1String("write_file") || name == QLatin1String("edit_file")
        || name == QLatin1String("email_send") || name == QLatin1String("task")
        || name == QLatin1String("mcp_call_tool")
        || name == QLatin1String("browser_skill_replay")
        || name.startsWith(QLatin1String("desktop_"))
        || name.startsWith(QLatin1String("mcp__"))) return true;
    if (name == QLatin1String("memory")) {
        const QString action = args.value(QStringLiteral("action")).toString().toLower();
        return action == QLatin1String("save") || action == QLatin1String("forget")
            || (action == QLatin1String("prune")
                && !args.value(QStringLiteral("dry_run")).toBool());
    }
    if (name == QLatin1String("graph")) {
        const QString action = args.value(QStringLiteral("action")).toString().toLower();
        return action != QLatin1String("query") && action != QLatin1String("decisions");
    }
    return false;
}

SubAgentRunner::SubAgentRunner(const QString &id, const QString &serverBaseUrl,
                               const QString &modelId, const QString &cwd,
                               const QString &taskPrompt, double temperature,
                               bool honey, QObject *parent)
    : QObject(parent), m_id(id), m_serverBaseUrl(serverBaseUrl), m_modelId(modelId),
      m_cwd(cwd), m_taskPrompt(taskPrompt), m_temperature(temperature), m_honey(honey)
{
    m_nam = new QNetworkAccessManager(this);
}

QString SubAgentRunner::systemPrompt(const QString &cwd, bool honey)
{
    QString sys = QStringLiteral(
        "Sos un sub-agente de coding autónomo. Trabajás en una copia aislada del "
        "proyecto (git worktree) en: %1. Tenés tools para leer/escribir/editar "
        "archivos, listar, buscar (grep/glob) y ejecutar shell, todas confinadas a "
        "esa carpeta. Resolvé la subtarea encomendada de forma completa y autónoma "
        "(no pidas permisos, no preguntes). Cuando termines, respondé con un RESUMEN "
        "conciso de qué hiciste y qué archivos cambiaste. Sé directo.")
        .arg(cwd);
    if (honey)
        sys += QStringLiteral(
            "\n\nFRUGALIDAD (honey): emití lo mínimo. Código YAGNI: parar en el "
            "primer escalón que funciona, sin scaffolding especulativo. "
            "Respuesta-primero, sin narrar lo que ya se lee en el código. El RESUMEN "
            "final en clave:valor compacto (files: ..., changes: ...), no prosa.");
    return sys;
}

SubAgentRunner::~SubAgentRunner()
{
    if (m_reply) { m_reply->abort(); m_reply->deleteLater(); m_reply = nullptr; }
    if (m_workerThread) {
        if (m_worker) {
            disconnect(m_worker, nullptr, this, nullptr);
            QMetaObject::invokeMethod(m_worker, "shutdown", Qt::BlockingQueuedConnection);
        }
        m_workerThread->quit();
        if (!m_workerThread->wait(5000)) { m_workerThread->terminate(); m_workerThread->wait(1000); }
        delete m_worker;
        delete m_workerThread;
    }
}

void SubAgentRunner::setReasoningPolicy(const QString &effort, int budget)
{
    m_reasoningEffort = ReasoningWire::normalizeEffort(effort);
    m_reasoningBudget = qMax(-1, budget);
}

QJsonObject SubAgentRunner::buildCompletionPayload(const QJsonArray &messages,
                                                   const QJsonArray &tools,
                                                   const QString &modelId,
                                                   double temperature,
                                                   const QString &reasoningEffort,
                                                   int reasoningBudget,
                                                   int maxOutputTokens)
{
    const int budget = qMax(-1, reasoningBudget);
    QJsonObject payload{
        {QStringLiteral("model"), modelId.isEmpty() ? QStringLiteral("local") : modelId},
        {QStringLiteral("messages"), messages},
        {QStringLiteral("tools"), tools},
        {QStringLiteral("tool_choice"), QStringLiteral("auto")},
        {QStringLiteral("parallel_tool_calls"), false},
        {QStringLiteral("parse_tool_calls"), false},
        {QStringLiteral("max_tokens"), qBound(256, maxOutputTokens, 32768)},
        {QStringLiteral("stream"), true},
        {QStringLiteral("cache_prompt"), true},
        {QStringLiteral("chat_template_kwargs"),
         ReasoningWire::templateKwargs(budget != 0, false, reasoningEffort)}
    };
    ReasoningWire::insertBudget(payload, budget);
    if (temperature >= 0.0) payload.insert(QStringLiteral("temperature"), temperature);
    return payload;
}

void SubAgentRunner::start()
{
    // Worker propio (tools confinadas a la worktree).
    m_workerThread = new QThread(this);
    m_worker = new AgentToolRunner;
    m_worker->moveToThread(m_workerThread);
    m_worker->setConfined(true);
    m_worker->setHiddenPaths(m_hiddenPaths);
    m_worker->setReadOnly(m_readOnly);
    m_worker->setReadOnlyShell(m_readOnlyShell);
    m_worker->setServerBaseUrl(m_serverBaseUrl);
    connect(m_worker, &AgentToolRunner::toolExecuted, this, &SubAgentRunner::onToolExecuted);
    m_workerThread->start();

    QString sys = m_systemOverride.isEmpty() ? systemPrompt(m_cwd, m_honey) : m_systemOverride;
    if (m_readOnly) {
        sys += QStringLiteral(
            "\n\nPOLÍTICA DE RAMA INDEPENDIENTE: esta rama es solo lectura. No uses "
            "write_file, edit_file, desktop_*, email_send ni MCP con efectos. %1")
            .arg(m_readOnlyShell
                ? QStringLiteral("Podés usar run_shell únicamente para ejecutar tests o inspecciones; no escribas desde shell.")
                : QStringLiteral("run_shell también está bloqueada; usá sólo lectura y análisis."));
    }

    m_messages = QJsonArray{
        QJsonObject{{QStringLiteral("role"), QStringLiteral("system")}, {QStringLiteral("content"), sys}},
        QJsonObject{{QStringLiteral("role"), QStringLiteral("user")}, {QStringLiteral("content"), m_taskPrompt}}
    };
    if (m_wallMs > 0)
        QTimer::singleShot(m_wallMs, this, [this]() { stopWith(QStringLiteral("[corte: se acabó el tiempo]")); });
    runCompletion();
}

void SubAgentRunner::cancel()
{
    stopWith(QStringLiteral("[sub-agente cancelado]"));
}

void SubAgentRunner::stopWith(const QString &reason)
{
    if (m_done) return;
    if (m_reply) { QNetworkReply *r = m_reply; m_reply = nullptr; r->disconnect(this); r->abort(); r->deleteLater(); }
    if (m_worker) QMetaObject::invokeMethod(m_worker, "cancelShell", Qt::QueuedConnection);
    finishUp(reason, false);
}

void SubAgentRunner::setPaused(bool on)
{
    if (m_paused == on || m_done) return;
    m_paused = on;
    if (on) {
        if (!m_reply || !m_streamContent.isEmpty() || !m_streamToolCalls.isEmpty()) return;
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->disconnect(this);
        r->abort();
        r->deleteLater();
        --m_iters;
        m_waiting = true;
    } else if (m_waiting) {
        m_waiting = false;
        runCompletion();
    }
}

void SubAgentRunner::runCompletion()
{
    if (m_done) return;
    if (m_paused) { m_waiting = true; return; }
    if (++m_iters > kMaxIters) { finishUp(m_lastAssistantText + QStringLiteral("\n[corte: límite de iteraciones]"), false); return; }

    QJsonArray tools = filteredToolSchemas(m_readOnly, m_readOnlyShell, m_desktopBlocked);
    if (!m_allowedTools.isEmpty()) {
        for (qsizetype i = tools.size() - 1; i >= 0; --i)
            if (!m_allowedTools.contains(tools.at(i).toObject().value(QStringLiteral("function"))
                                             .toObject().value(QStringLiteral("name")).toString()))
                tools.removeAt(i);
    }
    int outputLimit = m_maxOutputTokens;
    if (m_totalTokens > 0) {
        // Estimación prudente (2 bytes por token), igual que el presupuesto proactivo.
        const int prompt = int(qMin<qsizetype>(1 << 28,
            (QJsonDocument(m_messages).toJson(QJsonDocument::Compact).size()
             + QJsonDocument(tools).toJson(QJsonDocument::Compact).size()) / 2));
        m_maxPromptTokens = qMax(m_maxPromptTokens, prompt);
        const int left = m_totalTokens - tokensUsed();
        if (left < 256) return stopWith(QStringLiteral("[corte: se acabaron los tokens]"));
        outputLimit = qMin(outputLimit, left);
    }
    const QJsonObject payload = buildCompletionPayload(
        m_messages, tools, m_modelId, m_temperature, m_reasoningEffort,
        m_reasoningBudget, outputLimit);

    QNetworkRequest req((QUrl(m_serverBaseUrl + QStringLiteral("/v1/chat/completions"))));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("application/json"));

    m_sseBuf.clear();
    m_streamContent.clear();
    m_streamToolCalls.clear();
    m_reply = m_nam->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    connect(m_reply, &QNetworkReply::readyRead, this, [this]() { handleStreamData(); });
    connect(m_reply, &QNetworkReply::finished, this, [this]() {
        QNetworkReply *r = m_reply;
        if (!r) return;
        const bool ok = r->error() == QNetworkReply::NoError;
        const QString err = r->errorString();
        m_reply = nullptr;
        r->deleteLater();
        handleStreamFinished(ok, err);
    });
}

void SubAgentRunner::handleStreamData()
{
    if (!m_reply) return;
    m_sseBuf.append(m_reply->readAll());
    while (true) {
        const int nl = m_sseBuf.indexOf('\n');
        if (nl < 0) break;
        const QByteArray line = m_sseBuf.left(nl).trimmed();
        m_sseBuf.remove(0, nl + 1);
        if (!line.startsWith("data: ")) continue;
        const QByteArray data = line.mid(6).trimmed();
        if (data == "[DONE]") continue;
        const QJsonDocument d = QJsonDocument::fromJson(data);
        if (!d.isObject()) continue;
        const QJsonArray choices = d.object().value(QStringLiteral("choices")).toArray();
        if (choices.isEmpty()) continue;
        const QJsonObject delta = choices.first().toObject().value(QStringLiteral("delta")).toObject();
        m_streamContent += delta.value(QStringLiteral("content")).toString();
        const QJsonArray tcs = delta.value(QStringLiteral("tool_calls")).toArray();
        for (const QJsonValue &tv : tcs) {
            const QJsonObject tc = tv.toObject();
            const int idx = tc.value(QStringLiteral("index")).toInt(0);
            QJsonObject acc = m_streamToolCalls.value(idx);
            if (tc.contains(QStringLiteral("id"))) acc[QStringLiteral("id")] = tc.value(QStringLiteral("id")).toString();
            const QJsonObject fn = tc.value(QStringLiteral("function")).toObject();
            if (fn.contains(QStringLiteral("name"))) acc[QStringLiteral("name")] = fn.value(QStringLiteral("name")).toString();
            if (fn.contains(QStringLiteral("arguments")))
                acc[QStringLiteral("arguments")] = acc.value(QStringLiteral("arguments")).toString()
                                                   + fn.value(QStringLiteral("arguments")).toString();
            m_streamToolCalls.insert(idx, acc);
        }
    }
}

void SubAgentRunner::handleStreamFinished(bool ok, const QString &err)
{
    if (m_done) return;
    if (!ok) { finishUp(QStringLiteral("[error de red en sub-agente: %1]").arg(err), false); return; }

    qsizetype produced = m_streamContent.toUtf8().size();
    for (const QJsonObject &call : std::as_const(m_streamToolCalls))
        produced += QJsonDocument(call).toJson(QJsonDocument::Compact).size();
    m_outputTokens += int(produced / 2);

    // Quitar <think> del texto (el sub-agente no necesita reenviarlo).
    QString content = m_streamContent;
    content.remove(QRegularExpression(QStringLiteral("<think>[\\s\\S]*?</think>"),
                                      QRegularExpression::CaseInsensitiveOption));
    content = content.trimmed();
    if (!content.isEmpty()) m_lastAssistantText = content;

    QJsonArray toolCalls;
    QList<int> idxs = m_streamToolCalls.keys();
    std::sort(idxs.begin(), idxs.end());
    for (int i : idxs) {
        const QJsonObject acc = m_streamToolCalls.value(i);
        QString argStr = acc.value(QStringLiteral("arguments")).toString();
        QJsonParseError perr;
        QJsonDocument::fromJson(argStr.toUtf8(), &perr);
        if (perr.error != QJsonParseError::NoError && !argStr.trimmed().isEmpty())
            argStr = QStringLiteral("{}");
        toolCalls.append(QJsonObject{
            {QStringLiteral("id"), acc.value(QStringLiteral("id")).toString()},
            {QStringLiteral("type"), QStringLiteral("function")},
            {QStringLiteral("function"), QJsonObject{
                {QStringLiteral("name"), acc.value(QStringLiteral("name")).toString()},
                {QStringLiteral("arguments"), argStr}}}});
    }

    if (toolCalls.isEmpty()) {
        finishUp(content.isEmpty() ? QStringLiteral("[sub-agente terminó sin resumen]") : content, true);
        return;
    }

    m_messages.append(QJsonObject{
        {QStringLiteral("role"), QStringLiteral("assistant")},
        {QStringLiteral("content"), content},
        {QStringLiteral("tool_calls"), toolCalls}});
    m_pendingCalls = toolCalls;

    // Ejecutar el primer tool_call (secuencial dentro del sub-agente). Si el
    // guardrail lo bloquea, dispatchCall avanza solo hasta despachar/terminar.
    while (!m_pendingCalls.isEmpty()) {
        if (dispatchCall(m_pendingCalls.first().toObject())) return;  // esperando worker
        m_pendingCalls.removeFirst();                                 // bloqueado → siguiente
    }
    runCompletion();
}

QJsonArray SubAgentRunner::filteredToolSchemas(bool readOnly, bool readOnlyShell, bool desktopBlocked)
{
    QJsonArray filtered;
    for (const QJsonValue &value : LlamaAgentBackend::toolSchemas()) {
        const QString name = value.toObject().value(QStringLiteral("function"))
                                 .toObject().value(QStringLiteral("name")).toString();
        if (readOnly && subAgentReadOnlyBlocked(name, {}, readOnlyShell)) continue;
        if (desktopBlocked && name.startsWith(QLatin1String("desktop_"))) continue;
        filtered.append(value);
    }
    return filtered;
}

bool SubAgentRunner::dispatchCall(const QJsonObject &call)
{
    const QJsonObject fn = call.value(QStringLiteral("function")).toObject();
    const QString name = fn.value(QStringLiteral("name")).toString();
    const QString id = call.value(QStringLiteral("id")).toString();
    const QString argStr = subArgsToString(fn.value(QStringLiteral("arguments")));

    if (!m_allowedTools.isEmpty() && !m_allowedTools.contains(name)) {
        emit progressed(m_id, QStringLiteral("⛔ %1 (no habilitada en esta tarea)").arg(name));
        m_messages.append(QJsonObject{
            {QStringLiteral("role"), QStringLiteral("tool")},
            {QStringLiteral("tool_call_id"), id},
            {QStringLiteral("content"), QStringLiteral(
                "['%1' no está habilitada en esta tarea. Usá sólo: %2.]")
                 .arg(name, m_allowedTools.join(QStringLiteral(", ")))}});
        return false;
    }

    // Aunque no se le ofrezca, un modelo puede inventar la llamada: rechazarla.
    if (m_desktopBlocked && name.startsWith(QLatin1String("desktop_"))) {
        emit progressed(m_id, QStringLiteral("⛔ %1 (bloqueada: el escritorio es del agente principal)").arg(name));
        m_messages.append(QJsonObject{
            {QStringLiteral("role"), QStringLiteral("tool")},
            {QStringLiteral("tool_call_id"), id},
            {QStringLiteral("content"), QStringLiteral(
                "[tarea en segundo plano: '%1' está bloqueada; el mouse y el teclado los "
                "usa el agente principal. Resolvelo sin operar el escritorio o decí que "
                "hace falta hacerlo en primer plano.]").arg(name)}});
        return false;
    }

    if (m_readOnly) {
        QJsonParseError readOnlyParseError;
        const QJsonObject args = QJsonDocument::fromJson(argStr.toUtf8(),
                                                          &readOnlyParseError).object();
        if (subAgentReadOnlyBlocked(name, args, m_readOnlyShell)) {
            emit progressed(m_id, QStringLiteral("⛔ %1 (bloqueada: rama solo lectura)").arg(name));
            m_messages.append(QJsonObject{
                {QStringLiteral("role"), QStringLiteral("tool")},
                {QStringLiteral("tool_call_id"), id},
                {QStringLiteral("content"), QStringLiteral(
                    "[rama solo lectura: '%1' está bloqueada. Reportá el hallazgo "
                    "sin modificar el workspace ni producir efectos externos.]").arg(name)}});
            return false;
        }
    }

    // Guardrail: el sub-agente no tiene HITL → rechazar destructivas de plano.
    if (m_hitlDestructive) {
        QJsonParseError perr;
        const QJsonObject args =
            QJsonDocument::fromJson(argStr.toUtf8(), &perr).object();
        QString outbound = OutboundGuard::approvalReason(name, args, {});
        if (outbound.isEmpty() && m_shellNetworkIsolation && name == QLatin1String("run_shell")
            && ShellNetwork::available())
            outbound = ShellNetwork::approvalReason(args.value(QStringLiteral("command")).toString(),
                                                    args.value(QStringLiteral("network")).toBool());
        const bool rule = outbound.isEmpty();
        if (rule) outbound = StandingRuleGuard::approvalReason(name, args, {});
        if (!outbound.isEmpty()) {
            emit progressed(m_id, (rule ? QStringLiteral("⛔ %1 (bloqueada: cambia reglas permanentes)")
                                        : QStringLiteral("⛔ %1 (bloqueada: envía datos afuera)")).arg(name));
            m_messages.append(QJsonObject{
                {QStringLiteral("role"), QStringLiteral("tool")},
                {QStringLiteral("tool_call_id"), id},
                {QStringLiteral("content"), QStringLiteral(
                    "[guardrail: %1 Un sub-agente no puede pedir aprobación, así que NO se "
                    "ejecutó. Reportáselo al agente principal y seguí con lo demás.]").arg(outbound)}});
            return false;
        }
        if (LlamaAgentBackend::isDestructiveAction(name, args)) {
            emit progressed(m_id, QStringLiteral("⛔ %1 (bloqueada: destructiva)").arg(name));
            m_messages.append(QJsonObject{
                {QStringLiteral("role"), QStringLiteral("tool")},
                {QStringLiteral("tool_call_id"), id},
                {QStringLiteral("content"), QStringLiteral(
                    "[guardrail: '%1' es una acción destructiva/irreversible y está "
                    "prohibida dentro de un sub-agente (no hay aprobación humana). "
                    "NO la ejecutes. Reportá al agente principal que esta acción "
                    "requiere confirmación y dejá que él la maneje.]").arg(name)}});
            return false;   // bloqueada; el caller avanza al siguiente
        }
    }

    emit progressed(m_id, QStringLiteral("🔧 %1").arg(name));
    m_execCallId = id;
    QString workerArgs = argStr;
    if (name == QLatin1String("run_shell")) {
        QJsonObject shellArgs = QJsonDocument::fromJson(argStr.toUtf8()).object();
        const QString command = shellArgs.value(QStringLiteral("command")).toString();
        shellArgs.insert(AgentToolRunner::kIsolateNetworkArg,
                         m_shellNetworkIsolation && ShellNetwork::available()
                             && ShellNetwork::inspect(command).runsLocalCode);
        workerArgs = QString::fromUtf8(QJsonDocument(shellArgs).toJson(QJsonDocument::Compact));
    }
    QMetaObject::invokeMethod(m_worker, "executeTool", Qt::QueuedConnection,
                              Q_ARG(QString, id), Q_ARG(QString, name),
                              Q_ARG(QString, workerArgs), Q_ARG(QString, m_cwd));
    return true;
}

void SubAgentRunner::onToolExecuted(const QVariantMap &result)
{
    if (m_done) return;
    const QString callId = result.value(QStringLiteral("callId")).toString();
    if (callId.isEmpty() || callId != m_execCallId) return;
    m_execCallId.clear();
    const QString res = result.value(QStringLiteral("result")).toString().left(16 * 1024);

    m_messages.append(QJsonObject{
        {QStringLiteral("role"), QStringLiteral("tool")},
        {QStringLiteral("tool_call_id"), callId},
        {QStringLiteral("content"), res}});

    if (!m_pendingCalls.isEmpty()) m_pendingCalls.removeFirst();
    // Siguiente tool del mismo turno (saltando las que el guardrail bloquee).
    while (!m_pendingCalls.isEmpty()) {
        if (dispatchCall(m_pendingCalls.first().toObject())) return;  // esperando worker
        m_pendingCalls.removeFirst();
    }
    runCompletion();   // re-consultar con los resultados
}

void SubAgentRunner::finishUp(const QString &result, bool ok)
{
    if (m_done) return;
    m_done = true;
    emit finished(m_id, result, ok);
}
