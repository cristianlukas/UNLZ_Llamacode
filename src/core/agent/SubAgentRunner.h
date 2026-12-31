#pragma once
#include <QObject>
#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>

class QThread;
class AgentToolRunner;

// Sub-agente headless: corre un loop ReAct propio (sin UI/sesiones/MCP) contra
// el mismo llama-server, con su propio worker de tools confinado a `cwd` (una
// git worktree aislada). Lo usa la tool `task` del agente principal para delegar
// subtareas en paralelo. Emite finished(result) al terminar.
class SubAgentRunner : public QObject
{
    Q_OBJECT
public:
    SubAgentRunner(const QString &id, const QString &serverBaseUrl, const QString &modelId,
                   const QString &cwd, const QString &taskPrompt,
                   double temperature, bool honey = false, QObject *parent = nullptr);
    ~SubAgentRunner() override;

    QString id() const { return m_id; }
    QString cwd() const { return m_cwd; }
    void start();
    void cancel();
    // La voz tiene prioridad: en pausa no sale ningún pedido nuevo y se corta el que
    // todavía está LEYENDO el prompt (eso es lo que demora a los demás; escribir casi no).
    // El server conserva lo ya leído. Al soltarla sigue donde estaba.
    void setPaused(bool on);
    bool isPaused() const { return m_paused; }

    // Guardrail Zero-Autonomy en el sub-agente: como corre headless (sin HITL), no
    // puede pedir aprobación. Con el guardrail ON, una tool destructiva/irreversible
    // se RECHAZA de plano (no se ejecuta) y se le devuelve al sub-agente un mensaje
    // para que difiera la acción al agente principal. ON por defecto; lo propaga el
    // agente principal desde su propio m_hitlDestructive. Sin efecto en modo super.
    void setHitlDestructive(bool on) { m_hitlDestructive = on; }
    void setShellNetworkIsolation(bool on) { m_shellNetworkIsolation = on; }
    void setHiddenPaths(const QStringList &paths) { m_hiddenPaths = paths; }
    // Hereda la política del agente principal. Sin esto los sub-agentes quedaban
    // a merced del default del servidor (habitualmente xhigh/unlimited).
    void setReasoningPolicy(const QString &effort, int budget);
    void setMaxOutputTokens(int tokens) { m_maxOutputTokens = qBound(256, tokens, 32768); }
    static QJsonObject buildCompletionPayload(const QJsonArray &messages,
                                               const QJsonArray &tools,
                                               const QString &modelId,
                                               double temperature,
                                               const QString &reasoningEffort,
                                               int reasoningBudget,
                                               int maxOutputTokens = 32768);
    // Política de ramas de revisión/verificación. Una rama read-only sólo
    // recibe tools de lectura; allowShell agrega la excepción necesaria para
    // ejecutar tests, siempre dentro del cwd confinado.
    void setReadOnly(bool on) { m_readOnly = on; }
    // Tareas en segundo plano de Ingi Charla: sin desktop_* (el mouse y el
    // teclado son del agente principal; dos agentes tecleando a la vez se pisan)
    // y con su propio system prompt en vez del de sub-agente de coding.
    void setDesktopBlocked(bool on) { m_desktopBlocked = on; }
    void setSystemPromptOverride(const QString &prompt) { m_systemOverride = prompt; }
    // Tools que ve el modelo, ya filtradas por las políticas de esta rama.
    static QJsonArray filteredToolSchemas(bool readOnly, bool readOnlyShell, bool desktopBlocked);
    void setReadOnlyShell(bool allow) { m_readOnlyShell = allow; }
    // Lista cerrada: lo que no está no se ofrece ni se ejecuta. Vacía = sin límite.
    void setAllowedTools(const QStringList &tools) { m_allowedTools = tools; }
    // Tope de reloj y de tokens (contexto más grande + todo lo generado). Al llegar
    // se corta y el resultado dice por qué. 0 = sin tope.
    void setBudget(int wallMs, int totalTokens) { m_wallMs = wallMs; m_totalTokens = totalTokens; }
    int tokensUsed() const { return m_maxPromptTokens + m_outputTokens; }

    // System prompt del sub-agente. Pura y estática → unit-testeable. honey=true
    // suma la directiva de frugalidad (código YAGNI, respuesta-primero, salida
    // mínima) para que el sub-árbol entero emita menos. Se propaga desde la
    // directiva 'honey' del perfil del agente principal.
    static QString systemPrompt(const QString &cwd, bool honey);

signals:
    void progressed(const QString &id, const QString &note);   // tool/avance (para tarjeta en vivo)
    void finished(const QString &id, const QString &result, bool ok);

private slots:
    void onToolExecuted(const QVariantMap &result);

private:
    void runCompletion();
    // Despacha el tool_call `call` al worker, salvo que el guardrail lo clasifique
    // destructivo: en ese caso NO ejecuta, inyecta un tool result de rechazo y sigue
    // con el resto del turno. Devuelve true si despachó (hay que esperar el worker),
    // false si lo bloqueó (ya avanzó al siguiente).
    bool dispatchCall(const QJsonObject &call);
    void handleStreamData();
    void handleStreamFinished(bool ok, const QString &err);
    void finishUp(const QString &result, bool ok);
    void stopWith(const QString &reason);

    QString m_id;
    QString m_serverBaseUrl;
    QString m_modelId;
    QString m_cwd;
    QString m_taskPrompt;
    double  m_temperature = -1.0;
    bool    m_honey = false;
    QString m_reasoningEffort;
    int     m_reasoningBudget = -1;
    int     m_maxOutputTokens = 32768;
    QStringList m_hiddenPaths;                // ver AgentToolRunner::accountServerPaths
    bool    m_shellNetworkIsolation = true;   // código local sin red (ver ShellNetwork)
    bool    m_hitlDestructive = true;   // guardrail: rechazar destructivas (headless)
    bool    m_readOnly = false;
    bool    m_readOnlyShell = false;
    bool    m_desktopBlocked = false;
    QStringList m_allowedTools;
    int     m_wallMs = 0;
    int     m_totalTokens = 0;
    int     m_maxPromptTokens = 0;
    int     m_outputTokens = 0;
    QString m_systemOverride;

    QNetworkAccessManager *m_nam = nullptr;
    QNetworkReply *m_reply = nullptr;
    QThread *m_workerThread = nullptr;
    AgentToolRunner *m_worker = nullptr;

    QJsonArray m_messages;        // conversación API del sub-agente
    QJsonArray m_pendingCalls;    // tool_calls del turno actual
    QString    m_execCallId;
    QString    m_lastAssistantText;

    QByteArray m_sseBuf;
    QString    m_streamContent;
    QHash<int, QJsonObject> m_streamToolCalls;

    int  m_iters = 0;
    bool m_done = false;
    bool m_paused = false;
    bool m_waiting = false;   // hay un pedido esperando a que se suelte la pausa
    static constexpr int kMaxIters = 40;
};
