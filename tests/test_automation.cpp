#include <QtTest>
#include <QElapsedTimer>
#include <QImage>
#include <QFile>
#include <QDir>
#include <QTemporaryDir>
#include <limits>
#include "core/automation/AutomationArtifactStore.h"
#include "core/automation/AutomationRunner.h"
#include "core/automation/DesktopAutomationBackend.h"
#include "core/automation/DesktopComputerUse.h"
#include "core/automation/DesktopRecoveryPolicy.h"
#include "core/automation/LinuxDesktopBackend.h"
#include "core/automation/AgentDesktopCli.h"
#include "core/automation/TeachKeyBuffer.h"

class AutomationTests : public QObject
{
    Q_OBJECT
private slots:
    void agentDesktopParsesEnvelopeWindowsAndSnapshot();
    void screenGrabRectIsRelativeToTheMonitor();
    void blankCaptureIsDetected();
    void initTestCase();
    void launchedWindowIsTheNewOne();
    void linuxLaunchMapsWindowsAliases();
    void windowRebindSelectsLargestWindowFromSameProcess();
    void keyChordNormalizesReversedModifier();
    void keyNameNormalizesLineBreakAsEnter();
    void existingTextGuardOnlyBlocksTextEntryControls();
    void controlListLimitIsBounded();
    void launchArgumentsSplitQuotedPaths();
    void launchDocumentGuardRequiresOpenFileEvidence();
    void launchWaitReturnsWithoutGuessing();
    void normalizedCoordinatesScaleAcrossResolutions();
    void normalizedCoordinatesRejectVisualGridAndNonFiniteValues();
    void sensitiveActionClassification();
    void desktopRequiresTraining();
    void limitsAreClamped();
    void autoModeRoutesBySurface();
    void recipeWebStepDetection();
    void desktopPromptPrefersNativeTools();
    void desktopToolPolicyKeepsGuiToolsAvailable();
    void readTextFormatsNormalizedCentersAndFilters();
    void linuxPointerArgsSupportModifiersAndHorizontalScroll();
    void calculatorMismatchRejectsHistoryFalsePositive();
    void desktopWarmStartUsesTeachWithoutHardcodedApps();
    void browserPromptUsesForegroundTeachEvidence();
    void actionTraceSurvivesRecipeAndPrompt();
    void strokePointsSurviveRecipeAndPrompt();
    void datasetParseAndVariableExpansion();
    void assertStepRendersInPrompt();
    void runReportFromToolMessages();
    void hotkeyParseAndTriggers();
    void desktopReplayStepsFiltersMechanical();
    void reanchorPointsToWindowMapsCoords();
    void windowTitleMatchesByAppSuffix();
    void recordedWindowStateSupportsExplicitAndLegacyRecipes();
    void headlessBrowserCommandForcesHeadless();
    void artifactsRoundTripAndRedactSecrets();
    void artifactLearningsAppendAndPrompt();
    void networkDiscoveriesPersistDedupAndReachPrompt();
    void promptDedupsRepeatedLearnings();
    void desktopPromptKeepsVerboseRecipesCompact();
    void keyBufferAccumulatesTextIntoTypeStep();
    void keyBufferFlushesTextBeforeNamedKey();
    void keyBufferEmitsShortcutWithModifiers();
    void winTapDistinguishesLoneTapFromShortcut();
    void targetIdTextPreservesNumericWindowIds();
    void controlIdTextPreservesNumericOpaqueIds();
    void desktopComputerUseContractsAndReceipts();
    void desktopProcessGuardIsExclusive();
    void desktopActionClassificationIsGeneric();
    void desktopRecoveryPolicyBuildsContracts();
};

void AutomationTests::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
}

void AutomationTests::normalizedCoordinatesScaleAcrossResolutions()
{
    const QPointF normalized = DesktopAutomationBackend::normalizePoint(
        QPoint(960, 540), QRect(0, 0, 1920, 1080));
    QVERIFY(qAbs(normalized.x() - 0.5) < 0.001);
    QVERIFY(qAbs(normalized.y() - 0.5) < 0.001);
    QCOMPARE(DesktopAutomationBackend::denormalizePoint(
                 normalized, QRect(100, 50, 3840, 2160)),
             QPoint(2020, 1130));
}

void AutomationTests::normalizedCoordinatesRejectVisualGridAndNonFiniteValues()
{
    QVERIFY(DesktopAutomationBackend::isNormalizedPoint(0.0, 0.0));
    QVERIFY(DesktopAutomationBackend::isNormalizedPoint(0.578, 0.674));
    QVERIFY(DesktopAutomationBackend::isNormalizedPoint(1.0, 1.0));
    QVERIFY(!DesktopAutomationBackend::isNormalizedPoint(578.0, 674.0));
    QVERIFY(!DesktopAutomationBackend::isNormalizedPoint(-0.01, 0.5));
    QVERIFY(!DesktopAutomationBackend::isNormalizedPoint(0.5, 1.01));
    QVERIFY(!DesktopAutomationBackend::isNormalizedPoint(
        std::numeric_limits<double>::infinity(), 0.5));
    QVERIFY(!DesktopAutomationBackend::isNormalizedPoint(
        std::numeric_limits<double>::quiet_NaN(), 0.5));

    // Debe fallar antes de consultar la sesión interactiva o mover el cursor.
    QString error;
    QVERIFY(!DesktopAutomationBackend::click(QStringLiteral("screen"), QStringLiteral("0"),
                                              578.0, 674.0, QStringLiteral("left"), &error));
    QVERIFY(error.contains(QStringLiteral("no se ejecutó ningún clic")));
}

void AutomationTests::sensitiveActionClassification()
{
    QVERIFY(AutomationRunner::isSensitiveAction(QStringLiteral("Confirmar pago")));
    QVERIFY(AutomationRunner::isSensitiveAction(QStringLiteral("Enviar formulario")));
    QVERIFY(!AutomationRunner::isSensitiveAction(QStringLiteral("Abrir la calculadora")));
}

void AutomationTests::desktopRequiresTraining()
{
    QVariantMap task{{"executionMode", "desktop"}};
    QVERIFY(AutomationRunner::validateTask(task, false).contains(QStringLiteral("enseñada")));
    task["teachArtifactId"] = QStringLiteral("demo");
    QVERIFY(AutomationRunner::validateTask(task, false).isEmpty());
}

void AutomationTests::limitsAreClamped()
{
    const QVariantMap limits = AutomationRunner::limits(
        QVariantMap{{"timeoutSec", 1}, {"maxActions", 9999}, {"maxRetries", -4}});
    QCOMPARE(limits.value("timeoutSec").toInt(), 30);
    QCOMPARE(limits.value("maxActions").toInt(), 500);
    QCOMPARE(limits.value("maxRetries").toInt(), 0);
}

void AutomationTests::autoModeRoutesBySurface()
{
    using R = AutomationRunner;
    // "auto" sin pasos de escritorio → web (browserBackground).
    QCOMPARE(R::resolveExecutionMode(QVariantMap{{"executionMode", "auto"}}),
             QStringLiteral("browserBackground"));
    QCOMPARE(R::resolveExecutionMode(QVariantMap{
                 {"executionMode", "auto"},
                 {"steps", QVariantList{QVariantMap{{"kind", "browser"}}}}}),
             QStringLiteral("browserBackground"));
    // "auto" con algún paso de escritorio → escritorio.
    QCOMPARE(R::resolveExecutionMode(QVariantMap{
                 {"executionMode", "auto"},
                 {"steps", QVariantList{QVariantMap{{"kind", "browser"}},
                                        QVariantMap{{"kind", "desktop"}}}}}),
             QStringLiteral("desktop"));
    // Modos concretos pasan tal cual.
    QCOMPARE(R::resolveExecutionMode(QVariantMap{{"executionMode", "desktop"}}),
             QStringLiteral("desktop"));
    QCOMPARE(R::resolveExecutionMode(QVariantMap{{"executionMode", "browserBackground"}}),
             QStringLiteral("browserBackground"));
    // Legacy/vacío caen en "auto" (→ web por defecto, sin pasos de escritorio).
    QCOMPARE(R::resolveExecutionMode(QVariantMap{{"executionMode", "agent"}}),
             QStringLiteral("browserBackground"));
    QCOMPARE(R::resolveExecutionMode(QVariantMap{}),
             QStringLiteral("browserBackground"));
}

void AutomationTests::recipeWebStepDetection()
{
    using R = AutomationRunner;
    // Puro escritorio (teclado/UIA) → sin pasos web → no necesita browser/MCP.
    QVERIFY(!R::recipeHasWebStep(QVariantList{
        QVariantMap{{"kind", "key"}}, QVariantMap{{"kind", "type"}},
        QVariantMap{{"kind", "desktop"}}, QVariantMap{{"kind", "click"}}}));
    QVERIFY(!R::recipeHasWebStep(QVariantList{}));
    // Cualquier paso browser/web → sí necesita el MCP de navegador.
    QVERIFY(R::recipeHasWebStep(QVariantList{
        QVariantMap{{"kind", "type"}}, QVariantMap{{"kind", "browser"}}}));
    QVERIFY(R::recipeHasWebStep(QVariantList{QVariantMap{{"kind", "web"}}}));
}

void AutomationTests::desktopPromptPrefersNativeTools()
{
    const QString prompt = AutomationRunner::augmentPrompt(
        QVariantMap{{"executionMode", "desktop"}},
        QVariantMap{{"id", "calc-demo"}},
        QVariantMap{{"steps", QVariantList{
            QVariantMap{{"kind", "key"}, {"intent", "Tecla WIN"}},
    QVariantMap{{"kind", "type"}, {"intent", "Escribir: \"2+2\""}}}}});
    QVERIFY(prompt.contains(QStringLiteral("Superficie: escritorio foreground nativo")));
    QVERIFY(prompt.contains(QStringLiteral("No leas")));
    // Regresión del bug "sumar 2+2": el modelo se colgaba repitiendo
    // desktop_windows/desktop_observe sin nunca escribir. El prompt debe empujar
    // el camino rápido por teclado, verificación por texto y una regla anti-loop.
    QVERIFY(prompt.contains(QStringLiteral("CAMINO RÁPIDO")));
    QVERIFY(prompt.contains(QStringLiteral("TECLADO: desktop_focus id actual")));
    QVERIFY(prompt.contains(QStringLiteral("desktop_type")));
    QVERIFY(prompt.contains(QStringLiteral("desktop_type \"<expresión>=\"")));
    QVERIFY(prompt.contains(QStringLiteral("desktop_key ESC")));
    QVERIFY(prompt.contains(QStringLiteral("En tablas/grillas")));
    QVERIFY(prompt.contains(QStringLiteral("celda exacta con desktop_controls")));
    QVERIFY(prompt.contains(QStringLiteral("keyboardFocusConfirmed=true")));
    QVERIFY(prompt.contains(QStringLiteral("keyboard_focus=1")));
    QVERIFY(prompt.contains(QStringLiteral("requieren el snapshot_id")));
    QVERIFY(prompt.contains(QStringLiteral("Si expone set_value")));
    QVERIFY(prompt.contains(QStringLiteral("desktop_control_action action='set_value'")));
    QVERIFY(prompt.contains(QStringLiteral("Clic + dígito puede anexarse")));
    QVERIFY(prompt.contains(QStringLiteral("confirma con Enter una vez")));
    QVERIFY(prompt.contains(QStringLiteral("no repitas set_value")));
    QVERIFY(prompt.contains(QStringLiteral("selecciónala con navegación antes de escribir")));
    QVERIFY(prompt.contains(QStringLiteral("visor ACTUAL")));
    QVERIFY(prompt.contains(QStringLiteral("Historial")));
    QVERIFY(prompt.contains(QStringLiteral("desktop_controls")));
    QVERIFY(prompt.contains(QStringLiteral("Si completar no ejecuta la acción, confirmala una vez")));
    QVERIFY(prompt.contains(QStringLiteral("verificá el cambio antes de informar éxito")));
    QVERIFY(prompt.contains(QStringLiteral("ANTI-LOOP")));
    // desktop_launch devuelve el id: no hace falta (ni conviene) listar ventanas.
    QVERIFY(prompt.contains(QStringLiteral("desktop_launch devuelve el id")));
    QVERIFY(prompt.contains(QStringLiteral("desktop_windows sólo si no lo encontró")));
    QVERIFY(prompt.contains(QStringLiteral("desktop_key usa última ventana (sin target_id)")));
    QVERIFY(prompt.contains(QStringLiteral("tras rebind, reenfoca id nuevo")));
    QVERIFY(prompt.contains(QStringLiteral("no repitas type/click/submit")));
    QVERIFY(prompt.contains(QStringLiteral("BLOCKED")));
    QVERIFY(prompt.contains(QStringLiteral("observá una sola vez")));
}

void AutomationTests::desktopToolPolicyKeepsGuiToolsAvailable()
{
    const QStringList tools = AutomationRunner::desktopToolNames();
    QVERIFY(tools.contains(QStringLiteral("desktop_observe")));
    QVERIFY(tools.contains(QStringLiteral("desktop_launch")));
    QVERIFY(tools.contains(QStringLiteral("desktop_key")));
    QVERIFY(tools.contains(QStringLiteral("desktop_type")));
    QVERIFY(!tools.contains(QStringLiteral("run_shell")));
}

