#include <QtTest>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDateTime>
#include <QTime>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTemporaryDir>
#include <QTimer>
#include <QStandardPaths>
#include <QSettings>
#include <QTcpServer>
#include <QFile>

#include "core/assistant/AssistantRuntime.h"
#include "core/assistant/ProactiveCoordinator.h"

class AssistantRuntimeTests : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanupTestCase();
    void rejectsInvalidTokenAndEmptyText();
    void acceptsAndDeduplicatesMessages();
    void queuedMessagesPersistAndInterruptedWorkBecomesUncertain();
    void corruptMessageStoreFailsClosedWithoutOverwriting();
    void queuedCancellationAndExplicitUncertainRetry();
    void localScheduledMessagesAreIdempotentAcrossRestart();
    void proactiveMessageCarriesDurableLeaseMetadata();
    void proactiveMessageRejectsInvalidLeaseMetadata();
    void safeProactiveReplayRequiresMatchingUncertainReadOnlyMessage();
    void proactiveDeliveryChannelsGateInAppNotifications();
    void proactiveMessageRetentionScrubsContent();
    void proactiveRetentionRunsAtStartup();
    void backgroundBriefingUsesDefaultRetention();
    void completesMessageAndCreatesNotification();
    void proactiveNotificationDailyLimitPersistsAcrossRestart();
    void proactiveNotificationCooldownSuppressesBurst();
    void proactiveQuietHoursSuppressNotificationButKeepResult();
    void proactiveCategoryMuteSuppressesNotificationButKeepsResult();
    void categoryQuietHoursRemainIndependentAcrossMidnight();
    void notificationEventIdIsIdempotentAcrossRestart();
    void servesAuthenticatedHttpEndpoint();
    void acceptsOnlyAuthorizedReadOnlyProactiveWebhooks();
};

void AssistantRuntimeTests::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName(QStringLiteral("LlamaCodeTests"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("tests.llamacode.local"));
    QCoreApplication::setApplicationName(QStringLiteral("AssistantRuntimeTests"));
    QFile::remove(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                  + QStringLiteral("/assistant-events.json"));
    QFile::remove(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                  + QStringLiteral("/assistant-messages.json"));
    QSettings settings;
    settings.remove(QStringLiteral("agent/proactiveNotificationTimes"));
    settings.remove(QStringLiteral("agent/proactiveNotificationSuppressedCount"));
    settings.remove(QStringLiteral("agent/proactiveNotificationMaxPer24h"));
    settings.remove(QStringLiteral("agent/proactiveNotificationCooldownMinutes"));
    settings.remove(QStringLiteral("agent/proactiveQuietHoursEnabled"));
    settings.remove(QStringLiteral("agent/proactiveQuietHoursStartMinute"));
    settings.remove(QStringLiteral("agent/proactiveQuietHoursEndMinute"));
    settings.remove(QStringLiteral("agent/proactiveAnalysisNotificationsEnabled"));
    settings.remove(QStringLiteral("agent/backgroundBriefingNotificationsEnabled"));
    settings.remove(QStringLiteral("agent/proactiveAnalysisQuietHoursEnabled"));
    settings.remove(QStringLiteral("agent/proactiveAnalysisQuietHoursStartMinute"));
    settings.remove(QStringLiteral("agent/proactiveAnalysisQuietHoursEndMinute"));
    settings.remove(QStringLiteral("agent/backgroundBriefingQuietHoursEnabled"));
    settings.remove(QStringLiteral("agent/backgroundBriefingQuietHoursStartMinute"));
    settings.remove(QStringLiteral("agent/backgroundBriefingQuietHoursEndMinute"));
    settings.sync();
}

void AssistantRuntimeTests::cleanupTestCase()
{
    QFile::remove(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                  + QStringLiteral("/assistant-events.json"));
    QFile::remove(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                  + QStringLiteral("/assistant-messages.json"));
    QSettings settings;
    settings.remove(QStringLiteral("agent/proactiveNotificationTimes"));
    settings.remove(QStringLiteral("agent/proactiveNotificationSuppressedCount"));
    settings.remove(QStringLiteral("agent/proactiveNotificationMaxPer24h"));
    settings.remove(QStringLiteral("agent/proactiveNotificationCooldownMinutes"));
    settings.remove(QStringLiteral("agent/proactiveQuietHoursEnabled"));
    settings.remove(QStringLiteral("agent/proactiveQuietHoursStartMinute"));
    settings.remove(QStringLiteral("agent/proactiveQuietHoursEndMinute"));
    settings.remove(QStringLiteral("agent/proactiveAnalysisNotificationsEnabled"));
    settings.remove(QStringLiteral("agent/backgroundBriefingNotificationsEnabled"));
    settings.remove(QStringLiteral("agent/proactiveAnalysisQuietHoursEnabled"));
    settings.remove(QStringLiteral("agent/proactiveAnalysisQuietHoursStartMinute"));
    settings.remove(QStringLiteral("agent/proactiveAnalysisQuietHoursEndMinute"));
    settings.remove(QStringLiteral("agent/backgroundBriefingQuietHoursEnabled"));
    settings.remove(QStringLiteral("agent/backgroundBriefingQuietHoursStartMinute"));
    settings.remove(QStringLiteral("agent/backgroundBriefingQuietHoursEndMinute"));
    settings.sync();
}

void AssistantRuntimeTests::init()
{
    QFile::remove(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                  + QStringLiteral("/assistant-events.json"));
    QFile::remove(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                  + QStringLiteral("/assistant-messages.json"));
    QSettings settings;
    settings.remove(QStringLiteral("agent/proactiveNotificationTimes"));
    settings.remove(QStringLiteral("agent/proactiveNotificationSuppressedCount"));
    settings.remove(QStringLiteral("agent/proactiveNotificationMaxPer24h"));
    settings.remove(QStringLiteral("agent/proactiveNotificationCooldownMinutes"));
    settings.remove(QStringLiteral("agent/proactiveQuietHoursEnabled"));
    settings.remove(QStringLiteral("agent/proactiveQuietHoursStartMinute"));
    settings.remove(QStringLiteral("agent/proactiveQuietHoursEndMinute"));
    settings.remove(QStringLiteral("agent/proactiveAnalysisNotificationsEnabled"));
    settings.remove(QStringLiteral("agent/backgroundBriefingNotificationsEnabled"));
    settings.remove(QStringLiteral("agent/proactiveAnalysisQuietHoursEnabled"));
    settings.remove(QStringLiteral("agent/proactiveAnalysisQuietHoursStartMinute"));
    settings.remove(QStringLiteral("agent/proactiveAnalysisQuietHoursEndMinute"));
    settings.remove(QStringLiteral("agent/backgroundBriefingQuietHoursEnabled"));
    settings.remove(QStringLiteral("agent/backgroundBriefingQuietHoursStartMinute"));
    settings.remove(QStringLiteral("agent/backgroundBriefingQuietHoursEndMinute"));
    settings.sync();
}

