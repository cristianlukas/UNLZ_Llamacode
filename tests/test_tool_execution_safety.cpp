#include <QScopeGuard>
#include <QtTest>

#include "core/agent/McpClient.h"
#include "core/agent/TenantIdentity.h"
#include "core/agent/ToolExecutionSafety.h"
#include "core/automation/DesktopComputerUse.h"

class ToolExecutionSafetyTests : public QObject
{
    Q_OBJECT
private slots:
    void unknownIsConservative();
    void standardAnnotationsAreHonored();
    void explicitContractOverridesHints();
    void workspaceMutationPathsApplyOnlyToLocalFileEffects();
    void browserNavigationNeedsHostApprovalAndHttpScheme();
    void mcpVerificationGateRequiresFreshReadFromSameServer();
    void mcpVerificationNudgeRequiresImmediateReadOnlyDesktopObservation();
    void desktopFailedVerificationBlocksMutationUntilEvidence();
    void desktopVerificationCoversKeyboardAndSemanticActions();
    void desktopStaleRecoveryAllowsOnlyOneReobservedRetry();
    void desktopRepeatedClickAfterUnchangedObservationIsBlocked();
    void desktopRepeatedTypingAfterSuccessIsBlockedForTurn();
    void desktopRepeatedSetValueAfterSuccessIsBlockedForTurn();
    void desktopRepeatedFailedMutationBlocksOnlySameArguments();
    void desktopActionRepeatSignatureIgnoresOnlySnapshotId();
    void canonicalHashIgnoresObjectKeyOrder();
    void idempotencyIsScopedByCorrelation();
    void localPrincipalIsBoundToWorkspace();
    void resourceAuthorizationFailsClosed();
    void tenantTokenAndProofAreBound();
    void tenantServerOnlyServesTheBoundAccount();
};

void ToolExecutionSafetyTests::unknownIsConservative()
{
    const auto c = ToolExecutionSafety::fromMcpTool(
        QStringLiteral("do_thing"), QString(), {});
    QCOMPARE(c.effect, QStringLiteral("external_write"));
    QVERIFY(c.approvalRequired);
    QCOMPARE(c.source, QStringLiteral("conservative_default"));
}

void ToolExecutionSafetyTests::standardAnnotationsAreHonored()
{
    const auto c = ToolExecutionSafety::fromMcpTool(
        QStringLiteral("lookup"), QString(),
        {{QStringLiteral("readOnlyHint"), true},
         {QStringLiteral("destructiveHint"), false},
         {QStringLiteral("idempotentHint"), true},
         {QStringLiteral("openWorldHint"), false}});
    QCOMPARE(c.effect, QStringLiteral("read"));
    QVERIFY(!c.approvalRequired);
    QVERIFY(c.idempotent);
    QVERIFY(!c.openWorld);
}

void ToolExecutionSafetyTests::explicitContractOverridesHints()
{
    const QJsonObject annotations{
        {QStringLiteral("readOnlyHint"), true},
        {QStringLiteral("llamacode"), QJsonObject{
             {QStringLiteral("effect"), QStringLiteral("proposal")},
             {QStringLiteral("approvalRequired"), true},
             {QStringLiteral("receipt"), QStringLiteral("external_id")}}}};
    const auto c = ToolExecutionSafety::fromMcpTool(
        QStringLiteral("draft_update"), QString(), annotations);
    QCOMPARE(c.effect, QStringLiteral("proposal"));
    QVERIFY(c.approvalRequired);
    QCOMPARE(c.receipt, QStringLiteral("external_id"));
}