// desktop_read_text: el modelo recibe cada renglón con su centro normalizado en
// el alcance (lo mismo que acepta desktop_click). Filtro sin acentos/mayúsculas.
void AutomationTests::readTextFormatsNormalizedCentersAndFilters()
{
    const QRect bounds(100, 200, 1000, 500);
    const QList<DesktopComputerUse::TextLine> lines{
        {QStringLiteral("Archivo  Edición  Ver"), QRect(100, 200, 200, 20)},
        {QStringLiteral("Guardar como..."), QRect(500, 400, 200, 20)},
        {QStringLiteral("   "), QRect(0, 0, 1, 1)},
    };
    const QString all = DesktopComputerUse::formatReadText(lines, bounds, QString(), 80);
    QVERIFY(all.startsWith(QStringLiteral("2 renglón(es)")));
    QVERIFY(all.contains(QStringLiteral("(0.100, 0.020)  Archivo Edición Ver")));
    QVERIFY(all.contains(QStringLiteral("(0.500, 0.420)  Guardar como...")));

    const QString filtered = DesktopComputerUse::formatReadText(lines, bounds, QStringLiteral("EDICION"), 80);
    QVERIFY(filtered.startsWith(QStringLiteral("1 renglón(es)")));
    QVERIFY(!filtered.contains(QStringLiteral("Guardar")));

    const QString capped = DesktopComputerUse::formatReadText(lines, bounds, QString(), 1);

    // Fila de una tabla: un punto por columna, no uno en el medio (que era "Rechazar").
    const OcrLine row{QStringLiteral("A-1886 Ada Pons Aprobar Rechazar"),
                      {{QStringLiteral("A-1886"), QRect(12, 100, 36, 9)}, {QStringLiteral("Ada"), QRect(102, 100, 16, 9)},
                       {QStringLiteral("Pons"), QRect(121, 100, 22, 9)}, {QStringLiteral("Aprobar"), QRect(240, 100, 50, 11)},
                       {QStringLiteral("Rechazar"), QRect(335, 100, 55, 9)}}};
    const auto columns = DesktopComputerUse::splitColumns(row);
    QCOMPARE(columns.size(), 4);
    QCOMPARE(columns.at(1).text, QStringLiteral("Ada Pons"));
    const QString table = DesktopComputerUse::formatReadText(
        {{row.text, QRect(12, 100, 378, 11), columns}}, QRect(0, 0, 1000, 1000), QStringLiteral("ada pons"), 5);
    QVERIFY2(table.contains(QStringLiteral("(0.265, 0.")) && table.contains(QStringLiteral("|")), qPrintable(table));
    // Los bordes de los botones leídos como "|" y "—" separan y no se muestran.
    const auto framed = DesktopComputerUse::splitColumns({QStringLiteral("| Aprobar | — | Rechazar |"),
        {{QStringLiteral("|"), QRect(240, 100, 2, 14)}, {QStringLiteral("Aprobar"), QRect(246, 100, 50, 12)},
         {QStringLiteral("|"), QRect(300, 100, 2, 14)}, {QStringLiteral("—"), QRect(304, 106, 8, 2)},
         {QStringLiteral("|"), QRect(314, 100, 2, 14)}, {QStringLiteral("Rechazar|"), QRect(320, 100, 60, 12)}}});
    QCOMPARE(framed.size(), 2);
    QCOMPARE(framed.at(0).text, QStringLiteral("Aprobar"));
    QCOMPARE(framed.at(1).text, QStringLiteral("Rechazar"));
    QVERIFY(framed.at(0).rect.right() < 300);
    QVERIFY(DesktopComputerUse::splitColumns({QStringLiteral("uno — dos"),
        {{QStringLiteral("uno"), QRect(0, 0, 30, 12)}, {QStringLiteral("—"), QRect(34, 5, 8, 2)},
         {QStringLiteral("dos"), QRect(46, 0, 30, 12)}}}).isEmpty());
    QVERIFY(DesktopComputerUse::isStaticTextRole(QStringLiteral("table cell")));
    QVERIFY(!DesktopComputerUse::isStaticTextRole(QStringLiteral("push button")));
    QVERIFY(!DesktopComputerUse::isStaticTextRole(QStringLiteral("text")));
    QVERIFY(DesktopComputerUse::splitColumns({QStringLiteral("Guardar como"),
        {{QStringLiteral("Guardar"), QRect(0, 0, 50, 12)}, {QStringLiteral("como"), QRect(55, 0, 30, 12)}}}).isEmpty());
    QVERIFY(capped.contains(QStringLiteral("mostrando 1")));

    // Teclear sólo en la ventana que el agente eligió.
    QVERIFY(!DesktopComputerUse::typingTargetAllowed(QStringLiteral("abc"), QString()));
    QVERIFY(!DesktopComputerUse::typingTargetAllowed(QStringLiteral("abc"), QStringLiteral("def")));
    QVERIFY(DesktopComputerUse::typingTargetAllowed(QStringLiteral("ABC"), QStringLiteral("abc")));
    QVERIFY(DesktopComputerUse::typingTargetAllowed(QStringLiteral("dialog"), QStringLiteral("main"),
                                                    42, 42));
    QVERIFY(!DesktopComputerUse::typingTargetAllowed(QStringLiteral("other"), QStringLiteral("main"),
                                                     99, 42));
    QVERIFY(!DesktopComputerUse::typingTargetAllowed(QStringLiteral("main"), QStringLiteral("main"),
                                                     99, 42));
    QVERIFY(DesktopComputerUse::keyFocusChangeHint(
                QStringLiteral("main"), 42, QStringLiteral("dialog"), 42, 42)
                .contains(QStringLiteral("no supongas que se abrió un diálogo")));
    QVERIFY(DesktopComputerUse::keyFocusChangeHint(
                QStringLiteral("main"), 42, QStringLiteral("dialog"), 42, 42)
                .contains(QStringLiteral("ni presiones Enter para comprobarlo")));
    QVERIFY(DesktopComputerUse::keyFocusChangeHint(
                QStringLiteral("main"), 42, QStringLiteral("other"), 99, 42)
                .contains(QStringLiteral("fuera de la aplicación elegida")));
    QVERIFY(DesktopComputerUse::keyFocusChangeHint(
                QStringLiteral("main"), 42, QStringLiteral("main"), 42, 42).isEmpty());
    QVERIFY(DesktopComputerUse::typingTargetAllowed(QString(), QStringLiteral("abc")));
    QVERIFY(!DesktopComputerUse::typingTargetAllowed(QString(), QString()));
    // Foco perdido con ventana ya elegida → re-enfocar (no negarse); sin ventana
    // elegida o con el foco donde corresponde, nada que re-enfocar.
    QVERIFY(DesktopComputerUse::typingNeedsRefocus(QStringLiteral("llamacode"), QStringLiteral("calc")));
    QVERIFY(!DesktopComputerUse::typingNeedsRefocus(QStringLiteral("CALC"), QStringLiteral("calc")));
    QVERIFY(!DesktopComputerUse::typingNeedsRefocus(QStringLiteral("abc"), QString()));
    QVERIFY(!DesktopComputerUse::typingNeedsRefocus(QString(), QStringLiteral("calc")));

    // Texto UIA para desktop_read_text: la pantalla de la Calculadora (text) sí;
    // botones y text invocables no; valor de un edit; sin repetidos; query.
    const QVariantList uia{
        QVariantMap{{"role", "text"}, {"name", "La pantalla muestra 9"}},
        QVariantMap{{"role", "text"}, {"name", "La expresión es 3 × 3="}},
        QVariantMap{{"role", "button"}, {"name", "Tres"}, {"invokable", true}},
        QVariantMap{{"role", "text"}, {"name", "Ayuda"}, {"invokable", true}},
        QVariantMap{{"role", "edit"}, {"name", "Buscar"}, {"value", "hola"}},
        QVariantMap{{"role", "dataitem"}, {"name", "D2"}, {"value", "6"},
                    {"invokable", true}},
        QVariantMap{{"role", "dataitem"}, {"name", "E2"}, {"value", ""}},
        QVariantMap{{"role", "text"}, {"name", "la pantalla muestra 9"}},
        QVariantMap{{"role", "text"}, {"name", "  "}},
        QVariantMap{{"role", "document"}, {"name", "Editor de texto"},
                    {"text", "contenido beta solicitado"}},
    };
    const QStringList read = DesktopComputerUse::uiaReadableText(uia, QString(), 30);
    QCOMPARE(read, (QStringList{QStringLiteral("La pantalla muestra 9"),
                                QStringLiteral("La expresión es 3 × 3="),
                                QStringLiteral("Buscar: hola"),
                                QStringLiteral("D2: 6"),
                                QStringLiteral("contenido beta solicitado")}));
    QCOMPARE(DesktopComputerUse::uiaReadableText(uia, QStringLiteral("EXPRESION"), 30),
             QStringList{QStringLiteral("La expresión es 3 × 3=")});
    QCOMPARE(DesktopComputerUse::uiaReadableText(uia, QStringLiteral("D2"), 30),
             QStringList{QStringLiteral("D2: 6")});
    QCOMPARE(DesktopComputerUse::uiaReadableText(uia, QStringLiteral("contenido beta"), 30),
             QStringList{QStringLiteral("contenido beta solicitado")});
    QCOMPARE(DesktopComputerUse::uiaReadableText(uia, QString(), 30).last(),
             QStringLiteral("contenido beta solicitado"));
    QVERIFY(DesktopComputerUse::valueActionReadbackMatches(
        QStringLiteral("=B2+B3+B4"), QStringLiteral("=B2+B3+B4")));
    QVERIFY(!DesktopComputerUse::valueActionReadbackMatches(
        QStringLiteral("=B2+B3+B4"), QString()));
    QVERIFY(!DesktopComputerUse::valueActionReadbackMatches(
        QStringLiteral("=B2+B3+B4"), QStringLiteral("#¿NOMBRE?")));
    QCOMPARE(DesktopComputerUse::uiaReadableText(uia, QString(), 1).size(), 1);

    // Alcance: explícito manda; si falta y el id es una ventana → window.
    QCOMPARE(DesktopComputerUse::inferScopeKind(QStringLiteral("screen"), true, QStringLiteral("screen")),
             QStringLiteral("screen"));
    QCOMPARE(DesktopComputerUse::inferScopeKind(QString(), true, QStringLiteral("screen")),
             QStringLiteral("window"));
    QCOMPARE(DesktopComputerUse::inferScopeKind(QString(), false, QStringLiteral("screen")),
             QStringLiteral("screen"));
    QCOMPARE(DesktopComputerUse::inferScopeKind(QStringLiteral("Window"), false, QStringLiteral("screen")),
             QStringLiteral("window"));

    // desktop_launch: nombres "humanos" → lo que entiende `start`. "calculator"
    // abria el dialogo de error de Windows y el agente tecleaba en el.
    QCOMPARE(DesktopComputerUse::launchAlias(QStringLiteral("calculator")), QStringLiteral("calc"));
    QCOMPARE(DesktopComputerUse::launchAlias(QStringLiteral("  Calculadora ")), QStringLiteral("calc"));
    QCOMPARE(DesktopComputerUse::launchAlias(QStringLiteral("Bloc de notas")), QStringLiteral("notepad"));
    QCOMPARE(DesktopComputerUse::launchAlias(QStringLiteral("Configuración")), QStringLiteral("ms-settings:"));
    QCOMPARE(DesktopComputerUse::launchAlias(QStringLiteral("notepad")), QStringLiteral("notepad"));
    QCOMPARE(DesktopComputerUse::launchAlias(QStringLiteral("C:/x/app.exe")), QStringLiteral("C:/x/app.exe"));
    QVERIFY(DesktopComputerUse::launchTargetIsPathOrUri(QStringLiteral("ms-settings:")));
    QVERIFY(DesktopComputerUse::launchTargetIsPathOrUri(QStringLiteral("C:\\Windows\\notepad.exe")));
    QVERIFY(DesktopComputerUse::launchTargetIsPathOrUri(QStringLiteral("https://example.com")));
    QVERIFY(!DesktopComputerUse::launchTargetIsPathOrUri(QStringLiteral("calc")));
    QVERIFY(!DesktopComputerUse::launchTargetIsPathOrUri(QStringLiteral(":raro")));

    // Computer use: ¿preguntar, segundo plano o controlar la PC?
    using DesktopComputerUse::computerUseChoice;
    QCOMPARE(computerUseChoice(QStringLiteral("ask"), QString(), false), QString());
    QCOMPARE(computerUseChoice(QStringLiteral("ask"), QString(), true), QStringLiteral("ask"));
    QCOMPARE(computerUseChoice(QStringLiteral("auto"), QString(), true), QStringLiteral("ask"));
    QCOMPARE(computerUseChoice(QStringLiteral("super"), QString(), true), QStringLiteral("foreground"));
    QCOMPARE(computerUseChoice(QStringLiteral("ask"), QStringLiteral("background"), true),
             QStringLiteral("background"));
    // Lo que el usuario eligió manda aun en Super Agente.
    QCOMPARE(computerUseChoice(QStringLiteral("super"), QStringLiteral("background"), true),
             QStringLiteral("background"));
    // Mouse/teclado reales vs UI Automation.
    QVERIFY(DesktopComputerUse::usesUserInput(QStringLiteral("desktop_type")));
    QVERIFY(DesktopComputerUse::usesUserInput(QStringLiteral("desktop_click")));
    QVERIFY(DesktopComputerUse::usesUserInput(QStringLiteral("desktop_focus")));
    QVERIFY(!DesktopComputerUse::usesUserInput(QStringLiteral("desktop_control_action")));
    QVERIFY(!DesktopComputerUse::usesUserInput(QStringLiteral("desktop_click_element")));
    QVERIFY(!DesktopComputerUse::usesUserInput(QStringLiteral("desktop_launch")));
    QVERIFY(!DesktopComputerUse::usesUserInput(QStringLiteral("desktop_read_text")));

    QCOMPARE(DesktopComputerUse::clampClickCount(0), 1);
    QCOMPARE(DesktopComputerUse::clampClickCount(2), 2);
    QCOMPARE(DesktopComputerUse::clampClickCount(9), 3);

    const QStringList tools = AutomationRunner::desktopToolNames();
    QVERIFY(tools.contains(QStringLiteral("desktop_read_text")));
    QVERIFY(DesktopComputerUse::isDesktopReadTool(QStringLiteral("desktop_read_text")));
    QVERIFY(DesktopComputerUse::isDesktopActionTool(QStringLiteral("desktop_hover")));
}

// Linux (xdotool): modificadores sostenidos alrededor del clic, en UNA sola
// invocación (si un paso falla no queda un CTRL apretado), y rueda horizontal
// con los botones 6/7 de X11.
void AutomationTests::linuxPointerArgsSupportModifiersAndHorizontalScroll()
{
    const QStringList dbl = LinuxDesktopBackend::buildClickArgs(QPoint(10, 20), "left", 2,
                                                                {"CTRL", "shift"});
    QCOMPARE(dbl, QStringList({"mousemove", "10", "20", "keydown", "ctrl", "keydown", "shift",
                               "click", "--repeat", "2", "--delay", "80", "1",
                               "keyup", "shift", "keyup", "ctrl"}));
    const QStringList right = LinuxDesktopBackend::buildClickArgs(QPoint(1, 2), "right", 9, {});
    QCOMPARE(right.mid(3), QStringList({"click", "--repeat", "3", "--delay", "80", "3"}));
    QString err;
    QVERIFY(LinuxDesktopBackend::buildClickArgs(QPoint(), "left", 1, {"HYPER"}, &err).isEmpty());
    QVERIFY(err.contains(QStringLiteral("HYPER")));

    QCOMPARE(LinuxDesktopBackend::buildScrollArgs(-240, false),
             QStringList({"click", "--repeat", "2", "5"}));            // abajo
    QCOMPARE(LinuxDesktopBackend::buildScrollArgs(120, false).last(), QString("4"));   // arriba
    QCOMPARE(LinuxDesktopBackend::buildScrollArgs(120, true).last(), QString("7"));    // derecha
    QCOMPARE(LinuxDesktopBackend::buildScrollArgs(-360, true),
             QStringList({"click", "--repeat", "3", "6"}));            // izquierda
}

