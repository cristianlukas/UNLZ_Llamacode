#pragma once
#include <QDate>
#include "IAgentBackend.h"
#include "AgentProgressGovernor.h"
#include "RegressionGate.h"
#include "HarnessEventLog.h"
#include "HarnessEffectLedger.h"
#include "HarnessCapabilitySnapshot.h"
#include "AgentLifecycle.h"
#include "AgentRunStore.h"
#include "AgentDeliverableStore.h"
#include "ToolExecutionSafety.h"
#include "core/profiles/HarnessEngine.h"
#include "core/profiles/HarnessSpec.h"
#include "ToolSurfaceRouter.h"
#include <QHash>
#include <QList>
#include <QSet>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSharedPointer>
#include <QElapsedTimer>
#include <QPointer>

struct AgentDurableRunState;

class QThread;
class QTimer;
class AgentToolRunner;
class SubAgentRunner;
class HarnessWorkerDriver;
class AuxiliaryInferenceWorker;

// Backend propio ("llamaagent"): loop ReAct con tool-calling OpenAI contra
// llama-server. No lanza proceso externo; ejecuta tools nativas (lectura/
// escritura/shell/grep) con aprobación human-in-the-loop vía IAgentBackend.
class LlamaAgentBackend : public IAgentBackend
{
    Q_OBJECT
public:
    // Contexto con el que arrancó (server, modelo, slots): Charla lo usa para
    // lanzar agentes en paralelo contra el mismo llama-server.
    const AgentContext &context() const { return m_ctx; }
    explicit LlamaAgentBackend(QObject *parent = nullptr);
    ~LlamaAgentBackend() override;

    QString adapter() const override { return QStringLiteral("llamaagent"); }
    bool running() const override { return m_running; }

    void start(const AgentContext &ctx) override;
    void stop() override;
    void sendMessage(const QString &text) override;
    // Envía un payload enriquecido al modelo, pero conserva en conversación,
    // título y auditoría únicamente el texto que realmente escribió el usuario.
    void sendMessageWithVisibleText(const QString &apiText, const QString &visibleText);
    static QString visibleUserTextForTest(const QString &apiText, const QString &visibleText);
    void prefillWarmup() override;
    void cancelGeneration() override;
    void steerMessage(const QString &text) override;
    void queueMessage(const QString &text) override;
    int queuedCount() const override;
    QStringList queuedMessages() const override;
    bool updateQueuedMessage(int index, const QString &text) override;
    bool removeQueuedMessage(int index) override;
    void clearQueue() override;

    // Rebobinar la conversación al estado previo a un mensaje de usuario (índice
    // en la lista de UI). Trunca mensajes + contexto y revierte edits posteriores.
    void rollbackToMessage(int msgIndex);
    // Editar el texto de un mensaje (user o IA) en msgIndex y descartar todo lo
    // posterior. Rebuildea m_apiMessages (system + turnos de texto) → pierde la
    // estructura de tool_calls pero deja el contexto válido para continuar.
    void editMessage(int msgIndex, const QString &newText);

    void newSession() override;
    void newTaskSession();
    // Cierra la sesión efímera de la Task y restaura la sesión previa del usuario.
    void endTaskSession();
    void newSessionInProject(const QString &projectDir) override;
    void switchSession(const QString &sessionId) override;
    void renameSession(const QString &sessionId, const QString &title) override;
    void deleteSession(const QString &sessionId) override;
    void deleteProject(const QString &projectDir) override;
    void forkSession(const QString &sessionId) override;
    void forkSessionAtMessage(int msgIndex);
    void refreshSessions() override;
    // Descarta sesiones sin ningún mensaje (creadas y abandonadas). `keepId`
    // nunca se toca (la sesión recién creada / recién abierta).
    void pruneEmptySessions(const QString &keepId);
    bool sessionHasNoMessages(const QString &sessionId) const;

    void approveTool(const QString &id, bool always = false) override;
    void rejectTool(const QString &id) override;
    void expireApproval(const QString &id, int waitedSeconds) override;
    // Resultado que ve el modelo cuando la aprobación venció sin respuesta. Pura.
    static QString approvalTimeoutResult(int waitedSeconds);
    void setApprovalPolicy(const QString &mode) override;
    void resolveComputerUseChoice(const QString &choice) override;
    QString computerUseMode() const override { return m_computerUseMode; }
    // Tests: fijar el modo de la sesión sin pasar por la pregunta.
    void setComputerUseModeForTest(const QString &mode) { m_computerUseMode = mode; }
    bool computerUseChoicePending() const { return m_cuAwaitingChoice; }
    // Marca los args de una tool desktop_* para que el runner no use mouse/teclado.
    static int toolSchemaTokensForTest(const QJsonArray &tools);
    // Agrega lo que dijo el usuario a los argumentos de commitment_suggest.
    static QJsonValue withUserText(const QJsonValue &arguments, const QString &text);
    static QString userTurnsText(const QJsonArray &messages);
    // Compromisos confirmados y cercanos para retomarlos en otra conversación.
    static QString openCommitmentsSection(const QVariantList &reminders, const QDateTime &now);
    static QJsonValue markBackgroundDesktopArgs(const QJsonValue &arguments);
    // Instrucciones del turno cuando el usuario eligió "en segundo plano".
    static QString backgroundComputerUseNote();
    // Razonamiento invisible (Pensar apagado y el modelo piensa igual): cuándo
    // cortarlo y qué mostrar mientras tanto.
    static bool shouldCutHiddenReasoning(bool thinkingEnabled, int hiddenChars,
                                         bool hasOutput, int retriesUsed);
    static QString hiddenReasoningIndicator(int hiddenChars);
    // Línea de log cuando el modelo "no respondió nada": qué llegó por cada canal.
    static QString emptyResponseDiagnostic(const QString &rawContent, int hiddenReasonChars,
                                           const QString &visibleReason,
                                           const QString &finishReason, int genTokens);
    // Tests: el payload del modo texto (tools descritas en el system prompt).
    QJsonObject textToolPayloadForTest(const QJsonObject &nativePayload) const
    { return buildTextToolPayload(nativePayload); }
    void setPermissionRules(const QString &rules) override;
    void revertEdit(const QString &path) override;
    void setAgentTuning(const QString &systemExtra, double temperature) override;
    void setProgressPolicy(const AgentProgressGovernor::Policy &policy,
                           int quickToolTimeoutSec = 15);
    // HARNESS MODULAR: políticas que antes eran constantes compiladas. Los
    // defaults de los módulos reproducen exactamente el comportamiento previo,
    // así que no llamarlos = no regresionar.
    void setLoopPolicy(const HarnessLoopModule &loop);
    void setContextPolicy(const HarnessContextModule &context);
    void setEscalationPolicy(const HarnessEscalationModule &escalation);
    // Memoria inyectada en el system prompt (hechos + memoria de proyecto) y
    // gate de la consolidacion automatica. Ver modulo `memory` del HarnessSpec.
    void setMemoryPolicy(const HarnessMemoryModule &memory);
    void setAuxiliaryInferenceWorker(AuxiliaryInferenceWorker *worker);
    HarnessMemoryModule memoryPolicyForTest() const { return m_memoryPolicy; }
    void setKnowledgePolicy(const HarnessKnowledgeModule &knowledge);
    HarnessKnowledgeModule knowledgePolicyForTest() const { return m_knowledgePolicy; }
    HarnessEscalationModule escalationPolicyForTest() const { return m_escalationPolicy; }
    HarnessLoopModule loopPolicyForTest() const { return m_loopPolicy; }
    HarnessContextModule contextPolicyForTest() const { return m_contextPolicy; }
    // Directivas de usuario (packs .md) a inyectar tras las built-in, en orden.
    // Cada entrada: {slug, body, when}. `when` gatea la inyección por contexto
    // (tools.desktop / vision / project.hasGit); vacío = siempre.
    void setCustomDirectives(const QVariantList &directives);
    QVariantList customDirectivesForTest() const { return m_customDirectives; }
    // Tope de tamaño del system prompt compuesto (0 = sin tope). No trunca:
    // avisa por log — cortar una instrucción al medio es peor que un prompt largo.
    void setPromptMaxChars(int chars) { m_promptMaxChars = qMax(0, chars); }
    // Evaluación pura del gate `when` de una directiva de usuario.
    static bool directiveConditionMet(const QString &when, const QVariantMap &facts);
    // Claves de los hechos que entiende `when` (para la UI y el editor). Ver el
    // .cpp: son la única fuente, y un test fija que coincidan con directiveFacts.
    static QStringList directiveFactKeys();
    QVariantMap directiveFactsForTest() const { return directiveFacts(false); }
    void setDeterministicSeed(int seed) { m_seed = seed; }

