#pragma once
#include "AgentTypes.h"
#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

// Interfaz común para todos los runtimes de agente (opencode, goose, raw, ...).
// Cada backend es un QObject que gestiona su proceso/conexión y emite señales
// que AppController repropaga a QML. La UI nunca conoce el backend concreto.
class IAgentBackend : public QObject
{
    Q_OBJECT
public:
    explicit IAgentBackend(QObject *parent = nullptr) : QObject(parent) {}
    ~IAgentBackend() override = default;

    virtual QString adapter() const = 0;
    virtual bool running() const = 0;

    // Ciclo de vida
    virtual void start(const AgentContext &ctx) = 0;
    virtual void stop() = 0;

    // Conversación
    virtual void sendMessage(const QString &text) = 0;
    virtual void cancelGeneration() {}
    // Precalentamiento del prompt-cache: pide al server que prefil-ee el prefijo
    // estable (system+tools+historial) SIN generar respuesta, para que el próximo
    // sendMessage solo evalúe el sufijo nuevo. Lo dispara Ingi Charla cuando el
    // usuario empieza a hablar (el LLM "piensa" mientras el usuario habla).
    // Default: no-op (backends cloud no lo necesitan / no exponen KV cache).
    virtual void prefillWarmup() {}
    // true mientras el texto que se está generando es PROVISIONAL: hubo una
    // acción externa (escritorio/MCP) todavía sin observar y la compuerta de
    // verificación puede retener esta respuesta. La voz no lo habla en vivo
    // (si se retiene, se habría escuchado una respuesta que después cambia).
    virtual bool provisionalAnswerPending() const { return false; }
    // Steering: interrumpe el turno/generación en curso (cancela tools/aprobación
    // pendientes) y envía `text` como turno nuevo de inmediato. Default: si no hay
    // soporte específico, equivale a enviar normal.
    virtual void steerMessage(const QString &text) { sendMessage(text); }
    // Cola: si hay un turno en curso, guarda `text` y lo envía cuando el turno
    // termine por completo; si no hay turno, lo envía ya. Default: enviar normal.
    virtual void queueMessage(const QString &text) { sendMessage(text); }
    virtual int queuedCount() const { return 0; }
    virtual QStringList queuedMessages() const { return {}; }
    // Cambios puntuales sobre la cola visible. Devuelven false si el índice o el
    // texto no son válidos, para que la UI pueda conservar su edición local.
    virtual bool updateQueuedMessage(int index, const QString &text)
        { Q_UNUSED(index) Q_UNUSED(text) return false; }
    virtual bool removeQueuedMessage(int index) { Q_UNUSED(index) return false; }
    virtual void clearQueue() {}

    // Sesiones (no todos los backends las soportan; default: no-op)
    virtual void newSession() {}
    virtual void newSessionInProject(const QString &projectDir) { Q_UNUSED(projectDir) }
    virtual void switchSession(const QString &sessionId) { Q_UNUSED(sessionId) }
    virtual void renameSession(const QString &sessionId, const QString &title)
        { Q_UNUSED(sessionId) Q_UNUSED(title) }
    virtual void deleteSession(const QString &sessionId) { Q_UNUSED(sessionId) }
    // Borra TODAS las sesiones de un proyecto (default: no-op).
    virtual void deleteProject(const QString &projectDir) { Q_UNUSED(projectDir) }
    virtual void forkSession(const QString &sessionId) { Q_UNUSED(sessionId) }
    virtual void refreshSessions() {}