void AssistantRuntimeTests::rejectsInvalidTokenAndEmptyText()
{
    AssistantRuntime runtime;
    QTcpServer probe;
    QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
    const quint16 port = probe.serverPort();
    probe.close();
    QVERIFY(runtime.start(port, QStringLiteral("secret")));
    const QVariantMap invalid = runtime.receiveMessage(
        {{QStringLiteral("text"), QStringLiteral("hola")}}, QStringLiteral("bad"));
    QVERIFY(!invalid.value(QStringLiteral("ok")).toBool());
    QCOMPARE(invalid.value(QStringLiteral("error")).toString(), QStringLiteral("unauthorized"));
    const QVariantMap empty = runtime.receiveMessage(
        {{QStringLiteral("text"), QString()}}, QStringLiteral("secret"));
    QVERIFY(!empty.value(QStringLiteral("ok")).toBool());
    QCOMPARE(empty.value(QStringLiteral("error")).toString(), QStringLiteral("text_required"));
}

void AssistantRuntimeTests::acceptsAndDeduplicatesMessages()
{
    AssistantRuntime runtime;
    const QVariantMap first = runtime.receiveMessage(
        {{QStringLiteral("id"), QStringLiteral("m-1")},
         {QStringLiteral("text"), QStringLiteral("revisá el estado")}}, QStringLiteral("secret"));
    // Sin token configurado, el runtime no acepta mensajes, incluso si se usa
    // como objeto in-process. Esto evita un bypass accidental de la frontera.
    QVERIFY(!first.value(QStringLiteral("ok")).toBool());

    QVERIFY(runtime.start(0, QStringLiteral("secret")) == false);
    QVERIFY(runtime.start(0, QStringLiteral("secret")) == false);
    // El endpoint usa puertos efímeros sólo a través de QTcpServer de prueba; el
    // flujo in-process se prueba con un puerto local disponible más abajo.
    QTcpServer probe;
    QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
    const quint16 port = probe.serverPort();
    probe.close();
    QVERIFY(runtime.start(port, QStringLiteral("secret")));

    const QVariantMap accepted = runtime.receiveMessage(
        {{QStringLiteral("id"), QStringLiteral("m-1")},
         {QStringLiteral("text"), QStringLiteral("revisá el estado")}}, QStringLiteral("secret"));
    QVERIFY(accepted.value(QStringLiteral("ok")).toBool());
    QCOMPARE(runtime.pendingMessages().size(), 1);
    const QVariantMap duplicate = runtime.receiveMessage(
        {{QStringLiteral("id"), QStringLiteral("m-1")},
         {QStringLiteral("text"), QStringLiteral("duplicado")}}, QStringLiteral("secret"));
    QVERIFY(duplicate.value(QStringLiteral("duplicate")).toBool());
    QCOMPARE(runtime.pendingMessages().size(), 1);
}

void AssistantRuntimeTests::queuedMessagesPersistAndInterruptedWorkBecomesUncertain()
{
    {
        AssistantRuntime runtime;
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const quint16 port = probe.serverPort();
        probe.close();
        QVERIFY(runtime.start(port, QStringLiteral("secret")));
        QVERIFY(runtime.receiveMessage(
                    {{QStringLiteral("id"), QStringLiteral("resume-me")},
                     {QStringLiteral("text"), QStringLiteral("Prepará el resumen de hoy.")}},
                    QStringLiteral("secret")).value(QStringLiteral("ok")).toBool());
        QVERIFY(runtime.receiveMessage(
                    {{QStringLiteral("id"), QStringLiteral("uncertain-me")},
                     {QStringLiteral("text"), QStringLiteral("Revisá este proyecto.")}},
                    QStringLiteral("secret")).value(QStringLiteral("ok")).toBool());
        QVERIFY(runtime.startMessage(QStringLiteral("uncertain-me")));
        QCOMPARE(runtime.pendingMessages().size(), 1);
    }

    {
        AssistantRuntime restored;
        QCOMPARE(restored.pendingMessages().size(), 1);
        QCOMPARE(restored.pendingMessages().first().toMap()
                     .value(QStringLiteral("id")).toString(), QStringLiteral("resume-me"));
        QCOMPARE(restored.messages().size(), 2);
        QCOMPARE(restored.messages().at(0).toMap().value(QStringLiteral("status")).toString(),
                 QStringLiteral("queued"));
        QCOMPARE(restored.messages().at(1).toMap().value(QStringLiteral("status")).toString(),
                 QStringLiteral("uncertain"));
        QVERIFY(!restored.startMessage(QStringLiteral("uncertain-me")));
        QVERIFY(!restored.completeMessage(QStringLiteral("uncertain-me"), QStringLiteral("repetido"), true));

        QVERIFY(restored.startMessage(QStringLiteral("resume-me")));
        QVERIFY(restored.pendingMessages().isEmpty());
        QVERIFY(restored.completeMessage(QStringLiteral("resume-me"), QStringLiteral("Listo."), true));
    }

    AssistantRuntime restored;
    const QVariantList messages = restored.messages();
    QCOMPARE(messages.size(), 2);
    QCOMPARE(messages.first().toMap().value(QStringLiteral("status")).toString(),
             QStringLiteral("completed"));
    QCOMPARE(messages.first().toMap().value(QStringLiteral("response")).toString(),
             QStringLiteral("Listo."));
    QTcpServer probe;
    QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
    const quint16 port = probe.serverPort();
    probe.close();
    QVERIFY(restored.start(port, QStringLiteral("secret")));
    const QVariantMap duplicate = restored.receiveMessage(
        {{QStringLiteral("id"), QStringLiteral("resume-me")},
         {QStringLiteral("text"), QStringLiteral("no duplicar")}}, QStringLiteral("secret"));
    QVERIFY(duplicate.value(QStringLiteral("duplicate")).toBool());
    QCOMPARE(duplicate.value(QStringLiteral("response")).toString(), QStringLiteral("Listo."));
}

void AssistantRuntimeTests::corruptMessageStoreFailsClosedWithoutOverwriting()
{
    const QString path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
        + QStringLiteral("/assistant-messages.json");
    const QByteArray corrupt = QByteArrayLiteral("{\"version\":99,\"messages\":[]}");
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(corrupt), qint64(corrupt.size()));
    }

    AssistantRuntime runtime;
    QVERIFY(!runtime.messageStoreReady());
    QTcpServer probe;
    QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
    const quint16 port = probe.serverPort();
    probe.close();
    QVERIFY(runtime.start(port, QStringLiteral("secret")));
    const QVariantMap rejected = runtime.receiveMessage(
        {{QStringLiteral("id"), QStringLiteral("must-not-overwrite")},
         {QStringLiteral("text"), QStringLiteral("no perder cola")}}, QStringLiteral("secret"));
    QVERIFY(!rejected.value(QStringLiteral("ok")).toBool());
    QCOMPARE(rejected.value(QStringLiteral("error")).toString(),
             QStringLiteral("storage_unavailable"));
    QString localError;
    QVERIFY(!runtime.enqueueLocalMessage(QStringLiteral("local-must-not-overwrite"),
                                         QStringLiteral("resumen"),
                                         QStringLiteral("background-briefing"),
                                         &localError));
    QCOMPARE(localError, QStringLiteral("storage_unavailable"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), corrupt);
}