    // El backend sigue siendo el mismo loop ReAct en ambos perfiles durante la
    // primera etapa, pero el contrato, las sesiones y la evidencia quedan
    // explícitamente aislados. Los getters son para QA/benchmarks y no forman
    // parte del flujo normal de la UI.
    QString harnessEngineIdForTest() const { return m_harnessEngineId; }
    int harnessEngineVersionForTest() const { return m_harnessEngineVersion; }
    QString harnessStorageDirForTest() const { return storageDir(); }
    QString harnessEventLogPathForTest() const { return m_harnessEventLog.path(); }
    HarnessCapabilitySnapshot harnessCapabilitiesForTest() const { return m_harnessCapabilities; }
    bool harnessWorkerConfiguredForTest() const;
    bool harnessWorkerReadyForTest() const { return m_harnessWorkerReady; }

    // Razonamiento (Qwen3): on por defecto para que el agente piense las tools.
    void setThinkingEnabled(bool enabled);
    bool thinkingEnabled() const { return m_thinkingEnabled; }
    void setReasoningPolicy(const QString &effort, int budget);
    void setThinkingLeakGuard(bool enabled) { m_thinkingLeakGuard = enabled; }
    void setStablePhasePrefix(bool enabled) { m_stablePhasePrefix = enabled; }
    // Ingi Charla en modo asistente: el agente es la voz de la PC. Cambia la
    // identidad del system prompt (asistente hablado en vez de agente de coding),
    // pide respuestas cortas para TTS y anunciar antes de usar tools. Lo prende
    // AppController mientras la charla está activa y lo apaga al salir.
    void setVoiceMode(bool enabled);
    bool voiceMode() const { return m_voiceMode; }
    bool stablePhasePrefixForTest() const { return m_stablePhasePrefix; }
    QVariantMap efficiencySummary() const;
    QVariantMap progressSummary() const {
        return {{QStringLiteral("progressEvents"), m_progressEvents},
                {QStringLiteral("stagnationEvents"), m_stagnationEvents},
                {QStringLiteral("replanEvents"), m_replanEvents}};
    }
    void setEphemeralSessions(bool enabled) { m_ephemeralSessions = enabled; }
    // Título breve y determinista a partir del primer objetivo del usuario.
    // Público para cubrir el límite de tres palabras sin requerir un servidor.
    static QString suggestSessionTitle(const QString &firstPrompt);

    // Adjuntos (imágenes/docs) a incluir en el PRÓXIMO sendMessage (modelo VL).
    void setPendingAttachments(const QStringList &paths) { m_pendingAttachments = paths; }

    // Capacidad de visión del server activo (mmproj cargado). Cuando una tool
    // devuelve una captura (desktop_observe / browser screenshot), si hay visión
    // la imagen se inyecta en el contexto como mensaje user con image_url, así el
    // modelo VE el resultado que pidió observar (loop de debug visual recursivo).
    void setVisionAvailable(bool v) { m_visionReady = v; }
    // Captura opt-in para el inspector de Tasks; no afecta el modo headless
    // normal ni la conversación de Chat.
    void setLivePreviewEnabled(bool enabled);
    // Experimento de orden de contexto aislado a Computer Use. La bandera queda
    // apagada por defecto y sólo se aplica después de una tool desktop_*.
    void setComputerUseSandwich(bool enabled);
    bool computerUseSandwichForTest() const { return m_computerUseSandwich; }
    // Pausa la planificación de nuevas tools sin matar la tool que ya está en
    // vuelo. stepExecution() permite liberar exactamente una acción.
    void setExecutionPaused(bool paused);
    void stepExecution();
    bool executionPaused() const { return m_executionPaused; }

    // Forzar el protocolo textual de tools (TOOL_CALL por texto) desde el primer
    // request, sin esperar el 400 del server. Lo activa AppController cuando el
    // tool-calling del modelo activo es "unsupported" (chat-template del GGUF sin
    // tools, ej. Gemma): así el modelo igual puede operar tools vía texto.
    void setForceTextTools(bool v) { m_forceTextTools = v; }
    // Pura: ¿historial + schemas nativos + una reserva mínima de salida exceden
    // el contexto? ctxLimit <= 0 (desconocido) → false.
    static bool nativeToolSchemasOverflow(int ctxLimit, int historyTokens, int schemaTokens);

    // Protocolo declarado por el perfil (módulo `protocol` del HarnessSpec):
    //   "auto"   → como siempre: nativo, con fallback a texto si el server da 400
    //   "text"   → texto desde el primer request (= setForceTextTools(true))
    //   "native" → nativo y NO caer a texto aunque el server rechace (útil para
    //              detectar un perfil mal armado en vez de degradar en silencio)
    void setToolProtocol(const QString &mode);
    QString toolProtocolForTest() const { return m_toolProtocol; }

    // Servers MCP (stdio) a usar. Cada entrada: {name, command, type, enabled}.
    // Se relanzan en start(). Sus tools se inyectan con prefijo mcp__<server>__<tool>.
    void setMcpServers(const QVariantList &servers);

    // Gating de las tools MCP en el contexto (independiente de qué servers corren).
    // false = buildToolSchemas NO inyecta las tools MCP descubiertas → ahorra el
    // payload de schemas MCP por request. Lo setea el perfil de agente (mcpEnabled):
    // las tools MCP no están en toolCatalog(), así que enabledTools no las apaga.
    void setMcpToolsEnabled(bool on) { m_mcpToolsEnabled = on; }
    // Política global de privacidad: oculta/bloquea tools con salida de red.
    // No reemplaza un firewall; run_shell puede lanzar procesos con su propia red.
    void setPrivacyModeEnabled(bool enabled);
    bool privacyModeEnabledForTest() const { return m_privacyModeEnabled; }

    // Cuentas de correo (con password resuelto) para las tools email_*. Se
    // reenvían al worker. mailAutoSend=true permite que email_send NO pida
    // aprobación (default false: enviar correo es acción externa irreversible).
    void setMailAccounts(const QVariantList &accounts);
    // Credenciales efímeras para Gmail/Calendar/Tasks de sólo lectura.
    void setGoogleWorkspaceCredentials(const QString &accessToken,
                                       const QStringList &grantedScopes);
    void setWebProviders(const QVariantList &providers);
    // Política de skills portables proveniente del HarnessSpec.
    void setPortableSkillPolicy(const HarnessSkillsModule &policy);
    HarnessSkillsModule portableSkillPolicyForTest() const { return m_skillPolicy; }
    void setMailAutoSend(bool on) { m_mailAutoSend = on; }

    // Guardrail "Zero-Autonomy": si una tool es destructiva/irreversible (borrado
    // recursivo, format, drop de DB, memory forget/prune, click de escritorio sobre
    // un control delete/eliminar/format), fuerza aprobación humana AUNQUE el modo sea
    // auto o haya Task auto-approve. Excepción: modo "super" (autonomía total). ON por
    // defecto. Es el mismo mecanismo que el gate de email_send.
    void setHitlDestructive(bool on) { m_hitlDestructive = on; }
    void setShellNetworkIsolation(bool on) { m_shellNetworkIsolation = on; }
    // Juez de decisión (Mica, /v1/systemone): segunda opinión que sólo AGREGA
    // aprobaciones a acciones que el guardrail fijo dejó pasar. Vacío = apagado.
    void setDecisionJudgeUrl(const QString &url) { m_decisionJudgeUrl = url.trimmed(); }
    QString decisionJudgeUrl() const { return m_decisionJudgeUrl; }
    // Exigir pruebas guardadas y el conjunto completo en verde al cerrar un pedido de código.
    void setRegressionGateEnabled(bool on) { m_regressionGateEnabled = on; }
    void setRequestReviewEnabled(bool on) { m_requestReviewEnabled = on; }
    // ¿Corresponde consultar al juez para esta tool? (pura, para tests)
    static bool judgeAppliesTo(const QString &kind, bool alreadyGated, bool willAutoApprove,
                               const QString &approvalMode);
    // Clasificador puro (testeable): true si (name,args) representa una acción
    // destructiva/irreversible según las heurísticas de shell/desktop/memory.
    // desktopControlsText = salida cacheada del último desktop_controls (formato
    // 'controlId=<id> [role]... "<name>"' por línea); se usa para resolver el
    // control_id de un desktop_click_element a su nombre y decidir si es destructivo.
    static bool isDestructiveAction(const QString &name, const QJsonObject &args,
                                    const QString &desktopControlsText = QString());

    // Diff unificado simple (prefijo/sufijo común; líneas +/-/ ).
    static QString makeDiff(const QString &oldText, const QString &newText);

    // Sección del system prompt con la disciplina anti-regresión (blast radius,
    // cambios mínimos, correr tests al tocar código existente). Pública y pura →
    // unit-testeable y reusable. La consume buildSystemPrompt().
    static QString developmentDisciplineSection();

    // Sección del system prompt con la "red de tests": detectar el runner del
    // proyecto, escribir un test caja-negra por cada feature/cambio, registrarlo y
    // correr el suite. Pura y testeable. La consume buildSystemPrompt().
    static QString testSafetyNetSection();