void ToolExecutionSafetyTests::workspaceMutationPathsApplyOnlyToLocalFileEffects()
{
    const QJsonObject browserSchema{
        {QStringLiteral("properties"), QJsonObject{
             {QStringLiteral("url"), QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}}},
             {QStringLiteral("filename"), QJsonObject{
                  {QStringLiteral("type"), QStringLiteral("string")},
                  {QStringLiteral("description"), QStringLiteral(
                       "Relative file names are saved against the workspace root.")}}}}}};
    QVERIFY(!ToolExecutionSafety::requiresWorkspaceMutationPaths(
        QStringLiteral("browser_navigate"), QStringLiteral("Navigate the browser to a URL."),
        browserSchema, {}, {{QStringLiteral("url"), QStringLiteral("https://example.test")}},
        QStringLiteral("external_write")));
    QVERIFY(!ToolExecutionSafety::requiresWorkspaceMutationPaths(
        QStringLiteral("browser_take_screenshot"), QStringLiteral("Capture the browser page."),
        browserSchema, {}, {{QStringLiteral("scale"), QStringLiteral("css")}},
        QStringLiteral("external_write")));
    QVERIFY(ToolExecutionSafety::requiresWorkspaceMutationPaths(
        QStringLiteral("browser_take_screenshot"), QStringLiteral("Capture the browser page."),
        browserSchema, {}, {{QStringLiteral("filename"), QStringLiteral("capture.png")}},
        QStringLiteral("external_write")));
    QVERIFY(ToolExecutionSafety::requiresWorkspaceMutationPaths(
        QStringLiteral("opaque_operation"), QStringLiteral("Unknown operation."),
        {}, {}, {}, QStringLiteral("external_write")));
    QVERIFY(!ToolExecutionSafety::requiresWorkspaceMutationPaths(
        QStringLiteral("opaque_read"), QStringLiteral("Read-only operation."),
        {}, {}, {}, QStringLiteral("read")));
    QVERIFY(!ToolExecutionSafety::requiresWorkspaceMutationPaths(
        QStringLiteral("opaque_operation"), QStringLiteral("Unknown operation."),
        {}, {{QStringLiteral("llamacode"), QJsonObject{
                 {QStringLiteral("workspaceMutation"), false}}}}, {},
        QStringLiteral("external_write")));
}

void ToolExecutionSafetyTests::browserNavigationNeedsHostApprovalAndHttpScheme()
{
    const QJsonObject schema{{QStringLiteral("properties"), QJsonObject{
        {QStringLiteral("url"), QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}}}}}};
    const QJsonObject https{{QStringLiteral("url"), QStringLiteral(
        "https://example.test/account?token=secret")}};
    QVERIFY(ToolExecutionSafety::isBrowserNavigationCall(
        QStringLiteral("browser_navigate"), QStringLiteral("Navigate browser to URL"),
        schema, https));
    QCOMPARE(ToolExecutionSafety::browserNavigationPolicyError(
                 QStringLiteral("browser_navigate"), QStringLiteral("Navigate browser"),
                 schema, https), QString());
    QCOMPARE(ToolExecutionSafety::browserNavigationApprovalOrigin(
                 QStringLiteral("browser_navigate"), QStringLiteral("Navigate browser"),
                 schema, https), QStringLiteral("https://example.test"));

    for (const QString &url : {QStringLiteral("file:///etc/passwd"),
                               QStringLiteral("javascript:alert(1)"),
                               QStringLiteral("https://user:pass@example.test/")}) {
        QVERIFY(!ToolExecutionSafety::browserNavigationPolicyError(
                     QStringLiteral("browser_navigate"), QStringLiteral("Navigate browser"),
                     schema, {{QStringLiteral("url"), url}}).isEmpty());
    }
    QVERIFY(!ToolExecutionSafety::isBrowserNavigationCall(
        QStringLiteral("browser_snapshot"), QStringLiteral("Read current page"),
        schema, https));
    QVERIFY(!ToolExecutionSafety::isBrowserNavigationCall(
        QStringLiteral("email_lookup"), QStringLiteral("Find a URL"), schema, https));
}

void ToolExecutionSafetyTests::mcpVerificationGateRequiresFreshReadFromSameServer()
{
    ToolExecutionSafety::McpVerificationGate gate;
    gate.recordAction(QStringLiteral("browser"), true, false);
    QVERIFY(gate.hasPending());
    QCOMPARE(gate.pendingServers(), QStringList{QStringLiteral("browser")});
    gate.recordObservation(QStringLiteral("mail"), true, true);
    QVERIFY(gate.hasPending());
    gate.recordObservation(QStringLiteral("browser"), false, true);
    QVERIFY(gate.hasPending());
    gate.recordObservation(QStringLiteral("browser"), true, false);
    QVERIFY(gate.hasPending());
    gate.recordObservation(QStringLiteral("browser"), true, true);
    QVERIFY(!gate.hasPending());

    gate.recordAction(QStringLiteral("calendar"), true, true);
    QVERIFY(!gate.hasPending());
    gate.recordAction(QStringLiteral("calendar"), false, false);
    QVERIFY(!gate.hasPending());
    QCOMPARE(gate.completionDecision(0, 2),
             ToolExecutionSafety::McpVerificationGate::CompletionDecision::Allow);

    gate.recordAction(QStringLiteral("drive"), true, false);
    QCOMPARE(gate.completionDecision(0, 2),
             ToolExecutionSafety::McpVerificationGate::CompletionDecision::RequestObservation);
    QCOMPARE(gate.completionDecision(2, 2),
             ToolExecutionSafety::McpVerificationGate::CompletionDecision::Block);
    gate.recordObservation(QStringLiteral("drive"), true, true);
    QCOMPARE(gate.completionDecision(2, 2),
             ToolExecutionSafety::McpVerificationGate::CompletionDecision::Allow);
}