void AssistantRuntimeTests::queuedCancellationAndExplicitUncertainRetry()
{
    AssistantRuntime runtime;
    QTcpServer probe;
    QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
    const quint16 port = probe.serverPort();
    probe.close();
    QVERIFY(runtime.start(port, QStringLiteral("secret")));

    QVERIFY(runtime.receiveMessage(
                {{QStringLiteral("id"), QStringLiteral("cancel-me")},
                 {QStringLiteral("text"), QStringLiteral("tarea cancelable")}},
                QStringLiteral("secret")).value(QStringLiteral("ok")).toBool());
    QVERIFY(runtime.cancelQueuedMessage(QStringLiteral("cancel-me")));
    QVERIFY(runtime.pendingMessages().isEmpty());
    QCOMPARE(runtime.messages().first().toMap().value(QStringLiteral("status")).toString(),
             QStringLiteral("cancelled"));

    QVERIFY(runtime.receiveMessage(
                {{QStringLiteral("id"), QStringLiteral("retry-me")},
                 {QStringLiteral("text"), QStringLiteral("revisar proyecto")}},
                QStringLiteral("secret")).value(QStringLiteral("ok")).toBool());
    QVERIFY(runtime.startMessage(QStringLiteral("retry-me")));
    QVERIFY(runtime.markMessageUncertain(QStringLiteral("retry-me"),
                                         QStringLiteral("resultado a revisar")));
    QVERIFY(!runtime.requeueMessage(QStringLiteral("retry-me"), false));
    QVERIFY(runtime.requeueMessage(QStringLiteral("retry-me"), true));
    const QVariantMap retried = runtime.messages().last().toMap();
    QCOMPARE(retried.value(QStringLiteral("status")).toString(), QStringLiteral("queued"));
    QCOMPARE(retried.value(QStringLiteral("retryCount")).toInt(), 1);
    QVERIFY(!retried.contains(QStringLiteral("response")));
}

void AssistantRuntimeTests::localScheduledMessagesAreIdempotentAcrossRestart()
{
    const QString id = QStringLiteral("background-briefing-2026-12-04");
    {
        AssistantRuntime runtime;
        QSignalSpy received(&runtime, &AssistantRuntime::messageReceived);
        QVERIFY(runtime.enqueueLocalMessage(id, QStringLiteral("resumen de hoy"),
                                            QStringLiteral("background-briefing")));
        QVERIFY(runtime.enqueueLocalMessage(id, QStringLiteral("texto duplicado"),
                                            QStringLiteral("background-briefing")));
        QCOMPARE(runtime.pendingMessages().size(), 1);
        QCOMPARE(received.count(), 1);
        const QVariantMap row = runtime.messages().constFirst().toMap();
        QCOMPARE(row.value(QStringLiteral("source")).toString(),
                 QStringLiteral("background-briefing"));
        QCOMPARE(row.value(QStringLiteral("text")).toString(), QStringLiteral("resumen de hoy"));
    }
    {
        AssistantRuntime recovered;
        QVERIFY(recovered.enqueueLocalMessage(id, QStringLiteral("otra copia"),
                                              QStringLiteral("background-briefing")));
        QCOMPARE(recovered.pendingMessages().size(), 1);
        QCOMPARE(recovered.messages().size(), 1);
        QCOMPARE(recovered.messages().constFirst().toMap()
                     .value(QStringLiteral("text")).toString(), QStringLiteral("resumen de hoy"));
    }
}

void AssistantRuntimeTests::proactiveMessageCarriesDurableLeaseMetadata()
{
    const QString id = QStringLiteral("proactive-job-1");
    const QVariantMap metadata{
        {QStringLiteral("proactiveJobId"), QStringLiteral("job-1")},
        {QStringLiteral("proactiveResponsibilityId"), QStringLiteral("resp-1")},
        {QStringLiteral("proactiveWallBudgetMs"), 300000},
        {QStringLiteral("proactiveTokenBudget"), 512},
        {QStringLiteral("proactiveRetentionDays"), 30},
        {QStringLiteral("proactiveModelRole"), QStringLiteral("proactive_analysis")},
        {QStringLiteral("proactiveComputePlacement"), QStringLiteral("gpu1")}};
    {
        AssistantRuntime runtime;
        QString error;
        QVERIFY2(runtime.enqueueLocalMessage(id, QStringLiteral("análisis"),
                                             QStringLiteral("proactive-analysis"),
                                             metadata, &error), qPrintable(error));
        const QVariantMap message = runtime.pendingMessages().constFirst().toMap();
        QCOMPARE(message.value(QStringLiteral("proactiveJobId")).toString(), QStringLiteral("job-1"));
        QCOMPARE(message.value(QStringLiteral("proactiveWallBudgetMs")).toInt(), 300000);
        QCOMPARE(message.value(QStringLiteral("proactiveTokenBudget")).toInt(), 512);
        QCOMPARE(message.value(QStringLiteral("proactiveRetentionDays")).toInt(), 30);
        QCOMPARE(message.value(QStringLiteral("proactiveModelRole")).toString(),
                 QStringLiteral("proactive_analysis"));
        QCOMPARE(message.value(QStringLiteral("proactiveComputePlacement")).toString(),
                 QStringLiteral("gpu1"));
        QVERIFY(!runtime.enqueueLocalMessage(QStringLiteral("other-source"),
                                             QStringLiteral("texto"),
                                             QStringLiteral("background-briefing"),
                                             metadata, &error));
    }
    AssistantRuntime recovered;
    const QVariantMap message = recovered.pendingMessages().constFirst().toMap();
    QCOMPARE(message.value(QStringLiteral("id")).toString(), id);
    QVERIFY(!message.contains(QStringLiteral("proactiveLeaseToken")));
    QCOMPARE(message.value(QStringLiteral("proactiveResponsibilityId")).toString(),
             QStringLiteral("resp-1"));
    QCOMPARE(message.value(QStringLiteral("proactiveModelRole")).toString(),
             QStringLiteral("proactive_analysis"));
    QCOMPARE(message.value(QStringLiteral("proactiveComputePlacement")).toString(),
             QStringLiteral("gpu1"));
}

void AssistantRuntimeTests::proactiveMessageRejectsInvalidLeaseMetadata()
{
    AssistantRuntime runtime;
    QString error;
    const QVariantMap validIds{
        {QStringLiteral("proactiveJobId"), QStringLiteral("job-invalid-test")},
        {QStringLiteral("proactiveResponsibilityId"), QStringLiteral("resp-invalid-test")}};
    QVariantMap invalidBudget = validIds;
    invalidBudget.insert(QStringLiteral("proactiveWallBudgetMs"), 999);
    QVERIFY(!runtime.enqueueLocalMessage(QStringLiteral("invalid-budget"),
                                         QStringLiteral("análisis"),
                                         QStringLiteral("proactive-analysis"),
                                         invalidBudget, &error));
    QCOMPARE(error, QStringLiteral("proactive_metadata_invalid"));

    QVariantMap invalidPlacement = validIds;
    invalidPlacement.insert(QStringLiteral("proactiveComputePlacement"), QStringLiteral("gpu9"));
    QVERIFY(!runtime.enqueueLocalMessage(QStringLiteral("invalid-placement"),
                                         QStringLiteral("análisis"),
                                         QStringLiteral("proactive-analysis"),
                                         invalidPlacement, &error));
    QCOMPARE(error, QStringLiteral("proactive_metadata_invalid"));

    QVariantMap forgedLease = validIds;
    forgedLease.insert(QStringLiteral("proactiveLeaseToken"), QStringLiteral("secret"));
    QVERIFY(!runtime.enqueueLocalMessage(QStringLiteral("forged-lease"),
                                         QStringLiteral("análisis"),
                                         QStringLiteral("proactive-analysis"),
                                         forgedLease, &error));
    QCOMPARE(error, QStringLiteral("proactive_metadata_invalid"));
    QVERIFY(runtime.messages().isEmpty());
}