    enum RetryClass { RetryNone, RetryTransient, RetryContextOverflow };
    static RetryClass classifyCompletionError(int httpStatus, const QString &errorText);
    // Extrae el límite que un servidor OpenAI-compatible devuelve en un 400 de
    // overflow. Permite aprender el n_ctx real cuando el endpoint no expone
    // /props (por ejemplo vLLM detrás de un perfil cloud).
    static int contextLimitFromError(const QString &errorText);
    static int outputTokenReservation(int contextLimit, int estimatedInputTokens,
                                      bool thinking = false,
                                      bool extendedReasoning = false);
    static int applyOutputTokenBudget(int reservedTokens, int budgetTokens);
    // Salida máxima que el server todavía admite según su 400 por exceso de
    // contexto (Strata y vLLM lo informan). 0 = el error no es de ese tipo.
    static int allowedOutputFromError(const QString &errorText);
    // Tokens reales del prompt según un 400 por exceso de contexto. 0 = no lo dice.
    static int promptTokensFromError(const QString &errorText);
    // Factor real/estimado para el modelo en uso. Sube de inmediato (quedarse corto
    // termina en un 400) y baja de a poco. Nunca es menor que 1.
    static int compactionOutputReserve(int ctxLimit, bool measured);
    static double calibratedTokenScale(double current, int actualTokens, int estimatedTokens);

    // Sección del system prompt sobre contexto del proyecto: entender el PORQUÉ
    // antes de tocar (no romper workarounds deliberados), revisar co-cambios por
    // git, y dejar las decisiones durables en .llamacode/memory.md. Pura y
    // testeable. La consume buildSystemPrompt().
    static QString projectContextSection();

    // Secciones de eficiencia (menos pasos/tool calls) y estilo (respuestas
    // concisas). Antes inline en buildSystemPrompt; extraídas para poder
    // habilitarlas/deshabilitarlas por directiva. Puras y testeables.
    static QString efficiencySection();
    static QString styleSection();
    // Reglas del modo voz (ver setVoiceMode). Pura y testeable. `today` entra
    // al prompt con precisión de DÍA: "buscá el clima de mañana" necesita saber
    // qué día es, y la hora invalidaría el prompt-cache en cada turno.
    static QString voiceModeSection(const QDate &today = QDate());

    // Playbook de AUTOMATIZACIÓN DE ESCRITORIO: guía concreta para operar apps
    // nativas de Windows con las tools desktop_* sin flailar. Camino rápido por
    // teclado (calc/notepad), verificación por TEXTO (desktop_controls/UIA) en vez
    // de capturas cuando no hay visión, y clic semántico por nombre. 'visionReady'
    // adapta si puede usar desktop_observe para VER. Pura y testeable. La consume
    // buildSystemPrompt() sólo si las tools de escritorio están habilitadas.
    static QString desktopPlaybookSection(bool visionReady);
    static bool redundantDesktopConfirmKey(const QString &previousTool,
                                           const QString &previousTypeText,
                                           const QString &key);

    // Sección "Frugalidad (Honey)": reduce lo que el modelo EMITE. Código
    // YAGNI-first (parar en el primer escalón que funciona, sin scaffolding
    // especulativo), respuesta-primero sin narrar, y handoffs agente↔agente
    // densos (clave:valor compacto, no JSON pretty). Pura y testeable. Apaga por
    // defecto vía catálogo (off-by-default), distinta de style/efficiency. La
    // consume buildSystemPrompt().
    static QString honeySection();

    // Sección "Anti-sesgo": endurece el razonamiento contra pattern-matching.
    // Basar la respuesta en las premisas DADAS; "usual/standard/typical/classical"
    // es señal de sesgo (re-examinar); responder una vez cumplida la premisa
    // primaria sin re-derivar checks ya pasados. Opt-in puro (off-by-default),
    // distinta de efficiency (que ataca el sobre-pensar por el lado de pasos).
    // La consume buildSystemPrompt().
    static QString antiBiasSection();

    // Catálogo de DIRECTIVAS del system prompt para la UI de toggles: lista de
    // {key, name, description}. Las keys (discipline/testNet/projectContext/
    // efficiency/style) son la fuente de verdad para buildSystemPrompt y el editor
    // de perfiles de agente. El orden define el de la UI.
    static QVariantList directiveCatalog();

    // Directivas habilitadas (keys de directiveCatalog). Vacío/sin setear =
    // TODAS activas (comportamiento histórico, no regresiona). Refresca el system
    // prompt si ya hay sesión.
    void setDirectives(const QStringList &keys);

    // Hook de test: expone el system prompt construido (buildSystemPrompt es
    // privada). Permite verificar el gating por directiva sin arrancar una sesión.
    QString systemPromptForTest() const { return buildSystemPrompt(); }

    // Hooks de test para medir el PRESUPUESTO DE CONTEXTO que el harness inyecta
    // (system prompt + schemas de tools con MCP + memoria de proyecto) sin una
    // sesión viva. Sirven para bisecar qué toggle infla el contexto (lo que en un
    // perfil al límite de VRAM como MAX-Q tira el decode a swap). No tocan estado
    // de runtime: setean caches/campos que normalmente llena el worker.
    QJsonArray toolSchemasForTest() const { return buildToolSchemas(); }
    void setMcpToolsForTest(const QVariantList &tools) { m_mcpTools = tools; }
    void setMcpHoldMsForTest(int ms) { m_mcpHoldMs = ms; }
    void setCwdForTest(const QString &dir) { m_cwd = dir; }
    // Hooks para testear planCompaction (decide si compactar según budget). El
    // budget depende de si las tools viajan como payload nativo (reservan tokens)
    // o embebidas en texto (modo text-tools → no reservan). Ver test_agent_wire.
    void setCtxLimitForTest(int n) { m_ctxLimit = n; }
    int ctxLimitForTest() const { return m_ctxLimit; }
    void setApiMessagesForTest(const QJsonArray &m) {
        m_apiMessages = m;
        m_transcriptMessages = m;
    }
    QJsonArray apiMessagesForTest() const { return m_apiMessages; }
    void setMessagesForTest(const QVariantList &messages) { m_messages = messages; }
    QString pendingPhaseControlForTest() const { return m_pendingPhaseControl; }
    void setAwaitingApprovalForTest(const QString &id) { m_awaitId = id; }
    QJsonArray transcriptMessagesForTest() const { return m_transcriptMessages; }
    int pruneWorkingContextForTest() { return pruneWorkingContext(); }
    bool planCompactionForTest(int &head, int &keepFrom) const {
        return planCompaction(head, keepFrom);
    }
    // Anti-loop de compactación: aplicar el tramo y leer el contador de estancamiento.
    void applyCompactionForTest(int head, int keepFrom, const QString &summary) {
        applyCompaction(head, keepFrom, summary);
    }
    int compactStallForTest() const { return m_compactStall; }
    double tokenScaleForTest() const { return m_tokenScale; }
    // Arrastre determinista de pedidos/requisitos/pendientes entre compactaciones
    // (pura: no toca estado). Ver el comentario en LlamaAgentBackend.cpp.
    static QJsonObject currentRequestToKeep(const QJsonArray &messages, int head,
                                            int keepFrom, int maxTokens);
    static QString mergeCompactionCarry(const QString &normalizedSummary,
                                        const QJsonArray &range, int dropped, int maxTokens = 0);
    static bool shouldHoldReread(int used, int tokens, int capacity, bool shortRange);
    static QString fileOutline(const QString &path, const QString &content, int maxChars);
    static QString fileMap(const QStringList &paths, const QString &cwd, int maxChars);
    void noteSeenFileForTest(const QString &path) { noteSeenFile(path); }
    QVariantMap contextCompactionSummaryForTest() const {
        return {{QStringLiteral("compactions"), m_compactionCount},
                {QStringLiteral("fallbacks"), m_compactionFallbacks},
                {QStringLiteral("compactionMs"), static_cast<double>(m_compactionMs)}};
    }
    static QString failureFingerprint(const QString &tool, const QString &result);
    // Firma semántica estable para anti-loop: normaliza JSON equivalente
    // (espacios y orden de claves) antes de comparar llamadas consecutivas.
    static QString toolCallSignature(const QString &tool, const QString &arguments);
    // Saca del final de la conversación las repeticiones idénticas de una llamada y deja
    // la primera, con su resultado. removed devuelve cuántas vueltas sacó.
    static QJsonArray dropRepeatedCalls(const QJsonArray &messages, const QString &signature,
                                        int *removed = nullptr);
    // Igual, para vueltas de varias lecturas o que se alternan de a dos o tres.
    static QJsonArray dropRepeatedReadRounds(const QJsonArray &messages, int *removed = nullptr);
    static int toolWatchdogSeconds(const QString &tool, const QJsonObject &arguments,
                                   int quickTimeoutSec = 15, int webTimeoutSec = 180);
    static int repeatedSuffixStart(const QString &text, int repeats = 3,
                                   int minBlockChars = 80);
    // Igual, pero para el razonamiento: exige >= 1200 caracteres repetidos. Al
    // pensar código es normal releer tres veces la misma línea.
    static int repeatedReasoningStart(const QString &text);
    static constexpr int kMaxReasoningLoopRetries = 2;
    // El modelo gastó todo max_tokens pensando y no llegó a responder.
    // La respuesta terminó por el tope de salida, lo diga el server o se deduzca del uso.
    static bool outputWasCut(const QString &finishReason, int generated, int maxTokens);
    static QString keyFirstJson(const QJsonObject &object);
    static QByteArray payloadWire(const QJsonObject &payload);
    static bool reasoningExhaustedOutput(const QString &finishReason, const QString &content);
    // Llamada a tool que el modelo escribió al final del razonamiento sin cerrarlo:
    // el servidor no la entrega como tool_call. Devuelve su texto, o vacío.
    static QString toolCallLeftInReasoning(const QString &reasoning);
    // Inicio de la cola reciente que se conserva al compactar de urgencia: hasta
    // tailTokens, al menos el último mensaje y sin un `tool` huérfano al principio.
    static bool toolResultStillVisible(const QJsonArray &messages, const QString &callId,
                                       const QString &content);
    static int recentTailStart(const QJsonArray &messages, int head, int tailTokens);
    static QString reasoningExhaustedPrompt(const QString &reasoning);
    bool recordToolOutcomeForTest(const QString &tool, bool ok, bool isWrite,
                                  const QString &result) {
        return recordToolOutcome(tool, ok, isWrite, result);
    }
    bool recoveryLearningEligibleForTest() const {
        return m_turnHadDifficulty && m_turnRecovered;
    }
    QJsonObject buildTextToolPayloadForTest(const QJsonObject &nativePayload) const {
        return buildTextToolPayload(nativePayload);
    }