void ToolExecutionSafetyTests::mcpVerificationNudgeRequiresImmediateReadOnlyDesktopObservation()
{
    ToolExecutionSafety::McpVerificationGate gate;
    gate.recordAction(QStringLiteral("desktop"), true, false);
    QVERIFY(!gate.requiresDesktopObservationTool());
    const QString desktopPrompt = gate.observationPrompt();
    QVERIFY(desktopPrompt.contains(QStringLiteral("siguiente llamada de herramienta debe ser sólo de lectura")));
    QVERIFY(desktopPrompt.contains(QStringLiteral("desktop_read_text una vez")));
    QVERIFY(desktopPrompt.contains(QStringLiteral("target_id literal")));
    QVERIFY(desktopPrompt.contains(QStringLiteral("No pulses teclas, escribas ni hagas clic")));
    QVERIFY(desktopPrompt.contains(QStringLiteral("checkpoint intermedio")));
    QVERIFY(desktopPrompt.contains(QStringLiteral("continúa con el siguiente paso pendiente")));
    QVERIFY(desktopPrompt.contains(QStringLiteral("no respondas final si aún falta guardar")));

    gate.requestObservationTool();
    QVERIFY(gate.requiresDesktopObservationTool());
    gate.recordObservation(QStringLiteral("desktop"), false, true);
    QVERIFY(gate.requiresDesktopObservationTool());
    gate.recordObservation(QStringLiteral("desktop"), true, true);
    QVERIFY(!gate.requiresDesktopObservationTool());

    gate.clear();
    gate.recordAction(QStringLiteral("drive"), true, false);
    gate.requestObservationTool();
    QVERIFY(!gate.requiresDesktopObservationTool());
    const QString mcpPrompt = gate.observationPrompt();
    QVERIFY(mcpPrompt.contains(QStringLiteral("lectura del mismo servidor pendiente")));
    QVERIFY(mcpPrompt.contains(QStringLiteral("drive")));
    QVERIFY(mcpPrompt.contains(QStringLiteral("checkpoint intermedio")));
    QVERIFY(mcpPrompt.contains(QStringLiteral("continúa los pasos pendientes")));
    QVERIFY(!mcpPrompt.contains(QStringLiteral("desktop_read_text")));
}

void ToolExecutionSafetyTests::desktopFailedVerificationBlocksMutationUntilEvidence()
{
    ToolExecutionSafety::DesktopActionSafetyGate gate;
    QVERIFY(!gate.blocksActions());
    QVERIFY(!gate.needsBlockedCompletion());

    gate.recordFailedVerification(QStringLiteral("TOTAL 42"));
    QVERIFY(gate.blocksActions());
    QVERIFY(gate.needsBlockedCompletion());

    // Un texto de lectura sin la condición esperada no autoriza otra mutación.
    gate.recordTextObservation(true, QStringLiteral("El total todavía no aparece"));
    QVERIFY(gate.blocksActions());
    gate.recordTextObservation(false, QStringLiteral("TOTAL 42"));
    QVERIFY(gate.blocksActions());

    // La lectura visible puede resolver un assert UIA que no expuso el contenido.
    gate.recordTextObservation(true, QStringLiteral("Se muestra Tótal 42"));
    QVERIFY(!gate.blocksActions());
    QVERIFY(!gate.needsBlockedCompletion());

    // Una lectura intermedia no borra que hubo una mutación aún sin verificar.
    gate.recordActionResult(true, false);
    gate.recordObservation();
    QVERIFY(gate.hasUnverifiedAction());
    gate.recordFailedVerification(QStringLiteral("otro valor"), QStringLiteral("condition-2"));
    QVERIFY(gate.blocksActions());
    gate.recordVerified(QStringLiteral("condition-1"));
    QVERIFY(gate.blocksActions());
    gate.recordVerified(QStringLiteral("condition-2"));
    QVERIFY(!gate.blocksActions());

    // Una lectura OCR positiva anterior al FAIL del assert ya confirma el texto.
    gate.clear();
    gate.recordActionResult(true, false);
    gate.recordTextObservation(true, QStringLiteral("Se muestra TOTAL 42"));
    gate.recordFailedVerification(QStringLiteral("TOTAL 42"), QStringLiteral("condition-3"));
    QVERIFY(!gate.blocksActions());
    QVERIFY(!gate.hasUnverifiedAction());
}