void AssistantRuntimeTests::safeProactiveReplayRequiresMatchingUncertainReadOnlyMessage()
{
    AssistantRuntime runtime;
    const QString id = QStringLiteral("proactive-job-safe-replay");
    const QVariantMap metadata{
        {QStringLiteral("proactiveJobId"), QStringLiteral("job-safe-replay")},
        {QStringLiteral("proactiveResponsibilityId"), QStringLiteral("resp-safe-replay")}};
    QString error;
    QVERIFY2(runtime.enqueueLocalMessage(id, QStringLiteral("análisis original"),
                                         QStringLiteral("proactive-analysis"),
                                         metadata, &error), qPrintable(error));
    QVERIFY(runtime.startMessage(id));
    QVERIFY(runtime.markMessageUncertain(id, QStringLiteral("cierre simulado")));

    QVERIFY2(runtime.requeueProactiveMessageForSafeReplay(
                 id, QStringLiteral("job-safe-replay"), QStringLiteral("resp-safe-replay"),
                 QStringLiteral("análisis reconstruido"), metadata, &error), qPrintable(error));
    QCOMPARE(runtime.pendingMessages().size(), 1);
    const QVariantMap replay = runtime.pendingMessages().constFirst().toMap();
    QCOMPARE(replay.value(QStringLiteral("id")).toString(), id);
    QCOMPARE(replay.value(QStringLiteral("text")).toString(),
             QStringLiteral("análisis reconstruido"));
    QCOMPARE(replay.value(QStringLiteral("status")).toString(), QStringLiteral("queued"));
    QVERIFY(!replay.contains(QStringLiteral("response")));

    QVERIFY(!runtime.requeueProactiveMessageForSafeReplay(
        id, QStringLiteral("other-job"), QStringLiteral("resp-safe-replay"),
        QStringLiteral("no debe reemplazar"), metadata, &error));
    QVERIFY(runtime.startMessage(id));
    QVERIFY(runtime.completeMessage(id, QStringLiteral("resultado guardado"), true));
    QVERIFY(!runtime.requeueProactiveMessageForSafeReplay(
        id, QStringLiteral("job-safe-replay"), QStringLiteral("resp-safe-replay"),
        QStringLiteral("no debe duplicar"), metadata, &error));

    const QString nonProactiveId = QStringLiteral("ordinary-uncertain");
    QVERIFY(runtime.enqueueLocalMessage(nonProactiveId, QStringLiteral("tarea"),
                                        QStringLiteral("local-test")));
    QVERIFY(runtime.startMessage(nonProactiveId));
    QVERIFY(runtime.markMessageUncertain(nonProactiveId, QStringLiteral("cierre simulado")));
    QVERIFY(!runtime.requeueProactiveMessageForSafeReplay(
        nonProactiveId, QStringLiteral("job-safe-replay"), QStringLiteral("resp-safe-replay"),
        QStringLiteral("no debe cambiar de canal"), metadata, &error));
}

void AssistantRuntimeTests::proactiveDeliveryChannelsGateInAppNotifications()
{
    AssistantRuntime runtime;
    QString error;
    const QVariantMap metadata{
        {QStringLiteral("proactiveJobId"), QStringLiteral("channels-job")},
        {QStringLiteral("proactiveResponsibilityId"), QStringLiteral("channels-responsibility")},
        {QStringLiteral("proactiveDeliveryChannels"), QVariantMap{
             {QStringLiteral("inApp"), false},
             {QStringLiteral("push"), true},
             {QStringLiteral("voice"), false}}}};
    QVERIFY2(runtime.enqueueLocalMessage(QStringLiteral("channels-message"),
                                         QStringLiteral("análisis"),
                                         QStringLiteral("proactive-analysis"),
                                         metadata, &error), qPrintable(error));
    QVERIFY(runtime.startMessage(QStringLiteral("channels-message")));
    QVERIFY(runtime.completeMessage(QStringLiteral("channels-message"),
                                    QStringLiteral("resultado guardado"), true));
    QVERIFY(!runtime.notificationSuppressed(QStringLiteral("channels-message")));
    QVERIFY(runtime.notifications().isEmpty());
    QCOMPARE(runtime.messages().constFirst().toMap().value(QStringLiteral("response")).toString(),
             QStringLiteral("resultado guardado"));

    const QVariantMap disabledChannels{
        {QStringLiteral("proactiveJobId"), QStringLiteral("channels-disabled-job")},
        {QStringLiteral("proactiveResponsibilityId"), QStringLiteral("channels-disabled-responsibility")},
        {QStringLiteral("proactiveDeliveryChannels"), QVariantMap{
             {QStringLiteral("inApp"), false},
             {QStringLiteral("push"), false},
             {QStringLiteral("voice"), false}}}};
    QVERIFY(runtime.enqueueLocalMessage(QStringLiteral("channels-disabled-message"),
                                         QStringLiteral("análisis"),
                                         QStringLiteral("proactive-analysis"),
                                         disabledChannels, &error));
    QVERIFY(runtime.startMessage(QStringLiteral("channels-disabled-message")));
    QVERIFY(runtime.completeMessage(QStringLiteral("channels-disabled-message"),
                                    QStringLiteral("resultado conservado"), true));
    QVERIFY(runtime.notificationSuppressed(QStringLiteral("channels-disabled-message")));
    QCOMPARE(runtime.messages().last().toMap()
                 .value(QStringLiteral("notificationSuppressedReason")).toString(),
             QStringLiteral("delivery_channels_unavailable"));
    QCOMPARE(runtime.messages().last().toMap().value(QStringLiteral("response")).toString(),
             QStringLiteral("resultado conservado"));

    QVariantMap invalid = metadata;
    invalid.insert(QStringLiteral("proactiveDeliveryChannels"), QVariantMap{
        {QStringLiteral("inApp"), false}, {QStringLiteral("push"), QStringLiteral("yes")},
        {QStringLiteral("voice"), false}});
    QVERIFY(!runtime.enqueueLocalMessage(QStringLiteral("channels-invalid"),
                                         QStringLiteral("análisis"),
                                         QStringLiteral("proactive-analysis"), invalid, &error));
    QCOMPARE(error, QStringLiteral("proactive_metadata_invalid"));
}