    // Schemas de las tools built-in (sin MCP). Público para reusar en sub-agentes.
    static QJsonArray toolSchemas();
    // Algunos templates Ling emiten JSON válido pero incrustan el siguiente
    // par <arg_key>/<arg_value> dentro del valor del argumento anterior.
    // Normaliza sólo ese patrón acotado antes de entregar la llamada al executor.
    static QJsonObject normalizeTaggedToolArguments(const QJsonObject &arguments);
    static QJsonObject textToolCallFromContent(
        const QString &content, const QString &continuationPrefix = QString());
    // Detecta un TOOL_CALL inicial que quedó incompleto al terminar por length.
    static bool hasIncompleteTextToolCall(const QString &content);
    // Offset donde arranca el SEGUNDO TOOL_CALL de una ráfaga (-1 si no hay).
    static int secondTextToolCallStart(const QString &content);
    // Señal de tool-calling nativo del /props del server (caps > regex jinja).
    static bool toolSupportFromProps(const QJsonObject &props, bool *haveTemplate = nullptr);

    // Texto VISIBLE de una respuesta del modelo según "Pensar". Con Pensar ON deja
    // el content tal cual (la UI muestra <think>). Con Pensar OFF quita los bloques
    // <think>…</think>; pero si el modelo metió TODA la respuesta dentro de <think>
    // (Qwen con thinking off suele hacerlo) y al quitar quedaría vacío, RESCATA el
    // texto interno en vez de mostrar una burbuja vacía: silencio es peor que
    // verboso, y era la causa de los saludos "sin respuesta". PURA → unit-testeable.
    static QString visibleAnswer(const QString &content, bool thinkingEnabled,
                                 bool thinkingLeakGuard = false);
    // Reanuda sólo una respuesta que el server cortó explícitamente por
    // finish_reason=length. Es pura para probar la política sin un server.
    static bool shouldAutoContinueAfterLength(const QString &finishReason,
                                              const QString &content,
                                              int continuations,
                                              int maxContinuations = 2);
    static QString lengthContinuationPrompt();
    static QJsonObject thinkingTemplateKwargs(bool thinkingEnabled,
                                              bool thinkingLeakGuard,
                                              const QString &reasoningEffort = QString());

    // Une los deltas incrementales de tool_calls (streaming OpenAI) en el
    // acumulador `acc` (index → {id,name,arguments}). id/name se setean cuando
    // llegan; arguments se concatena chunk a chunk. PURA → unit-testeable.
    static void mergeToolCallDelta(QHash<int, QJsonObject> &acc,
                                   const QJsonArray &deltaToolCalls);
    // Sólo las tandas compuestas exclusivamente por task conservan el fan-out.
    // Las demás se replanifican tras el primer resultado para no ejecutar
    // argumentos preparados antes de observar la evidencia intermedia.
    static bool toolBatchRequiresReplan(const QJsonArray &toolCalls);
    // Índice de la última tool que se ejecuta antes de cortar la tanda para
    // replanificar (-1 = se ejecuta entera). Ver el .cpp.
    static int toolBatchReplanCutIndex(const QJsonArray &toolCalls);
    // Tools de pura observación (sin efectos) que pueden ir juntas en una tanda.
    // "Dale, lo busco." como respuesta completa: anunció una acción y no la hizo.
    static bool isUnexecutedAnnouncement(const QString &content);
    static bool isBatchSafeReadTool(const QString &name);
    // Tanda mixta → lecturas primero (ver el .cpp).
    static QJsonArray readsFirst(const QJsonArray &toolCalls);

    // Arma el mensaje user multimodal con las capturas observadas por las tools
    // (data-URIs ya codificadas). Devuelve un QJsonObject role=user con content =
    // [text, image_url...]. Objeto vacío si no hay imágenes. PURA → unit-testeable.
    static QJsonObject buildObservationMessage(const QStringList &imageDataUris,
                                               const QStringList &textEvidence = {});
    // Variante experimental: objetivo → estado visual → recordatorio. Se mantiene
    // pura para poder probar que el flag no contamina la ruta histórica.
    static QJsonObject buildComputerUseObservationMessage(
        const QStringList &imageDataUris, const QString &goal, bool enabled);
    static QString computerUseSandwichReminder();
    static QString computerUseSandwichReminderMessage(const QString &goal);

    // Rol para notas inyectadas EN MEDIO de la conversación (hoy: el resumen de
    // compactación). "system" es el rol equivocado: varios chat-templates
    // (DeepSeek-V4 y sus ports jinja) HOISTEAN todos los mensajes system al tope
    // del prompt, así que la nota pierde su posición (el modelo no sabe dónde se
    // cortó el hilo) y encima corre el prefijo → invalida el prompt-cache de todo
    // lo que sigue, en cada turno.
    //   deepseek-v4 → "latest_reminder" (el rol que DS entrenó para esto)
    //   resto       → "user" (aceptado por todo server OpenAI-compat y
    //                 posicionalmente fiel; un rol inventado da 400 en cloud)
    // PURA → unit-testeable.
    static QString midConversationNoteRole(const QString &modelId);

signals:
    // Progreso crudo de la generación actual (razonamiento + respuesta), sin
    // prefijos ni reensamblado visual. Los consumidores que imponen límites de
    // salida no deben contar snapshots de `streamingText`: el bloque <think> se
    // inserta delante de la respuesta y vuelve no monotónicos esos snapshots.
    void generationProgress(int messageIndex, int generatedChars);

public:

    // Cap adaptativo para sub-agentes: combina slots reales del perfil, contexto
    // por secuencia y VRAM. Público/puro para pruebas y UI futura.
    static int adaptiveSubagentLimit(int parallelSlots, int ctxTokens,
                                     double vramTotalMb, double vramFreeMb = 0.0,
                                     int subagentContextTokens = 0);

    // Catálogo de tools built-in con metadata para la UI de habilitar/deshabilitar:
    // lista de {name, group, description, approxTokens}. El orden define el de la UI.
    static QVariantList toolCatalog();

    // Tools deshabilitadas por el usuario (nombres built-in y/o mcp__server__tool).
    // Se excluyen de buildToolSchemas() → no se ofrecen al modelo (ahorra contexto).
    // Apaga la escalada de escritorio: un recorte que no viene de un perfil de
    // agente interactivo (política de Task, benchmark) no se puede reabrir con
    // palabras del pedido. applyAgentProfileCaps la vuelve a permitir.
    void setDisabledTools(const QStringList &names);
    // Oculta schemas y rechaza en runtime cualquier tool que aparezca en la
    // respuesta del modelo. Se usa en turnos proactivos de análisis local.
    void setToolsDisabledForCurrentTurn(bool disabled)
    { m_toolsDisabledForCurrentTurn = disabled; }
    // Per-turn cap used by bounded background analyses. Zero restores the
    // profile-derived reservation without changing later interactive turns.
    void setOutputTokenLimitForCurrentTurn(int tokens)
    { m_turnOutputTokenLimit = qBound(0, tokens, 1000000); }
    void setDesktopEscalationAllowed(bool on) { m_desktopEscalationAllowed = on; }
    bool desktopEscalationAllowed() const { return m_desktopEscalationAllowed; }
    // Si el perfil activo no trae tools de escritorio (p.ej. "Intermedio", de
    // código) y el pedido es de computer use, las suma para el resto de la
    // sesión. Sin esto el agente respondía "no puedo abrir aplicaciones". No
    // actúa en modo privacidad. Devuelve true si habilitó algo.
    bool escalateDesktopToolsIfRequested(const QString &prompt);
    bool desktopToolsEscalated() const { return m_desktopEscalated; }
    // Recorte adaptativo de la superficie inicial. No modifica permisos: sólo
    // decide qué schemas se anuncian en el primer request.
    void setAdaptiveToolRouting(bool enabled);
    QVariantMap toolSurfaceDecisionForTest() const
    { return m_toolSurfaceDecision.toVariantMap(); }