void ToolExecutionSafetyTests::desktopVerificationCoversKeyboardAndSemanticActions()
{
    // Los dos recorridos de regresión usan un editor de texto (teclado) y una
    // calculadora (acción UIA); la política común no depende de esos nombres.
    const QList<QPair<QString, QVariantMap>> appActions{
        {QStringLiteral("desktop_type"), {}},
        {QStringLiteral("desktop_control_action"),
         {{QStringLiteral("action"), QStringLiteral("invoke")}}}};
    for (const auto &entry : appActions) {
        QVERIFY(DesktopComputerUse::isDesktopMutationTool(entry.first, entry.second));
        ToolExecutionSafety::DesktopActionSafetyGate gate;
        gate.recordActionResult(true, false);
        gate.recordFailedVerification(QStringLiteral("42"), entry.first);
        QVERIFY(gate.blocksActions());
        gate.recordTextObservation(true, QStringLiteral("Se muestra 42"));
        QVERIFY(!gate.blocksActions());
    }
}

void ToolExecutionSafetyTests::desktopStaleRecoveryAllowsOnlyOneReobservedRetry()
{
    ToolExecutionSafety::DesktopActionSafetyGate gate;
    gate.recordActionResult(false, true);
    QVERIFY(gate.needsFreshObservation());
    QVERIFY(gate.needsBlockedCompletion());
    QVERIFY(!gate.blocksActions());

    // Si vuelve a fallar stale antes de reobservar, no se permite otro intento.
    gate.recordActionResult(false, true);
    QVERIFY(gate.blocksActions());
    gate.clear();

    // El flujo válido refresca una vez y permite una sola acción re-resuelta.
    gate.recordActionResult(false, true);
    gate.recordObservation();
    QVERIFY(!gate.needsFreshObservation());
    gate.recordActionResult(true, false);
    QVERIFY(!gate.blocksActions());
    QVERIFY(!gate.needsBlockedCompletion());

    // Un segundo fallo stale del intento re-resuelto cierra la recuperación.
    gate.clear();
    gate.recordActionResult(false, true);
    gate.recordObservation();
    gate.recordActionResult(false, true);
    QVERIFY(gate.blocksActions());
    QVERIFY(gate.needsBlockedCompletion());

    // También se bloquea si la única acción re-resuelta falla por otra causa.
    gate.clear();
    gate.recordActionResult(false, true);
    gate.recordObservation();
    gate.recordActionResult(false, false);
    QVERIFY(gate.blocksActions());
}

void ToolExecutionSafetyTests::desktopRepeatedClickAfterUnchangedObservationIsBlocked()
{
    ToolExecutionSafety::DesktopActionRepeatGuard guard;
    const QString key = QStringLiteral("desktop_controls|paint-window");
    const QString clickFormas = QStringLiteral("click-element-formas");
    const QString clickRectangle = QStringLiteral("click-element-rectangle");
    const QString before = QStringLiteral("32 controls; same snapshot");

    guard.recordObservation(key, before);
    guard.recordAction(clickFormas, key);
    guard.recordObservation(key, before);
    QVERIFY(guard.blocks(clickFormas));
    QVERIFY(!guard.blocks(clickRectangle));

    // A different action is allowed; stale evidence keeps the original action blocked.
    guard.recordAction(clickRectangle, key);
    QVERIFY(guard.blocks(clickFormas));
    QVERIFY(!guard.blocks(clickRectangle));
    guard.recordObservation(key, QStringLiteral("31 controls; menu changed"));
    QVERIFY(!guard.blocks(clickFormas));
    QVERIFY(!guard.blocks(clickRectangle));

    // Once state changes, the same click can be retried against fresh evidence.
    guard.recordAction(clickFormas, key);
    guard.recordObservation(key, QStringLiteral("30 controls; shape selected"));
    QVERIFY(!guard.blocks(clickFormas));
}