void AutomationTests::calculatorMismatchRejectsHistoryFalsePositive()
{
    const QVariantMap task{
        {QStringLiteral("name"), QStringLiteral("sumar 2 + 2")},
        {QStringLiteral("description"), QStringLiteral("sumar 2+2 en la calculadora de windows")}};
    const QString badLog = QStringLiteral(
        "[desktop_controls: 3 control(es)]\n"
        "controlId=1 [text] \"Se muestra 6\"\n"
        "controlId=2 [text] \"2 + 2= 4\"\n");
    QString message;
    QVERIFY(AutomationRunner::arithmeticResultMismatch(task, badLog, &message));
    QVERIFY(message.contains(QStringLiteral("visor actual dice 6")));
    QVERIFY(message.contains(QStringLiteral("esperaba 4")));

    const QString goodLog = QStringLiteral("[desktop_controls]\ncontrolId=1 [text] \"Se muestra 4\"\n");
    QVERIFY(!AutomationRunner::arithmeticResultMismatch(task, goodLog));

    // Regresión: el resultado puede venir de la salida de la tarjeta de tool y
    // no del log técnico del backend.
    const QString toolCardEvidence = QStringLiteral(
        "[turn] model requested 1 tool call(s)\n"
        "desktop_controls output: controlId=1 [text] \"Se muestra 4\"");
    QVERIFY(!AutomationRunner::arithmeticResultMismatch(task, toolCardEvidence));

    const QVariantMap otherSum{
        {QStringLiteral("name"), QStringLiteral("sumar 3 + 3")},
        {QStringLiteral("description"), QStringLiteral("sumar 3+3 en la calculadora de windows")}};
    QVERIFY(!AutomationRunner::arithmeticResultMismatch(
        otherSum, QStringLiteral("[desktop_controls]\ncontrolId=1 [text] \"Se muestra 6\"\n")));
    QVERIFY(AutomationRunner::arithmeticResultMismatch(
        otherSum, QStringLiteral("[desktop_controls]\ncontrolId=1 [text] \"Se muestra 4\"\n")));

    QString missingDisplayMessage;
    QVERIFY(AutomationRunner::arithmeticResultMismatch(
        otherSum,
        QStringLiteral("[desktop_controls]\ncontrolId=1 [text] \"3 + 3= 6\"\n"),
        &missingDisplayMessage));
    QVERIFY(missingDisplayMessage.contains(QStringLiteral("falta el visor actual")));

    const QVariantMap product{
        {QStringLiteral("name"), QStringLiteral("multiplicar 3 x 4")},
        {QStringLiteral("description"), QStringLiteral("hacer 3 x 4 en la calculadora")}};
    QVERIFY(!AutomationRunner::arithmeticResultMismatch(
        product, QStringLiteral("[desktop_controls]\ncontrolId=1 [text] \"Se muestra 12\"\n")));
}

void AutomationTests::desktopWarmStartUsesTeachWithoutHardcodedApps()
{
    const QVariantMap recipe{{"steps", QVariantList{
        QVariantMap{{"kind", "start"}, {"atMs", 0}},
        QVariantMap{{"kind", "key"}, {"key", "WIN"}, {"atMs", 100}},
        QVariantMap{{"kind", "type"}, {"text", "cualquier app"}, {"atMs", 300}},
        QVariantMap{{"kind", "key"}, {"key", "ENTER"}, {"atMs", 350}},
        QVariantMap{{"kind", "type"}, {"text", "dato"}, {"atMs", 1200}},
        QVariantMap{{"kind", "key"}, {"key", "ENTER"}, {"atMs", 1250}},
        QVariantMap{{"kind", "click"}, {"atMs", 1400}}}}};
    const QVariantMap normal{{"executionMode", "desktop"}, {"name", "probar app"}};
    const QVariantList allKeyboard = AutomationRunner::safeDesktopWarmStart(normal, recipe);
    QCOMPARE(allKeyboard.size(), 5);
    QCOMPARE(allKeyboard.at(1).toMap().value("text").toString(), QStringLiteral("cualquier app"));

    // El contenido no se reinterpreta: si el usuario enseñó la secuencia, se
    // reproduce igual aunque el texto mencione WhatsApp o enviar un mensaje.
    const QVariantMap sensitive{{"executionMode", "desktop"},
                                {"name", "enviar mensaje por WhatsApp"}};
    QCOMPARE(AutomationRunner::safeDesktopWarmStart(sensitive, recipe).size(), 5);

    QVERIFY(AutomationRunner::safeDesktopWarmStart(
        QVariantMap{{"executionMode", "browserBackground"}}, recipe).isEmpty());
    QVERIFY(AutomationRunner::safeDesktopWarmStart(
        normal, QVariantMap{{"steps", QVariantList{
            QVariantMap{{"kind", "key"}, {"key", "ENTER"}}}}}).isEmpty());
}

void AutomationTests::browserPromptUsesForegroundTeachEvidence()
{
    const QString prompt = AutomationRunner::augmentPrompt(
        QVariantMap{{"executionMode", "browserBackground"}},
        QVariantMap{{"id", "web-demo"}},
        QVariantMap{{"steps", QVariantList{
            QVariantMap{{"kind", "click"}, {"intent", "Click login"},
                        {"x", 0.4}, {"y", 0.2}, {"evidence", "0002.jpg"}}}}});
    QVERIFY(prompt.contains(QStringLiteral("browser foreground de Playwright")));
    QVERIFY(!prompt.contains(QStringLiteral("captura: evidence/0002.jpg")));
    QVERIFY(prompt.contains(QStringLiteral("adaptá selectores")));
    QVERIFY(prompt.contains(QStringLiteral("LOOP DE ACCIÓN FINITA")));
    QVERIFY(prompt.contains(QStringLiteral("una sola operación")));
    QVERIFY(prompt.contains(QStringLiteral("targets ofrecidos por la observación más reciente")));
    QVERIFY(prompt.contains(QStringLiteral("un target válido para una no se puede reutilizar para otra")));
    QVERIFY(prompt.contains(QStringLiteral("nunca debe generar selectores, JavaScript ni coordenadas")));
    QVERIFY(prompt.contains(QStringLiteral("Ante snapshot stale o target ambiguo")));
    QVERIFY(prompt.contains(QStringLiteral("DONE requiere evidencia visible")));
}

void AutomationTests::actionTraceSurvivesRecipeAndPrompt()
{
    QVariantMap task{{"id", "trace-demo"}, {"name", "Trace"},
                     {"description", "Clickear Guardar"},
                     {"executionMode", "desktop"}};
    const QVariantMap click{
        {QStringLiteral("kind"), QStringLiteral("click")},
        {QStringLiteral("intent"), QStringLiteral("Click en Guardar")},
        {QStringLiteral("button"), QStringLiteral("left")},
        {QStringLiteral("x"), 0.25},
        {QStringLiteral("y"), 0.75},
        {QStringLiteral("pointer"), QVariantMap{
            {QStringLiteral("button"), QStringLiteral("left")},
            {QStringLiteral("xAbs"), 100},
            {QStringLiteral("yAbs"), 200},
            {QStringLiteral("xNorm"), 0.25},
            {QStringLiteral("yNorm"), 0.75}}},
        {QStringLiteral("target"), QVariantMap{
            {QStringLiteral("surface"), QStringLiteral("desktop")},
            {QStringLiteral("role"), QStringLiteral("button")},
            {QStringLiteral("name"), QStringLiteral("Guardar")}}}};
    const QString id = AutomationArtifactStore::create(
        task, QVariantMap{{"kind", "window"}, {"targetId", "abc"}}, QVariantList{click}, {});
    const QVariantMap stored = AutomationArtifactStore::recipe(id)
                                  .value(QStringLiteral("steps")).toList().first().toMap();
    QCOMPARE(stored.value(QStringLiteral("pointer")).toMap().value(QStringLiteral("xAbs")).toInt(), 100);
    QCOMPARE(stored.value(QStringLiteral("target")).toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("Guardar"));

    const QString prompt = AutomationRunner::augmentPrompt(
        task, AutomationArtifactStore::manifest(id), AutomationArtifactStore::recipe(id));
    QVERIFY(prompt.contains(QStringLiteral("botón left")));
    QVERIFY(prompt.contains(QStringLiteral("target button \"Guardar\"")));
    QVERIFY(prompt.contains(QStringLiteral("trace con pointer/target")));
    QDir(AutomationArtifactStore::artifactDir(id)).removeRecursively();
}

void AutomationTests::strokePointsSurviveRecipeAndPrompt()
{
    // Un trazo (dibujar en Paint) se graba como paso [stroke] con su lista de
    // puntos normalizados; deben sobrevivir el round-trip del artefacto y salir
    // en el prompt como points= para que el modelo los pase a desktop_stroke.
    QVariantMap task{{"id", "stroke-demo"}, {"name", "Dibujar"},
                     {"description", "Pintar una línea"},
                     {"executionMode", "desktop"}};
    QVariantList points;
    for (int i = 0; i <= 4; ++i)
        points << QVariantMap{{"x", 0.1 * i}, {"y", 0.2 + 0.1 * i}};
    const QVariantMap stroke{
        {QStringLiteral("kind"), QStringLiteral("stroke")},
        {QStringLiteral("intent"), QStringLiteral("Arrastrar con botón left (traza de 5 puntos)")},
        {QStringLiteral("button"), QStringLiteral("left")},
        {QStringLiteral("x"), 0.0}, {QStringLiteral("y"), 0.2},
        {QStringLiteral("points"), points},
        {QStringLiteral("target"), QVariantMap{
             {QStringLiteral("windowLabel"), QStringLiteral("Sin título - Paint")},
             {QStringLiteral("winWidth"), 1200}, {QStringLiteral("winHeight"), 800},
             {QStringLiteral("windowMaximized"), false}}}};
    const QString id = AutomationArtifactStore::create(
        task, QVariantMap{{"kind", "window"}, {"targetId", "abc"}}, QVariantList{stroke}, {});
    const QVariantMap stored = AutomationArtifactStore::recipe(id)
                                  .value(QStringLiteral("steps")).toList().first().toMap();
    QCOMPARE(stored.value(QStringLiteral("points")).toList().size(), 5);

    const QString prompt = AutomationRunner::augmentPrompt(
        task, AutomationArtifactStore::manifest(id), AutomationArtifactStore::recipe(id));
    QVERIFY(prompt.contains(QStringLiteral("[stroke]")));
    QVERIFY(prompt.contains(QStringLiteral("points=")));
    QVERIFY(prompt.contains(QStringLiteral("desktop_stroke")));
    QVERIFY(prompt.contains(QStringLiteral("desktop_resize")));
    QVERIFY(prompt.contains(QStringLiteral("tamaño Teach 1200x800")));
    QVERIFY(prompt.contains(QStringLiteral("maximizada=no")));
    QVERIFY(prompt.contains(QStringLiteral("[0.400,0.600]")));   // último punto
    // El prompt de escritorio ofrece la sincronización por condición.
    QVERIFY(prompt.contains(QStringLiteral("desktop_wait_for")));
    QDir(AutomationArtifactStore::artifactDir(id)).removeRecursively();
}

void AutomationTests::assertStepRendersInPrompt()
{
    // Un paso [assert] grabado en Teach debe salir en el prompt con su texto
    // esperado y la instrucción de reproducirlo con desktop_assert.
    QVariantMap task{{"id", "assert-demo"}, {"name", "Verif"},
                     {"description", "Confirmar total"},
                     {"executionMode", "desktop"}};
    const QVariantMap assertStep{
        {QStringLiteral("kind"), QStringLiteral("assert")},
        {QStringLiteral("intent"), QStringLiteral("Verificar que aparezca: \"TOTAL 42\"")},
        {QStringLiteral("expectText"), QStringLiteral("TOTAL 42")}};
    const QString id = AutomationArtifactStore::create(
        task, QVariantMap{{"kind", "window"}, {"targetId", "abc"}}, QVariantList{assertStep}, {});

    const QString prompt = AutomationRunner::augmentPrompt(
        task, AutomationArtifactStore::manifest(id), AutomationArtifactStore::recipe(id));
    QVERIFY(prompt.contains(QStringLiteral("[assert]")));
    QVERIFY(prompt.contains(QStringLiteral("desktop_assert")));
    QVERIFY(prompt.contains(QStringLiteral("TOTAL 42")));
    QDir(AutomationArtifactStore::artifactDir(id)).removeRecursively();
}

void AutomationTests::windowTitleMatchesByAppSuffix()
{
    using R = AutomationRunner;
    QVERIFY(R::windowTitleMatches("Sin título - Paint", "Sin título - Paint"));   // exacto
    QVERIFY(R::windowTitleMatches("Sin título - Paint", "Sin guardar - Paint"));  // mismo app
    QVERIFY(R::windowTitleMatches("doc1.txt: Bloc de notas", "doc2.txt: Bloc de notas"));
    QVERIFY(!R::windowTitleMatches("Sin título - Paint", "Documento - Word"));    // otra app
    QVERIFY(!R::windowTitleMatches("", "Paint"));                                 // vacío
}

void AutomationTests::recordedWindowStateSupportsExplicitAndLegacyRecipes()
{
    using R = AutomationRunner;
    const QVariantMap scope{{"x", 0}, {"y", 0}, {"width", 2560}, {"height", 1440}};
    QVariantMap explicitRestored{{"windowMaximized", false}, {"winWidth", 2500}, {"winHeight", 1400}};
    QVariantMap state = R::recordedWindowState(explicitRestored, scope);
    QVERIFY(state.value("known").toBool());
    QVERIFY(!state.value("maximized").toBool());
    QCOMPARE(state.value("width").toInt(), 2500);
    QCOMPARE(state.value("height").toInt(), 1400);

    state = R::recordedWindowState(
        QVariantMap{{"winWidth", 2576}, {"winHeight", 1408}}, scope);
    QVERIFY(state.value("known").toBool());
    QVERIFY(state.value("maximized").toBool());

    state = R::recordedWindowState(
        QVariantMap{{"winWidth", 900}, {"winHeight", 700}}, scope);
    QVERIFY(state.value("known").toBool());
    QVERIFY(!state.value("maximized").toBool());
    QCOMPARE(state.value("width").toInt(), 900);
    QCOMPARE(state.value("height").toInt(), 700);

    state = R::recordedWindowState(QVariantMap{}, scope);
    QVERIFY(!state.value("known").toBool());
}