    // Permisos de filesystem por Task (no persisten; aplican a la corrida actual).
    //   scope = "project" → confinado al cwd (default)
    //           "folder"  → confinado al cwd + las `folders` indicadas
    //           "full"    → sin confinamiento (todo el disco)
    void setTaskScope(const QString &scope, const QStringList &folders);
    // Restaura el confinamiento según el modo de aprobación persistido y limpia roots.
    void clearTaskScope();
    // Auto-aprueba todas las tools (salvo email_send gateado) durante una Task, sin
    // tocar la preferencia persistida (m_approvalMode).
    void setTaskAutoApprove(bool on);

    // Config del modelo maestro (tool ask_teacher). Se reenvía al worker.
    void setTeacherConfig(const QString &url, const QString &model, const QString &key);
    // Endpoint/modelos opcionales para embeddings y rerank. No altera el chat
    // ni el endpoint del maestro.
    void setAuxiliaryServerConfig(const QString &url, const QString &embeddingModel,
                                  const QString &rerankModel, const QString &bearer);
    // Config de maestro tipo CLI (claude-code / codex). Se reenvía al worker.
    // escalation: "manual"|"auto"|"both"; autoAfterFails dispara el escalado auto.
    void setMasterCli(const QString &kind, const QString &cliName, const QString &cliPath,
                      const QString &escalation, int autoAfterFails,
                      bool applyEdits, int timeoutSec);
    // Cadena de fallbacks del maestro (resuelta por AppController: keys y cliPath
    // ya resueltos). Se reenvía al worker. Tiene prioridad sobre setMasterCli.
    void setMasterChain(const QVariantList &chain, const QString &escalation,
                        int autoAfterFails);
    void completeManagedAgentRun(const QString &requestId,
                                 const QVariantMap &run) override;
    // Escalado manual: el usuario pide pasar el problema actual al maestro.
    // Envía un turno que instruye al agente a usar ask_teacher. Devuelve false si
    // no hay maestro configurado.
    bool escalateToMaster(const QString &problem);
    bool masterConfigured() const {
        return !m_masterChain.isEmpty() || m_masterKind != QLatin1String("none");
    }

    // Memoria por proyecto: ruta del archivo de memoria dentro de un cwd.
    static QString memoryFilePath(const QString &cwd);

    // Raíz de trabajo utilizable, o vacío si `dir` no sirve como proyecto.
    // Rechaza el home del usuario, su carpeta padre y la raíz de una unidad:
    // ahí las tools (con auto-aprobación) escribirían sobre .ssh/.claude/perfiles.
    static QString safeProjectDir(const QString &dir);
    // Workspace aislado que se usa cuando no hay proyecto válido. Nunca el home.
    static QString fallbackWorkspaceDir();

    // Normaliza el historial antes de enviarlo a backends OpenAI-compatible:
    // elimina pares assistant/tool incompletos, conserva un user de anclaje y
    // evita system messages no iniciales (degradados con midConversationNoteRole,
    // que depende del modelo).
    static QJsonArray sanitizeApiMessagesForWire(const QJsonArray &messages,
                                                 const QString &modelId = QString());

    // Poda de capturas viejas (pura, testeable): conserva las imágenes solo en los
    // últimos `keepLast` mensajes que las tengan; en los anteriores reemplaza cada
    // image_url por un texto "[captura omitida]". Cada screenshot son miles de
    // tokens de prefill con mmproj — una sesión con varias desktop_observe
    // acumulaba prompts de 50k+ tokens (minutos de prefill en frío).
    static QJsonArray trimStaleImages(const QJsonArray &messages, int keepLast = 1);

    // Payload de precalentamiento del prompt-cache (pura, testeable): mismo
    // prefijo que un turno real pero max_tokens=1, stream=false, cache_prompt=true.
    static QJsonObject buildWarmupPayload(const QJsonArray &wireMessages,
                                          const QJsonArray &tools,
                                          const QString &modelId,
                                          double temperature,
                                          bool thinkingEnabled,
                                          const QString &reasoningEffort = QString(),
                                          int reasoningBudget = -1);

    // Qwen/vLLM incluye las tools en el prefijo de prefix caching. MCP puede
    // entregarlas con otro orden de tools o de claves JSON aunque el schema
    // sea idéntico. Canonicalizamos objetos recursivamente y ordenamos sólo el
    // array de tools; los demás arrays conservan su orden semántico.
    static QJsonArray canonicalizeToolSchemasForWire(const QJsonArray &tools);

    // Consolidación de memoria (background): corre 1 completion sobre el transcript
    // actual y extrae hechos durables → MemoryStore (source="consolidation"). Async,
    // fire-and-forget. Se dispara solo al dejar una sesión y puede invocarse manual.
    void consolidateMemory(bool recoveredSkill = false);
    void cancelMemoryConsolidation(const QString &sessionId = QString());
    void finishMemoryConsolidation(const QString &jobId, bool ok,
                                  const QString &response);

    QString currentSessionId() const override {
        return m_viewSessionId.isEmpty() ? m_sessionId : m_viewSessionId;
    }
    QString currentSessionTitle() const override {
        return m_viewSessionId.isEmpty() ? m_sessionTitle : m_viewSessionTitle;
    }
    QString currentProjectDir() const override {
        return m_viewSessionId.isEmpty() ? m_cwd : m_viewProjectDir;
    }
    QVariantList messages() const override {
        return m_viewSessionId.isEmpty() ? m_messages : m_viewMessages;
    }
    QVariantList sessions() const override;
    bool isBusy() const;               // turno/tool/compactación en curso
    bool selectedSessionBusy() const;  // runtime de la sesión visible

private:
    void sendMessageImpl(const QString &apiText, const QString &visibleText);
    enum CompletionMode { NativeFull, NativeCompat, TextTools };

    // Loop
    void runCompletion();
    void postCompletionRequest(QJsonObject payload, CompletionMode mode);
    QJsonObject buildTextToolPayload(const QJsonObject &nativePayload) const;
    void processPendingCalls();     // procesa m_pendingCalls (approval/exec)
    void resetPendingBatchReplan();
    void flushPendingPhaseControl();
    void finishTurn(const QString &finalText, bool persistFinalToApi = true,
                    const QString &terminalStatus = QStringLiteral("completed"));
    void appendAssistantText(const QString &text);
    void setTyping(bool typing);

    // Tools
    QJsonArray buildToolSchemas() const;             // built-in + MCP (cache)
    static QString toolKind(const QString &name);    // read | write | shell | mcp
    static QStringList requiredArgs(const QString &name);

    // Worker de ejecución de tools (hilo aparte; no bloquea UI).
    void ensureWorker();
    void configureWorker();
    QString connectedMcpServers() const;
    void initMcpServers();             // arranca los servidores MCP (ninguno en Modo privacidad)
    bool holdForMcpServers();          // true = el primer pedido espera a los servidores MCP
    void releaseMcpHold();
    void restartWorkerAfterTimeout();
    void abandonWorkerAfterTimeout();
    void teardownWorker();
    void startHarnessWorker();
    void stopHarnessWorker();
    void failExternalWorkerCalls(const QString &reason);
    void failWorkerCapabilities(const QString &reason);
    void dispatchWorkerCapability(const QString &requestId, const QString &capability,
                                  const QString &operation, const QJsonObject &payload);
    void finishWorkerCapability(const QVariantMap &result);

private slots:
    void onServersReady(const QVariantList &toolDefs);
    void onToolExecuted(const QVariantMap &result);
    void onToolStarted(const QVariantMap &info);          // run_shell async: tarjeta en vivo
    void onToolOutputChunk(const QString &callId, const QString &chunk);
    void onSubFinished(const QString &id, const QString &result, bool ok);
    void onSubProgress(const QString &id, const QString &note);
    void onHarnessWorkerAuthenticated(bool authenticated);
    void onHarnessWorkerCallResult(const QString &callId, const QJsonObject &payload);
    void onHarnessWorkerCapabilityCall(const QString &requestId, const QString &capability,
                                       const QString &operation, const QJsonObject &payload);
    void onHarnessWorkerError(const QString &message);
    void onHarnessWorkerExited(int exitCode);
    void flushQueue();                 // envía el próximo mensaje encolado (si lo hay)

private:
    // Subagents (tool `task`): spawn paralelo en git worktrees aisladas.
    void spawnTasks(const QJsonArray &taskCalls);
    void pumpSubs();                   // lanza subs de la cola hasta el cap
    void launchSub(const QJsonObject &call);
    bool subsActive() const { return !m_subQueue.isEmpty() || !m_subs.isEmpty(); }
    QString createWorktree(const QString &callId, bool &isolated);
    QString mergeAndCleanupWorktree(const QString &callId, bool ok, bool isolated);
    void cancelAllSubs();
    int subagentLimit() const;
    static constexpr int kAbsoluteMaxParallelSubs = 5;