void ToolExecutionSafetyTests::desktopRepeatedTypingAfterSuccessIsBlockedForTurn()
{
    ToolExecutionSafety::DesktopActionRepeatGuard guard;
    const QString key = QStringLiteral("desktop_read_text|excel-window|b2");
    const QString typeFour = QStringLiteral("desktop_type|target=excel-window|text=4");
    const QString differentAction = QStringLiteral("desktop_click|target=excel-window|x=0.25");

    guard.recordObservation(key, QStringLiteral("B2: 2\nreceipt_id=before"));
    // LlamaAgentBackend blocks the successful signature as soon as the tool
    // settles, even if the control appended the text wrongly.
    guard.blockAction(typeFour);
    guard.clearPending();
    QVERIFY(guard.blocks(typeFour));

    // A changed readback does not authorize repeating a type that may already
    // have changed the application state.
    guard.recordAction(differentAction, key);
    QVERIFY(guard.blocks(typeFour));
    guard.recordObservation(key, QStringLiteral("B2: 42\nreceipt_id=changed"));
    QVERIFY(guard.blocks(typeFour));

    // The next user turn clears the one-turn repeat block.
    guard.clear();
    QVERIFY(!guard.blocks(typeFour));
}

void ToolExecutionSafetyTests::desktopRepeatedSetValueAfterSuccessIsBlockedForTurn()
{
    ToolExecutionSafety::DesktopActionRepeatGuard guard;
    const QString setB2ToFour = QStringLiteral(
        "desktop_control_action|{\"action\":\"set_value\",\"control_id\":\"B2\","
        "\"target_id\":\"excel-window\",\"value\":\"4\"}");
    const QString setB2ToFive = QStringLiteral(
        "desktop_control_action|{\"action\":\"set_value\",\"control_id\":\"B2\","
        "\"target_id\":\"excel-window\",\"value\":\"5\"}");

    // set_value reports a UIA readback; the same successful assignment is
    // unnecessary again during this turn, even if another cell still looks stale.
    guard.blockAction(setB2ToFour);
    QVERIFY(guard.blocks(setB2ToFour));
    QVERIFY(!guard.blocks(setB2ToFive));

    // A new user turn clears the per-turn repeat block.
    guard.clear();
    QVERIFY(!guard.blocks(setB2ToFour));
}

void ToolExecutionSafetyTests::desktopRepeatedFailedMutationBlocksOnlySameArguments()
{
    ToolExecutionSafety::DesktopActionRepeatGuard guard;
    const QString key = QStringLiteral("desktop_controls|excel-window");
    const QString failedSetValue = QStringLiteral(
        "desktop_control_action|{\"action\":\"set_value\",\"control_id\":\"\","
        "\"target_id\":\"excel-window\",\"value\":\"B2\"}");
    const QString correctedControl = QStringLiteral(
        "desktop_control_action|{\"action\":\"set_value\",\"control_id\":\"name-box\","
        "\"target_id\":\"excel-window\",\"value\":\"B2\"}");

    guard.recordObservation(key, QStringLiteral("32 controls; before"));
    guard.blockAction(failedSetValue, key);
    QVERIFY(guard.blocks(failedSetValue));
    QVERIFY(!guard.blocks(correctedControl));

    // Una lectura igual no habilita el mismo error; un cambio UIA real sí.
    guard.recordObservation(key, QStringLiteral("32 controls; before"));
    QVERIFY(guard.blocks(failedSetValue));
    guard.recordObservation(key, QStringLiteral("31 controls; dialog changed"));
    QVERIFY(!guard.blocks(failedSetValue));

    guard.blockAction(failedSetValue);
    guard.clear();
    QVERIFY(!guard.blocks(failedSetValue));
}

void ToolExecutionSafetyTests::desktopActionRepeatSignatureIgnoresOnlySnapshotId()
{
    const QString first = ToolExecutionSafety::desktopActionRepeatSignature(
        QStringLiteral("desktop_control_action"), QJsonObject{
            {QStringLiteral("action"), QStringLiteral("set_value")},
            {QStringLiteral("control_id"), QString()},
            {QStringLiteral("snapshot_id"), QStringLiteral("snapshot-1")},
            {QStringLiteral("target_id"), QStringLiteral("excel-window")},
            {QStringLiteral("value"), QStringLiteral("B2")}});
    const QString refreshedSnapshot = ToolExecutionSafety::desktopActionRepeatSignature(
        QStringLiteral("desktop_control_action"), QJsonObject{
            {QStringLiteral("action"), QStringLiteral("set_value")},
            {QStringLiteral("control_id"), QString()},
            {QStringLiteral("snapshot_id"), QStringLiteral("snapshot-2")},
            {QStringLiteral("target_id"), QStringLiteral("excel-window")},
            {QStringLiteral("value"), QStringLiteral("B2")}});
    const QString correctedControl = ToolExecutionSafety::desktopActionRepeatSignature(
        QStringLiteral("desktop_control_action"), QJsonObject{
            {QStringLiteral("action"), QStringLiteral("set_value")},
            {QStringLiteral("control_id"), QStringLiteral("name-box")},
            {QStringLiteral("snapshot_id"), QStringLiteral("snapshot-2")},
            {QStringLiteral("target_id"), QStringLiteral("excel-window")},
            {QStringLiteral("value"), QStringLiteral("B2")}});

    QCOMPARE(first, refreshedSnapshot);
    QVERIFY(first != correctedControl);
}