void AssistantRuntimeTests::proactiveMessageRetentionScrubsContent()
{
    AssistantRuntime runtime;
    const QVariantMap metadata{
        {QStringLiteral("proactiveJobId"), QStringLiteral("retention-job")},
        {QStringLiteral("proactiveResponsibilityId"), QStringLiteral("retention-responsibility")},
        {QStringLiteral("proactiveWallBudgetMs"), 60000},
        {QStringLiteral("proactiveTokenBudget"), 512},
        {QStringLiteral("proactiveRetentionDays"), 1}};
    QVERIFY(runtime.enqueueLocalMessage(QStringLiteral("retention-completed"),
                                        QStringLiteral("prompt privado de evento"),
                                        QStringLiteral("proactive-analysis"), metadata));
    QVERIFY(runtime.startMessage(QStringLiteral("retention-completed")));
    QVERIFY(runtime.completeMessage(QStringLiteral("retention-completed"),
                                    QStringLiteral("respuesta privada del modelo"), true));

    QVERIFY(runtime.enqueueLocalMessage(QStringLiteral("retention-running"),
                                        QStringLiteral("prompt activo que se conserva"),
                                        QStringLiteral("proactive-analysis"), metadata));
    QVERIFY(runtime.startMessage(QStringLiteral("retention-running")));
    QVERIFY(runtime.enqueueLocalMessage(QStringLiteral("retention-queued"),
                                        QStringLiteral("prompt viejo en espera"),
                                        QStringLiteral("proactive-analysis"), metadata));

    const qint64 future = QDateTime::currentMSecsSinceEpoch() + 2 * 24LL * 60 * 60 * 1000;
    QVERIFY(runtime.redactExpiredMessages(future) > 0);
    QCOMPARE(runtime.redactExpiredMessages(future), 0);

    QHash<QString, QVariantMap> byId;
    for (const QVariant &value : runtime.messages()) {
        const QVariantMap message = value.toMap();
        byId.insert(message.value(QStringLiteral("id")).toString(), message);
    }
    QCOMPARE(byId.value(QStringLiteral("retention-completed"))
                 .value(QStringLiteral("status")).toString(), QStringLiteral("completed"));
    QCOMPARE(byId.value(QStringLiteral("retention-completed"))
                 .value(QStringLiteral("text")).toString(),
             QStringLiteral("[Contenido redactado por retención]"));
    QVERIFY(byId.value(QStringLiteral("retention-completed"))
                .value(QStringLiteral("response")).toString().isEmpty());
    QVERIFY(!byId.value(QStringLiteral("retention-completed"))
                 .value(QStringLiteral("text")).toString().contains(QStringLiteral("privado")));
    QCOMPARE(byId.value(QStringLiteral("retention-running"))
                 .value(QStringLiteral("status")).toString(), QStringLiteral("running"));
    QCOMPARE(byId.value(QStringLiteral("retention-running"))
                 .value(QStringLiteral("text")).toString(),
             QStringLiteral("prompt activo que se conserva"));
    QCOMPARE(byId.value(QStringLiteral("retention-queued"))
                 .value(QStringLiteral("status")).toString(), QStringLiteral("cancelled"));
    QVERIFY(runtime.pendingMessages().isEmpty());

    bool notificationRedacted = false;
    for (const QVariant &value : runtime.notifications()) {
        const QVariantMap notification = value.toMap();
        if (notification.value(QStringLiteral("messageId")).toString()
            == QLatin1String("retention-completed")) {
            notificationRedacted = true;
            QVERIFY(!notification.value(QStringLiteral("text")).toString()
                         .contains(QStringLiteral("respuesta privada")));
        }
    }
    QVERIFY(notificationRedacted);

    AssistantRuntime recovered;
    const QVariantMap restoredCompleted = recovered.messages().first().toMap();
    QCOMPARE(restoredCompleted.value(QStringLiteral("id")).toString(),
             QStringLiteral("retention-completed"));
    QCOMPARE(restoredCompleted.value(QStringLiteral("text")).toString(),
             QStringLiteral("[Contenido redactado por retención]"));
    QVERIFY(restoredCompleted.value(QStringLiteral("response")).toString().isEmpty());
    bool restoredNotificationRedacted = false;
    for (const QVariant &value : recovered.notifications()) {
        const QVariantMap notification = value.toMap();
        if (notification.value(QStringLiteral("messageId")).toString()
            == QLatin1String("retention-completed")) {
            restoredNotificationRedacted = true;
            QCOMPARE(notification.value(QStringLiteral("text")).toString(),
                     QStringLiteral("Contenido eliminado por retención."));
        }
    }
    QVERIFY(restoredNotificationRedacted);
}

void AssistantRuntimeTests::backgroundBriefingUsesDefaultRetention()
{
    AssistantRuntime runtime;
    QVERIFY(runtime.enqueueLocalMessage(QStringLiteral("briefing-default-retention"),
                                        QStringLiteral("resumen privado"),
                                        QStringLiteral("background-briefing")));
    QVERIFY(runtime.startMessage(QStringLiteral("briefing-default-retention")));
    QVERIFY(runtime.completeMessage(QStringLiteral("briefing-default-retention"),
                                    QStringLiteral("respuesta privada"), true));
    const qint64 future = QDateTime::currentMSecsSinceEpoch() + 100 * 24LL * 60 * 60 * 1000;
    QVERIFY(runtime.redactExpiredMessages(future) > 0);
    const QVariantMap redacted = runtime.messages().constFirst().toMap();
    QCOMPARE(redacted.value(QStringLiteral("text")).toString(),
             QStringLiteral("[Contenido redactado por retención]"));
    QVERIFY(redacted.value(QStringLiteral("response")).toString().isEmpty());
}

void AssistantRuntimeTests::proactiveRetentionRunsAtStartup()
{
    const QString id = QStringLiteral("startup-retention-expired");
    const QVariantMap metadata{
        {QStringLiteral("proactiveJobId"), QStringLiteral("startup-retention-job")},
        {QStringLiteral("proactiveResponsibilityId"), QStringLiteral("startup-retention-resp")},
        {QStringLiteral("proactiveRetentionDays"), 1}};
    {
        AssistantRuntime runtime;
        QVERIFY(runtime.enqueueLocalMessage(id, QStringLiteral("prompt que debe vencer"),
                                            QStringLiteral("proactive-analysis"), metadata));
        QVERIFY(runtime.startMessage(id));
        QVERIFY(runtime.completeMessage(id, QStringLiteral("respuesta que debe vencer"), true));
    }

    const QString path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
        + QStringLiteral("/assistant-messages.json");
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    QJsonArray rows = root.value(QStringLiteral("messages")).toArray();
    bool found = false;
    for (int i = 0; i < rows.size(); ++i) {
        QJsonObject row = rows.at(i).toObject();
        if (row.value(QStringLiteral("id")).toString() != id) continue;
        row.insert(QStringLiteral("receivedAt"),
                   QDateTime::currentMSecsSinceEpoch() - 2 * 24LL * 60 * 60 * 1000);
        rows.replace(i, row);
        found = true;
        break;
    }
    QVERIFY(found);
    root.insert(QStringLiteral("messages"), rows);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(QJsonDocument(root).toJson(QJsonDocument::Compact)),
             qint64(QJsonDocument(root).toJson(QJsonDocument::Compact).size()));
    file.close();

    AssistantRuntime recovered;
    QVariantMap restored;
    for (const QVariant &value : recovered.messages()) {
        const QVariantMap row = value.toMap();
        if (row.value(QStringLiteral("id")).toString() == id) restored = row;
    }
    QCOMPARE(restored.value(QStringLiteral("status")).toString(), QStringLiteral("completed"));
    QCOMPARE(restored.value(QStringLiteral("text")).toString(),
             QStringLiteral("[Contenido redactado por retención]"));
    QVERIFY(restored.value(QStringLiteral("response")).toString().isEmpty());
}