    // Aprobación de herramientas (human-in-the-loop)
    virtual void approveTool(const QString &id, bool always = false)
        { Q_UNUSED(id) Q_UNUSED(always) }
    virtual void rejectTool(const QString &id) { Q_UNUSED(id) }
    // Nadie contestó la aprobación a tiempo (Task desatendida). NO es un "no":
    // la acción no se ejecuta y el agente recibe que quedó pendiente para el
    // usuario, así sigue con lo que no la necesita (idea de Dodaios, fila 154).
    virtual void expireApproval(const QString &id, int waitedSeconds)
        { Q_UNUSED(id) Q_UNUSED(waitedSeconds) }
    // Política: "auto" (aprueba todo), "ask" (auto lectura, pide escritura+shell),
    // "manual" (pide todo). Default del backend: "ask".
    virtual void setApprovalPolicy(const QString &mode) { Q_UNUSED(mode) }
    // Computer use: respuesta a computerUseChoiceNeeded. "background" (sin tocar
    // mouse/teclado del usuario), "foreground" (controla la PC) o "cancel".
    virtual void resolveComputerUseChoice(const QString &choice) { Q_UNUSED(choice) }
    virtual QString computerUseMode() const { return QString(); }
    // Reglas de permiso por patrón (una por línea: "allow|deny|ask [kind:]<glob>").
    // Se evalúan antes de la política global. Default: sin reglas.
    virtual void setPermissionRules(const QString &rules) { Q_UNUSED(rules) }
    // Revertir una edición de archivo aplicada por el agente (default: no-op).
    virtual void revertEdit(const QString &path) { Q_UNUSED(path) }
    // Ajuste del agente: system prompt extra + temperatura (<0 = default del server).
    virtual void setAgentTuning(const QString &systemExtra, double temperature)
        { Q_UNUSED(systemExtra) Q_UNUSED(temperature) }
    // Puente opcional para handoffs a CLIs externos administrados por la app.
    // Los backends que no delegan conservan el no-op compatible.
    virtual void completeManagedAgentRun(const QString &requestId,
                                         const QVariantMap &run)
        { Q_UNUSED(requestId) Q_UNUSED(run) }

    // Estado expuesto a la UI
    virtual QString currentSessionId() const { return {}; }
    virtual QString currentSessionTitle() const { return {}; }
    virtual QString currentProjectDir() const { return {}; }
    virtual QVariantList messages() const { return {}; }
    virtual QVariantList sessions() const { return {}; }

signals:
    void runningChanged();
    // El turno actual terminó por completo (sin tools/aprobaciones pendientes).
    // Lo usa el scheduler de Tasks para saber cuándo apagar un agente auto-iniciado.
    void turnFinished();
    void messagesChanged();
    // Update incremental SOLO del texto del mensaje en `index` durante streaming.
    // Permite a la UI refrescar una burbuja sin reconstruir toda la lista (evita
    // el jank de re-instanciar todos los delegates por cada token). Estructura
    // (mensajes nuevos, tarjetas de tool, fin de turno) sigue por messagesChanged.
    void streamingText(int index, const QString &content);
    // La cola de mensajes pendientes cambió (encolar/desencolar/limpiar).
    void queueChanged();
    void sessionsChanged();
    void logAppended(const QString &chunk);
    // Eventos normalizados del ciclo del agente: session.start, prompt.submit,
    // context.preflight/resync y tool.request/start/finish. Los consumidores no
    // deben depender del payload particular de Claude/Codex/OpenCode.
    void agentLifecycleEvent(const QVariantMap &event);
    void toolApprovalNeeded(const QVariantMap &toolCall);
    // El pedido necesita usar la PC y el usuario todavía no eligió cómo. El
    // turno queda en espera hasta resolveComputerUseChoice.
    void computerUseChoiceNeeded(const QString &request);
    // Actividad de control del escritorio para indicadores de privacidad/UI.
    // active=false marca el fin incluso cuando la tool falla.
    void desktopActivityChanged(bool active, const QString &tool, const QString &detail);
    void errorOccurred(const QString &message);
    // Uso de contexto del último turno: tokens usados / límite (n_ctx). -1 = desconocido.
    void contextUsage(int used, int limit);
    void contextManaged(int workingTokens, int transcriptTokens,
                        qint64 prunedTokens, int pruneEvents);
    // El agente quiso usar subagents (tool `task`) pero git no está instalado.
    void gitRequired();
    // Resultado de inspeccionar el chat-template del modelo (vía /props de
    // llama-server): si respondió y si la plantilla referencia tools. Lo usa
    // AppController para advertir si el perfil activo no soporta tool-calling.
    void chatTemplateDetected(bool haveTemplate, bool supportsTools);
    void managedAgentRunRequested(const QVariantMap &request);
    void managedAgentRunCancelRequested(const QString &requestId);
};