void ToolExecutionSafetyTests::canonicalHashIgnoresObjectKeyOrder()
{
    const QJsonObject a{{QStringLiteral("z"), 1},
                        {QStringLiteral("nested"), QJsonObject{
                             {QStringLiteral("b"), 2}, {QStringLiteral("a"), 1}}}};
    const QJsonObject b{{QStringLiteral("nested"), QJsonObject{
                             {QStringLiteral("a"), 1}, {QStringLiteral("b"), 2}}},
                        {QStringLiteral("z"), 1}};
    QCOMPARE(ToolExecutionSafety::payloadHash(QStringLiteral("s"), QStringLiteral("t"), a),
             ToolExecutionSafety::payloadHash(QStringLiteral("s"), QStringLiteral("t"), b));
}

void ToolExecutionSafetyTests::idempotencyIsScopedByCorrelation()
{
    const QString hash = ToolExecutionSafety::payloadHash(
        QStringLiteral("s"), QStringLiteral("t"), {{QStringLiteral("x"), 1}});
    const QString one = ToolExecutionSafety::idempotencyKey(QStringLiteral("run-1"), hash);
    QCOMPARE(one, ToolExecutionSafety::idempotencyKey(QStringLiteral("run-1"), hash));
    QVERIFY(one != ToolExecutionSafety::idempotencyKey(QStringLiteral("run-2"), hash));
}

void ToolExecutionSafetyTests::localPrincipalIsBoundToWorkspace()
{
    const QJsonObject one = ToolExecutionSafety::localPrincipal(
        QStringLiteral("/home/alice"), QStringLiteral("/work/project-a"));
    const QJsonObject same = ToolExecutionSafety::localPrincipal(
        QStringLiteral("/home/alice"), QStringLiteral("/work/project-a"));
    const QJsonObject otherWorkspace = ToolExecutionSafety::localPrincipal(
        QStringLiteral("/home/alice"), QStringLiteral("/work/project-b"));
    QVERIFY(!one.isEmpty());
    QCOMPARE(one.value(QStringLiteral("issuer")).toString(),
             QStringLiteral("io.llamacode.local"));
    QCOMPARE(one.value(QStringLiteral("subjectId")), same.value(QStringLiteral("subjectId")));
    QCOMPARE(one.value(QStringLiteral("workspaceId")), same.value(QStringLiteral("workspaceId")));
    QVERIFY(one.value(QStringLiteral("workspaceId")).toString()
            != otherWorkspace.value(QStringLiteral("workspaceId")).toString());
    QVERIFY(!one.value(QStringLiteral("subjectId")).toString().contains(QStringLiteral("alice")));
}

void ToolExecutionSafetyTests::resourceAuthorizationFailsClosed()
{
    const QJsonObject principal = ToolExecutionSafety::localPrincipal(
        QStringLiteral("/home/alice"), QStringLiteral("/work/project-a"));
    const QString workspaceId = principal.value(QStringLiteral("workspaceId")).toString();
    const QJsonObject workspaceAnnotations{{QStringLiteral("llamacode"), QJsonObject{
        {QStringLiteral("authorization"), QJsonObject{
             {QStringLiteral("scope"), QStringLiteral("workspace")},
             {QStringLiteral("resourceParameter"), QStringLiteral("workspace_id")}}}}}};
    QVERIFY(ToolExecutionSafety::resourceAuthorizationError(
        workspaceAnnotations, {{QStringLiteral("workspace_id"), workspaceId}}, principal).isEmpty());
    QVERIFY(!ToolExecutionSafety::resourceAuthorizationError(
        workspaceAnnotations, {{QStringLiteral("workspace_id"), QStringLiteral("other-workspace")}},
        principal).isEmpty());
    QVERIFY(!ToolExecutionSafety::resourceAuthorizationError(
        workspaceAnnotations, {{QStringLiteral("workspace_id"), workspaceId}}, {}).isEmpty());

    const QJsonObject tenantAnnotations{{QStringLiteral("llamacode"), QJsonObject{
        {QStringLiteral("authorization"), QJsonObject{
             {QStringLiteral("scope"), QStringLiteral("tenant")}}}}}};
    QVERIFY(!ToolExecutionSafety::resourceAuthorizationError(
        tenantAnnotations, {{QStringLiteral("record_id"), QStringLiteral("42")}}, principal).isEmpty());
    QVERIFY(!ToolExecutionSafety::resourceAuthorizationError(
        {}, {{QStringLiteral("filter"), QJsonObject{
                 {QStringLiteral("tenant_id"), QStringLiteral("other-tenant")}}}}, principal).isEmpty());
}