void AutomationTests::reanchorPointsToWindowMapsCoords()
{
    // Alcance = pantalla 1000x1000. Ventana grabada en (200,200) de 400x400.
    // Un punto al centro de pantalla (0.5,0.5 → abs 500,500) cae en la fracción
    // (500-200)/400 = 0.75 dentro de la ventana → así el replay lo denormaliza
    // contra la ventana ACTUAL (esté donde esté).
    const QVariantMap scope{{"x", 0}, {"y", 0}, {"width", 1000}, {"height", 1000}};
    const QVariantMap win{{"x", 200}, {"y", 200}, {"width", 400}, {"height", 400}};
    const QVariantList pts{QVariantMap{{"x", 0.5}, {"y", 0.5}}};
    const QVariantList out = AutomationRunner::reanchorPointsToWindow(pts, scope, win);
    QCOMPARE(out.size(), 1);
    QCOMPARE(out.first().toMap().value("x").toDouble(), 0.75);
    QCOMPARE(out.first().toMap().value("y").toDouble(), 0.75);
    // Datos incompletos (win sin tamaño) → devuelve los puntos sin cambio.
    const QVariantList same = AutomationRunner::reanchorPointsToWindow(
        pts, scope, QVariantMap{{"x", 0}, {"y", 0}});
    QCOMPARE(same.first().toMap().value("x").toDouble(), 0.5);
}

void AutomationTests::desktopReplayStepsFiltersMechanical()
{
    // desktopReplaySteps deja sólo key/type/click/stroke en orden (descarta start/
    // verification/note) para la reproducción fiel determinista.
    const QVariantMap recipe{{"steps", QVariantList{
        QVariantMap{{"kind", "start"}},
        QVariantMap{{"kind", "key"}, {"key", "WIN"}, {"atMs", 10}},
        QVariantMap{{"kind", "type"}, {"text", "paint"}, {"atMs", 200}},
        QVariantMap{{"kind", "stroke"}, {"atMs", 900}, {"button", "left"},
                    {"points", QVariantList{QVariantMap{{"x", 0.1}, {"y", 0.1}},
                                            QVariantMap{{"x", 0.5}, {"y", 0.5}}}}},
        QVariantMap{{"kind", "verification"}}}}};
    const QVariantList out = AutomationRunner::desktopReplaySteps(recipe);
    QCOMPARE(out.size(), 3);   // key, type, stroke (sin start/verification)
    QCOMPARE(out.at(0).toMap().value("kind").toString(), QStringLiteral("key"));
    QCOMPARE(out.at(2).toMap().value("kind").toString(), QStringLiteral("stroke"));
    QCOMPARE(out.at(2).toMap().value("points").toList().size(), 2);
    // Sin pasos mecánicos → vacío (el caller cae al replay adaptativo).
    QVERIFY(AutomationRunner::desktopReplaySteps(
        QVariantMap{{"steps", QVariantList{QVariantMap{{"kind", "verification"}}}}}).isEmpty());
}

void AutomationTests::hotkeyParseAndTriggers()
{
    using R = AutomationRunner;
    // Parse válido: modificador(es) + tecla.
    const QVariantMap ok = R::parseHotkey(QStringLiteral("ctrl+alt+R"));
    QVERIFY(ok.value("valid").toBool());
    QCOMPARE(ok.value("key").toString(), QStringLiteral("R"));
    QCOMPARE(ok.value("mods").toStringList(), (QStringList{"CTRL", "ALT"}));
    // F-key con Win.
    QVERIFY(R::parseHotkey(QStringLiteral("WIN+F5")).value("valid").toBool());
    // Inválidos: sin modificador, sin tecla, tecla basura.
    QVERIFY(!R::parseHotkey(QStringLiteral("R")).value("valid").toBool());
    QVERIFY(!R::parseHotkey(QStringLiteral("CTRL")).value("valid").toBool());
    QVERIFY(!R::parseHotkey(QStringLiteral("CTRL+F99")).value("valid").toBool());

    // hotkeyTriggers: filtra por triggerType + hotkey válido.
    const QVariantList tasks{
        QVariantMap{{"id", "a"}, {"triggerType", "hotkey"}, {"triggerHotkey", "CTRL+ALT+R"}},
        QVariantMap{{"id", "b"}, {"triggerType", "hotkey"}, {"triggerHotkey", "sinmods"}},  // inválido
        QVariantMap{{"id", "c"}, {"triggerType", "manual"}}};
    const QVariantList trg = R::hotkeyTriggers(tasks);
    QCOMPARE(trg.size(), 1);
    QCOMPARE(trg.first().toMap().value("id").toString(), QStringLiteral("a"));
}

void AutomationTests::runReportFromToolMessages()
{
    // Del hilo de mensajes del agente, buildRunReport queda sólo con los toolcall
    // y marca ok=false cuando el output trae un marcador de error.
    const QVariantList msgs{
        QVariantMap{{"role", "assistant"}, {"content", "voy a abrir"}},
        QVariantMap{{"role", "toolcall"}, {"name", "desktop_launch"}, {"output", "[desktop_launch: ok]"}},
        QVariantMap{{"role", "toolcall"}, {"name", "desktop_assert"},
                    {"output", "[desktop_assert: FAIL] el texto no apareció"}},
    };
    const QVariantList rep = AutomationRunner::buildRunReport(msgs);
    QCOMPARE(rep.size(), 2);   // sólo los 2 toolcall
    QCOMPARE(rep.at(0).toMap().value("tool").toString(), QStringLiteral("desktop_launch"));
    QCOMPARE(rep.at(0).toMap().value("ok").toBool(), true);
    QCOMPARE(rep.at(1).toMap().value("ok").toBool(), false);   // FAIL → ok=false
    QCOMPARE(rep.at(1).toMap().value("n").toInt(), 2);
}

void AutomationTests::datasetParseAndVariableExpansion()
{
    using R = AutomationRunner;
    // CSV con encabezados + comillas dobles con coma interna.
    const QVariantList csv = R::parseDataset(
        QStringLiteral("nombre,ciudad\nAna,\"La Plata, BA\"\nBeto,Rosario"));
    QCOMPARE(csv.size(), 2);
    QCOMPARE(csv.at(0).toMap().value("nombre").toString(), QStringLiteral("Ana"));
    QCOMPARE(csv.at(0).toMap().value("ciudad").toString(), QStringLiteral("La Plata, BA"));

    // JSON autodetectado (empieza con '[').
    const QVariantList json = R::parseDataset(
        QStringLiteral("[{\"a\":\"1\",\"b\":\"x\"},{\"a\":\"2\",\"b\":\"y\"}]"));
    QCOMPARE(json.size(), 2);
    QCOMPARE(json.at(1).toMap().value("a").toString(), QStringLiteral("2"));

    // Sustitución {{var}}: case-insensitive, con espacios, y clave ausente intacta.
    const QVariantMap row{{"nombre", "Ana"}, {"Edad", "30"}};
    QCOMPARE(R::expandVariables(QStringLiteral("Hola {{nombre}}, {{ EDAD }} años {{falta}}"), row),
             QStringLiteral("Hola Ana, 30 años {{falta}}"));

    // datasetRows resuelve desde datasetInline + format.
    const QVariantMap task{{"datasetInline", "k\nv1\nv2\nv3"}, {"datasetFormat", "csv"}};
    QCOMPARE(R::datasetRows(task).size(), 3);
    // Sin dataset → vacío.
    QVERIFY(R::datasetRows(QVariantMap{{"name", "x"}}).isEmpty());
}

void AutomationTests::headlessBrowserCommandForcesHeadless()
{
    using R = AutomationRunner;
    // El MCP de Playwright por defecto se fuerza headless.
    QCOMPARE(R::headlessBrowserCommand(QStringLiteral("npx @playwright/mcp@latest")),
             QStringLiteral("npx @playwright/mcp@latest --headless"));
    // Si ya hay un flag explícito, se respeta (no se duplica).
    QCOMPARE(R::headlessBrowserCommand(QStringLiteral("npx @playwright/mcp@latest --headless")),
             QStringLiteral("npx @playwright/mcp@latest --headless"));
    QCOMPARE(R::headlessBrowserCommand(QStringLiteral("npx @playwright/mcp@latest --headed")),
             QStringLiteral("npx @playwright/mcp@latest --headed"));
    // MCP de terceros no se toca.
    QCOMPARE(R::headlessBrowserCommand(QStringLiteral("node mi-mcp.js")),
             QStringLiteral("node mi-mcp.js"));
    QCOMPARE(R::foregroundBrowserCommand(QStringLiteral("npx @playwright/mcp@latest")),
             QStringLiteral("npx @playwright/mcp@latest --headed"));
    QCOMPARE(R::foregroundBrowserCommand(QStringLiteral("npx @playwright/mcp@latest --headless")),
             QStringLiteral("npx @playwright/mcp@latest --headed"));
    QCOMPARE(R::foregroundBrowserCommand(QStringLiteral("node mi-mcp.js")),
             QStringLiteral("node mi-mcp.js"));
}

void AutomationTests::artifactsRoundTripAndRedactSecrets()
{
    QVariantMap task{{"id", "demo-automation"}, {"name", "Demo"},
                     {"description", "Completar formulario"},
                     {"executionMode", "desktop"}, {"approvalPolicy", "sensitive"}};
    const QString templateDir = AutomationArtifactStore::artifactDir(QStringLiteral("demo-automation"))
                                + QStringLiteral("/templates");
    QDir().mkpath(templateDir);
    QImage needle(24, 24, QImage::Format_RGB32);
    needle.fill(Qt::red);
    QVERIFY(needle.save(templateDir + QStringLiteral("/template-0001.png")));
    const QVariantList events{
        QVariantMap{{"kind", "note"}, {"text", "password=secreto"},
                    {"intent", "Ingresar datos"}},
        QVariantMap{{"kind", "click"}, {"locators", QVariantList{QVariantMap{
                        {"type", "image"}, {"file", "templates/template-0001.png"},
                        {"width", 24}, {"height", 24}, {"threshold", 0.88}}}}},
        QVariantMap{{"kind", "verification"}, {"intent", "Verificar resultado"},
                    {"evidence", "final.jpg"}}};
    const QString id = AutomationArtifactStore::create(
        task, QVariantMap{{"kind", "screen"}, {"targetId", "0"}}, events, {});
    QCOMPARE(id, QStringLiteral("demo-automation"));
    QCOMPARE(AutomationArtifactStore::manifest(id).value("formatVersion").toInt(),
             AutomationArtifactStore::FormatVersion);
    const QVariantList timeline = AutomationArtifactStore::timeline(id);
    QCOMPARE(timeline.size(), 3);
    QVERIFY(timeline.first().toMap().value("text").toString().contains(QStringLiteral("[REDACTED]")));
    const QString redactedJson = AutomationArtifactStore::redact(
        QStringLiteral("{\"password\":\"secreto\",\"value\":1}"));
    QVERIFY(!redactedJson.contains(QStringLiteral("secreto")));
    QVERIFY(redactedJson.contains(QStringLiteral("[REDACTED]")));
    QCOMPARE(AutomationArtifactStore::recipe(id).value("finalReference").toString(),
             QStringLiteral("final.jpg"));
    QCOMPARE(AutomationArtifactStore::templates(id).size(), 1);
    QTemporaryDir replacements;
    QImage replacement(30, 18, QImage::Format_RGB32);
    replacement.fill(Qt::blue);
    const QString replacementPath = replacements.filePath(QStringLiteral("replacement.png"));
    QVERIFY(replacement.save(replacementPath));
    QVERIFY(AutomationArtifactStore::replaceTemplate(
        id, QStringLiteral("template-0001.png"), replacementPath));
    QVariantMap updated = AutomationArtifactStore::templates(id).first().toMap();
    QCOMPARE(updated.value("width").toInt(), 30);
    QCOMPARE(updated.value("height").toInt(), 18);
    QVERIFY(!updated.value("sha256").toString().isEmpty());
    const QVariantList updatedLocators = AutomationArtifactStore::timeline(id).at(1).toMap()
                                              .value("locators").toList();
    QCOMPARE(updatedLocators.first().toMap().value("width").toInt(), 30);
    QVERIFY(AutomationArtifactStore::addTemplateVariant(
        id, QStringLiteral("template-0001.png"), replacementPath));
    QCOMPARE(AutomationArtifactStore::templates(id).size(), 2);
    QVERIFY(AutomationArtifactStore::removeTemplate(id, QStringLiteral("template-0001.png")));
    QVERIFY(AutomationArtifactStore::templates(id).isEmpty());
    // Eliminar el primario limpia variantes y localizadores para no dejar rutas huérfanas.
    QVERIFY(AutomationArtifactStore::timeline(id).at(1).toMap()
                .value("locators").toList().isEmpty());
    QDir(AutomationArtifactStore::artifactDir(id)).removeRecursively();
}