    void interruptForSteer();          // aborta y deja m_apiMessages consistente
    void repairDanglingToolCalls();    // cierra tool_calls sin respuesta tras abortar
    void finalizeLiveToolCard(bool cancelled);  // cierra tarjeta run_shell en vivo

private:
    void approveAndContinue(const QString &id, const QString &response); // once|always|reject
    void emitToolLifecycleFinish(const QString &id, const QString &name, bool ok,
                                 bool isWrite, bool externalWrite,
                                 const QString &content, const QStringList &paths = {});
    void appendToolResult(const QString &id, const QString &name, const QString &content,
                          bool ok = false, bool isWrite = false,
                          bool externalWrite = false, const QStringList &paths = {});
    bool recordToolOutcome(const QString &tool, bool ok, bool isWrite,
                           const QString &result);
    // Burbuja de asistente: crear/cerrar por iteración para no apilar texto LLM
    // con las tarjetas de tools.
    void ensureAssistantBubble();
    void closeAssistantBubble();
    // Tarjeta separada para una ejecución de tool (nombre, comando, salida).
    void appendToolCard(const QString &name, const QString &kind, bool ok,
                        const QString &command, const QString &output);
    void setAssistantStatus(const QString &status);
    static QString toolStatusText(const QString &name, const QString &kind,
                                  const QString &detail = QString());

    // Streaming SSE (igual patrón que RawChatBackend)
    void handleStreamData();             // parsea m_sseBuf incremental
    void handleStreamFinished(bool ok, const QString &err);
    void resetStreamState();
    void resetStreamIdleWatchdog();
    int streamIdleTimeoutMs() const;

    // Sesión + persistencia a disco (patrón RawChatBackend)
    void ensureSession();
    void releaseWorkClaim();
    void configureHarnessEventLog();
    void configureDurableRunStore();
    void beginDurableRun(const QString &objective);
    void finishDurableRun(const QString &status, const QString &detail);
    void scheduleDurableCapture(const QSharedPointer<AgentDurableRunState> &state);
    QString buildSystemPrompt() const;   // prompt base + memoria del proyecto
    void logFromConst(const QString &text) const;  // log desde métodos const
    QVariantMap directiveFacts(bool super) const;  // hechos para el gate `when`
    void fetchContextLimit();            // n_ctx desde /props
    // Aplica Content-Type + Authorization Bearer (si hay provider cloud con apiKey).
    void applyHeaders(QNetworkRequest &req) const;
    // Auto-compactación vía modelo: cuando el historial se acerca al n_ctx del
    // perfil, resume el tramo intermedio con el propio LLM y lo reemplaza por un
    // mensaje de resumen, conservando system + objetivo inicial + cola reciente.
    int  estimateApiTokens() const;      // estimación de tokens del historial API
    int  estimateMessageTokens(const QJsonArray &messages) const;
    bool planCompaction(int &head, int &keepFrom) const;  // ¿hay tramo a compactar?
    void startCompaction(int head, int keepFrom, bool allowQuick = true);  // resumen (async)
    QJsonObject quickSummaryPayload() const;   // resumen sobre lo que el server ya leyó
    static int compactionSummaryTokens(int contextLimit);
    void postCompactionRequest(const QJsonObject &payload, int head, int keepFrom,
                               bool isRetry, const QString &partial, bool quick = false);
    void applyCompaction(int head, int keepFrom, const QString &summary); // reemplaza tramo
    int compactionHead() const;    // system + primer pedido real del usuario (no se compacta)
    void appendApiMessage(const QJsonObject &message);
    void replaceSystemMessage(const QJsonObject &message);
    // Reconstruye el system prompt cuando cambió el contexto (cwd, modo). Sin
    // esto el prompt persistido sigue anunciando el proyecto y los permisos de
    // cuando se creó la sesión, y el modelo pide rutas que el runner deniega.
    void refreshSystemPromptContext();
    void resyncContextAfterMutation(const QString &reason,
                                    const QStringList &knownPaths = {});
    int pruneWorkingContext();
    bool isProtectedContextMessage(const QJsonObject &message) const;
    QString normalizeCompactionSummary(const QString &summary) const;
    QString storageDir() const;
    QString sessionFilePath(const QString &sessionId) const;
    void loadFromDisk();
    void persistIndex() const;
    void persistSession(const QString &sessionId) const;
    void persistAll() const;
    void removeSessionFile(const QString &sessionId) const;
    void saveCurrentSession();           // vuelca m_messages+m_apiMessages al store
    void autoTitleCurrentSession(const QString &firstPrompt);
    void setCurrentSession(const QString &sessionId);
    void showSessionWhileTurnRuns(const QString &sessionId);
    void activateViewedSessionIfIdle();
    void forkSessionImpl(const QString &sessionId, int msgIndex);
    LlamaAgentBackend *viewRuntime() const;
    LlamaAgentBackend *ensureSessionRuntime(const QString &sessionId);
    void copyRuntimeConfigurationTo(LlamaAgentBackend *runtime) const;
    int activeRuntimeCount() const;
    void pumpSessionRuntimes();
    void syncRuntimeSession(const QString &sessionId, LlamaAgentBackend *runtime);