void ToolExecutionSafetyTests::tenantTokenAndProofAreBound()
{
    using namespace TenantIdentity;
    Binding a; a.required = true; a.tenant = "norte"; a.key = QByteArray(32, 'k');
    QVERIFY(a.valid());
    const QString token = requestToken(a, {}, "erp", "leer", {{"id", 1}}, "n1", 1000);
    QCOMPARE(token.count('.'), 1);
    QVERIFY(!verifyProof(a, token, "erp", "n1"));       // devolver el pedido no es prueba
    QVERIFY(!verifyProof(a, QString(), "erp", "n1"));
    QVERIFY(!verifyProof(a, ".", "erp", "n1"));
    Binding weak = a; weak.key = "corta";
    QVERIFY(!weak.valid());
    QVERIFY(requestToken(weak, {}, "erp", "leer", {}, "n", 1).isEmpty());
    QVERIFY(newNonce() != newNonce());

    QVERIFY(selectorsMatch({{"id", 1}, {"tenant_id", "norte"}}, "norte"));
    QVERIFY(selectorsMatch({{"f", QJsonObject{{"orgId", "norte"}}}}, "norte"));
    for (const QJsonObject &args : {QJsonObject{{"tenant_id", "sur"}}, QJsonObject{{"Tenant-ID", "NORTE"}},
                                    QJsonObject{{"tenant", QJsonArray{"norte", "sur"}}},
                                    QJsonObject{{"tenant", QJsonArray{}}}, QJsonObject{{"tenant", QJsonValue::Null}},
                                    QJsonObject{{"l", QJsonArray{QJsonObject{{"organization_id", "sur"}}}}}})
        QVERIFY2(!selectorsMatch(args, "norte"), QJsonDocument(args).toJson().constData());

    const QJsonObject tenant{{"llamacode", QJsonObject{{"authorization", QJsonObject{{"scope", "tenant"}}}}}};
    QVERIFY(ToolExecutionSafety::resourceAuthorizationError(tenant, {{"id", "1"}}, {}, "norte").isEmpty());
    const QString denied = ToolExecutionSafety::resourceAuthorizationError(tenant, {{"tenant_id", "sur"}}, {}, "norte");
    QVERIFY(!denied.isEmpty());
    QVERIFY(!denied.contains("sur"));
    // Una política inválida sigue cerrada aunque haya cuenta.
    QVERIFY(!ToolExecutionSafety::resourceAuthorizationError(
        {{"llamacode", QJsonObject{{"authorization", QJsonObject{{"scope", "x"}}}}}}, {}, {}, "norte").isEmpty());
}