void AutomationTests::artifactLearningsAppendAndPrompt()
{
    QVariantMap task{{"id", "learn-demo"}, {"name", "Demo"},
                     {"description", "Completar login"},
                     {"executionMode", "browserBackground"}};
    const QString id = AutomationArtifactStore::create(
        task, QVariantMap{{"kind", "screen"}, {"targetId", "0"}},
        QVariantList{QVariantMap{{"kind", "browser"}, {"intent", "Abrir login"}}}, {});
    QCOMPARE(id, QStringLiteral("learn-demo"));
    QVERIFY(AutomationArtifactStore::appendLearning(
        id,
        QStringLiteral("La interfaz movió Login a Acceder y se completó con el selector nuevo."),
        QStringLiteral("[tool] mcp__playwright__browser_click ok")));
    const QVariantList learnings = AutomationArtifactStore::recipe(id)
                                       .value(QStringLiteral("learnings")).toList();
    QCOMPARE(learnings.size(), 1);

    // Dedup: partiendo del learning previo (login), un resumen de éxito nuevo
    // distinto se guarda (→2); su repetición casi idéntica (sólo cambian números/
    // emoji/puntuación) NO apila otro (→sigue 2); una adaptación con texto
    // distinto SÍ (→3).
    QVERIFY(AutomationArtifactStore::appendLearning(
        id, QStringLiteral("¡Tarea completada! La calculadora muestra 2+2 = 4."),
        QStringLiteral("[tool] desktop_type ok")));
    QCOMPARE(AutomationArtifactStore::recipe(id)
                 .value(QStringLiteral("learnings")).toList().size(), 2);   // distinto del login → guarda
    QVERIFY(AutomationArtifactStore::appendLearning(
        id, QStringLiteral("Tarea completada :) la calculadora muestra 5+5 = 10"),
        QStringLiteral("[tool] desktop_type ok")));
    QCOMPARE(AutomationArtifactStore::recipe(id)
                 .value(QStringLiteral("learnings")).toList().size(), 2);   // firma igual → sin duplicar
    QVERIFY(AutomationArtifactStore::appendLearning(
        id, QStringLiteral("La UI movió el visor a otro control; leí el resultado por desktop_controls."),
        QStringLiteral("[tool] desktop_controls ok")));
    QCOMPARE(AutomationArtifactStore::recipe(id)
                 .value(QStringLiteral("learnings")).toList().size(), 3);   // texto distinto → sí guarda
    const QString prompt = AutomationRunner::augmentPrompt(
        QVariantMap{{"executionMode", "browserBackground"}},
        AutomationArtifactStore::manifest(id),
        AutomationArtifactStore::recipe(id));
    QVERIFY(prompt.contains(QStringLiteral("Aprendizajes auto-actualizados")));
    QVERIFY(prompt.contains(QStringLiteral("desktop_controls")));
    QDir(AutomationArtifactStore::artifactDir(id)).removeRecursively();
}

void AutomationTests::desktopComputerUseContractsAndReceipts()
{
    using namespace DesktopComputerUse;
    const QVariantMap target{{QStringLiteral("id"), QStringLiteral("w1")},
                             {QStringLiteral("label"), QStringLiteral("Editor")},
                             {QStringLiteral("pid"), 42},
                             {QStringLiteral("width"), 800},
                             {QStringLiteral("height"), 600}};
    const QVariantList controls{QVariantMap{{QStringLiteral("controlId"), QStringLiteral("c1")},
                                             {QStringLiteral("name"), QStringLiteral("Guardar")},
                                             {QStringLiteral("role"), QStringLiteral("button")}}};
    const QString first = snapshotId(QStringLiteral("window"), QStringLiteral("w1"),
                                     target, {}, controls);
    const QString second = snapshotId(QStringLiteral("window"), QStringLiteral("w1"),
                                      target, {}, controls);
    QCOMPARE(first, second);
    QVERIFY(!first.isEmpty());
    QString error;
    QVERIFY(snapshotMatches(first, second, &error));
    QVERIFY(!snapshotMatches(first, QStringLiteral("stale"), &error));
    QVERIFY(error.contains(QStringLiteral("obsoleto")));
    const QVariantList filteredControls{controls.first()};
    const QVariantList fullControls{controls.first(),
        QVariantMap{{QStringLiteral("controlId"), QStringLiteral("c2")},
                    {QStringLiteral("name"), QStringLiteral("Guardar como")},
                    {QStringLiteral("role"), QStringLiteral("button")}}};
    const QVariantMap unrelatedWindow{{QStringLiteral("id"), QStringLiteral("w2")},
                                      {QStringLiteral("label"), QStringLiteral("Browser")},
                                      {QStringLiteral("pid"), 99}};
    const QVariantList desktopWindows{unrelatedWindow, target};
    const QVariantList reorderedDesktopWindows{target, unrelatedWindow};
    QCOMPARE(snapshotIdentityWindows(QStringLiteral("window"), target, desktopWindows),
             QVariantList{target});
    QCOMPARE(snapshotIdentityWindows(QStringLiteral("window"), target,
                                     reorderedDesktopWindows), QVariantList{target});
    QCOMPARE(snapshotIdentityWindows(QStringLiteral("screen"), target, desktopWindows),
             desktopWindows);
    QCOMPARE(snapshotIdentityControls(filteredControls, fullControls), fullControls);
    QCOMPARE(snapshotIdentityControls(filteredControls, {}), filteredControls);

    // agent-desktop (Linux): el prefijo de captura del controlId cambia en cada
    // lectura; la misma ventana tiene que dar la misma huella.
    const auto adControls = [](const QString &capture, const QString &name, const QString &value) {
        return QVariantList{
            QVariantMap{{QStringLiteral("controlId"), QStringLiteral("ad:@%1:e1").arg(capture)},
                        {QStringLiteral("name"), QStringLiteral("Guardar")}},
            QVariantMap{{QStringLiteral("controlId"), QStringLiteral("ad:@%1:e2").arg(capture)},
                        {QStringLiteral("name"), name}, {QStringLiteral("value"), value}}};
    };
    const auto adId = [&](const QVariantList &controls) {
        return snapshotId(QStringLiteral("window"), QStringLiteral("w1"), target, {target},
                          snapshotIdentityControls(controls, {}));
    };
    const QString adBase = adId(adControls(QStringLiteral("s3sf8m0"), QStringLiteral("Nombre"), {}));
    QCOMPARE(adId(adControls(QStringLiteral("s201gqs"), QStringLiteral("Nombre"), {})), adBase);
    // Un cambio real de la ventana sigue invalidando el snapshot.
    QVERIFY(adId(adControls(QStringLiteral("s201gqs"), QStringLiteral("Importe"), {})) != adBase);
    QVERIFY(adId(adControls(QStringLiteral("s201gqs"), QStringLiteral("Nombre"), QStringLiteral("Ana"))) != adBase);

    // Antes de apretar por coordenadas: ¿sigue ahí lo que el agente leyó?
    const QRect win(100, 200, 400, 400);
    const auto control = [](const QString &name, int x, int y, bool button) {
        return QVariant(QVariantMap{
            {QStringLiteral("name"), name}, {QStringLiteral("role"), button ? QStringLiteral("button")
                                                                            : QStringLiteral("text")},
            {QStringLiteral("x"), x}, {QStringLiteral("y"), y}, {QStringLiteral("width"), 80},
            {QStringLiteral("height"), 30}, {QStringLiteral("invokable"), button}});
    };
    const auto rows = [&](const QStringList &codes, int dx, int dy) {
        QVariantList out;
        for (int i = 0; i < codes.size(); ++i)
            out << control(codes.at(i), 100 + dx, 200 + dy + 40 * i, false)
                << control(QStringLiteral("Aprobar"), 300 + dx, 200 + dy + 40 * i, true);
        return out;
    };
    const QVariantList seen = rows({QStringLiteral("A-1"), QStringLiteral("A-2")}, 0, 0);
    const double bx = 240 / 400.0, by = 55 / 400.0;                       // Aprobar de A-2
    QVERIFY(controlUnderPointUnchanged(seen, win, seen, win, bx, by));
    QVERIFY(!controlUnderPointUnchanged(seen, win, rows({QStringLiteral("A-1"), QStringLiteral("A-2")}, 0, 28),
                                        win, bx, by));                     // se corrió
    QVERIFY(!controlUnderPointUnchanged(seen, win, rows({QStringLiteral("A-0"), QStringLiteral("A-1"),
                                                         QStringLiteral("A-2")}, 0, 0), win, bx, by));
    QVERIFY(controlUnderPointUnchanged(seen, win, rows({QStringLiteral("A-1"), QStringLiteral("A-2")}, 50, 60),
                                       win.translated(50, 60), bx, by));   // se movió la ventana entera
    QVERIFY(controlUnderPointUnchanged(seen, win, {}, win, 0.05, 0.95));   // ahí no había nada conocido

    // Dos "Aprobar" iguales: se aprieta el de la fila que se leyó, o ninguno.
    QVariantList withIds = seen;
    QVariantMap secondRow = withIds.at(3).toMap();
    secondRow[QStringLiteral("controlId")] = QStringLiteral("ad:@s1:e2");
    withIds[3] = secondRow;
    QCOMPARE(AgentDesktopCli::rectForAmbiguous(QStringLiteral("ad:@s1:e2"), withIds, seen, win),
             QRect(300, 240, 80, 30));
    QVERIFY(!AgentDesktopCli::rectForAmbiguous(QStringLiteral("ad:@s1:e2"), withIds,
        rows({QStringLiteral("A-0"), QStringLiteral("A-1"), QStringLiteral("A-2")}, 0, 0), win).isValid());
    QVERIFY(!AgentDesktopCli::rectForAmbiguous(QStringLiteral("ad:@s9:e2"), withIds, seen, win).isValid());

    const ActionReceipt receipt = makeReceipt(
        QStringLiteral("desktop_control_action"),
        QJsonObject{{QStringLiteral("action"), QStringLiteral("set_value")},
                    {QStringLiteral("value"), QStringLiteral("password=secret")}},
        true, QStringLiteral("password=secret"), QStringLiteral("session"),
        QStringLiteral("corr"), QStringLiteral("uia-pattern"), first, target);
    const QVariantMap serialized = receipt.toVariantMap();
    QCOMPARE(serialized.value(QStringLiteral("status")).toString(), QStringLiteral("settled"));
    QVERIFY(serialized.value(QStringLiteral("receiptId")).toString().size() > 10);
    QVERIFY(!serialized.value(QStringLiteral("payloadHash")).toString().isEmpty());
    QVERIFY(serialized.value(QStringLiteral("detail")).toString().contains(QStringLiteral("[REDACTED]")));
}

void AutomationTests::desktopProcessGuardIsExclusive()
{
    DesktopComputerUse::ProcessSessionGuard first;
    DesktopComputerUse::ProcessSessionGuard second;
    QString error;
    QVERIFY(first.acquire(&error));
    QVERIFY(first.isHeld());
    QVERIFY(!second.acquire(&error));
    QVERIFY(error.contains(QStringLiteral("otra instancia")));
    first.release();
    QVERIFY(!first.isHeld());
    QVERIFY(second.acquire(&error));
    QVERIFY(second.isHeld());
}

void AutomationTests::desktopActionClassificationIsGeneric()
{
    using namespace DesktopComputerUse;
    QVERIFY(isDesktopTool(QStringLiteral("desktop_snapshot")));
    QVERIFY(isDesktopReadTool(QStringLiteral("desktop_observe")));
    QVERIFY(!isDesktopActionTool(QStringLiteral("desktop_observe")));
    QVERIFY(isDesktopActionTool(QStringLiteral("desktop_control_action")));
    QVERIFY(isDesktopMutationTool(QStringLiteral("desktop_control_action"),
                                  {{QStringLiteral("action"), QStringLiteral("invoke")}}));
    QVERIFY(!isDesktopMutationTool(QStringLiteral("desktop_control_action"),
                                   {{QStringLiteral("action"), QStringLiteral("read")}}));
    QVERIFY(isDesktopMutationTool(QStringLiteral("desktop_clipboard"),
                                  {{QStringLiteral("op"), QStringLiteral("set")}}));
    QVERIFY(!isDesktopMutationTool(QStringLiteral("desktop_focus")));
    QVERIFY(isSensitiveTarget(QVariantMap{{QStringLiteral("password"), true}}));
    QVERIFY(isSensitiveTarget(QVariantMap{{QStringLiteral("role"), QStringLiteral("edit")},
                                         {QStringLiteral("name"), QStringLiteral("Token")}}));
    QVERIFY(isDestructiveLabel(QStringLiteral("Eliminar elemento")));
    QVERIFY(!isDestructiveLabel(QStringLiteral("Guardar cambios")));
}

void AutomationTests::desktopRecoveryPolicyBuildsContracts()
{
    const QStringList order = DesktopRecoveryPolicy::strategies(QStringLiteral("template"));
    QCOMPARE(order.first(), QStringLiteral("template"));
    QCOMPARE(order.size(), 4);
    QVERIFY(DesktopRecoveryPolicy::shouldReobserve(QStringLiteral("snapshot obsoleto")));
    QVERIFY(DesktopRecoveryPolicy::shouldReobserve(QStringLiteral("resultado ambiguo")));
    QVERIFY(!DesktopRecoveryPolicy::shouldReobserve(QStringLiteral("timeout de espera")));
    const QVariantMap contract = DesktopRecoveryPolicy::contractForStep(
        QVariantMap{{QStringLiteral("kind"), QStringLiteral("click")},
                    {QStringLiteral("intent"), QStringLiteral("Activar opción")}});
    QVERIFY(contract.contains(QStringLiteral("precondition")));
    QVERIFY(contract.contains(QStringLiteral("postcondition")));
    const QVariantMap repair = contract.value(QStringLiteral("repair")).toMap();
    QCOMPARE(repair.value(QStringLiteral("maxAttempts")).toInt(), 2);
    QCOMPARE(repair.value(QStringLiteral("strategies")).toList().size(), 4);
}

void AutomationTests::networkDiscoveriesPersistDedupAndReachPrompt()
{
    const QVariantMap task{{"id", "network-discovery-test"},
                           {"name", "Descubrir contrato"},
                           {"description", "Crear un elemento"},
                           {"executionMode", "browserBackground"},
                           {"discoverNetwork", true}};
    const QString id = AutomationArtifactStore::create(
        task, QVariantMap{{"kind", "browser"}}, QVariantList{}, QStringList{});
    QVERIFY(!id.isEmpty());
    const QVariantMap evidence{
        {"kind", "browser_network_evidence"},
        {"endpoints", QVariantList{
             QVariantMap{{"method", "POST"},
                         {"origin", "https://api.example.com"},
                         {"pathTemplate", "/v1/items/{id}"},
                         {"count", 2},
                         {"statuses", QVariantList{201, 202}}}}},
        {"privacy", QVariantMap{{"queryValuesRetained", false},
                                {"headersRetained", false},
                                {"bodiesRetained", false}}}};
    QVERIFY(AutomationArtifactStore::appendNetworkDiscovery(
        id, evidence, QStringLiteral("Click en Crear token=SECRETO")));
    QVERIFY(AutomationArtifactStore::appendNetworkDiscovery(
        id, evidence, QStringLiteral("Click repetido")));
    const QVariantList discoveries = AutomationArtifactStore::networkDiscoveries(id);
    QCOMPARE(discoveries.size(), 1);
    QVERIFY(!discoveries.first().toMap().value("action").toString().contains("SECRETO"));
    QCOMPARE(discoveries.first().toMap().value("reviewStatus").toString(),
             QStringLiteral("pending"));
    const QString signature = discoveries.first().toMap().value("signature").toString();
    QVERIFY(AutomationArtifactStore::setNetworkDiscoveryReview(
        id, signature, QStringLiteral("approved")));
    QCOMPARE(AutomationArtifactStore::networkDiscoveries(id).first().toMap()
                 .value("reviewStatus").toString(), QStringLiteral("approved"));
    QVERIFY(!AutomationArtifactStore::setNetworkDiscoveryReview(
        id, signature, QStringLiteral("unsafe-status")));

    const QString prompt = AutomationRunner::augmentPrompt(
        task, AutomationArtifactStore::manifest(id), AutomationArtifactStore::recipe(id));
    QVERIFY(prompt.contains(QStringLiteral("browser_network_discover")));
    QVERIFY(prompt.contains(QStringLiteral("POST https://api.example.com/v1/items/{id}")));
    QVERIFY(prompt.contains(QStringLiteral("no autorización")));
    QVERIFY(AutomationArtifactStore::clearNetworkDiscoveries(id));
    QVERIFY(AutomationArtifactStore::networkDiscoveries(id).isEmpty());
    QDir(AutomationArtifactStore::artifactDir(id)).removeRecursively();
}