void AssistantRuntimeTests::completesMessageAndCreatesNotification()
{
    AssistantRuntime runtime;
    QTcpServer probe;
    QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
    const quint16 port = probe.serverPort();
    probe.close();
    QVERIFY(runtime.start(port, QStringLiteral("secret")));
    QVERIFY(runtime.receiveMessage({{QStringLiteral("id"), QStringLiteral("m-2")},
                                    {QStringLiteral("text"), QStringLiteral("hola")}},
                                   QStringLiteral("secret"))
                .value(QStringLiteral("ok")).toBool());
    QVERIFY(runtime.completeMessage(QStringLiteral("m-2"), QStringLiteral("listo"), true));
    QVERIFY(runtime.pendingMessages().isEmpty());
    QVERIFY(!runtime.notifications().isEmpty());
    QCOMPARE(runtime.notifications().last().toMap().value(QStringLiteral("type")).toString(),
             QStringLiteral("assistant.reply"));
    QVERIFY(!runtime.completeMessage(QStringLiteral("missing"), QString(), true));
}

void AssistantRuntimeTests::proactiveNotificationDailyLimitPersistsAcrossRestart()
{
    QSettings settings;
    settings.setValue(QStringLiteral("agent/proactiveNotificationMaxPer24h"), 1);
    settings.setValue(QStringLiteral("agent/proactiveNotificationCooldownMinutes"), 0);
    settings.sync();
    {
        AssistantRuntime runtime;
        QVERIFY(runtime.enqueueLocalMessage(QStringLiteral("briefing-limit-1"),
                                            QStringLiteral("resumen uno"),
                                            QStringLiteral("background-briefing")));
        QVERIFY(runtime.startMessage(QStringLiteral("briefing-limit-1")));
        QVERIFY(runtime.completeMessage(QStringLiteral("briefing-limit-1"),
                                        QStringLiteral("respuesta uno"), true));
        QCOMPARE(runtime.notifications().size(), 1);
        QVERIFY(!runtime.notificationSuppressed(QStringLiteral("briefing-limit-1")));
    }
    {
        AssistantRuntime restored;
        QVERIFY(restored.enqueueLocalMessage(QStringLiteral("briefing-limit-2"),
                                             QStringLiteral("resumen dos"),
                                             QStringLiteral("background-briefing")));
        QVERIFY(restored.startMessage(QStringLiteral("briefing-limit-2")));
        QVERIFY(restored.completeMessage(QStringLiteral("briefing-limit-2"),
                                         QStringLiteral("respuesta dos"), true));
        QCOMPARE(restored.notifications().size(), 1);
        QVERIFY(restored.notificationSuppressed(QStringLiteral("briefing-limit-2")));
        settings.sync();
        QCOMPARE(settings.value(QStringLiteral("agent/proactiveNotificationSuppressedCount")).toInt(), 1);
    }
}

void AssistantRuntimeTests::proactiveNotificationCooldownSuppressesBurst()
{
    QSettings settings;
    settings.setValue(QStringLiteral("agent/proactiveNotificationMaxPer24h"), 6);
    settings.setValue(QStringLiteral("agent/proactiveNotificationCooldownMinutes"), 60);
    settings.sync();
    AssistantRuntime runtime;
    for (const QString &id : {QStringLiteral("briefing-cooldown-1"),
                              QStringLiteral("briefing-cooldown-2")}) {
        QVERIFY(runtime.enqueueLocalMessage(id, QStringLiteral("resumen"),
                                            QStringLiteral("background-briefing")));
        QVERIFY(runtime.startMessage(id));
        QVERIFY(runtime.completeMessage(id, QStringLiteral("respuesta"), true));
    }
    QCOMPARE(runtime.notifications().size(), 1);
    QVERIFY(runtime.notificationSuppressed(QStringLiteral("briefing-cooldown-2")));
    settings.sync();
    QCOMPARE(settings.value(QStringLiteral("agent/proactiveNotificationSuppressedCount")).toInt(), 1);

    settings.remove(QStringLiteral("agent/proactiveNotificationTimes"));
    settings.setValue(QStringLiteral("agent/proactiveNotificationMaxPer24h"), 0);
    settings.setValue(QStringLiteral("agent/proactiveNotificationCooldownMinutes"), 0);
    settings.sync();
    const QString disabledId = QStringLiteral("briefing-disabled-limit");
    QVERIFY(runtime.enqueueLocalMessage(disabledId, QStringLiteral("resumen"),
                                        QStringLiteral("background-briefing")));
    QVERIFY(runtime.startMessage(disabledId));
    QVERIFY(runtime.completeMessage(disabledId, QStringLiteral("respuesta"), true));
    QCOMPARE(runtime.notifications().size(), 1);
    QVERIFY(runtime.notificationSuppressed(disabledId));
    settings.sync();
    QCOMPARE(settings.value(QStringLiteral("agent/proactiveNotificationSuppressedCount")).toInt(), 2);
}

void AssistantRuntimeTests::proactiveQuietHoursSuppressNotificationButKeepResult()
{
    QSettings settings;
    settings.remove(QStringLiteral("agent/proactiveNotificationTimes"));
    settings.setValue(QStringLiteral("agent/proactiveNotificationMaxPer24h"), 6);
    settings.setValue(QStringLiteral("agent/proactiveNotificationCooldownMinutes"), 0);
    settings.setValue(QStringLiteral("agent/proactiveQuietHoursEnabled"), true);
    const QTime now = QTime::currentTime();
    const int currentMinute = now.hour() * 60 + now.minute();
    const int startMinute = (currentMinute + 1430) % (24 * 60);
    const int endMinute = (currentMinute + 10) % (24 * 60);
    settings.setValue(QStringLiteral("agent/proactiveQuietHoursStartMinute"), startMinute);
    settings.setValue(QStringLiteral("agent/proactiveQuietHoursEndMinute"), endMinute);
    settings.sync();

    AssistantRuntime runtime;
    const QString id = QStringLiteral("quiet-hours-briefing");
    QVERIFY(runtime.enqueueLocalMessage(id, QStringLiteral("resumen privado"),
                                        QStringLiteral("background-briefing")));
    QVERIFY(runtime.startMessage(id));
    QVERIFY(runtime.completeMessage(id, QStringLiteral("resultado conservado"), true));
    QVERIFY(runtime.notifications().isEmpty());
    QVERIFY(runtime.notificationSuppressed(id));
    const QVariantList messages = runtime.messages();
    QCOMPARE(messages.size(), 1);
    const QVariantMap message = messages.first().toMap();
    QCOMPARE(message.value(QStringLiteral("response")).toString(),
             QStringLiteral("resultado conservado"));
    QCOMPARE(message.value(QStringLiteral("notificationSuppressedReason")).toString(),
             QStringLiteral("proactive_quiet_hours"));
}