    AgentContext m_ctx;
    QNetworkAccessManager *m_nam = nullptr;
    QNetworkReply *m_compactReply = nullptr;   // request de resumen (compactación)
    QNetworkReply *m_warmupReply = nullptr;    // prefill del prompt-cache (charla)
    bool m_compacting = false;                 // compactación en curso
    int  m_compactStall = 0;                   // compactaciones consecutivas sin reducir tokens
                                               // (anti-loop: si no baja, dejar de compactar)
    int  m_contextPrunedMessages = 0;
    qint64 m_contextPrunedTokens = 0;
    int  m_compactionCount = 0;
    int  m_compactionFallbacks = 0;
    int  m_quickSummaries = 0;                 // resúmenes que reutilizaron la caché
    int  m_quickSummaryMisses = 0;             // fallas seguidas (2 = no insistir)
    QJsonObject m_sentPayload;                 // último pedido enviado al server
    int  m_sentApiCount = 0;                   // m_apiMessages.size() en ese envío
    qint64 m_compactionMs = 0;
    QElapsedTimer m_compactionTimer;
    int  m_lastPromptTokens = 0;
    void learnTokenScale(int actualTokens);
    bool m_tokenScaleKnown = false;  // el server ya informó un tamaño real
    int  m_requestEstimate = 0;      // estimación (sin escalar) del último pedido enviado
    double m_tokenScale = 1.0;       // tokens reales por token estimado (chars/4)
    QPointer<AuxiliaryInferenceWorker> m_auxiliaryInferenceWorker;
    QString m_consolidateJobId;
    QString m_consolidateCwd;
    QString m_consolidateSessionId;
    QString m_consolidateCorrelationId;
    QStringList m_consolidateUserMessages;
    QHash<QString, int> m_consolidatedLen;     // sessionId → nº de msgs ya consolidados (dedupe)
    QNetworkReply *m_reply = nullptr;
    QTimer *m_streamIdleTimer = nullptr;
    bool m_streamIdleTimedOut = false;
    int m_transportRetries = 0;
    int m_contextRecoveries = 0;
    bool m_running = false;
    bool m_textToolFallback = false;       // server rechazó OpenAI tools nativo (400)
    bool m_forceTextTools = false;         // modelo sin tool-template → texto desde el inicio
    QString m_toolProtocol = QStringLiteral("auto");  // auto | native | text (spec)
    bool m_visionReady = false;            // server cargó mmproj (ve imágenes)
    bool m_livePreviewEnabled = false;     // screenshots post-acción, sólo Tasks
    bool m_executionPaused = false;
    bool m_executionStep = false;
    // Verdadero si el turno debe usar el protocolo textual de tools (por 400 del
    // server o por gating proactivo de AppController para modelos "unsupported").
    bool usingTextTools() const { return m_textToolFallback || m_forceTextTools; }
public:
    bool provisionalAnswerPending() const override
    { return m_externalVerificationGate.hasPending(); }
private:
    // Si los schemas nativos de tools no entran en el contexto del slot, pasar
    // al protocolo textual ANTES de mandar nada. Sin esto, con perfiles de 4k por
    // slot (n_parallel=auto) y el set de JARVIS (~10k tokens de schemas), cada
    // turno rebotaba dos veces con 400 y además disparaba compactaciones sin
    // progreso (~12 s de "pensando" en voz). Devuelve true si cambió el protocolo.
    bool preferTextToolsIfSchemasOverflow();
    // Capturas devueltas por tools en el turno de tools en curso (data-URIs). Se
    // vuelcan como mensaje user multimodal cuando se resuelven TODAS las tools del
    // turno (no interleavear entre tool_results → rompería el contrato OpenAI).
    QStringList m_pendingObservations;
    QStringList m_pendingObservationEvidence;
    bool m_computerUseSandwich = false;
    QString m_currentComputerUseGoal;
    ToolExecutionSafety::McpVerificationGate m_externalVerificationGate;
    ToolExecutionSafety::DesktopActionSafetyGate m_desktopActionSafetyGate;
    ToolExecutionSafety::DesktopActionRepeatGuard m_desktopActionRepeatGuard;
    QHash<QString, QString> m_desktopLastObservationKeyByTarget;
    int m_externalVerificationNudges = 0;
    int m_desktopRecoveryNudges = 0;
    bool computerUseSandwichActive() const {
        return m_computerUseSandwich
            && m_lastDesktopTool.startsWith(QStringLiteral("desktop_"));
    }
    QString m_cwd;
    QString m_harnessEngineId = QStringLiteral("legacy");
    int m_harnessEngineVersion = 1;
    QString m_harnessProfileId;
    QString m_harnessSpecHash;
    HarnessEventLog m_harnessEventLog;
    HarnessEffectLedger m_harnessEffectLedger;
    AgentRunStore m_agentRunStore;
    QTimer *m_runLeaseTimer = nullptr;
    QString m_runId;
    QString m_runLeaseToken;
    QString m_runOwnerId;
    QSharedPointer<AgentDurableRunState> m_runAsyncState;
    static constexpr qint64 kRunLeaseMs = 120000;
    QString m_harnessActivationId;
    HarnessCapabilitySnapshot m_harnessCapabilities;
    HarnessWorkerModule m_harnessWorkerModule;
    HarnessWorkerDriver *m_harnessWorker = nullptr;
    bool m_harnessWorkerReady = false;
    QHash<QString, QString> m_externalWorkerCalls; // driver call id → model tool-call id
    QHash<QString, QString> m_externalWorkerDescriptions;
    QHash<QString, QString> m_workerCapabilityCalls; // native call id → broker request id
    QHash<QString, QString> m_workerCapabilityNames;
    QString m_approvalMode = QStringLiteral("ask");
    QString m_pendingPhaseControl;        // [FASE=...] diferido hasta que no haya tool en vuelo
    // Computer use: "" = preguntar cuando haga falta; "background" / "foreground"
    // = lo que eligió el usuario (vale para el resto de la sesión de la app).
    QString m_computerUseMode;
    bool m_cuAwaitingChoice = false;
    QString m_cuPendingText;
    QString m_cuPendingVisible;
    QStringList m_cuPendingAttachments;
    bool    m_taskAutoApprove = false;   // override temporal durante una Task
    QString m_systemExtra;          // instrucciones extra del usuario (perfil de agente)
    double  m_temperature = -1.0;   // <0 = no enviar (default del server)
    bool    m_thinkingEnabled = false;
    bool    m_voiceMode = false;
    QString m_reasoningEffort;
    int     m_reasoningBudget = -1;
    bool    m_thinkingLeakGuard = false;
    bool    m_stablePhasePrefix = true;
    QVariantList m_efficiencyRequests;
    // Directivas del system prompt ON (keys de directiveCatalog). Sin setear
    // (m_directivesSet=false) = todas activas (no regresiona el comportamiento).
    QSet<QString> m_directives;
    bool    m_directivesSet = false;

    QStringList m_pendingAttachments;  // adjuntos para el próximo sendMessage

    // Permisos por patrón (evaluados antes de la política global).
    enum PermAction { PermDeny, PermAllow, PermAsk };
    struct PermRule { PermAction action; QString kind; QRegularExpression rx; QString glob; };
    QList<PermRule> m_permRules;

    QSet<QString> m_disabledTools;   // tools off por el usuario (built-in y MCP)
    bool m_toolsDisabledForCurrentTurn = false;
    bool m_adaptiveToolRouting = false;
    bool m_desktopEscalated = false;
    bool m_desktopEscalationAllowed = false;
    ToolSurfaceRouter::Decision m_toolSurfaceDecision;
    QString m_teacherUrl, m_teacherModel, m_teacherKey;  // ask_teacher (config UI)
    QString m_auxiliaryUrl, m_auxiliaryEmbeddingModel, m_auxiliaryRerankModel,
        m_auxiliaryBearer;
    // Maestro CLI (claude-code / codex) por perfil.
    QString m_masterKind = QStringLiteral("none");
    QString m_masterCliName, m_masterCliPath, m_masterEscalation = QStringLiteral("manual");
    int     m_masterAutoAfterFails = 3;
    bool    m_masterApplyEdits = true;
    int     m_masterTimeoutS = 300;
    QVariantList m_masterChain;      // cadena de fallbacks resuelta (ver setMasterChain)
    QSet<QString> m_escalatedSigs;   // firmas ya escaladas al maestro (anti-recursión)
    bool masterAutoEnabled() const {
        return (!m_masterChain.isEmpty() || m_masterKind != QLatin1String("none"))
            && (m_masterEscalation == QLatin1String("auto")
                || m_masterEscalation == QLatin1String("both"));
    }

    QVariantList m_mcpConfig;        // config de servers MCP (de AppController)
    bool         m_forceToolOnce = false;   // el próximo pedido va con tool_choice=required
    int          m_announceNudges = 0;      // avisos seguidos por anunciar sin actuar
    int          m_announceTotal = 0;       // y en todo el turno (tope)
    int          m_mcpInits = 0;            // initServers pedidos y sin responder
    bool         m_mcpExpected = false;     // la última configuración tiene servidores para arrancar
    bool         m_mcpHold = false;         // turno retenido hasta que respondan (o venza el tope)
    bool         m_mcpHoldExpired = false;  // ya se esperó el tope una vez: no volver a retener
    int          m_mcpHoldToken = 0;
    int          m_mcpHoldMs = 5000;
    QVariantList m_mailAccounts;     // cuentas de correo (password resuelto)
    QString m_googleAccessToken;     // sólo memoria; no se serializa ni se agrega al prompt
    QStringList m_googleGrantedScopes;
    QVariantList m_webProviders;     // proveedores web externos opt-in
    HarnessSkillsModule m_skillPolicy; // ausente = todas las skills portables
    bool         m_mailAutoSend = false; // permitir email_send sin aprobación
    bool         m_shellNetworkIsolation = true;   // ver ShellNetwork
    bool         m_execWithoutNetwork = false;     // la tool que se despacha va sin red
    QSet<QString> m_networkApprovedCommands;       // aprobados por el usuario en esta sesión
    bool         m_hitlDestructive = true; // guardrail Zero-Autonomy (ver setHitlDestructive)
    QString      m_decisionJudgeUrl;       // ver setDecisionJudgeUrl
    QVariantList m_mcpTools;         // cache de tool-defs MCP del worker {server,name,description,schema}
    bool         m_mcpToolsEnabled = true; // false = no inyectar tools MCP (perfil mcpEnabled)
    bool         m_privacyModeEnabled = false;

    // Worker thread para ejecución de tools (nativas + MCP).
    QThread *m_workerThread = nullptr;
    AgentToolRunner *m_worker = nullptr;
    QString m_execCallId;            // tool_call en ejecución ("" = ninguno)
    QString m_execCommand;           // comando/ruta del tool en ejecución (para la tarjeta)
    QString m_execToolName;
    QString m_execArguments;
    QTimer *m_toolWatchdog = nullptr;
    int m_quickToolTimeoutSec = 15;
    int m_execWatchdogSec = 15;
    AgentProgressGovernor m_progressGovernor;
    RegressionGate m_regressionGate;
    bool m_regressionGateEnabled = true;
    bool m_requestReviewEnabled = true;
    QString m_turnRequest;   // pedido textual del turno, para la revisión final
    // Políticas del harness modular (defaults == comportamiento histórico).
    HarnessLoopModule m_loopPolicy;
    HarnessContextModule m_contextPolicy;
    HarnessEscalationModule m_escalationPolicy;
    HarnessMemoryModule m_memoryPolicy;
    HarnessKnowledgeModule m_knowledgePolicy;
    QVariantList m_customDirectives;   // {slug, body, when} del perfil
    int m_promptMaxChars = 0;          // 0 = sin tope (default histórico)
    int m_progressEvents = 0;
    int m_stagnationEvents = 0;
    int m_replanEvents = 0;
    qint64  m_lastUiEmitMs = 0;       // throttle de messagesChanged durante streaming
    // run_shell async: tarjeta de tool "en vivo" (creada al arrancar, actualizada
    // con chunks de salida, finalizada al terminar).
    QString m_liveToolCallId;
    int     m_liveToolMsgIdx = -1;
    qint64  m_lastToolEmitMs = 0;     // throttle de chunks de salida del shell
    // Métricas REALES de generación del server (no estimadas chars/4 + wall):
    // del objeto `timings`/`usage` del último completion. predicted_n tokens en
    // predicted_ms ms → tps de generación pura (sin prompt-processing/TTFT).
    int     m_genTokens = 0;
    double  m_genMs = 0.0;
    int     m_turnOutputTokenLimit = 0;
    int     m_seed = -1;             // >=0: reproducibilidad de benchmark