void AutomationTests::promptDedupsRepeatedLearnings()
{
    // Artefacto viejo con 3 learnings de éxito casi idénticos (misma firma
    // normalizada, sólo cambian números/emoji). augmentPrompt debe colapsarlos a
    // UN bullet (el más reciente), no reinyectar el mismo texto 3 veces.
    QVariantMap recipe;
    recipe[QStringLiteral("steps")] = QVariantList{};
    recipe[QStringLiteral("learnings")] = QVariantList{
        QVariantMap{{QStringLiteral("summary"), QStringLiteral("Tarea completada: 2+2 = 4.")}},
        QVariantMap{{QStringLiteral("summary"), QStringLiteral("Tarea completada :) 3+3 = 6")}},
        QVariantMap{{QStringLiteral("summary"), QStringLiteral("Tarea completada! 9+9 = 18")}}};
    const QString prompt = AutomationRunner::augmentPrompt(
        QVariantMap{{"executionMode", "desktop"}}, QVariantMap{{"id", "x"}}, recipe);
    QCOMPARE(prompt.count(QStringLiteral("Aprendizajes auto-actualizados")), 1);
    QCOMPARE(prompt.count(QStringLiteral("- Tarea completada")), 1);   // un solo bullet
    QVERIFY(prompt.contains(QStringLiteral("9+9 = 18")));              // el más reciente
}

void AutomationTests::desktopPromptKeepsVerboseRecipesCompact()
{
    QVariantList steps;
    for (int i = 0; i < 24; ++i) {
        steps << QVariantMap{
            {QStringLiteral("kind"), QStringLiteral("type")},
            {QStringLiteral("intent"), QStringLiteral("Paso verbose %1: escribir texto largo para simular una receta enseñada con mucha evidencia y notas repetidas que no deben inflar el prompt.").arg(i)},
            {QStringLiteral("evidence"), QStringLiteral("%1.jpg").arg(i, 4, 10, QLatin1Char('0'))}};
    }
    const QString longSummary = QStringLiteral(
        "Task ejecutada correctamente. Resultado: la calculadora muestra Se muestra 4. "
        "Resumen largo con pasos, tool calls, ids de ventana y explicación repetida para simular "
        "aprendizajes acumulados en recipe.json que antes empujaban perfiles 8k fuera de contexto. ");
    QVariantList learnings;
    for (int i = 0; i < 8; ++i)
        learnings << QVariantMap{{QStringLiteral("summary"), longSummary.repeated(8)}};

    const QString prompt = AutomationRunner::augmentPrompt(
        QVariantMap{{"executionMode", "desktop"}},
        QVariantMap{{"id", "sumar-2-2"}},
        QVariantMap{{"steps", steps}, {"learnings", learnings}});

    QVERIFY(prompt.contains(QStringLiteral("CAMINO RÁPIDO")));
    QVERIFY(prompt.contains(QStringLiteral("Aprendizajes auto-actualizados")));
    QVERIFY(!prompt.contains(QStringLiteral("captura: evidence/")));
    // Margen para la instrucción global de edición segura en tablas/grillas.
    QVERIFY2(prompt.size() < 7400, qPrintable(QStringLiteral("prompt chars=%1").arg(prompt.size())));
}

void AutomationTests::keyBufferAccumulatesTextIntoTypeStep()
{
    TeachKeyBuffer kb;
    for (QChar c : QStringLiteral("2 + 2")) kb.feedChar(c);
    QVERIFY(kb.hasPending());
    const QVariantList steps = kb.flush();
    QCOMPARE(steps.size(), 1);
    const QVariantMap step = steps.first().toMap();
    QCOMPARE(step.value("kind").toString(), QStringLiteral("type"));
    QCOMPARE(step.value("text").toString(), QStringLiteral("2 + 2"));
    QVERIFY(step.value("intent").toString().contains(QStringLiteral("2 + 2")));
    // El buffer queda vacío tras el flush → no re-emite.
    QVERIFY(!kb.hasPending());
    QVERIFY(kb.flush().isEmpty());
}

void AutomationTests::keyBufferFlushesTextBeforeNamedKey()
{
    TeachKeyBuffer kb;
    for (QChar c : QStringLiteral("hola")) kb.feedChar(c);
    const QVariantList steps = kb.feedKey(QStringLiteral("ENTER"));
    // Orden real: primero el texto tipeado, después la tecla.
    QCOMPARE(steps.size(), 2);
    QCOMPARE(steps.at(0).toMap().value("kind").toString(), QStringLiteral("type"));
    QCOMPARE(steps.at(0).toMap().value("text").toString(), QStringLiteral("hola"));
    QCOMPARE(steps.at(1).toMap().value("kind").toString(), QStringLiteral("key"));
    QCOMPARE(steps.at(1).toMap().value("key").toString(), QStringLiteral("ENTER"));
    // Sin texto pendiente, feedKey emite sólo el paso de tecla.
    const QVariantList only = kb.feedKey(QStringLiteral("TAB"));
    QCOMPARE(only.size(), 1);
    QCOMPARE(only.first().toMap().value("key").toString(), QStringLiteral("TAB"));
}

void AutomationTests::keyBufferEmitsShortcutWithModifiers()
{
    TeachKeyBuffer kb;
    const QVariantList steps = kb.feedKey(QStringLiteral("R"),
                                          QStringList{QStringLiteral("WIN")});
    QCOMPARE(steps.size(), 1);
    const QVariantMap step = steps.first().toMap();
    QCOMPARE(step.value("kind").toString(), QStringLiteral("key"));
    QCOMPARE(step.value("key").toString(), QStringLiteral("R"));
    QCOMPARE(step.value("modifiers").toStringList(), QStringList{QStringLiteral("WIN")});
    QCOMPARE(step.value("intent").toString(), QStringLiteral("Tecla WIN+R"));
}

void AutomationTests::winTapDistinguishesLoneTapFromShortcut()
{
    WinTapTracker t;
    // Tap solo: down → up sin combo → es tap (abre menú Inicio).
    t.down();
    QVERIFY(t.up());
    // up sin down previo → no es tap.
    QVERIFY(!t.up());
    // Win+R: down → markCombo (al pulsar R) → up NO es tap solo.
    t.down();
    t.markCombo();
    QVERIFY(!t.up());
    // Tras un combo, el estado se reinicia: un nuevo tap solo vuelve a contar.
    t.down();
    QVERIFY(t.up());
    // markCombo sin down no arma nada → el próximo down/up es tap limpio.
    t.markCombo();
    t.down();
    QVERIFY(t.up());
}

namespace {
QVariantMap winRow(const QString &id, const QString &title, const QString &cls = QStringLiteral("Window"),
                   int w = 800, int h = 600)
{
    return QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("label"), title},
                       {QStringLiteral("className"), cls}, {QStringLiteral("pid"), 1},
                       {QStringLiteral("width"), w}, {QStringLiteral("height"), h}};
}
} // namespace

void AutomationTests::launchedWindowIsTheNewOne()
{
    using DesktopComputerUse::pickLaunchedWindow;
    const QVariantList before{winRow(QStringLiteral("a1"), QStringLiteral("LlamaCode")),
                              winRow(QStringLiteral("b2"), QStringLiteral("Claude"))};

    // Sin cambios: nada que reportar todavia.
    QVERIFY(pickLaunchedWindow(before, before, QStringLiteral("calc")).isEmpty());

    // La ventana nueva es la de la app; el titulo se reconoce por el alias.
    QVariantList after = before;
    after << winRow(QStringLiteral("c3"), QStringLiteral("Calculadora"), QStringLiteral("ApplicationFrameWindow"), 320, 500);
    QVariantMap w = pickLaunchedWindow(before, after, QStringLiteral("calculator"));
    QCOMPARE(w.value(QStringLiteral("id")).toString(), QStringLiteral("c3"));
    QVERIFY(w.value(QStringLiteral("titleMatch")).toBool());
    QVERIFY(!w.value(QStringLiteral("dialog")).toBool());

    // Con otra ventana nueva mas grande (ej. un aviso), gana la que se parece a la app.
    after << winRow(QStringLiteral("d4"), QStringLiteral("Notificacion"), QStringLiteral("Window"), 1900, 1000);
    QCOMPARE(pickLaunchedWindow(before, after, QStringLiteral("calc")).value(QStringLiteral("id")).toString(),
             QStringLiteral("c3"));

    // El caso real: Windows abre su dialogo de error titulado como el pedido.
    // NO es la app (el agente tecleaba ahi).
    QVariantList err = before;
    err << winRow(QStringLiteral("e5"), QStringLiteral("calculator"), QStringLiteral("#32770"), 572, 140);
    w = pickLaunchedWindow(before, err, QStringLiteral("calculator"));
    QCOMPARE(w.value(QStringLiteral("id")).toString(), QStringLiteral("e5"));
    QVERIFY(w.value(QStringLiteral("dialog")).toBool());

    // App de instancia unica ya abierta: no aparece otra, se reusa la existente.
    const QVariantList open{winRow(QStringLiteral("a1"), QStringLiteral("LlamaCode")),
                            winRow(QStringLiteral("n6"), QStringLiteral("Sin titulo - Bloc de notas"))};
    w = pickLaunchedWindow(open, open, QStringLiteral("notepad"));
    QCOMPARE(w.value(QStringLiteral("id")).toString(), QStringLiteral("n6"));
    QVERIFY(w.value(QStringLiteral("existing")).toBool());

    // Texto para el modelo: id directo, sin pedir desktop_windows.
    bool ok = false;
    const QString text = DesktopComputerUse::formatLaunchResult(
        QStringLiteral("calc"), pickLaunchedWindow(before, after, QStringLiteral("calc")), false, &ok);
    QVERIFY(ok);
    QVERIFY2(text.contains(QStringLiteral("id=c3")), qPrintable(text));
    QVERIFY(text.contains(QStringLiteral("target_id=\"c3\"")));
    QVERIFY(text.contains(QStringLiteral("NO hace falta desktop_windows")));
    QVERIFY(text.contains(QStringLiteral("sin agregar comillas al valor")));
    QVERIFY(text.contains(QStringLiteral("HWND fue reemplazado")));
    QVERIFY(text.contains(QStringLiteral("desktop_focus antes de cualquier desktop_key/desktop_type")));

    const QVariantList alreadyOpen{winRow(QStringLiteral("a1"), QStringLiteral("LlamaCode")),
                                   winRow(QStringLiteral("n6"),
                                          QStringLiteral("CU20: Bloc de notas"))};
    const QVariantMap reusedNotepad = pickLaunchedWindow(
        alreadyOpen, alreadyOpen, QStringLiteral("notepad"));
    const QString reusedText = DesktopComputerUse::formatLaunchResult(
        QStringLiteral("notepad"), reusedNotepad, false, &ok);
    QVERIFY(ok);
    QVERIFY(reusedText.contains(QStringLiteral("La ventana ya existía")));
    QVERIFY(reusedText.contains(QStringLiteral("desktop_read_text target_id=\"n6\"")));
    QVERIFY(reusedText.contains(QStringLiteral("desktop_focus target_id=\"n6\"")));
    QVERIFY(!reusedText.contains(QStringLiteral("Ya está en primer plano")));

    const QString bg = DesktopComputerUse::formatLaunchResult(
        QStringLiteral("calc"), pickLaunchedWindow(before, after, QStringLiteral("calc")), true, &ok);
    QVERIFY(bg.contains(QStringLiteral("desktop_control_action")));
    QVERIFY(!bg.contains(QStringLiteral("desktop_type")));
    // Calculadora: sin '=' no hay resultado (el agente informaba "9" con "3 × 3" en pantalla).
    QVERIFY(text.contains(QStringLiteral("\"3*3=\"")));
    QVERIFY(bg.contains(QStringLiteral("Es igual a")));
    const QString dlg = DesktopComputerUse::formatLaunchResult(
        QStringLiteral("calculator"), pickLaunchedWindow(before, err, QStringLiteral("calculator")), false, &ok);
    QVERIFY(!ok);
    QVERIFY(dlg.contains(QStringLiteral("NO escribas")));
    const QString none = DesktopComputerUse::formatLaunchResult(QStringLiteral("calc"), {}, false, &ok);
    QVERIFY(!ok);
    QVERIFY(none.contains(QStringLiteral("no aparecio")) || none.contains(QStringLiteral("no apareció")));
    QVERIFY(none.contains(QStringLiteral("No escribas en otra app")));
}

void AutomationTests::targetIdTextPreservesNumericWindowIds()
{
    QCOMPARE(DesktopComputerUse::targetIdText(QJsonValue(QStringLiteral("271114"))),
             QStringLiteral("271114"));
    QCOMPARE(DesktopComputerUse::targetIdText(QJsonValue(271114.0)),
             QStringLiteral("271114"));
    QVERIFY(DesktopComputerUse::targetIdText(QJsonValue(271114.5)).isEmpty());
    QVERIFY(DesktopComputerUse::targetIdText(QJsonValue(-1.0)).isEmpty());
    QVERIFY(DesktopComputerUse::targetIdText(QJsonValue(true)).isEmpty());
}

void AutomationTests::controlIdTextPreservesNumericOpaqueIds()
{
    QCOMPARE(DesktopComputerUse::controlIdText(QJsonValue(QStringLiteral("42.72462"))),
             QStringLiteral("42.72462"));
    QCOMPARE(DesktopComputerUse::controlIdText(QJsonValue(42.72462)),
             QStringLiteral("42.72462"));
    QCOMPARE(DesktopComputerUse::controlIdText(QJsonValue(42.0)), QStringLiteral("42"));
    QVERIFY(DesktopComputerUse::controlIdText(QJsonValue(-1.0)).isEmpty());
    QVERIFY(DesktopComputerUse::controlIdText(QJsonValue(true)).isEmpty());
    QVERIFY(DesktopComputerUse::controlIdText(QJsonValue(QJsonValue::Null)).isEmpty());
}