void AssistantRuntimeTests::proactiveCategoryMuteSuppressesNotificationButKeepsResult()
{
    QSettings settings;
    settings.remove(QStringLiteral("agent/proactiveNotificationTimes"));
    settings.setValue(QStringLiteral("agent/proactiveNotificationMaxPer24h"), 6);
    settings.setValue(QStringLiteral("agent/proactiveNotificationCooldownMinutes"), 0);
    settings.setValue(QStringLiteral("agent/proactiveQuietHoursEnabled"), false);
    settings.setValue(QStringLiteral("agent/proactiveAnalysisNotificationsEnabled"), false);
    settings.setValue(QStringLiteral("agent/backgroundBriefingNotificationsEnabled"), true);
    settings.sync();

    AssistantRuntime runtime;
    const QString id = QStringLiteral("muted-analysis");
    QVERIFY(runtime.enqueueLocalMessage(id, QStringLiteral("análisis"),
                                        QStringLiteral("proactive-analysis")));
    QVERIFY(runtime.startMessage(id));
    QVERIFY(runtime.completeMessage(id, QStringLiteral("resultado conservado"), true));
    QVERIFY(runtime.notifications().isEmpty());
    QVERIFY(runtime.notificationSuppressed(id));
    const QVariantMap message = runtime.messages().first().toMap();
    QCOMPARE(message.value(QStringLiteral("notificationSuppressedReason")).toString(),
             QStringLiteral("proactive_category_muted"));
    QCOMPARE(message.value(QStringLiteral("response")).toString(),
             QStringLiteral("resultado conservado"));

    const QString briefingId = QStringLiteral("unmuted-briefing");
    QVERIFY(runtime.enqueueLocalMessage(briefingId, QStringLiteral("resumen"),
                                        QStringLiteral("background-briefing")));
    QVERIFY(runtime.startMessage(briefingId));
    QVERIFY(runtime.completeMessage(briefingId, QStringLiteral("resumen enviado"), true));
    QCOMPARE(runtime.notifications().size(), 1);
    QVERIFY(!runtime.notificationSuppressed(briefingId));
}

void AssistantRuntimeTests::categoryQuietHoursRemainIndependentAcrossMidnight()
{
    QSettings settings;
    settings.remove(QStringLiteral("agent/proactiveNotificationTimes"));
    settings.setValue(QStringLiteral("agent/proactiveNotificationMaxPer24h"), 6);
    settings.setValue(QStringLiteral("agent/proactiveNotificationCooldownMinutes"), 0);
    settings.setValue(QStringLiteral("agent/proactiveQuietHoursEnabled"), false);
    settings.setValue(QStringLiteral("agent/proactiveAnalysisNotificationsEnabled"), true);
    settings.setValue(QStringLiteral("agent/backgroundBriefingNotificationsEnabled"), true);

    const int currentMinute = QTime::currentTime().hour() * 60 + QTime::currentTime().minute();
    const int analysisStart = (currentMinute + 1430) % (24 * 60);
    const int analysisEnd = (currentMinute + 10) % (24 * 60);
    const int briefingStart = (currentMinute + 60) % (24 * 60);
    const int briefingEnd = (currentMinute + 120) % (24 * 60);
    settings.setValue(QStringLiteral("agent/proactiveAnalysisQuietHoursEnabled"), true);
    settings.setValue(QStringLiteral("agent/proactiveAnalysisQuietHoursStartMinute"), analysisStart);
    settings.setValue(QStringLiteral("agent/proactiveAnalysisQuietHoursEndMinute"), analysisEnd);
    settings.setValue(QStringLiteral("agent/backgroundBriefingQuietHoursEnabled"), true);
    settings.setValue(QStringLiteral("agent/backgroundBriefingQuietHoursStartMinute"), briefingStart);
    settings.setValue(QStringLiteral("agent/backgroundBriefingQuietHoursEndMinute"), briefingEnd);
    settings.sync();

    AssistantRuntime runtime;
    const QString analysisId = QStringLiteral("analysis-in-category-quiet-hours");
    QVERIFY(runtime.enqueueLocalMessage(analysisId, QStringLiteral("análisis"),
                                        QStringLiteral("proactive-analysis")));
    QVERIFY(runtime.startMessage(analysisId));
    QVERIFY(runtime.completeMessage(analysisId, QStringLiteral("resultado de análisis"), true));
    QVERIFY(runtime.notificationSuppressed(analysisId));
    QCOMPARE(runtime.messages().first().toMap()
                 .value(QStringLiteral("notificationSuppressedReason")).toString(),
             QStringLiteral("proactive_category_quiet_hours"));

    const QString briefingId = QStringLiteral("briefing-outside-category-quiet-hours");
    QVERIFY(runtime.enqueueLocalMessage(briefingId, QStringLiteral("resumen"),
                                        QStringLiteral("background-briefing")));
    QVERIFY(runtime.startMessage(briefingId));
    QVERIFY(runtime.completeMessage(briefingId, QStringLiteral("resumen enviado"), true));
    QCOMPARE(runtime.notifications().size(), 1);
    QVERIFY(!runtime.notificationSuppressed(briefingId));
}

void AssistantRuntimeTests::notificationEventIdIsIdempotentAcrossRestart()
{
    const QString eventId = QStringLiteral("local-reminder-stable-id");
    {
        AssistantRuntime runtime;
        runtime.clearNotifications();
        QSignalSpy addedSpy(&runtime, &AssistantRuntime::notificationAdded);
        bool alreadyPresent = true;
        QVERIFY(runtime.addNotification({
            {QStringLiteral("eventId"), eventId},
            {QStringLiteral("type"), QStringLiteral("local.reminder")},
            {QStringLiteral("text"), QStringLiteral("Revisar la entrega")}}, &alreadyPresent));
        QVERIFY(!alreadyPresent);
        QCOMPARE(addedSpy.size(), 1);
        QVERIFY(runtime.addNotification({
            {QStringLiteral("eventId"), eventId},
            {QStringLiteral("type"), QStringLiteral("local.reminder")},
            {QStringLiteral("text"), QStringLiteral("Revisar la entrega")}}, &alreadyPresent));
        QVERIFY(alreadyPresent);
        QCOMPARE(addedSpy.size(), 1);
    }
    AssistantRuntime restored;
    bool alreadyPresent = false;
    QVERIFY(restored.addNotification({
        {QStringLiteral("eventId"), eventId},
        {QStringLiteral("type"), QStringLiteral("local.reminder")}}, &alreadyPresent));
    QVERIFY(alreadyPresent);
    QCOMPARE(restored.notifications().size(), 1);
}

void AssistantRuntimeTests::servesAuthenticatedHttpEndpoint()
{
    AssistantRuntime runtime;
    QTcpServer probe;
    QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
    const quint16 port = probe.serverPort();
    probe.close();
    QVERIFY(runtime.start(port, QStringLiteral("secret")));

    QNetworkAccessManager nam;
    QNetworkRequest request(QUrl(QStringLiteral("http://127.0.0.1:%1/v1/assistant/messages")
                                 .arg(port)));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("application/json"));
    request.setRawHeader("Authorization", QByteArrayLiteral("Bearer secret"));
    QNetworkReply *reply = nam.post(request, QByteArrayLiteral(
        "{\"id\":\"http-1\",\"text\":\"estado\"}"));
    QEventLoop loop;
    connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    QCOMPARE(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 202);
    const QVariantMap result = QJsonDocument::fromJson(reply->readAll()).object().toVariantMap();
    QVERIFY(result.value(QStringLiteral("ok")).toBool());
    QCOMPARE(result.value(QStringLiteral("id")).toString(), QStringLiteral("http-1"));
    reply->deleteLater();

    QNetworkRequest historyRequest(QUrl(QStringLiteral(
        "http://127.0.0.1:%1/v1/assistant/messages?include_history=1").arg(port)));
    historyRequest.setRawHeader("Authorization", QByteArrayLiteral("Bearer secret"));
    QNetworkReply *historyReply = nam.get(historyRequest);
    QEventLoop historyLoop;
    connect(historyReply, &QNetworkReply::finished, &historyLoop, &QEventLoop::quit);
    historyLoop.exec();
    QCOMPARE(historyReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 200);
    const QVariantMap history = QJsonDocument::fromJson(historyReply->readAll())
                                    .object().toVariantMap();
    QCOMPARE(history.value(QStringLiteral("messages")).toList().size(), 1);
    QCOMPARE(history.value(QStringLiteral("messages")).toList().first().toMap()
                 .value(QStringLiteral("status")).toString(), QStringLiteral("queued"));
    historyReply->deleteLater();
}