    QString m_sessionId;
    QString m_sessionTitle;
    // Vista desacoplada del contexto que está ejecutando el turno. Permite mirar
    // otra sesión mientras el agente termina la original sin mezclar historiales.
    QString m_viewSessionId;
    QString m_viewSessionTitle;
    QString m_viewProjectDir;
    QVariantList m_viewMessages;
    // Una instancia completa por conversación concurrente: aísla request,
    // stream, contexto, tools, aprobaciones, compactación y subagentes.
    QHash<QString, LlamaAgentBackend *> m_sessionRuntimes;
    bool m_isSessionRuntime = false;
    QVariantList m_sessions;
    bool m_ephemeralSessions = false;
    // Estado para restaurar la sesión del usuario tras una Task efímera.
    QString m_preTaskSessionId;
    bool m_preTaskEphemeral = false;
    QVariantList m_messages;        // para UI: {role, content, typing}
    int m_curAsstIdx = -1;

    // Estado de streaming del turno en curso.
    QByteArray m_sseBuf;
    QByteArray m_streamErrBody;     // body crudo de una respuesta 4xx/5xx (no SSE) para diagnóstico
    QString    m_streamBase;        // contenido del bubble al iniciar el stream (se le concatena)
    QString    m_streamContent;     // delta.content acumulado
    QString    m_streamReason;      // delta.reasoning_content acumulado
    int        m_requestMaxTokens = 0; // max_tokens del request en curso
    QString    m_streamFinishReason; // choices[0].finish_reason del chunk final
    bool m_streamRepetitionDetected = false; // loop textual cortado durante generación
    bool m_streamReasoningLoopCut = false;   // el loop fue en el razonamiento, sin respuesta
    int  m_reasoningLoopRetries = 0;         // reintentos seguidos por eso
    int  m_reasoningLengthRetries = 0;       // ídem, por agotar max_tokens pensando
    bool m_streamToolCallCut = false;
    int  m_streamHiddenReasonChars = 0;      // reasoning_content con Pensar apagado
    bool m_streamHiddenReasonCut = false;    // cortado por razonamiento oculto
    int  m_hiddenReasonRetries = 0;          // reintentos por eso en el turno        // ráfaga de TOOL_CALL cortada en el segundo
    QHash<int, QJsonObject> m_streamToolCalls; // index → {id,name,arguments} mergeado

    // El transcript es la fuente de verdad inmutable de la sesión. m_apiMessages
    // es sólo la memoria de trabajo enviada al modelo y puede podarse/compactarse.
    QJsonArray m_transcriptMessages;
    QJsonArray m_apiMessages;
    QJsonArray m_pendingCalls;      // tool_calls restantes del turno actual
    QString m_pendingBatchFirstCallId;   // última tool que corre antes del corte
    bool m_pendingBatchRequiresReplan = false;
    bool m_pendingBatchFirstResultSeen = false;
    QSet<QString> m_alwaysAllowed;  // kinds aprobados con "Siempre"

    // Robustez (Etapa 7)
    int m_turnIters = 0;                 // completions consumidas en el turno actual
    int m_lengthContinues = 0;            // continuaciones automáticas del turno actual
    QString m_textToolContinuationPrefix; // prefijo incompleto entre streams por length
    int m_emptyTextRetries = 0;          // reintentos por turno text-tools vacío (nudge)
    QString m_lastCallSignature;         // firma de la última tool_call del turno
    int m_sameCallStreak = 0;            // repeticiones consecutivas de esa firma
    QSet<QString> m_replannedCallSigs;    // firmas ya devueltas al modelo para cambiar estrategia
    void omitPendingCalls(const QString &notice);
    int m_loopRescues = 0;               // salidas de bucle usadas desde el último cambio real
    int m_loopRescuesTotal = 0;          // las de todo el turno
    static constexpr int kMaxLoopRescues = 2;
    static constexpr int kMaxLoopRescuesPerTurn = 8;
    bool canRescueLoop() const
    {
        return m_loopRescues < kMaxLoopRescues && m_loopRescuesTotal < kMaxLoopRescuesPerTurn;
    }
    QString m_failureFingerprint;        // error normalizado de la racha actual
    int m_equivalentFailures = 0;        // fallos consecutivos equivalentes
    bool m_turnHadDifficulty = false;    // hubo al menos una tool fallida en este turno
    bool m_turnRecovered = false;        // luego hubo progreso exitoso comprobable
    int m_toolOk = 0;                    // salud: tools exitosas en la sesión
    int m_toolFail = 0;                  // salud: tools con error/inválidas
    int m_ctxLimit = -1;                 // n_ctx del server (vía /props)
    QString m_lastDesktopTool;           // última tool desktop_* ejecutada (nudge text-tools)
    QString m_lastDesktopResult;
    QStringList userWrittenTexts() const;
    QString m_lastDesktopTypeText;        // última entrada por desktop_type (guardrail teclado)
    QSet<QString> m_desktopLaunchApps;    // apps lanzadas, para errores de args malformados
    QSet<QString> m_desktopLaunchTargets; // pares app+args ya ejecutados en la sesión/Task
    QHash<QString, QString> m_pendingDesktopLaunchTargets; // clave por tool call hasta su resultado
    QSet<QString> m_lifecycleFinishedToolIds;
    // Tope de seguridad MUY alto: no cortar trabajo legítimo. El loop infinito
    // real lo frena m_loopPolicy.sameCallLimit (misma tool + mismos args
    // repetidos). Que el agente haga tantas iteraciones como necesite. Este
    // fusible NO es configurable a propósito: es el último freno del harness.
    static constexpr int kMaxTurnIters = 1000;
    static constexpr int kMaxTransportRetryDelayMs = 5000;
    // sameCallLimit / transportRetries / failureSpiral viven ahora en
    // m_loopPolicy (HarnessLoopModule), con los mismos defaults 3 / 60 / 3.

    // Aprobación en curso (1 tool a la vez)
    QString m_awaitId;
    int m_approvalTimeoutSeconds = 0;   // expireApproval → texto del resultado              // id del tool_call esperando respuesta ("" = ninguno)
    QJsonObject m_awaitCall;
    QString m_awaitPayloadHash;     // aprobación ligada al payload MCP/Google exacto
    QString m_correlationId;        // un ID por turno, propagado a tools/recibos
    QString m_workClaimId;          // claim expirable del objetivo actual en el proyecto

    // Snapshots para revertir ediciones: path absoluto → {existía, contenido viejo}
    struct EditSnapshot { bool existed = false; QByteArray oldContent; };
    QHash<QString, EditSnapshot> m_editSnapshots;

    // Read-dedup: ruta relativa → última lectura entregada en el turno (huella, id
    // de la llamada y texto exacto). Una relectura idéntica recibe un aviso sólo si
    // ese texto sigue en la conversación. Se limpia por pedido y al cambiar sesión.
    struct DeliveredRead { QString key; QString callId; QString content; };
    QHash<QString, DeliveredRead> m_deliveredReads;
    // Todas las lecturas del pedido (ruta + huella + tramo), para reconocer una relectura
    // de algo que ya no está en la conversación.
    QHash<QString, DeliveredRead> m_readHistory;
    int m_rereadTokens = 0;         // releído desde el último cambio guardado
    int compactionBudget() const;
    // Archivos leídos o escritos en la sesión, del más viejo al más reciente.
    QStringList m_seenFiles;
    void noteSeenFile(const QString &path);
    int fileMapTokens() const;

    // Mensajes encolados (modo "encolar"): se envían uno por uno al terminar cada
    // turno. Se limpia al cambiar/crear sesión.
    QStringList m_msgQueue;

    // Checkpoints para rollback: uno por turno de usuario (antes de enviar). Guarda
    // longitudes de m_messages/m_apiMessages y qué archivos ya estaban editados
    // (para revertir solo los editados DESPUÉS al rebobinar).
    struct Checkpoint { int apiLen; int transcriptLen; int msgLen; QStringList editKeys; };
    QList<Checkpoint> m_checkpoints;
    void pushCheckpoint();
    QJsonArray checkpointsToJson() const;
    void restoreCheckpoints(const QJsonArray &saved);

    // Sub-agentes en vuelo (callId → runner/worktree/branch/tarjeta). Mientras
    // m_subsOutstanding>0 el loop principal espera a que terminen todos.
    QHash<QString, SubAgentRunner *> m_subs;   // corriendo (callId → runner)
    QJsonArray              m_subQueue;        // task calls esperando un slot
    QHash<QString, QString> m_subWorktree;
    QHash<QString, QString> m_subBranch;
    QHash<QString, bool>    m_subIsolated;
    QHash<QString, int>     m_subMsgIdx;
};