void AutomationTests::windowRebindSelectsLargestWindowFromSameProcess()
{
    QVariantMap stale = winRow(QStringLiteral("old"), QStringLiteral("Abriendo - Excel"),
                               QStringLiteral("Window"), 300, 200);
    stale[QStringLiteral("pid")] = qulonglong(42);
    QVariantMap splash = winRow(QStringLiteral("splash"), QStringLiteral("Excel"),
                                QStringLiteral("Window"), 400, 240);
    splash[QStringLiteral("pid")] = qulonglong(42);
    QVariantMap main = winRow(QStringLiteral("main"), QStringLiteral("Libro1 - Excel"),
                              QStringLiteral("XLMAIN"), 1600, 900);
    main[QStringLiteral("pid")] = qulonglong(42);
    QVariantMap unrelated = winRow(QStringLiteral("other"), QStringLiteral("Otra app"),
                                   QStringLiteral("Window"), 2560, 1440);
    unrelated[QStringLiteral("pid")] = qulonglong(99);
    const QVariantMap rebound = DesktopComputerUse::largestWindowForProcess(
        QVariantList{splash, main, unrelated}, 42, QStringLiteral("old"));
    QCOMPARE(rebound.value(QStringLiteral("id")).toString(), QStringLiteral("main"));
    QCOMPARE(DesktopComputerUse::resolveSelectedWindow(
                 QVariantList{splash, main, unrelated}, QStringLiteral("splash"), 42)
                 .value(QStringLiteral("id")).toString(), QStringLiteral("splash"));
    QCOMPARE(DesktopComputerUse::resolveSelectedWindow(
                 QVariantList{splash, main, unrelated}, QStringLiteral("old"), 42)
                 .value(QStringLiteral("id")).toString(), QStringLiteral("main"));
    QVariantMap reusedId = unrelated;
    reusedId[QStringLiteral("id")] = QStringLiteral("old");
    QCOMPARE(DesktopComputerUse::resolveSelectedWindow(
                 QVariantList{reusedId, main}, QStringLiteral("old"), 42)
                 .value(QStringLiteral("id")).toString(), QStringLiteral("main"));
    QVERIFY(DesktopComputerUse::largestWindowForProcess(
                QVariantList{unrelated}, 42).isEmpty());
    QVERIFY(DesktopComputerUse::resolveSelectedWindow(
                QVariantList{unrelated}, QStringLiteral("old"), 42).isEmpty());
    QCOMPARE(DesktopComputerUse::selectedWindowProcessId(
                 QVariantList{unrelated}, QStringLiteral("old"), qulonglong(42)), qulonglong(42));
    QCOMPARE(DesktopComputerUse::selectedWindowProcessId(
                 QVariantList{unrelated, main}, QStringLiteral("main")), qulonglong(42));
    QCOMPARE(DesktopComputerUse::selectedWindowProcessId(
                 QVariantList{unrelated}, QStringLiteral("missing")), qulonglong(0));
}

void AutomationTests::keyChordNormalizesReversedModifier()
{
    QString key = QStringLiteral("CTRL");
    QStringList modifiers{QStringLiteral("s")};
    QVERIFY(DesktopComputerUse::normalizeKeyChord(&key, &modifiers));
    QCOMPARE(key, QStringLiteral("S"));
    QCOMPARE(modifiers, QStringList{QStringLiteral("CTRL")});

    key = QStringLiteral("ALT");
    modifiers = {QStringLiteral("CTRL"), QStringLiteral("F4")};
    QVERIFY(DesktopComputerUse::normalizeKeyChord(&key, &modifiers));
    QCOMPARE(key, QStringLiteral("F4"));
    QCOMPARE(modifiers, (QStringList{QStringLiteral("CTRL"), QStringLiteral("ALT")}));

    key = QStringLiteral("L");
    modifiers = {QStringLiteral("CTRL")};
    QVERIFY(!DesktopComputerUse::normalizeKeyChord(&key, &modifiers));
    QCOMPARE(key, QStringLiteral("L"));
    QCOMPARE(modifiers, QStringList{QStringLiteral("CTRL")});

    key = QStringLiteral("CTRL");
    modifiers = {QStringLiteral("S"), QStringLiteral("A")};
    QVERIFY(!DesktopComputerUse::normalizeKeyChord(&key, &modifiers));
}

void AutomationTests::keyNameNormalizesLineBreakAsEnter()
{
    for (const QString &lineBreak : {QStringLiteral("\n"), QStringLiteral("\r"),
                                     QStringLiteral("\r\n")}) {
        QString key = lineBreak;
        QVERIFY(DesktopComputerUse::normalizeKeyName(&key));
        QCOMPARE(key, QStringLiteral("ENTER"));
    }

    for (const QString &ordinaryKey : {QStringLiteral("Enter"), QStringLiteral(" "),
                                       QStringLiteral("\nsearch")}) {
        QString key = ordinaryKey;
        QVERIFY(!DesktopComputerUse::normalizeKeyName(&key));
        QCOMPARE(key, ordinaryKey);
    }
    QVERIFY(!DesktopComputerUse::normalizeKeyName(nullptr));
}

void AutomationTests::existingTextGuardOnlyBlocksTextEntryControls()
{
    QVERIFY(DesktopComputerUse::shouldBlockTypingIntoExistingText(true, true));
    QVERIFY(!DesktopComputerUse::shouldBlockTypingIntoExistingText(true, false));
    QVERIFY(!DesktopComputerUse::shouldBlockTypingIntoExistingText(false, true));
}

void AutomationTests::controlListLimitIsBounded()
{
    QCOMPARE(DesktopComputerUse::clampControlLimit(0), 32);
    QCOMPARE(DesktopComputerUse::clampControlLimit(-1), 32);
    QCOMPARE(DesktopComputerUse::clampControlLimit(12), 12);
    QCOMPARE(DesktopComputerUse::clampControlLimit(400), 80);
    QCOMPARE(DesktopComputerUse::clampControlLimit(0, 16), 16);
}

void AutomationTests::linuxLaunchMapsWindowsAliases()
{
    using DesktopComputerUse::linuxLaunchCandidates;
    using DesktopComputerUse::linuxLaunchProgram;
    // "Abrí la calculadora" en Ubuntu: launchAlias da "calc" y el backend Linux
    // fallaba con "No se encontró el programa: calc".
    const auto installed = [](const QStringList &names) {
        return [names](const QString &p) { return names.contains(p); };
    };
    QCOMPARE(linuxLaunchProgram(QStringLiteral("calc"), installed({QStringLiteral("gnome-calculator")})),
             QStringLiteral("gnome-calculator"));
    // El primero instalado, en orden de preferencia (MATE sin GNOME).
    QCOMPARE(linuxLaunchProgram(QStringLiteral("calculadora"),
                                installed({QStringLiteral("galculator"), QStringLiteral("mate-calc")})),
             QStringLiteral("mate-calc"));
    QCOMPARE(linuxLaunchProgram(QStringLiteral("calc.exe"), installed({QStringLiteral("kcalc")})),
             QStringLiteral("kcalc"));
    // `calc` de apcalc es de consola: aunque esté en el PATH no es candidato.
    QVERIFY(!linuxLaunchCandidates(QStringLiteral("calc")).contains(QStringLiteral("calc")));
    QCOMPARE(linuxLaunchProgram(QStringLiteral("notepad"),
                                installed({QStringLiteral("pluma"), QStringLiteral("xed")})),
             QStringLiteral("pluma"));
    QCOMPARE(linuxLaunchProgram(QStringLiteral("explorador de archivos"), installed({QStringLiteral("caja")})),
             QStringLiteral("caja"));
    QCOMPARE(linuxLaunchProgram(QStringLiteral("explorer"), installed({QStringLiteral("xdg-open")})),
             QStringLiteral("xdg-open"));
    QCOMPARE(linuxLaunchProgram(QStringLiteral("ms-settings:"),
                                installed({QStringLiteral("mate-control-center")})),
             QStringLiteral("mate-control-center"));
    QCOMPARE(linuxLaunchProgram(QStringLiteral("terminal"),
                                installed({QStringLiteral("x-terminal-emulator"), QStringLiteral("xterm")})),
             QStringLiteral("x-terminal-emulator"));
    QCOMPARE(linuxLaunchProgram(QStringLiteral("cmd"), installed({QStringLiteral("konsole")})),
             QStringLiteral("konsole"));
    QCOMPARE(linuxLaunchProgram(QStringLiteral("task manager"),
                                installed({QStringLiteral("mate-system-monitor")})),
             QStringLiteral("mate-system-monitor"));
    // Sin equivalente instalado o sin alias: el nombre tal cual (el error lo da el backend).
    QCOMPARE(linuxLaunchProgram(QStringLiteral("calc"), installed({})), QStringLiteral("calc"));
    QCOMPARE(linuxLaunchProgram(QStringLiteral(" firefox "), installed({QStringLiteral("firefox")})),
             QStringLiteral("firefox"));
    QVERIFY(linuxLaunchCandidates(QStringLiteral("firefox")).isEmpty());
    QVERIFY(linuxLaunchCandidates(QStringLiteral("/usr/bin/calc")).isEmpty());

    // La ventana de la app Linux se sigue reconociendo como la lanzada.
    const QVariantList before{winRow(QStringLiteral("a1"), QStringLiteral("LlamaCode"))};
    QVariantList after = before;
    after << winRow(QStringLiteral("p2"), QStringLiteral("Sin título 1 - Pluma"), QStringLiteral("pluma,Pluma"), 300, 200)
          << winRow(QStringLiteral("big"), QStringLiteral("Aviso"), QStringLiteral("x"), 1900, 1000);
    QVariantMap w = DesktopComputerUse::pickLaunchedWindow(before, after, QStringLiteral("notepad"));
    QCOMPARE(w.value(QStringLiteral("id")).toString(), QStringLiteral("p2"));
    QVERIFY(w.value(QStringLiteral("titleMatch")).toBool());
    after = before;
    after << winRow(QStringLiteral("m3"), QStringLiteral("Centro de control"), QStringLiteral("x"), 300, 200)
          << winRow(QStringLiteral("big"), QStringLiteral("Aviso"), QStringLiteral("x"), 1900, 1000);
    QCOMPARE(DesktopComputerUse::pickLaunchedWindow(before, after, QStringLiteral("configuracion"))
                 .value(QStringLiteral("id")).toString(), QStringLiteral("m3"));

    // La pista de '=' de la Calculadora también vale si el modelo pidió el
    // programa Linux por su nombre.
    const QVariantMap calcWindow = winRow(QStringLiteral("c4"), QStringLiteral("Calculadora"));
    bool ok = false;
    for (const QString &app : {QStringLiteral("calculadora"), QStringLiteral("gnome-calculator"),
                               QStringLiteral("mate-calc")}) {
        const QString text = DesktopComputerUse::formatLaunchResult(app, calcWindow, false, &ok);
        QVERIFY(ok);
        QVERIFY2(text.contains(QStringLiteral("\"3*3=\"")), qPrintable(app));
    }
    QVERIFY(!DesktopComputerUse::formatLaunchResult(QStringLiteral("pluma"), calcWindow, false, &ok)
                 .contains(QStringLiteral("\"3*3=\"")));
}

void AutomationTests::launchArgumentsSplitQuotedPaths()
{
    const QStringList args = DesktopComputerUse::splitLaunchArguments(
        QStringLiteral("--user-data-dir=\"C:\\Users\\Cristian\\Documents\\Llama Code\\Edge Profile\" "
                       "--inprivate --new-window"));
    QCOMPARE(args, (QStringList{
                       QStringLiteral("--user-data-dir=C:\\Users\\Cristian\\Documents\\Llama Code\\Edge Profile"),
                       QStringLiteral("--inprivate"),
                       QStringLiteral("--new-window"),
                   }));
    QCOMPARE(DesktopComputerUse::splitLaunchArguments(QString()), QStringList{});
}

void AutomationTests::launchDocumentGuardRequiresOpenFileEvidence()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString document = QDir(temp.path()).filePath(QStringLiteral("synthetic sheet.xlsx"));
    QFile file(document);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("fixture"), qint64(7));
    file.close();

    const QString args = QStringLiteral("/x \"%1\"").arg(QDir::toNativeSeparators(document));
    const QString expected = DesktopComputerUse::expectedDocumentNameFromLaunchArguments(
        args, temp.path());
    QCOMPARE(expected, QStringLiteral("synthetic sheet.xlsx"));
    QVERIFY(DesktopComputerUse::expectedDocumentNameFromLaunchArguments(
                QStringLiteral("/n --no-document"), temp.path()).isEmpty());
    const QString missingDocument = QDir(temp.path()).filePath(QStringLiteral("stale workbook.xlsx"));
    QVERIFY(!QFile::exists(missingDocument));
    QCOMPARE(DesktopComputerUse::expectedDocumentNameFromLaunchArguments(
                 QStringLiteral("/x \"%1\"").arg(QDir::toNativeSeparators(missingDocument)),
                 temp.path()), QStringLiteral("stale workbook.xlsx"));

    DesktopComputerUse::LaunchDocumentGuard guard;
    guard.arm(expected, QStringLiteral("window-old"), QStringLiteral("Microsoft Excel"));
    QVERIFY(guard.pending());
    QVERIFY(guard.blocks(QStringLiteral("desktop_type")));
    QVERIFY(guard.blocks(QStringLiteral("desktop_click_element")));
    QVERIFY(guard.blocks(QStringLiteral("desktop_key")));
    QVERIFY(!guard.blocks(QStringLiteral("desktop_focus")));
    QVERIFY(!guard.blocks(QStringLiteral("desktop_read_text")));
    QVERIFY(!guard.blocks(QStringLiteral("desktop_launch")));
    QVERIFY(guard.blockedActionMessage(QStringLiteral("desktop_type")).contains(
        QStringLiteral("NO ejecuté")));

    guard.rebindTarget(QStringLiteral("window-old"), QStringLiteral("window-new"));
    QCOMPARE(guard.targetId(), QStringLiteral("window-new"));
    QVERIFY(!guard.observe(QStringLiteral("window-old"),
                           QStringLiteral("synthetic sheet.xlsx - Excel"), QString()));
    QVERIFY(!guard.observe(QStringLiteral("window-new"), QStringLiteral("Microsoft Excel"),
                           QStringLiteral("Lo sentimos, no hemos encontrado synthetic sheet.xlsx")));
    QVERIFY(guard.pending());
    QVERIFY(!guard.observe(QStringLiteral("window-new"),
                           QStringLiteral("other workbook.xlsx - Excel"),
                           QStringLiteral("synthetic sheet.xlsx")));
    QVERIFY(guard.pending());
    QVERIFY(guard.observe(QStringLiteral("window-new"),
                          QStringLiteral("synthetic sheet.xlsx - Excel"), QString()));
    QVERIFY(!guard.pending());

    guard.arm(expected, QStringLiteral("window-2"), QStringLiteral("synthetic sheet.xlsx - Excel"));
    QVERIFY(!guard.pending());
}