void AssistantRuntimeTests::acceptsOnlyAuthorizedReadOnlyProactiveWebhooks()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    ProactiveCoordinator coordinator(temporary.filePath(QStringLiteral("proactive.sqlite")));
    QVERIFY(coordinator.ready());
    QVERIFY(coordinator.setGloballyEnabled(true));
    const QVariantMap responsibility = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Webhook local")},
        {QStringLiteral("objective"), QStringLiteral("Aceptar eventos de una fuente autorizada.")},
        {QStringLiteral("mode"), QStringLiteral("bounded")},
        {QStringLiteral("sources"), QVariantList{QVariantMap{
            {QStringLiteral("sourceId"), QStringLiteral("local-reminders")},
            {QStringLiteral("type"), QStringLiteral("local")},
            {QStringLiteral("accountId"), QStringLiteral("local")},
            {QStringLiteral("resourceId"), QStringLiteral("")},
            {QStringLiteral("enabled"), true},
            {QStringLiteral("authorized"), true}}}}});
    QVERIFY2(responsibility.value(QStringLiteral("ok")).toBool(),
             qPrintable(responsibility.value(QStringLiteral("error")).toString()));

    AssistantRuntime runtime;
    runtime.setProactiveEventHandler([&coordinator](const QVariantMap &event) {
        return coordinator.ingestEvent(event);
    });
    QTcpServer probe;
    QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
    const quint16 port = probe.serverPort();
    probe.close();
    QVERIFY(runtime.start(port, QStringLiteral("webhook-secret")));

    QNetworkAccessManager nam;
    const auto post = [&nam, port](const QJsonObject &body, const QByteArray &token) {
        QNetworkRequest request(QUrl(QStringLiteral("http://127.0.0.1:%1/v1/proactive/events")
                                     .arg(port)));
        request.setHeader(QNetworkRequest::ContentTypeHeader,
                          QByteArrayLiteral("application/json"));
        if (!token.isEmpty())
            request.setRawHeader("Authorization", QByteArrayLiteral("Bearer ") + token);
        QNetworkReply *reply = nam.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
        QEventLoop loop;
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        loop.exec();
        QVariantMap result = QJsonDocument::fromJson(reply->readAll()).object().toVariantMap();
        result.insert(QStringLiteral("httpStatus"),
                      reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt());
        reply->deleteLater();
        return result;
    };
    const auto event = [&responsibility](const QString &key) {
        return QJsonObject{
            {QStringLiteral("responsibilityId"), responsibility.value(QStringLiteral("id")).toString()},
            {QStringLiteral("sourceId"), QStringLiteral("local-reminders")},
            {QStringLiteral("accountId"), QStringLiteral("local")},
            {QStringLiteral("resourceId"), QStringLiteral("")},
            {QStringLiteral("dedupeKey"), key},
            {QStringLiteral("kind"), QStringLiteral("local.reminder_due")},
            {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
            {QStringLiteral("evidence"), QJsonObject{
                {QStringLiteral("title"), QStringLiteral("Revisar vencimiento")},
                {QStringLiteral("dueAt"), QStringLiteral("2026-12-09T00:00:00Z")}}}};
    };

    const QVariantMap unauthorized = post(event(QStringLiteral("webhook-unauthorized")), {});
    QCOMPARE(unauthorized.value(QStringLiteral("httpStatus")).toInt(), 401);
    QCOMPARE(coordinator.jobs().size(), 0);

    const QJsonObject acceptedEvent = event(QStringLiteral("webhook-accepted"));
    const QVariantMap accepted = post(acceptedEvent, QByteArrayLiteral("webhook-secret"));
    QCOMPARE(accepted.value(QStringLiteral("httpStatus")).toInt(), 202);
    QVERIFY(accepted.value(QStringLiteral("ok")).toBool());
    QCOMPARE(accepted.value(QStringLiteral("decision")).toString(),
             QStringLiteral("queue_bounded_read_only"));
    QCOMPARE(coordinator.jobs().size(), 1);

    const QVariantMap duplicate = post(acceptedEvent, QByteArrayLiteral("webhook-secret"));
    QCOMPARE(duplicate.value(QStringLiteral("httpStatus")).toInt(), 200);
    QVERIFY(duplicate.value(QStringLiteral("duplicate")).toBool());
    QCOMPARE(coordinator.jobs().size(), 1);

    QJsonObject wrongGrant = event(QStringLiteral("webhook-wrong-grant"));
    wrongGrant.insert(QStringLiteral("resourceId"), QStringLiteral("other"));
    const QVariantMap rejectedGrant = post(wrongGrant, QByteArrayLiteral("webhook-secret"));
    QCOMPARE(rejectedGrant.value(QStringLiteral("httpStatus")).toInt(), 400);
    QCOMPARE(rejectedGrant.value(QStringLiteral("error")).toString(),
             QStringLiteral("source_not_authorized"));
    QCOMPARE(coordinator.jobs().size(), 1);

    QJsonObject writeAction = event(QStringLiteral("webhook-write"));
    writeAction.insert(QStringLiteral("actionClass"), QStringLiteral("external_write"));
    QCOMPARE(post(writeAction, QByteArrayLiteral("webhook-secret"))
                 .value(QStringLiteral("httpStatus")).toInt(), 400);

    QJsonObject unknownField = event(QStringLiteral("webhook-extra-field"));
    unknownField.insert(QStringLiteral("tool"), QStringLiteral("shell"));
    QCOMPARE(post(unknownField, QByteArrayLiteral("webhook-secret"))
                 .value(QStringLiteral("httpStatus")).toInt(), 400);

    QJsonObject oversized = event(QStringLiteral("webhook-oversized"));
    QJsonObject largeEvidence = oversized.value(QStringLiteral("evidence")).toObject();
    largeEvidence.insert(QStringLiteral("summary"), QString(17000, QLatin1Char('x')));
    oversized.insert(QStringLiteral("evidence"), largeEvidence);
    QCOMPARE(post(oversized, QByteArrayLiteral("webhook-secret"))
                 .value(QStringLiteral("httpStatus")).toInt(), 413);

    coordinator.setPrivacySuppressed(true);
    QJsonObject privateModeEvent = event(QStringLiteral("webhook-privacy-mode"));
    QCOMPARE(post(privateModeEvent, QByteArrayLiteral("webhook-secret"))
                 .value(QStringLiteral("httpStatus")).toInt(), 403);
}

QTEST_MAIN(AssistantRuntimeTests)
#include "test_assistant_runtime.moc"