// Con el servidor de ejemplo real: dos cuentas, clave equivocada y servidores que no verifican.
void ToolExecutionSafetyTests::tenantServerOnlyServesTheBoundAccount()
{
#ifdef Q_OS_WIN
    const QString python = QStringLiteral("python");
#else
    const QString python = QStringLiteral("python3");
#endif
    if (QStandardPaths::findExecutable(python).isEmpty()) QSKIP("sin python");
    const QString script = QFINDTESTDATA("../tools/mcp/ejemplo_dos_cuentas.py");
    QVERIFY(!script.isEmpty());
    QTemporaryDir dir;
    const auto write = [&](const QString &name, const QByteArray &data) {
        QFile f(dir.filePath(name));
        return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
    };
    const QByteArray key(40, 'k');
    QVERIFY(write("clave", key));
    QVERIFY(write("datos.json", R"({"n1":{"cuenta":"norte","texto":"presupuesto 100"},
                                    "s1":{"cuenta":"sur","texto":"presupuesto SECRETO-SUR"}})"));
    const auto data = [&] { QFile f(dir.filePath("datos.json")); f.open(QIODevice::ReadOnly); return f.readAll(); };
    const auto open = [&](McpClient &client, const QString &tenant, const QByteArray &secret, const QString &fault) {
        client.setTrustedPrincipal(ToolExecutionSafety::localPrincipal("/home/a", dir.path()));
        if (!tenant.isNull()) {
            TenantIdentity::Binding b; b.required = true; b.tenant = tenant; b.key = secret;
            client.setTenantBinding(b);
        }
        return client.start(QStringLiteral("%1 \"%2\" \"%3\" \"%4\" %5").arg(python, script,
            dir.filePath("clave"), dir.filePath("datos.json"), fault), dir.path());
    };
    // MCP es UTF-8: LlamaCode se lo pide a Python (en Windows no es lo habitual)...
    QVERIFY(write("cod.py", R"(import json,os,sys
for line in sys.stdin:
    m = json.loads(line)
    if 'id' not in m: continue
    r = {'protocolVersion': '2024-11-05', 'capabilities': {}, 'serverInfo': {'name': 'n', 'version': '1'}}
    if m['method'] == 'tools/list':
        r = {'tools': [{'name': os.environ.get('PYTHONIOENCODING', ''), 'inputSchema': {}}]}
    print(json.dumps({'jsonrpc': '2.0', 'id': m['id'], 'result': r}), flush=True)
)"));
    qunsetenv("PYTHONIOENCODING");
    {
        McpClient c("cod");
        QVERIFY(c.start(QStringLiteral("%1 \"%2\"").arg(python, dir.filePath("cod.py")), dir.path()));
        QCOMPARE(c.tools().size(), 1);
        QCOMPARE(c.tools().first().name, QStringLiteral("utf-8"));
    }
    // ...y el servidor de ejemplo no depende de eso.
    qputenv("PYTHONIOENCODING", "cp1252");
    const auto restore = qScopeGuard([] { qunsetenv("PYTHONIOENCODING"); });
    const QString note = QStringLiteral("SECRETO-SUR");
    bool ok = false;
    {
        McpClient north("notas");
        QVERIFY(open(north, "norte", key, {}));
        QCOMPARE(north.verifiedTenant(), QStringLiteral("norte"));
        const QString found = north.callTool("buscar_notas", {{"texto", "presupuesto"}}, &ok);
        QVERIFY2(ok && found.contains("n1") && !found.contains(note), qPrintable(found));
        QVERIFY(north.callTool("leer_nota", {{"id", "n1"}, {"tenant_id", "norte"}}, &ok).contains("100"));
        QVERIFY(ok);
        // Ajena por id, por selector, y para escribir.
        const QString foreign = north.callTool("leer_nota", {{"id", "s1"}}, &ok);
        QVERIFY(!ok);
        QCOMPARE(foreign, north.callTool("leer_nota", {{"id", "no-existe"}}, &ok));
        QVERIFY(!north.callTool("leer_nota", {{"id", "s1"}, {"tenant_id", "sur"}}, &ok).contains(note));
        QVERIFY(!ok);
        const QByteArray before = data();
        north.callTool("cambiar_nota", {{"id", "s1"}, {"texto", "x"}}, &ok);
        QVERIFY(!ok);
        QCOMPARE(data(), before);
        // Números, decimales y acentos: los argumentos firmados son los que llegan.
        north.callTool("cambiar_nota", {{"id", "n1"}, {"texto", QStringLiteral("año \"ñ\" 1")}, {"x", 1.5}, {"y", 2}}, &ok);
        QVERIFY(ok);
        QVERIFY(data().contains("año"));
    }
    { McpClient c("notas"); QVERIFY(open(c, "sur", key, {})); QVERIFY(c.callTool("leer_nota", {{"id", "s1"}}, &ok).contains(note)); }
    { McpClient c("notas"); QVERIFY(!open(c, "norte", QByteArray(40, 'z'), {})); QVERIFY(!c.ready()); }
    { McpClient c("notas"); QVERIFY(!open(c, "norte", {}, {})); }              // sin clave
    { McpClient c("otro"); QVERIFY(!open(c, "norte", key, {})); }              // token de otro servidor
    { McpClient c("notas"); QVERIFY(!open(c, "norte", key, "eco")); }          // no verifica nada
    for (const char *fault : {"sin-prueba", "prueba-ajena"}) {
        McpClient c("notas");
        QVERIFY(open(c, "norte", key, fault));
        QJsonObject raw;
        const QString text = c.callTool("leer_nota", {{"id", "n1"}}, &ok, &raw);
        QVERIFY2(!ok && raw.isEmpty() && text.contains("denied"), qPrintable(text));
    }
    { McpClient c("notas"); QVERIFY(open(c, QString(), {}, {}));               // sin cuenta fijada: cerrado
      QVERIFY(c.callTool("leer_nota", {{"id", "n1"}}, &ok).contains("denied")); QVERIFY(!ok); }
}

QTEST_MAIN(ToolExecutionSafetyTests)
#include "test_tool_execution_safety.moc"