void AutomationTests::launchWaitReturnsWithoutGuessing()
{
    const QVariantList before{winRow(QStringLiteral("a1"), QStringLiteral("LlamaCode"))};
    // La ventana de la app aparece en el tercer sondeo: se devuelve sin esperar el resto.
    int polls = 0;
    QElapsedTimer t;
    t.start();
    QVariantMap w = DesktopAutomationBackend::waitForLaunchedWindow(
        before, QStringLiteral("calc"), 5000, [&]() {
            ++polls;
            QVariantList now = before;
            if (polls >= 3)
                now << winRow(QStringLiteral("c3"), QStringLiteral("Calculadora"));
            return now;
        }, 0);
    QCOMPARE(w.value(QStringLiteral("id")).toString(), QStringLiteral("c3"));
    QCOMPARE(polls, 3);
    QVERIFY(t.elapsed() < 1000);

    // Ventana nueva que no se parece a la app: se acepta tras la gracia (~1,2 s),
    // no al instante (podia ser otra cosa) ni recien al timeout.
    t.restart();
    w = DesktopAutomationBackend::waitForLaunchedWindow(
        before, QStringLiteral("miapp-rara"), 5000, [&]() {
            QVariantList now = before;
            now << winRow(QStringLiteral("x9"), QStringLiteral("Ventana principal"));
            return now;
        }, 20);
    QCOMPARE(w.value(QStringLiteral("id")).toString(), QStringLiteral("x9"));
    QVERIFY2(t.elapsed() >= 1100 && t.elapsed() < 4000, qPrintable(QString::number(t.elapsed())));

    // Dialogo de error: se devuelve al instante.
    t.restart();
    w = DesktopAutomationBackend::waitForLaunchedWindow(
        before, QStringLiteral("calculator"), 5000, [&]() {
            QVariantList now = before;
            now << winRow(QStringLiteral("e5"), QStringLiteral("calculator"), QStringLiteral("#32770"));
            return now;
        }, 20);
    QVERIFY(w.value(QStringLiteral("dialog")).toBool());
    QVERIFY(t.elapsed() < 500);

    // Nada nuevo: vacio al cumplirse el plazo.
    w = DesktopAutomationBackend::waitForLaunchedWindow(
        before, QStringLiteral("calc"), 200, [&]() { return before; }, 20);
    QVERIFY(w.isEmpty());

    // Un splash con título de la app no está listo si aún no expone UIA;
    // cuando aparece la ventana interactiva con otro HWND, se devuelve esa.
    int launchPolls = 0;
    w = DesktopAutomationBackend::waitForLaunchedWindow(
        before, QStringLiteral("excel"), 1000, [&]() {
            ++launchPolls;
            QVariantList now = before;
            if (launchPolls == 1)
                now << winRow(QStringLiteral("splash"), QStringLiteral("Abriendo - Excel"));
            else
                now << winRow(QStringLiteral("main"), QStringLiteral("Libro1 - Excel"));
            return now;
        }, 0, [](const QVariantMap &candidate) {
            return candidate.value(QStringLiteral("id")).toString() == QLatin1String("main");
        });
    QCOMPARE(w.value(QStringLiteral("id")).toString(), QStringLiteral("main"));
    QCOMPARE(launchPolls, 2);

    // Si sólo queda el splash, no se ofrece su HWND para escribir a ciegas.
    w = DesktopAutomationBackend::waitForLaunchedWindow(
        before, QStringLiteral("excel"), 30, [&]() {
            return QVariantList{before.first(),
                                winRow(QStringLiteral("splash"), QStringLiteral("Abriendo - Excel"))};
        }, 0, [](const QVariantMap &) { return false; });
    QVERIFY(w.isEmpty());
}


// Qt resta el origen de la pantalla en grabWindow(0, ...) también en X11. Con las
// coordenadas absolutas del escritorio virtual, una ventana en el monitor que
// empieza en x=1920 salía 99,5% negra (medido con la Calculadora de GNOME).
void AutomationTests::screenGrabRectIsRelativeToTheMonitor()
{
    QCOMPARE(DesktopAutomationBackend::screenGrabRect(QRect(1920, 936, 382, 504),
                                                      QRect(1920, 0, 2560, 1440), 1.0),
             QRect(0, 936, 382, 504));
    QCOMPARE(DesktopAutomationBackend::screenGrabRect(QRect(100, 40, 382, 504),
                                                      QRect(0, 0, 1920, 1080), 1.0),
             QRect(100, 40, 382, 504));
    // Monitor escalado al 150%: el rect lógico es el físico dividido.
    QCOMPARE(DesktopAutomationBackend::screenGrabRect(QRect(2860, 300, 600, 450),
                                                      QRect(2560, 0, 3840, 2160), 1.5),
             QRect(200, 200, 400, 300));
}

void AutomationTests::blankCaptureIsDetected()
{
    QImage black(382, 504, QImage::Format_RGB32);
    black.fill(Qt::black);
    QVERIFY(DesktopComputerUse::imageLooksBlank(black));
    QImage flat(200, 100, QImage::Format_RGB32);
    flat.fill(QColor(250, 250, 250));
    QVERIFY(DesktopComputerUse::imageLooksBlank(flat));
    QVERIFY(DesktopComputerUse::imageLooksBlank(QImage()));

    // Tema oscuro real: fondo gris oscuro con botones más claros. No es "vacía".
    QImage dark(382, 504, QImage::Format_RGB32);
    dark.fill(QColor(36, 36, 36));
    for (int row = 0; row < 5; ++row)
        for (int col = 0; col < 5; ++col)
            for (int y = 260 + row * 48; y < 300 + row * 48; ++y)
                for (int x = 12 + col * 73; x < 80 + col * 73; ++x)
                    dark.setPixel(x, y, qRgb(80, 80, 80));
    QVERIFY(!DesktopComputerUse::imageLooksBlank(dark));
}

// agent-desktop (Vercel Labs) como backend de controles: sobre JSON, ventana por
// PID y árbol de refs → filas de desktop_controls. Salida real de agent-desktop
// 1.2.0 contra gnome-calculator (GTK4), recortada.
void AutomationTests::agentDesktopParsesEnvelopeWindowsAndSnapshot()
{
    QString error;
    QVERIFY(!AgentDesktopCli::parseEnvelope(
        R"({"version":"2.6","ok":false,"command":"snapshot","error":{"code":"ACTION_NOT_SUPPORTED","message":"native window unproven"}})", &error).isValid());
    QVERIFY(error.contains(QStringLiteral("ACTION_NOT_SUPPORTED")));
    QVERIFY(!AgentDesktopCli::parseEnvelope("no json", &error).isValid());

    const QVariant windows = AgentDesktopCli::parseEnvelope(R"({"ok":true,"data":[
        {"accessible":true,"app_name":"gnome-calculator","id":"w-other","is_focused":false,"pid":99},
        {"accessible":true,"app_name":"gnome-calculator","id":"w-calc","is_focused":true,"pid":566971},
        {"accessible":true,"app_name":"gnome-calculator","id":"w-calc-2","is_focused":false,"pid":566971}]})", &error);
    QVERIFY(error.isEmpty());
    QCOMPARE(AgentDesktopCli::windowIdForPid(windows, 566971), QStringLiteral("w-calc"));
    QCOMPARE(AgentDesktopCli::windowIdForPid(windows, 99), QStringLiteral("w-other"));
    QVERIFY(AgentDesktopCli::windowIdForPid(windows, 1).isEmpty());

    const QVariant snap = AgentDesktopCli::parseEnvelope(R"({"ok":true,"data":{"app":"gnome-calculator","ref_count":3,
        "tree":{"children":[{"children":[
          {"available_actions":["RightClick","SetValue","TypeText","SetFocus"],"ref_id":"@s1:e4","role":"textfield","value":"9",
           "bounds":{"x":444.0,"y":365.0,"width":382.0,"height":45.0}},
          {"available_actions":["Click","SetFocus"],"name":"3","ref_id":"@s1:e7","role":"button",
           "bounds":{"x":602.0,"y":590.0,"width":69.0,"height":44.0}},
          {"available_actions":["Click","SetFocus"],"name":"×","ref_id":"@s1:e9","role":"button","states":["disabled"]}]}],"role":"window"}}})", &error);
    const QVariantList rows = AgentDesktopCli::rowsFromSnapshot(snap, QString(), 50);
    QCOMPARE(rows.size(), 3);
    const QVariantMap field = rows.at(0).toMap();
    QCOMPARE(field.value("controlId").toString(), QStringLiteral("ad:@s1:e4"));
    QCOMPARE(field.value("value").toString(), QStringLiteral("9"));
    QVERIFY(!field.value("invokable").toBool());
    const QVariantMap three = rows.at(1).toMap();
    QCOMPARE(three.value("name").toString(), QStringLiteral("3"));
    QCOMPARE(three.value("x").toInt(), 602);
    QVERIFY(three.value("invokable").toBool());
    QVERIFY(three.value("enabled").toBool());
    QVERIFY(!rows.at(2).toMap().value("enabled").toBool());
    QCOMPARE(AgentDesktopCli::rowsFromSnapshot(snap, QStringLiteral("×"), 50).size(), 1);
    QCOMPARE(AgentDesktopCli::rowsFromSnapshot(snap, QString(), 2).size(), 2);

    // Opción de un combo cerrado: se lista (para que el modelo sepa que existe)
    // pero no como accionable, porque el clic falla siempre.
    const QVariantMap combo{{QStringLiteral("tree"), QVariantMap{
        {QStringLiteral("ref_id"), QStringLiteral("@s1:e8")},
        {QStringLiteral("role"), QStringLiteral("menuitem")},
        {QStringLiteral("name"), QStringLiteral("Mayorista")},
        {QStringLiteral("available_actions"), QStringList{QStringLiteral("Click")}},
        {QStringLiteral("states"), QStringList{QStringLiteral("offscreen")}}}}};
    // Textos fijos: se leen (para ver el resultado de una acción) y no se accionan.
    const QVariant withText = QVariantMap{{"tree", QVariantMap{{"role", "window"}, {"name", "Facturas"}, {"children", QVariantList{
        QVariantMap{{"role", "statictext"}, {"name", "A-1886: aprobada. Comprobante 11609"}},
        QVariantMap{{"role", "statictext"}},
        QVariantMap{{"role", "button"}, {"name", "Aprobar"}, {"ref_id", "@s:e1"}, {"available_actions", QStringList{"Click"}}}}}}}};
    const QVariantList mixed = AgentDesktopCli::rowsFromSnapshot(withText, QString(), 1);
    QCOMPARE(mixed.size(), 2);
    QCOMPARE(mixed.at(0).toMap().value("role").toString(), QStringLiteral("text"));
    QVERIFY(mixed.at(0).toMap().value("controlId").toString().isEmpty());
    QVERIFY(!mixed.at(0).toMap().value("invokable").toBool());
    QCOMPARE(AgentDesktopCli::rowsFromSnapshot(withText, QString(), 5, false).size(), 1);
    // Los botones propios de Chrome, sin nombre ni tamaño, no gastan el tope.
    const QVariantMap nothing{{"x", 145}, {"y", 65}, {"width", 0}, {"height", 0}};
    const QVariant chrome = QVariantMap{{"tree", QVariantMap{{"role", "window"}, {"children", QVariantList{
        QVariantMap{{"role", "button"}, {"ref_id", "@s:e1"}, {"bounds", nothing}},
        QVariantMap{{"role", "button"}, {"ref_id", "@s:e2"}, {"bounds", nothing}},
        QVariantMap{{"role", "button"}, {"name", "Aprobar"}, {"ref_id", "@s:e3"}, {"bounds", nothing}}}}}}};
    const QVariantList page = AgentDesktopCli::rowsFromSnapshot(chrome, QString(), 1);
    QCOMPARE(page.size(), 1);
    QCOMPARE(page.at(0).toMap().value("name").toString(), QStringLiteral("Aprobar"));
    const QVariantMap option = AgentDesktopCli::rowsFromSnapshot(combo, QString(), 5).value(0).toMap();
    QCOMPARE(option.value("name").toString(), QStringLiteral("Mayorista"));
    QVERIFY(!option.value("invokable").toBool());
    QVERIFY(option.value("offscreen").toBool());
    QVERIFY(!three.contains("offscreen"));

    QVERIFY(AgentDesktopCli::isControlId(QStringLiteral("ad:@s1:e7")));
    QVERIFY(!AgentDesktopCli::isControlId(QStringLiteral("atspi:abc")));
    QCOMPARE(AgentDesktopCli::refFromControlId(QStringLiteral("ad:@s1:e7")), QStringLiteral("@s1:e7"));
    QCOMPARE(AgentDesktopCli::actionArgs("@s1:e7", "invoke", {}), (QStringList{"click", "@s1:e7"}));
    QCOMPARE(AgentDesktopCli::actionArgs("@s1:e4", "set_value", "42"), (QStringList{"set-value", "@s1:e4", "42"}));
    QCOMPARE(AgentDesktopCli::actionArgs("@s1:e4", "read", {}),
             (QStringList{"get", "@s1:e4", "--property", "text"}));
    QVERIFY(AgentDesktopCli::actionArgs("@s1:e4", "range_set", "3").isEmpty());

    // Sin binario (ruta explícita inexistente) no está disponible y no se ejecuta nada.
    qputenv("LLAMACODE_AGENT_DESKTOP", "/nonexistent/agent-desktop");
    QVERIFY(!AgentDesktopCli::available());
    QVERIFY(!AgentDesktopCli::run({QStringLiteral("status")}, &error).isValid());
    qunsetenv("LLAMACODE_AGENT_DESKTOP");
}

QTEST_MAIN(AutomationTests)
#include "test_automation.moc"
