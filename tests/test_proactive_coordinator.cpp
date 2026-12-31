#include <QtTest>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSemaphore>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QThread>
#include <QUuid>
#include <memory>

#include "core/assistant/ProactiveActions.h"
#include "core/assistant/ProactiveCoordinator.h"

class ProactiveCoordinatorTests final : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void rejectsInvalidResponsibilitiesAndUnverifiedSources();
    void persistsResponsibilitiesAndModeVersions();
    void eventAgePolicyIsBoundedAndDiscardsOldEvents();
    void staleQueuedEventsAreDiscardedBeforeClaim();
    void responsibilityPlanStagesAreValidatedVersionedAndPersistent();
    void responsePreferencesAreValidatedVersionedAndPersisted();
    void contextGraphIsValidatedVersionedPersistentAndScoped();
    void memoryRecallBudgetIsValidatedAndPersistent();
    void responsibilityDeliveryChannelsAreValidatedAndVersioned();
    void enforcesAuthorizedSourceAndDeduplicatesEvents();
    void acceptsBoundedGithubReleaseGrantAndReportsItsHealth();
    void sourceGrantCatalogListsExactScopeAndRevokesIndividually();
    void localFileGrantRequiresCanonicalScopeAndRevalidatesEvents();
    void evidenceLinksRequireSafeHttps();
    void fansOutOnlyToResponsibilitiesWithExactSourceGrants();
    void priorityTriageRanksExplicitDueDatesWithExplanation();
    void claimsSeriousLookingEventsFirst();
    void dateProvenanceRequiresAnExplicitAuthorizedDueSource();
    void scheduledTriggersRequireGrantAndDeduplicateByLocalDay();
    void cronTriggersValidateGrantAndCatchUpOnce();
    void scheduleCatchUpWindowsAreConfigurableAndBounded();
    void cronTriggersDistinguishRepeatedDstMinuteAndSkipSpringGap();
    void policyModesDoNotPromoteWritesToAutomaticJobs();
    void versionedScenarioCorpusMatchesLedgerPolicy();
    void boundsPersistentBacklogAndRejectsNewEvents();
    void leasesCheckpointAndExpireToUncertainWithoutRetry();
    void safeReadOnlyCheckpointResumesOnlyWithinBoundedAttempts();
    void startupRecoversExpiredLeasesWithGlobalGateDisabled();
    void restartAndConcurrentInstancesDoNotReplayOrDoubleClaim();
    void queueAdmissionFailuresRetryWithBackoffThenQuarantine();
    void quarantinedJobRequiresExplicitRetryAndCurrentGrants();
    void personalMemoryEvidenceRevalidatesResponsibilityAndPrivacy();
    void claimedJobsReturnEvidenceAndCanBeTerminatedSafely();
    void computePlacementLeavesMismatchedJobsQueued();
    void deferAndCancelOnlyPendingJobs();
    void pauseAndRevokeStopFutureWorkAndInvalidateWorkers();
    void revokingSourceGrantCancelsItsPendingWork();
    void sourceGrantExpiryIsValidatedAndStopsIngestion();
    void approvalsArePayloadBoundExpiringAndSingleUse();
    void proposalLineIsParsedStrictlyAndRemoved();
    void actionsRunOnlyWithTheExactCurrentApproval();
    void actionsSurviveRestartWithoutRunningTwice();
    void jobFeedbackPersistsAndExpiresWithResponsibilityRetention();
    void migratesSchemaV4ToV5WithFeedbackAvailable();
    void retentionRedactsOldDetailsAndPreservesDedupe();
    void migratesLegacyDedupeKeysAndRetentionDefaults();
    void enforcesPerResponsibilityStorageBudget();
    void sourceCursorsAndDeliveriesPersistIdempotently();
    void sourceStatusRequiresExactGrantAndKeepsLastSuccessOnFailure();
    void sourceHealthShowsFreshnessErrorsAndGrantExpiry();
    void globalKillSwitchStopsQueuedWorkAndApprovals();

private:
    QString databasePath() const;
    QVariantMap source() const;
    QString create(ProactiveCoordinator &coordinator, const QString &mode = QStringLiteral("bounded"),
                   bool includeSource = true, int retentionDays = 90, int storageMb = 0,
                   const QString &preferredPlacement = QStringLiteral("auto"),
                   int sourceGrantLifetimeMs = 0, int maxEventAgeDays = 30);
    QVariantMap ingest(ProactiveCoordinator &coordinator, const QString &responsibilityId,
                       const QString &dedupeKey, const QString &actionClass = QStringLiteral("read_only"),
                       const QString &accountId = QStringLiteral("user@example.test"),
                       const QString &resourceId = QStringLiteral("inbox"),
                       int eventAgeDays = 0);
    QString jobState(const ProactiveCoordinator &coordinator, const QString &jobId) const;

    std::unique_ptr<QTemporaryDir> m_temp;
};

void ProactiveCoordinatorTests::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
}

void ProactiveCoordinatorTests::init()
{
    m_temp = std::make_unique<QTemporaryDir>();
    QVERIFY(m_temp->isValid());
}

QString ProactiveCoordinatorTests::databasePath() const
{
    return m_temp->filePath(QStringLiteral("ingi/proactive.sqlite"));
}

QVariantMap ProactiveCoordinatorTests::source() const
{
    return {{QStringLiteral("sourceId"), QStringLiteral("gmail-primary")},
            {QStringLiteral("type"), QStringLiteral("gmail")},
            {QStringLiteral("accountId"), QStringLiteral("user@example.test")},
            {QStringLiteral("resourceId"), QStringLiteral("inbox")},
            {QStringLiteral("enabled"), true},
            {QStringLiteral("authorized"), true}};
}

QString ProactiveCoordinatorTests::create(ProactiveCoordinator &coordinator,
                                           const QString &mode, bool includeSource, int retentionDays,
                                           int storageMb, const QString &preferredPlacement,
                                           int sourceGrantLifetimeMs, int maxEventAgeDays)
{
    if (!coordinator.globallyEnabled()) coordinator.setGloballyEnabled(true);
    QVariantMap spec{{QStringLiteral("title"), QStringLiteral("Seguimiento profesional")},
                      {QStringLiteral("objective"), QStringLiteral("Detectar cambios relevantes y preparar el próximo paso con evidencia.")},
                      {QStringLiteral("successCriteria"), QStringLiteral("Cada aviso incluye su fuente y no ejecuta escrituras sin aprobación.")},
                      {QStringLiteral("mode"), mode},
                      {QStringLiteral("retentionDays"), retentionDays},
                      {QStringLiteral("maxEventAgeDays"), maxEventAgeDays},
                      {QStringLiteral("budgets"), QVariantMap{
                           {QStringLiteral("wallSeconds"), 300},
                           {QStringLiteral("tokens"), 0},
                           {QStringLiteral("tools"), 0},
                           {QStringLiteral("storageMb"), storageMb}}},
                      {QStringLiteral("computePolicy"), QVariantMap{{QStringLiteral("preferred"), preferredPlacement}}}};
    if (includeSource) {
        QVariantMap grant = source();
        if (sourceGrantLifetimeMs > 0)
            grant.insert(QStringLiteral("expiresAtUtc"),
                         QDateTime::currentDateTimeUtc().addMSecs(sourceGrantLifetimeMs)
                             .toString(Qt::ISODateWithMs));
        spec.insert(QStringLiteral("sources"), QVariantList{grant});
    }
    const QVariantMap result = coordinator.createResponsibility(spec);
    return result.value(QStringLiteral("id")).toString();
}

QVariantMap ProactiveCoordinatorTests::ingest(ProactiveCoordinator &coordinator,
                                               const QString &responsibilityId,
                                               const QString &dedupeKey,
                                               const QString &actionClass,
                                               const QString &accountId,
                                               const QString &resourceId,
                                               int eventAgeDays)
{
    const QDateTime occurredAt = QDateTime::currentDateTimeUtc().addDays(-eventAgeDays);
    return coordinator.ingestEvent({
        {QStringLiteral("responsibilityId"), responsibilityId},
        {QStringLiteral("sourceId"), QStringLiteral("gmail-primary")},
        {QStringLiteral("accountId"), accountId},
        {QStringLiteral("resourceId"), resourceId},
        {QStringLiteral("sourceVersion"), QStringLiteral("history-19")},
        {QStringLiteral("dedupeKey"), dedupeKey},
        {QStringLiteral("occurredAtUtc"), occurredAt.toString(Qt::ISODateWithMs)},
        {QStringLiteral("kind"), QStringLiteral("mail_change")},
        {QStringLiteral("actionClass"), actionClass},
        {QStringLiteral("evidence"), QVariantMap{{QStringLiteral("title"), QStringLiteral("Cambio de agenda")},
                                                  {QStringLiteral("uri"), QStringLiteral("https://example.test/item?token=do-not-store")},
                                                  {QStringLiteral("body"), QStringLiteral("must not be stored")},
                                                  {QStringLiteral("summary"), QStringLiteral("Hay una novedad")}}}});
}

QString ProactiveCoordinatorTests::jobState(const ProactiveCoordinator &coordinator,
                                             const QString &jobId) const
{
    for (const QVariant &value : coordinator.jobs()) {
        const QVariantMap row = value.toMap();
        if (row.value(QStringLiteral("id")).toString() == jobId)
            return row.value(QStringLiteral("state")).toString();
    }
    return {};
}

void ProactiveCoordinatorTests::rejectsInvalidResponsibilitiesAndUnverifiedSources()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY2(coordinator.ready(), qPrintable(coordinator.storageError()));
    QVERIFY(!coordinator.globallyEnabled());
    QVERIFY(coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Sin objetivo")},
        {QStringLiteral("objective"), QString()},
        {QStringLiteral("mode"), QStringLiteral("observe")}})
        .value(QStringLiteral("ok")).toBool() == false);
    const QVariantMap badSource{{QStringLiteral("sourceId"), QStringLiteral("mail")},
                                {QStringLiteral("type"), QStringLiteral("gmail")},
                                {QStringLiteral("enabled"), true},
                                {QStringLiteral("authorized"), false}};
    const QVariantMap badGrant = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Seguimiento")},
        {QStringLiteral("objective"), QStringLiteral("Observar sólo una fuente autorizada.")},
        {QStringLiteral("sources"), QVariantList{badSource}}});
    QVERIFY(!badGrant.value(QStringLiteral("ok")).toBool());
    const QVariantMap badZone = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Seguimiento")},
        {QStringLiteral("objective"), QStringLiteral("Rechazar zonas horarias no válidas.")},
        {QStringLiteral("timeZone"), QStringLiteral("Not/A_Zone")}});
    QVERIFY(!badZone.value(QStringLiteral("ok")).toBool());
}

void ProactiveCoordinatorTests::persistsResponsibilitiesAndModeVersions()
{
    QString id;
    {
        ProactiveCoordinator coordinator(databasePath());
        QVERIFY(coordinator.ready());
        id = create(coordinator, QStringLiteral("observe"));
        QVERIFY(!id.isEmpty());
        const QVariantMap original = coordinator.responsibilities().first().toMap();
        QCOMPARE(original.value(QStringLiteral("state")).toString(), QStringLiteral("active"));
        QCOMPARE(original.value(QStringLiteral("mode")).toString(), QStringLiteral("observe"));
        QCOMPARE(original.value(QStringLiteral("maxEventAgeDays")).toInt(), 30);
        QCOMPARE(original.value(QStringLiteral("computePolicy")).toMap()
                     .value(QStringLiteral("preferred")).toString(), QStringLiteral("auto"));
        QCOMPARE(original.value(QStringLiteral("version")).toInt(), 1);
        QVERIFY(coordinator.updateProgress(id, QStringLiteral("Leí 3 fuentes."),
                                           QStringLiteral("Revisar el plazo confirmado.")));
        QVERIFY(coordinator.setResponsibilityMode(id, QStringLiteral("propose")));
        const QVariantMap updated = coordinator.responsibilities().first().toMap();
        QCOMPARE(updated.value(QStringLiteral("version")).toInt(), 3);
        QCOMPARE(updated.value(QStringLiteral("progress")).toString(), QStringLiteral("Leí 3 fuentes."));
    }
    ProactiveCoordinator recovered(databasePath());
    QVERIFY(recovered.ready());
    QCOMPARE(recovered.responsibilities().size(), 1);
    QCOMPARE(recovered.responsibilities().first().toMap().value(QStringLiteral("id")).toString(), id);
    QVERIFY(recovered.setResponsibilityPaused(id, true));
    QCOMPARE(recovered.responsibilities().first().toMap().value(QStringLiteral("state")).toString(),
             QStringLiteral("paused"));
    QVERIFY(recovered.revokeResponsibility(id, QStringLiteral("El usuario revocó este seguimiento.")));
    QVERIFY(!recovered.setResponsibilityPaused(id, false));
}

void ProactiveCoordinatorTests::responsibilityPlanStagesAreValidatedVersionedAndPersistent()
{
    const auto stage = [](const QString &stageId, const QString &title, const QString &state,
                          const QString &preconditions, const QString &verificationCriteria,
                          const QString &preconditionEvidence = QString(),
                          const QString &verificationEvidence = QString(),
                          const QString &checkpointNote = QString()) {
        return QVariantMap{{QStringLiteral("id"), stageId},
                           {QStringLiteral("title"), title},
                           {QStringLiteral("state"), state},
                           {QStringLiteral("preconditions"), preconditions},
                           {QStringLiteral("verificationCriteria"), verificationCriteria},
                           {QStringLiteral("preconditionEvidence"), preconditionEvidence},
                           {QStringLiteral("verificationEvidence"), verificationEvidence},
                           {QStringLiteral("checkpointNote"), checkpointNote}};
    };
    QString id;
    QVariantList stages{
        stage(QStringLiteral("stage-research"), QStringLiteral("Revisar evidencia"),
              QStringLiteral("pending"), QStringLiteral("La fuente tiene autorización vigente."),
              QStringLiteral("La evidencia está citada.")),
        stage(QString(), QStringLiteral("Preparar borrador"), QStringLiteral("pending"),
              QString(), QString())};
    QVariantList completedDraft;
    {
        ProactiveCoordinator coordinator(databasePath());
        QVERIFY(coordinator.ready());
        id = create(coordinator);
        QVERIFY(!id.isEmpty());
        QVariantMap responsibility = coordinator.responsibilities().constFirst().toMap();
        QCOMPARE(responsibility.value(QStringLiteral("planStages")).toList().size(), 0);
        QCOMPARE(responsibility.value(QStringLiteral("version")).toInt(), 1);

        QVERIFY(!coordinator.setResponsibilityPlanStages(id, stages, 0));
        QVERIFY(!coordinator.setResponsibilityPlanStages(id, stages, 2));
        QVERIFY(coordinator.setResponsibilityPlanStages(id, stages, 1));
        responsibility = coordinator.responsibilities().constFirst().toMap();
        QCOMPARE(responsibility.value(QStringLiteral("version")).toInt(), 2);
        const QVariantList saved = responsibility.value(QStringLiteral("planStages")).toList();
        QCOMPARE(saved.size(), 2);
        const QVariantMap first = saved.at(0).toMap();
        const QVariantMap second = saved.at(1).toMap();
        QCOMPARE(first.value(QStringLiteral("title")).toString(), QStringLiteral("Revisar evidencia"));
        QCOMPARE(first.value(QStringLiteral("state")).toString(), QStringLiteral("pending"));
        QCOMPARE(first.value(QStringLiteral("preconditions")).toString(),
                 QStringLiteral("La fuente tiene autorización vigente."));
        QVERIFY(!second.value(QStringLiteral("id")).toString().isEmpty());
        const QVariantMap firstDraft = stage(first.value(QStringLiteral("id")).toString(),
            first.value(QStringLiteral("title")).toString(), first.value(QStringLiteral("state")).toString(),
            first.value(QStringLiteral("preconditions")).toString(),
            first.value(QStringLiteral("verificationCriteria")).toString());
        const QVariantMap secondPending = stage(second.value(QStringLiteral("id")).toString(),
            second.value(QStringLiteral("title")).toString(), QStringLiteral("pending"),
            QString(), QString());
        const QVariantList savedDraft{firstDraft, secondPending};
        QVERIFY(coordinator.setResponsibilityPlanStages(id, savedDraft, 2));
        QCOMPARE(coordinator.responsibilities().constFirst().toMap()
                     .value(QStringLiteral("version")).toInt(), 2);

        QVariantList transition = savedDraft;
        QVariantMap firstStage = transition.at(0).toMap();
        firstStage.insert(QStringLiteral("state"), QStringLiteral("in_progress"));
        transition[0] = firstStage;
        QVERIFY(!coordinator.setResponsibilityPlanStages(id, transition, 2));
        firstStage.insert(QStringLiteral("preconditionEvidence"),
                          QStringLiteral("Grant exacto vigente; precondición revisada."));
        firstStage.insert(QStringLiteral("checkpointNote"),
                          QStringLiteral("Encontré la fuente autorizada; falta contrastar la evidencia."));
        transition[0] = firstStage;
        firstStage.insert(QStringLiteral("state"), QStringLiteral("completed"));
        firstStage.insert(QStringLiteral("verificationEvidence"),
                          QStringLiteral("La evidencia está citada."));
        transition[0] = firstStage;
        QVERIFY(!coordinator.setResponsibilityPlanStages(id, transition, 2));
        firstStage.insert(QStringLiteral("state"), QStringLiteral("in_progress"));
        firstStage.insert(QStringLiteral("verificationEvidence"), QString());
        transition[0] = firstStage;
        QVERIFY(coordinator.setResponsibilityPlanStages(id, transition, 2));
        QCOMPARE(coordinator.responsibilities().constFirst().toMap()
                     .value(QStringLiteral("version")).toInt(), 3);
        const QVariantMap started = coordinator.responsibilities().constFirst().toMap()
                                        .value(QStringLiteral("planStages")).toList().at(0).toMap();
        QVERIFY(!started.value(QStringLiteral("preconditionsReviewedAtUtc")).toString().isEmpty());
        QVERIFY(!started.value(QStringLiteral("checkpointAtUtc")).toString().isEmpty());
        QCOMPARE(started.value(QStringLiteral("checkpointNote")).toString(),
                 QStringLiteral("Encontré la fuente autorizada; falta contrastar la evidencia."));
        QVariantMap changedPreconditions = stage(QStringLiteral("stage-research"),
            QStringLiteral("Revisar evidencia"), QStringLiteral("in_progress"),
            QStringLiteral("La cuenta y el recurso siguen autorizados."),
            QStringLiteral("La evidencia está citada."),
            QStringLiteral("Grant exacto vigente; precondición revisada."));
        QVERIFY(!coordinator.setResponsibilityPlanStages(id,
            QVariantList{changedPreconditions, secondPending}, 3));

        firstStage = stage(QStringLiteral("stage-research"), QStringLiteral("Revisar evidencia"),
                           QStringLiteral("completed"),
                           QStringLiteral("La fuente tiene autorización vigente."),
                           QStringLiteral("La evidencia está citada."),
                           QStringLiteral("Grant exacto vigente; precondición revisada."),
                           QString(),
                           QStringLiteral("Resultado preparado; retomar verificación final."));
        QVERIFY(!coordinator.setResponsibilityPlanStages(id,
            QVariantList{firstStage, secondPending}, 3));
        firstStage.insert(QStringLiteral("verificationEvidence"),
                          QStringLiteral("La revisión contiene la referencia esperada."));
        QVERIFY(coordinator.setResponsibilityPlanStages(id,
            QVariantList{firstStage, secondPending}, 3));
        QCOMPARE(coordinator.responsibilities().constFirst().toMap()
                     .value(QStringLiteral("version")).toInt(), 4);
        const QVariantList completedStages = coordinator.responsibilities().constFirst().toMap()
                                                 .value(QStringLiteral("planStages")).toList();
        const QVariantMap completed = completedStages.at(0).toMap();
        QVERIFY(!completed.value(QStringLiteral("verifiedAtUtc")).toString().isEmpty());
        completedDraft = {
            stage(QStringLiteral("stage-research"), QStringLiteral("Revisar evidencia"),
                  QStringLiteral("completed"),
                  QStringLiteral("La fuente tiene autorización vigente."),
                  QStringLiteral("La evidencia está citada."),
                  QStringLiteral("Grant exacto vigente; precondición revisada."),
                  QStringLiteral("La revisión contiene la referencia esperada."),
                  QStringLiteral("Resultado preparado; retomar verificación final.")),
            secondPending};
        QVERIFY(coordinator.setResponsibilityPlanStages(id, completedDraft, 4));
        QCOMPARE(coordinator.responsibilities().constFirst().toMap()
                     .value(QStringLiteral("version")).toInt(), 4);

        QVariantList invalid = stages;
        invalid[0] = stage(QStringLiteral("duplicate"), QStringLiteral("Uno"),
                           QStringLiteral("pending"), QString(), QString());
        invalid[1] = stage(QStringLiteral("duplicate"), QStringLiteral("Dos"),
                           QStringLiteral("pending"), QString(), QString());
        QVERIFY(!coordinator.setResponsibilityPlanStages(id, invalid, 4));
        invalid = {stage(QStringLiteral("bad-state"), QStringLiteral("Etapa"),
                         QStringLiteral("running"), QString(), QString())};
        QVERIFY(!coordinator.setResponsibilityPlanStages(id, invalid, 4));
        invalid = {stage(QStringLiteral("empty-title"), QStringLiteral("  "),
                         QStringLiteral("pending"), QString(), QString())};
        QVERIFY(!coordinator.setResponsibilityPlanStages(id, invalid, 4));
        invalid = {stage(QStringLiteral("long-title"), QString(161, QLatin1Char('x')),
                         QStringLiteral("pending"), QString(), QString())};
        QVERIFY(!coordinator.setResponsibilityPlanStages(id, invalid, 4));
        invalid = {stage(QStringLiteral("bad/id"), QStringLiteral("Etapa"),
                         QStringLiteral("pending"), QString(), QString())};
        QVERIFY(!coordinator.setResponsibilityPlanStages(id, invalid, 4));
        QVariantMap extra = stage(QStringLiteral("extra"), QStringLiteral("Etapa"),
                                  QStringLiteral("pending"), QString(), QString());
        extra.insert(QStringLiteral("tool"), QStringLiteral("write_file"));
        invalid = {extra};
        QVERIFY(!coordinator.setResponsibilityPlanStages(id, invalid, 4));
        invalid.clear();
        for (int i = 0; i < 33; ++i)
            invalid.append(stage(QStringLiteral("s%1").arg(i),
                                 QStringLiteral("Etapa %1").arg(i),
                                 QStringLiteral("pending"), QString(), QString()));
        QVERIFY(!coordinator.setResponsibilityPlanStages(id, invalid, 4));
        QVariantList deletingCompletedStage{secondPending};
        QVERIFY(!coordinator.setResponsibilityPlanStages(id, deletingCompletedStage, 4));

        QVERIFY(coordinator.updateProgress(id, QStringLiteral("Actualizado"), QString()));
        QVERIFY(!coordinator.setResponsibilityPlanStages(id, completedDraft, 4));
    }
    ProactiveCoordinator recovered(databasePath());
    QVERIFY(recovered.ready());
    const QVariantMap persisted = recovered.responsibilities().constFirst().toMap();
    QCOMPARE(persisted.value(QStringLiteral("id")).toString(), id);
    const QVariantList persistedStages = persisted.value(QStringLiteral("planStages")).toList();
    QCOMPARE(persistedStages.size(), 2);
    QCOMPARE(persistedStages.at(0).toMap().value(QStringLiteral("state")).toString(),
             QStringLiteral("completed"));
    QCOMPARE(persistedStages.at(0).toMap().value(QStringLiteral("verificationEvidence")).toString(),
             QStringLiteral("La revisión contiene la referencia esperada."));
    QCOMPARE(persistedStages.at(0).toMap().value(QStringLiteral("checkpointNote")).toString(),
             QStringLiteral("Resultado preparado; retomar verificación final."));
    QVERIFY(!persistedStages.at(0).toMap().value(QStringLiteral("checkpointAtUtc")).toString().isEmpty());
    QVERIFY(recovered.revokeResponsibility(id, QStringLiteral("revocado por prueba")));
    const int revokedVersion = recovered.responsibilities().constFirst().toMap()
                                   .value(QStringLiteral("version")).toInt();
    QVERIFY(!recovered.setResponsibilityPlanStages(id, completedDraft, revokedVersion));
}

void ProactiveCoordinatorTests::eventAgePolicyIsBoundedAndDiscardsOldEvents()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY(coordinator.ready());

    for (const QVariant invalid : {QVariant(0), QVariant(3651), QVariant(7.5),
                                   QVariant(QStringLiteral("7"))}) {
        const QVariantMap rejected = coordinator.createResponsibility({
            {QStringLiteral("title"), QStringLiteral("Política inválida")},
            {QStringLiteral("objective"), QStringLiteral("No aceptar un límite de edad inválido.")},
            {QStringLiteral("mode"), QStringLiteral("bounded")},
            {QStringLiteral("maxEventAgeDays"), invalid},
            {QStringLiteral("sources"), QVariantList{source()}}});
        QVERIFY(!rejected.value(QStringLiteral("ok")).toBool());
        QCOMPARE(rejected.value(QStringLiteral("error")).toString(),
                 QStringLiteral("event_age_policy_invalid"));
    }

    const QString id = create(coordinator, QStringLiteral("bounded"), true, 90, 0,
                              QStringLiteral("auto"), 0, 7);
    QVERIFY(!id.isEmpty());
    const QVariantMap stale = ingest(coordinator, id, QStringLiteral("mail-older-than-policy"),
                                      QStringLiteral("local_analysis"),
                                      QStringLiteral("user@example.test"), QStringLiteral("inbox"), 8);
    QVERIFY(stale.value(QStringLiteral("ok")).toBool());
    QCOMPARE(stale.value(QStringLiteral("decision")).toString(), QStringLiteral("discard"));
    QCOMPARE(stale.value(QStringLiteral("reason")).toString(), QStringLiteral("event_too_old"));
    QCOMPARE(stale.value(QStringLiteral("jobState")).toString(), QStringLiteral("discarded"));
    const QString staleJobId = stale.value(QStringLiteral("jobId")).toString();
    QCOMPARE(jobState(coordinator, staleJobId), QStringLiteral("discarded"));
    bool staleReasonVisible = false;
    for (const QVariant &value : coordinator.jobs()) {
        const QVariantMap job = value.toMap();
        if (job.value(QStringLiteral("id")).toString() == staleJobId)
            staleReasonVisible = job.value(QStringLiteral("detail")).toString()
                == QLatin1String("event_too_old");
    }
    QVERIFY(staleReasonVisible);

    const QVariantMap recent = ingest(coordinator, id, QStringLiteral("mail-within-policy"));
    QVERIFY(recent.value(QStringLiteral("ok")).toBool());
    QCOMPARE(recent.value(QStringLiteral("jobState")).toString(), QStringLiteral("queued"));
    const QVariantMap duplicate = ingest(coordinator, id,
        QStringLiteral("mail-older-than-policy"), QStringLiteral("local_analysis"),
        QStringLiteral("user@example.test"), QStringLiteral("inbox"), 8);
    QVERIFY(duplicate.value(QStringLiteral("duplicate")).toBool());
}

void ProactiveCoordinatorTests::staleQueuedEventsAreDiscardedBeforeClaim()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString id = create(coordinator, QStringLiteral("bounded"), true, 90, 0,
                              QStringLiteral("auto"), 0, 7);
    QVERIFY(!id.isEmpty());
    const QVariantMap accepted = ingest(coordinator, id, QStringLiteral("queued-before-suspension"));
    QVERIFY(accepted.value(QStringLiteral("ok")).toBool());
    const QString jobId = accepted.value(QStringLiteral("jobId")).toString();
    const QString eventId = accepted.value(QStringLiteral("eventId")).toString();

    const QString connectionName = QStringLiteral("stale_queued_event_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        db.setDatabaseName(databasePath());
        QVERIFY(db.open());
        QSqlQuery select(db);
        select.prepare(QStringLiteral("SELECT event_json FROM events WHERE id=:id"));
        select.bindValue(QStringLiteral(":id"), eventId);
        QVERIFY(select.exec() && select.next());
        QJsonObject event = QJsonDocument::fromJson(select.value(0).toString().toUtf8()).object();
        event.insert(QStringLiteral("occurredAtUtc"),
                     QDateTime::currentDateTimeUtc().addDays(-8).toString(Qt::ISODateWithMs));
        QSqlQuery update(db);
        update.prepare(QStringLiteral("UPDATE events SET event_json=:json WHERE id=:id"));
        update.bindValue(QStringLiteral(":json"), QString::fromUtf8(
            QJsonDocument(event).toJson(QJsonDocument::Compact)));
        update.bindValue(QStringLiteral(":id"), eventId);
        QVERIFY(update.exec());
        db.close();
    }
    QSqlDatabase::removeDatabase(connectionName);

    QVERIFY(coordinator.claimNextJob(QStringLiteral("resume-worker"), 60000,
                                     QStringLiteral("cpu")).isEmpty());
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("discarded"));
    QString decisionReason;
    for (const QVariant &value : coordinator.decisions(id)) {
        const QVariantMap decision = value.toMap();
        if (decision.value(QStringLiteral("eventId")).toString() == eventId
            && decision.value(QStringLiteral("action")).toString() == QLatin1String("discard"))
            decisionReason = decision.value(QStringLiteral("reason")).toString();
    }
    QCOMPARE(decisionReason, QStringLiteral("event_too_old"));
}

void ProactiveCoordinatorTests::responsibilityDeliveryChannelsAreValidatedAndVersioned()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY(coordinator.ready());
    const QString id = create(coordinator);
    QVERIFY(!id.isEmpty());

    QVariantMap responsibility = coordinator.responsibilities().constFirst().toMap();
    QVariantMap channels = responsibility.value(QStringLiteral("deliveryChannels")).toMap();
    QCOMPARE(channels.value(QStringLiteral("inApp")).toBool(), true);
    QCOMPARE(channels.value(QStringLiteral("push")).toBool(), false);
    QCOMPARE(channels.value(QStringLiteral("voice")).toBool(), false);
    QCOMPARE(responsibility.value(QStringLiteral("version")).toInt(), 1);

    QVERIFY(coordinator.setResponsibilityDeliveryChannels(
        id, {{QStringLiteral("voice"), true}}));
    responsibility = coordinator.responsibilities().constFirst().toMap();
    channels = responsibility.value(QStringLiteral("deliveryChannels")).toMap();
    QCOMPARE(channels.value(QStringLiteral("inApp")).toBool(), true);
    QCOMPARE(channels.value(QStringLiteral("push")).toBool(), false);
    QCOMPARE(channels.value(QStringLiteral("voice")).toBool(), true);
    QCOMPARE(responsibility.value(QStringLiteral("version")).toInt(), 2);

    QVERIFY(!coordinator.setResponsibilityDeliveryChannels(
        id, {{QStringLiteral("sms"), true}}));
    QVERIFY(!coordinator.setResponsibilityDeliveryChannels(
        id, {{QStringLiteral("push"), QStringLiteral("yes")}}));
    QVERIFY(coordinator.revokeResponsibility(id, QStringLiteral("revocada para prueba")));
    QVERIFY(!coordinator.setResponsibilityDeliveryChannels(
        id, {{QStringLiteral("voice"), false}}));
}

void ProactiveCoordinatorTests::responsePreferencesAreValidatedVersionedAndPersisted()
{
    const QString path = databasePath();
    QString id;
    {
        ProactiveCoordinator coordinator(path);
        QVERIFY(coordinator.ready());
        id = create(coordinator);
        QVERIFY(!id.isEmpty());

        QVariantMap responsibility = coordinator.responsibilities().constFirst().toMap();
        QCOMPARE(responsibility.value(QStringLiteral("version")).toInt(), 1);
        const QVariantMap originalPermissions =
            responsibility.value(QStringLiteral("permissions")).toMap();
        QVariantMap preferences = responsibility.value(QStringLiteral("responsePreferences")).toMap();
        QCOMPARE(preferences.value(QStringLiteral("language")).toString(), QStringLiteral("app"));
        QCOMPARE(preferences.value(QStringLiteral("detailLevel")).toString(), QStringLiteral("standard"));
        QCOMPARE(preferences.value(QStringLiteral("includeNextSteps")).toBool(), true);

        QVERIFY(!coordinator.setResponsibilityResponsePreferences(
            id, {{QStringLiteral("language"), QStringLiteral("fr")},
                 {QStringLiteral("detailLevel"), QStringLiteral("standard")},
                 {QStringLiteral("includeNextSteps"), true}}, 1));
        QVERIFY(!coordinator.setResponsibilityResponsePreferences(
            id, {{QStringLiteral("language"), QStringLiteral("en")},
                 {QStringLiteral("detailLevel"), QStringLiteral("concise")},
                 {QStringLiteral("includeNextSteps"), QStringLiteral("yes")}}, 1));
        QVERIFY(!coordinator.setResponsibilityResponsePreferences(
            id, {{QStringLiteral("language"), QStringLiteral("en")},
                 {QStringLiteral("detailLevel"), QStringLiteral("concise")},
                 {QStringLiteral("includeNextSteps"), false},
                 {QStringLiteral("enableTools"), true}}, 1));

        QVERIFY(coordinator.setResponsibilityResponsePreferences(
            id, {{QStringLiteral("language"), QStringLiteral("en")},
                 {QStringLiteral("detailLevel"), QStringLiteral("concise")},
                 {QStringLiteral("includeNextSteps"), false}}, 1));
        responsibility = coordinator.responsibilities().constFirst().toMap();
        QCOMPARE(responsibility.value(QStringLiteral("version")).toInt(), 2);
        QCOMPARE(responsibility.value(QStringLiteral("permissions")).toMap(), originalPermissions);
        preferences = responsibility.value(QStringLiteral("responsePreferences")).toMap();
        QCOMPARE(preferences.value(QStringLiteral("language")).toString(), QStringLiteral("en"));
        QCOMPARE(preferences.value(QStringLiteral("detailLevel")).toString(), QStringLiteral("concise"));
        QCOMPARE(preferences.value(QStringLiteral("includeNextSteps")).toBool(), false);

        QVERIFY(!coordinator.setResponsibilityResponsePreferences(
            id, {{QStringLiteral("language"), QStringLiteral("es")},
                 {QStringLiteral("detailLevel"), QStringLiteral("detailed")},
                 {QStringLiteral("includeNextSteps"), true}}, 1));
        QCOMPARE(coordinator.responsibilities().constFirst().toMap()
                     .value(QStringLiteral("responsePreferences")).toMap()
                     .value(QStringLiteral("language")).toString(), QStringLiteral("en"));

        QVERIFY(coordinator.setResponsibilityResponsePreferences(
            id, preferences, 2));
        QCOMPARE(coordinator.responsibilities().constFirst().toMap()
                     .value(QStringLiteral("version")).toInt(), 2);
        QVERIFY(coordinator.updateProgress(id, QStringLiteral("avance"), QStringLiteral("paso")));
        QVERIFY(!coordinator.setResponsibilityResponsePreferences(id, preferences, 2));
        QCOMPARE(coordinator.responsibilities().constFirst().toMap()
                     .value(QStringLiteral("version")).toInt(), 3);

        const QVariantMap invalidCreate = coordinator.createResponsibility({
            {QStringLiteral("title"), QStringLiteral("Idioma inválido")},
            {QStringLiteral("objective"), QStringLiteral("No aceptar preferencias desconocidas.")},
            {QStringLiteral("responsePreferences"), QVariantMap{
                {QStringLiteral("language"), QStringLiteral("fr")}}}});
        QVERIFY(!invalidCreate.value(QStringLiteral("ok")).toBool());
        QCOMPARE(invalidCreate.value(QStringLiteral("error")).toString(),
                 QStringLiteral("response_preferences_invalid"));
    }

    ProactiveCoordinator recovered(path);
    QVERIFY(recovered.ready());
    const QVariantMap restored = recovered.responsibilities().constFirst().toMap();
    QCOMPARE(restored.value(QStringLiteral("id")).toString(), id);
    QCOMPARE(restored.value(QStringLiteral("version")).toInt(), 3);
    const QVariantMap restoredPreferences =
        restored.value(QStringLiteral("responsePreferences")).toMap();
    QCOMPARE(restoredPreferences.value(QStringLiteral("language")).toString(), QStringLiteral("en"));
    QCOMPARE(restoredPreferences.value(QStringLiteral("detailLevel")).toString(), QStringLiteral("concise"));
    QCOMPARE(restoredPreferences.value(QStringLiteral("includeNextSteps")).toBool(), false);
}

void ProactiveCoordinatorTests::contextGraphIsValidatedVersionedPersistentAndScoped()
{
    const QVariantList relations{
        QVariantMap{{QStringLiteral("subjectScope"), QStringLiteral("personal")},
                    {QStringLiteral("subject"), QStringLiteral("Cristian")},
                    {QStringLiteral("predicate"), QStringLiteral("representa")},
                    {QStringLiteral("objectScope"), QStringLiteral("project")},
                    {QStringLiteral("object"), QStringLiteral("Expediente 2026-123")}},
        QVariantMap{{QStringLiteral("subjectScope"), QStringLiteral("project")},
                    {QStringLiteral("subject"), QStringLiteral("Expediente 2026-123")},
                    {QStringLiteral("predicate"), QStringLiteral("gestionado por")},
                    {QStringLiteral("objectScope"), QStringLiteral("project")},
                    {QStringLiteral("object"), QStringLiteral("Estudio Norte")}}};
    const QVariantMap graph{{QStringLiteral("relations"), relations}};
    QString id;
    {
        ProactiveCoordinator coordinator(databasePath());
        const QVariantMap created = coordinator.createResponsibility({
            {QStringLiteral("title"), QStringLiteral("Seguimiento de expediente")},
            {QStringLiteral("objective"), QStringLiteral("Revisar fechas y avances del expediente.")},
            {QStringLiteral("mode"), QStringLiteral("observe")},
            {QStringLiteral("contextGraph"), graph}});
        QVERIFY2(created.value(QStringLiteral("ok")).toBool(),
                 qPrintable(created.value(QStringLiteral("error")).toString()));
        id = created.value(QStringLiteral("id")).toString();
        QVariantMap responsibility = coordinator.responsibilities().first().toMap();
        QVariantMap savedGraph = responsibility.value(QStringLiteral("contextGraph")).toMap();
        QCOMPARE(savedGraph.value(QStringLiteral("entities")).toList().size(), 3);
        QCOMPARE(savedGraph.value(QStringLiteral("relations")).toList().size(), 2);
        const QVariantMap relation = savedGraph.value(QStringLiteral("relations")).toList()
                                         .first().toMap();
        QCOMPARE(relation.value(QStringLiteral("subjectScope")).toString(),
                 QStringLiteral("personal"));
        QCOMPARE(relation.value(QStringLiteral("objectScope")).toString(),
                 QStringLiteral("project"));
        QCOMPARE(relation.value(QStringLiteral("attribution")).toString(),
                 QStringLiteral("user_declared"));

        QVariantList updatedRelations = relations;
        QVariantMap updatedRelation = updatedRelations.at(0).toMap();
        updatedRelation.insert(QStringLiteral("predicate"), QStringLiteral("representa actualmente"));
        updatedRelations[0] = updatedRelation;
        QVERIFY(coordinator.setResponsibilityContextGraph(id,
            {{QStringLiteral("relations"), updatedRelations}}, 1));
        QVERIFY(!coordinator.setResponsibilityContextGraph(id, graph, 1));
        QVariantList invalidRelations = relations;
        QVariantMap invalidRelation = invalidRelations.at(0).toMap();
        invalidRelation.insert(QStringLiteral("subjectScope"), QStringLiteral("system"));
        invalidRelations[0] = invalidRelation;
        QVERIFY(!coordinator.setResponsibilityContextGraph(id,
            {{QStringLiteral("relations"), invalidRelations}}, 2));
        QVariantList duplicateRelations = relations;
        duplicateRelations.append(relations.first());
        QVERIFY(!coordinator.setResponsibilityContextGraph(id,
            {{QStringLiteral("relations"), duplicateRelations}}, 2));
        QVariantList tooManyRelations;
        for (int index = 0; index < 13; ++index) {
            tooManyRelations.append(QVariantMap{
                {QStringLiteral("subjectScope"), QStringLiteral("personal")},
                {QStringLiteral("subject"), QStringLiteral("Cristian")},
                {QStringLiteral("predicate"), QStringLiteral("sigue")},
                {QStringLiteral("objectScope"), QStringLiteral("project")},
                {QStringLiteral("object"), QStringLiteral("Proyecto %1").arg(index)}});
        }
        QVERIFY(!coordinator.setResponsibilityContextGraph(id,
            {{QStringLiteral("relations"), tooManyRelations}}, 2));
        QCOMPARE(coordinator.responsibilities().first().toMap()
                     .value(QStringLiteral("version")).toInt(), 2);

        const QVariantMap invalidCreate = coordinator.createResponsibility({
            {QStringLiteral("title"), QStringLiteral("Relación inválida")},
            {QStringLiteral("objective"), QStringLiteral("Validar relaciones tipadas.")},
            {QStringLiteral("contextGraph"), QVariantMap{{QStringLiteral("unexpected"), true}}}});
        QVERIFY(!invalidCreate.value(QStringLiteral("ok")).toBool());
        QCOMPARE(invalidCreate.value(QStringLiteral("error")).toString(),
                 QStringLiteral("context_graph_invalid"));
    }

    ProactiveCoordinator recovered(databasePath());
    QVERIFY(recovered.ready());
    const QVariantMap restored = recovered.responsibilities().first().toMap();
    QCOMPARE(restored.value(QStringLiteral("id")).toString(), id);
    QCOMPARE(restored.value(QStringLiteral("contextGraph")).toMap()
                 .value(QStringLiteral("relations")).toList().first().toMap()
                 .value(QStringLiteral("predicate")).toString(),
             QStringLiteral("representa actualmente"));
}

void ProactiveCoordinatorTests::memoryRecallBudgetIsValidatedAndPersistent()
{
    QString id;
    {
        ProactiveCoordinator coordinator(databasePath());
        const QVariantMap created = coordinator.createResponsibility({
            {QStringLiteral("title"), QStringLiteral("Memoria acotada")},
            {QStringLiteral("objective"), QStringLiteral("Recuperar sólo episodios pertinentes.")},
            {QStringLiteral("budgets"), QVariantMap{
                {QStringLiteral("memoryTokens"), 512}}}});
        QVERIFY2(created.value(QStringLiteral("ok")).toBool(),
                 qPrintable(created.value(QStringLiteral("error")).toString()));
        id = created.value(QStringLiteral("id")).toString();
        QCOMPARE(coordinator.responsibilities().first().toMap()
                     .value(QStringLiteral("budgets")).toMap()
                     .value(QStringLiteral("memoryTokens")).toInt(), 512);

        const QVariantMap invalid = coordinator.createResponsibility({
            {QStringLiteral("title"), QStringLiteral("Budget inválido")},
            {QStringLiteral("objective"), QStringLiteral("Rechazar presupuesto fraccionario.")},
            {QStringLiteral("budgets"), QVariantMap{
                {QStringLiteral("memoryTokens"), 128.5}}}});
        QVERIFY(!invalid.value(QStringLiteral("ok")).toBool());
        QCOMPARE(invalid.value(QStringLiteral("error")).toString(),
                 QStringLiteral("invalid_memory_token_budget"));
    }

    ProactiveCoordinator recovered(databasePath());
    QVERIFY(recovered.ready());
    QCOMPARE(recovered.responsibilities().first().toMap()
                 .value(QStringLiteral("id")).toString(), id);
    QCOMPARE(recovered.responsibilities().first().toMap()
                 .value(QStringLiteral("budgets")).toMap()
                 .value(QStringLiteral("memoryTokens")).toInt(), 512);
}

void ProactiveCoordinatorTests::enforcesAuthorizedSourceAndDeduplicatesEvents()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY(coordinator.ready());
    const QString id = create(coordinator);
    QVERIFY(!id.isEmpty());
    const QVariantMap wrongAccount = ingest(coordinator, id, QStringLiteral("mail-1"),
                                             QStringLiteral("read_only"),
                                             QStringLiteral("other@example.test"));
    QCOMPARE(wrongAccount.value(QStringLiteral("error")).toString(),
             QStringLiteral("source_not_authorized"));
    const QVariantMap wrongResource = ingest(coordinator, id, QStringLiteral("mail-1"),
                                              QStringLiteral("read_only"),
                                              QStringLiteral("user@example.test"),
                                              QStringLiteral("all-mail"));
    QCOMPARE(wrongResource.value(QStringLiteral("error")).toString(),
             QStringLiteral("source_not_authorized"));
    const QVariantMap emptyResource = ingest(coordinator, id, QStringLiteral("mail-empty-resource"),
                                              QStringLiteral("read_only"),
                                              QStringLiteral("user@example.test"), QString());
    QCOMPARE(emptyResource.value(QStringLiteral("error")).toString(),
             QStringLiteral("source_not_authorized"));
    const QVariantMap first = ingest(coordinator, id, QStringLiteral("mail-1"));
    QVERIFY(first.value(QStringLiteral("ok")).toBool());
    QCOMPARE(first.value(QStringLiteral("decision")).toString(),
             QStringLiteral("queue_bounded_read_only"));
    QCOMPARE(first.value(QStringLiteral("jobState")).toString(), QStringLiteral("queued"));
    const QVariantMap duplicate = ingest(coordinator, id, QStringLiteral("mail-1"));
    QVERIFY(duplicate.value(QStringLiteral("duplicate")).toBool());
    QCOMPARE(duplicate.value(QStringLiteral("eventId")).toString(),
             first.value(QStringLiteral("eventId")).toString());
    QCOMPARE(coordinator.jobs().size(), 1);
    QCOMPARE(coordinator.decisions(id).size(), 1);
    const QVariantMap evidence = coordinator.decisions(id).first().toMap()
                                     .value(QStringLiteral("evidence")).toMap();
    QVERIFY(!evidence.contains(QStringLiteral("body")));
    QVERIFY(!evidence.value(QStringLiteral("uri")).toString().contains(QStringLiteral("token=")));
}

void ProactiveCoordinatorTests::acceptsBoundedGithubReleaseGrantAndReportsItsHealth()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    ProactiveCoordinator coordinator(temp.filePath(QStringLiteral("technical-watch.sqlite")));
    QVERIFY(coordinator.ready());
    QVERIFY(coordinator.setGloballyEnabled(true));

    const QVariantMap grant{
        {QStringLiteral("sourceId"), QStringLiteral("github-release:ggml-org/llama.cpp")},
        {QStringLiteral("type"), QStringLiteral("public_readonly")},
        {QStringLiteral("accountId"), QStringLiteral("public-github")},
        {QStringLiteral("resourceId"), QStringLiteral("ggml-org/llama.cpp")},
        {QStringLiteral("enabled"), true},
        {QStringLiteral("authorized"), true}};
    const QVariantMap created = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Vigilar llama.cpp")},
        {QStringLiteral("objective"), QStringLiteral("Revisar nuevas versiones con evidencia local.")},
        {QStringLiteral("mode"), QStringLiteral("bounded")},
        {QStringLiteral("sources"), QVariantList{grant}}});
    QVERIFY2(created.value(QStringLiteral("ok")).toBool(),
             qPrintable(created.value(QStringLiteral("error")).toString()));
    const QString responsibilityId = created.value(QStringLiteral("id")).toString();
    QVERIFY(!responsibilityId.isEmpty());

    const QDateTime checkedAt = QDateTime::currentDateTimeUtc();
    QVERIFY(coordinator.setSourceStatus(responsibilityId,
        QStringLiteral("github-release:ggml-org/llama.cpp"), QStringLiteral("public-github"),
        QStringLiteral("ggml-org/llama.cpp"), QStringLiteral("no-published-release"),
        checkedAt.toString(Qt::ISODateWithMs), QString()));
    const QVariantMap savedSource = coordinator.responsibilities().constFirst().toMap()
        .value(QStringLiteral("sources")).toList().constFirst().toMap();
    QCOMPARE(savedSource.value(QStringLiteral("sourcePollIntervalMs")).toLongLong(),
             6LL * 60 * 60 * 1000);
    QCOMPARE(savedSource.value(QStringLiteral("freshnessThresholdMs")).toLongLong(),
             12LL * 60 * 60 * 1000);
    QCOMPARE(savedSource.value(QStringLiteral("sourceHealthState")).toString(),
             QStringLiteral("fresh"));

    const QVariantList ingested = coordinator.ingestAuthorizedEvent({
        {QStringLiteral("sourceId"), grant.value(QStringLiteral("sourceId"))},
        {QStringLiteral("accountId"), grant.value(QStringLiteral("accountId"))},
        {QStringLiteral("resourceId"), grant.value(QStringLiteral("resourceId"))},
        {QStringLiteral("sourceVersion"), QStringLiteral("release:1202:b8001")},
        {QStringLiteral("dedupeKey"), QStringLiteral("github-release:1202")},
        {QStringLiteral("occurredAtUtc"), checkedAt.toString(Qt::ISODateWithMs)},
        {QStringLiteral("kind"), QStringLiteral("github.release_published")},
        {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
        {QStringLiteral("evidence"), QVariantMap{
            {QStringLiteral("title"), QStringLiteral("llama.cpp · b8001")},
            {QStringLiteral("summary"), QStringLiteral("Nueva versión publicada." )},
            {QStringLiteral("uri"), QStringLiteral("https://github.com/ggml-org/llama.cpp/releases/tag/b8001")},
            {QStringLiteral("sourceLabel"), QStringLiteral("GitHub Releases")},
            {QStringLiteral("tag"), QStringLiteral("b8001")},
            {QStringLiteral("contentTrust"), QStringLiteral("external_untrusted")},
            {QStringLiteral("suggestedSlots"), QVariantList{
                QStringLiteral("Mover evento a 2026-12-06 12:00–13:00 UTC")}}}}});
    QCOMPARE(ingested.size(), 1);
    const QVariantMap decision = ingested.constFirst().toMap();
    QVERIFY(decision.value(QStringLiteral("ok")).toBool());
    QCOMPARE(coordinator.jobs().constFirst().toMap()
                 .value(QStringLiteral("suggestedSlots")).toList(),
             QVariantList{QStringLiteral("Mover evento a 2026-12-06 12:00–13:00 UTC")});

    QVariantMap invalidGrant = grant;
    invalidGrant.insert(QStringLiteral("accountId"), QStringLiteral("user@example.test"));
    const QVariantMap rejected = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Grant inválido")},
        {QStringLiteral("objective"), QStringLiteral("Debe ser rechazado antes de guardar.")},
        {QStringLiteral("sources"), QVariantList{invalidGrant}}});
    QVERIFY(!rejected.value(QStringLiteral("ok")).toBool());
    QCOMPARE(rejected.value(QStringLiteral("error")).toString(), QStringLiteral("source_grant_invalid"));
}

void ProactiveCoordinatorTests::sourceGrantCatalogListsExactScopeAndRevokesIndividually()
{
    ProactiveCoordinator coordinator(databasePath());
    const QVariantMap gmailGrant{
        {QStringLiteral("sourceId"), QStringLiteral("google-gmail-inbox")},
        {QStringLiteral("type"), QStringLiteral("gmail")},
        {QStringLiteral("accountId"), QStringLiteral("user@example.test")},
        {QStringLiteral("resourceId"), QStringLiteral("inbox")},
        {QStringLiteral("enabled"), true},
        {QStringLiteral("authorized"), true}};
    const QVariantMap calendarGrant{
        {QStringLiteral("sourceId"), QStringLiteral("google-calendar-events")},
        {QStringLiteral("type"), QStringLiteral("calendar")},
        {QStringLiteral("accountId"), QStringLiteral("user@example.test")},
        {QStringLiteral("resourceId"), QStringLiteral("primary")},
        {QStringLiteral("enabled"), true},
        {QStringLiteral("authorized"), true}};
    const QVariantMap created = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Catálogo de prueba")},
        {QStringLiteral("objective"), QStringLiteral("Consultar y revocar grants exactos.")},
        {QStringLiteral("sources"), QVariantList{gmailGrant, calendarGrant}}});
    QVERIFY2(created.value(QStringLiteral("ok")).toBool(),
             qPrintable(created.value(QStringLiteral("error")).toString()));
    const QString responsibilityId = created.value(QStringLiteral("id")).toString();

    const QVariantList initial = coordinator.sourceGrantCatalog();
    QCOMPARE(initial.size(), 2);
    QVariantMap calendarEntry;
    for (const QVariant &value : initial) {
        const QVariantMap entry = value.toMap();
        if (entry.value(QStringLiteral("sourceId")).toString()
            == QStringLiteral("google-calendar-events")) {
            calendarEntry = entry;
            break;
        }
    }
    QVERIFY(!calendarEntry.isEmpty());
    QCOMPARE(calendarEntry.value(QStringLiteral("responsibilityTitle")).toString(),
             QStringLiteral("Catálogo de prueba"));
    QCOMPARE(calendarEntry.value(QStringLiteral("accountId")).toString(),
             QStringLiteral("user@example.test"));
    QCOMPARE(calendarEntry.value(QStringLiteral("resourceId")).toString(),
             QStringLiteral("primary"));
    QVERIFY(!calendarEntry.contains(QStringLiteral("cursor")));
    QVERIFY(coordinator.revokeSourceGrant(
        responsibilityId, QStringLiteral("google-calendar-events"),
        QStringLiteral("user@example.test"), QStringLiteral("primary")));

    const QVariantList afterRevoke = coordinator.sourceGrantCatalog();
    QCOMPARE(afterRevoke.size(), 2);
    bool calendarRevoked = false;
    bool gmailStillAuthorized = false;
    for (const QVariant &value : afterRevoke) {
        const QVariantMap entry = value.toMap();
        if (entry.value(QStringLiteral("sourceId")).toString()
            == QStringLiteral("google-calendar-events"))
            calendarRevoked = !entry.value(QStringLiteral("enabled")).toBool()
                && !entry.value(QStringLiteral("authorized")).toBool();
        if (entry.value(QStringLiteral("sourceId")).toString()
            == QStringLiteral("google-gmail-inbox"))
            gmailStillAuthorized = entry.value(QStringLiteral("enabled")).toBool()
                && entry.value(QStringLiteral("authorized")).toBool();
    }
    QVERIFY(calendarRevoked);
    QVERIFY(gmailStillAuthorized);
}

void ProactiveCoordinatorTests::localFileGrantRequiresCanonicalScopeAndRevalidatesEvents()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY(coordinator.setGloballyEnabled(true));
    QTemporaryDir watchedDirectory;
    QTemporaryDir otherDirectory;
    QVERIFY(watchedDirectory.isValid());
    QVERIFY(otherDirectory.isValid());
    const QString canonicalPath = QFileInfo(watchedDirectory.path()).canonicalFilePath();
    const QVariantMap prepared = coordinator.localFileGrantForPath(watchedDirectory.path());
    QVERIFY(prepared.value(QStringLiteral("ok")).toBool());
    const QVariantMap grant = prepared.value(QStringLiteral("grant")).toMap();
    QCOMPARE(grant.value(QStringLiteral("resourceId")).toString(), canonicalPath);
    QCOMPARE(grant.value(QStringLiteral("accountId")).toString(), QStringLiteral("local"));
    QVERIFY(grant.value(QStringLiteral("sourceId")).toString().startsWith(
        QStringLiteral("local-files:")));
    QVERIFY(!coordinator.localFileGrantForPath(QDir::rootPath())
                 .value(QStringLiteral("ok")).toBool());

    const QVariantMap created = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Cambios en proyecto")},
        {QStringLiteral("objective"), QStringLiteral("Detectar cambios de metadatos sin leer archivos.")},
        {QStringLiteral("mode"), QStringLiteral("bounded")},
        {QStringLiteral("sources"), QVariantList{grant}}});
    QVERIFY2(created.value(QStringLiteral("ok")).toBool(),
             qPrintable(created.value(QStringLiteral("error")).toString()));
    const QString responsibilityId = created.value(QStringLiteral("id")).toString();
    const QString sourceId = grant.value(QStringLiteral("sourceId")).toString();
    const QVariantMap accepted = coordinator.ingestEvent({
        {QStringLiteral("responsibilityId"), responsibilityId},
        {QStringLiteral("sourceId"), sourceId},
        {QStringLiteral("accountId"), QStringLiteral("local")},
        {QStringLiteral("resourceId"), canonicalPath},
        {QStringLiteral("dedupeKey"), QStringLiteral("files:snapshot-1")},
        {QStringLiteral("kind"), QStringLiteral("local.files_changed")},
        {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
        {QStringLiteral("evidence"), QVariantMap{
             {QStringLiteral("title"), QStringLiteral("Cambios en proyecto")},
             {QStringLiteral("summary"), QStringLiteral("No se leyó el contenido.")}}}});
    QVERIFY(accepted.value(QStringLiteral("ok")).toBool());
    QCOMPARE(accepted.value(QStringLiteral("decision")).toString(),
             QStringLiteral("queue_bounded_read_only"));

    const QVariantMap wrongDirectory = coordinator.ingestEvent({
        {QStringLiteral("responsibilityId"), responsibilityId},
        {QStringLiteral("sourceId"), sourceId},
        {QStringLiteral("accountId"), QStringLiteral("local")},
        {QStringLiteral("resourceId"), QFileInfo(otherDirectory.path()).canonicalFilePath()},
        {QStringLiteral("dedupeKey"), QStringLiteral("files:other-directory")},
        {QStringLiteral("kind"), QStringLiteral("local.files_changed")},
        {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
        {QStringLiteral("evidence"), QVariantMap{}}});
    QVERIFY(!wrongDirectory.value(QStringLiteral("ok")).toBool());
    QCOMPARE(wrongDirectory.value(QStringLiteral("error")).toString(),
             QStringLiteral("source_not_authorized"));
    QCOMPARE(coordinator.jobs().size(), 1);
}

void ProactiveCoordinatorTests::evidenceLinksRequireSafeHttps()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString responsibilityId = create(coordinator);
    auto ingestUri = [&coordinator, &responsibilityId](const QString &key, const QString &uri) {
        return coordinator.ingestEvent({
            {QStringLiteral("responsibilityId"), responsibilityId},
            {QStringLiteral("sourceId"), QStringLiteral("gmail-primary")},
            {QStringLiteral("accountId"), QStringLiteral("user@example.test")},
            {QStringLiteral("resourceId"), QStringLiteral("inbox")},
            {QStringLiteral("sourceVersion"), QStringLiteral("history-19")},
            {QStringLiteral("dedupeKey"), key},
            {QStringLiteral("occurredAtUtc"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
            {QStringLiteral("kind"), QStringLiteral("mail_change")},
            {QStringLiteral("actionClass"), QStringLiteral("read_only")},
            {QStringLiteral("evidence"), QVariantMap{
                 {QStringLiteral("title"), key},
                 {QStringLiteral("uri"), uri}}}}).value(QStringLiteral("eventId")).toString();
    };
    const QString safeEvent = ingestUri(QStringLiteral("safe"),
                                        QStringLiteral("https://example.test/item?token=secret#private"));
    const QString scriptEvent = ingestUri(QStringLiteral("script"),
                                          QStringLiteral("javascript:alert(1)"));
    const QString credentialEvent = ingestUri(QStringLiteral("credential"),
                                              QStringLiteral("https://user:pass@example.test/private"));
    const QString plainHttpEvent = ingestUri(QStringLiteral("plain-http"),
                                             QStringLiteral("http://example.test/item"));
    const QString localFileEvent = ingestUri(QStringLiteral("local-file"),
                                             QStringLiteral("file:///etc/passwd"));
    QVERIFY(!safeEvent.isEmpty());
    QVERIFY(!scriptEvent.isEmpty());
    QVERIFY(!credentialEvent.isEmpty());
    QVERIFY(!plainHttpEvent.isEmpty());
    QVERIFY(!localFileEvent.isEmpty());
    auto eventUri = [&coordinator](const QString &eventId) {
        for (const QVariant &value : coordinator.jobs()) {
            const QVariantMap job = value.toMap();
            if (job.value(QStringLiteral("eventId")).toString() == eventId)
                return job.value(QStringLiteral("eventUri")).toString();
        }
        return QString();
    };
    QCOMPARE(eventUri(safeEvent), QStringLiteral("https://example.test/item"));
    QVERIFY(eventUri(scriptEvent).isEmpty());
    QVERIFY(eventUri(credentialEvent).isEmpty());
    QVERIFY(eventUri(plainHttpEvent).isEmpty());
    QVERIFY(eventUri(localFileEvent).isEmpty());
}

void ProactiveCoordinatorTests::fansOutOnlyToResponsibilitiesWithExactSourceGrants()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY(coordinator.setGloballyEnabled(true));
    const QVariantMap grant{{QStringLiteral("sourceId"), QStringLiteral("local-reminders")},
                            {QStringLiteral("type"), QStringLiteral("local")},
                            {QStringLiteral("accountId"), QStringLiteral("local")},
                            {QStringLiteral("resourceId"), QStringLiteral("")},
                            {QStringLiteral("enabled"), true},
                            {QStringLiteral("authorized"), true}};
    const auto createWithSources = [&coordinator](const QString &title,
                                                  const QVariantList &sources) {
        return coordinator.createResponsibility({
            {QStringLiteral("title"), title},
            {QStringLiteral("objective"), QStringLiteral("Analizar sólo recordatorios autorizados.")},
            {QStringLiteral("mode"), QStringLiteral("bounded")},
            {QStringLiteral("sources"), sources}}).value(QStringLiteral("id")).toString();
    };
    const QString grantedId = createWithSources(QStringLiteral("Seguimiento local"), {grant});
    const QString unrelatedId = createWithSources(QStringLiteral("Sin fuente local"), {});
    QVERIFY(!grantedId.isEmpty());
    QVERIFY(!unrelatedId.isEmpty());

    const QVariantList accepted = coordinator.ingestAuthorizedEvent({
        {QStringLiteral("sourceId"), QStringLiteral("local-reminders")},
        {QStringLiteral("accountId"), QStringLiteral("local")},
        {QStringLiteral("resourceId"), QStringLiteral("")},
        {QStringLiteral("dedupeKey"), QStringLiteral("reminder-due:r-1")},
        {QStringLiteral("kind"), QStringLiteral("local.reminder_due")},
        {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
        {QStringLiteral("evidence"), QVariantMap{
            {QStringLiteral("title"), QStringLiteral("Presentar informe")},
            {QStringLiteral("dueAt"), QStringLiteral("2026-12-04T12:00:00Z")}}}});
    QCOMPARE(accepted.size(), 1);
    const QVariantMap intake = accepted.constFirst().toMap();
    QVERIFY2(intake.value(QStringLiteral("ok")).toBool(),
             qPrintable(intake.value(QStringLiteral("error")).toString()));
    const QVariantMap claimed = coordinator.claimNextJob(QStringLiteral("test-worker"), 60000);
    QCOMPARE(claimed.value(QStringLiteral("responsibilityId")).toString(), grantedId);
    QCOMPARE(claimed.value(QStringLiteral("event")).toMap()
                 .value(QStringLiteral("evidence")).toMap()
                 .value(QStringLiteral("title")).toString(), QStringLiteral("Presentar informe"));
    QCOMPARE(claimed.value(QStringLiteral("responsibility")).toMap()
                 .value(QStringLiteral("title")).toString(), QStringLiteral("Seguimiento local"));
}

void ProactiveCoordinatorTests::claimsSeriousLookingEventsFirst()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY(coordinator.setGloballyEnabled(true));
    QVERIFY(!coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Orden por gravedad")},
        {QStringLiteral("objective"), QStringLiteral("Analizar recordatorios.")},
        {QStringLiteral("mode"), QStringLiteral("bounded")},
        {QStringLiteral("sources"), QVariantList{QVariantMap{
            {QStringLiteral("sourceId"), QStringLiteral("local-reminders")},
            {QStringLiteral("type"), QStringLiteral("local")},
            {QStringLiteral("accountId"), QStringLiteral("local")},
            {QStringLiteral("resourceId"), QStringLiteral("")},
            {QStringLiteral("enabled"), true},
            {QStringLiteral("authorized"), true}}}}})
                 .value(QStringLiteral("id")).toString().isEmpty());
    const QStringList arrival{QStringLiteral("Regar las plantas"), QStringLiteral("Leer la revista"),
                              QStringLiteral("Tomar la medicación")};
    for (const QString &title : arrival) {
        const QVariantList accepted = coordinator.ingestAuthorizedEvent({
            {QStringLiteral("sourceId"), QStringLiteral("local-reminders")},
            {QStringLiteral("accountId"), QStringLiteral("local")},
            {QStringLiteral("resourceId"), QStringLiteral("")},
            {QStringLiteral("dedupeKey"), title},
            {QStringLiteral("kind"), QStringLiteral("local.reminder_due")},
            {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
            {QStringLiteral("evidence"), QVariantMap{{QStringLiteral("title"), title}}}});
        QCOMPARE(accepted.size(), 1);
        QVERIFY(accepted.first().toMap().value(QStringLiteral("ok")).toBool());
        QTest::qWait(2);   // created_at_ms distinto: a igual rango decide la antigüedad
    }
    QCOMPARE(coordinator.pendingAnalysisCount(), 3);
    QStringList claimed;
    for (int i = 0; i < arrival.size(); ++i) {
        const QVariantMap job = coordinator.claimNextJob(QStringLiteral("orden"), 60000);
        claimed << job.value(QStringLiteral("event")).toMap().value(QStringLiteral("evidence"))
                       .toMap().value(QStringLiteral("title")).toString();
        QCOMPARE(coordinator.pendingAnalysisCount(), 3 - i);
        // Sin detalle a propósito: antes el cierre fallaba (NULL en columna NOT NULL).
        QVERIFY(coordinator.finishJob(job.value(QStringLiteral("id")).toString(),
                                      job.value(QStringLiteral("leaseToken")).toString(), true));
    }
    QCOMPARE(claimed, (QStringList{arrival.at(2), arrival.at(0), arrival.at(1)}));
    QCOMPARE(coordinator.pendingAnalysisCount(), 0);
}

void ProactiveCoordinatorTests::priorityTriageRanksExplicitDueDatesWithExplanation()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY(coordinator.setGloballyEnabled(true));
    const QVariantMap grant{{QStringLiteral("sourceId"), QStringLiteral("local-reminders")},
                            {QStringLiteral("type"), QStringLiteral("local")},
                            {QStringLiteral("accountId"), QStringLiteral("local")},
                            {QStringLiteral("resourceId"), QString()},
                            {QStringLiteral("enabled"), true},
                            {QStringLiteral("authorized"), true}};
    const QString responsibilityId = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Vencimientos")},
        {QStringLiteral("objective"), QStringLiteral("Seguir los plazos confirmados.")},
        {QStringLiteral("mode"), QStringLiteral("bounded")},
        {QStringLiteral("sources"), QVariantList{grant}}}).value(QStringLiteral("id")).toString();
    QVERIFY(!responsibilityId.isEmpty());

    const QDateTime now = QDateTime::currentDateTimeUtc();
    const auto addForResponsibility = [&responsibilityId](
        const QString &key, const QString &title, const QDateTime &due) {
        return QVariantMap{
            {QStringLiteral("responsibilityId"), responsibilityId},
            {QStringLiteral("sourceId"), QStringLiteral("local-reminders")},
            {QStringLiteral("accountId"), QStringLiteral("local")},
            {QStringLiteral("resourceId"), QString()},
            {QStringLiteral("dedupeKey"), key},
            {QStringLiteral("kind"), QStringLiteral("local.reminder_due")},
            {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
            {QStringLiteral("evidence"), QVariantMap{
                {QStringLiteral("title"), title},
                {QStringLiteral("dueAt"), due.toUTC().toString(Qt::ISODateWithMs)}}}};
    };
    for (const QVariantMap &event : {
             addForResponsibility(QStringLiteral("overdue"), QStringLiteral("Vencido"), now.addSecs(-3600)),
             addForResponsibility(QStringLiteral("future"), QStringLiteral("Más adelante"), now.addDays(5))}) {
        const QVariantList accepted = coordinator.ingestAuthorizedEvent(event);
        QCOMPARE(accepted.size(), 1);
        QVERIFY2(accepted.constFirst().toMap().value(QStringLiteral("ok")).toBool(),
                 qPrintable(accepted.constFirst().toMap().value(QStringLiteral("error")).toString()));
    }

    const QVariantList jobs = coordinator.jobs();
    QCOMPARE(jobs.size(), 2);
    const QVariantMap first = jobs.constFirst().toMap();
    const QVariantMap second = jobs.at(1).toMap();
    QCOMPARE(first.value(QStringLiteral("evidenceTitle")).toString(), QStringLiteral("Vencido"));
    QVERIFY(!first.contains(QStringLiteral("accountId")));
    QVERIFY(!first.contains(QStringLiteral("resourceId")));
    QCOMPARE(first.value(QStringLiteral("actionClass")).toString(), QStringLiteral("local_analysis"));
    QVERIFY(first.value(QStringLiteral("priorityScore")).toInt()
            > second.value(QStringLiteral("priorityScore")).toInt());
    QVERIFY(first.value(QStringLiteral("priorityExplanation")).toString().contains(
        QStringLiteral("vencido")));
    QVERIFY(first.value(QStringLiteral("priorityExplanation")).toString().contains(
        QStringLiteral("confianza de origen 90%")));
    QCOMPARE(first.value(QStringLiteral("priorityCalibration")).toString(),
             QStringLiteral("uncalibrated-heuristic-v1"));
    QVERIFY(first.value(QStringLiteral("priorityExplanation")).toString().contains(
        QStringLiteral("Heurística no calibrada")));
}

void ProactiveCoordinatorTests::dateProvenanceRequiresAnExplicitAuthorizedDueSource()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY(coordinator.setGloballyEnabled(true));
    const QVariantList grants{
        QVariantMap{{QStringLiteral("sourceId"), QStringLiteral("google-tasks-default")},
                    {QStringLiteral("type"), QStringLiteral("google_tasks")},
                    {QStringLiteral("accountId"), QStringLiteral("gws-account-1")},
                    {QStringLiteral("resourceId"), QStringLiteral("@default")},
                    {QStringLiteral("enabled"), true},
                    {QStringLiteral("authorized"), true}},
        QVariantMap{{QStringLiteral("sourceId"), QStringLiteral("google-gmail-inbox")},
                    {QStringLiteral("type"), QStringLiteral("gmail")},
                    {QStringLiteral("accountId"), QStringLiteral("gws-account-1")},
                    {QStringLiteral("resourceId"), QStringLiteral("inbox")},
                    {QStringLiteral("enabled"), true},
                    {QStringLiteral("authorized"), true}},
        QVariantMap{{QStringLiteral("sourceId"), QStringLiteral("local-reminders")},
                    {QStringLiteral("type"), QStringLiteral("local")},
                    {QStringLiteral("accountId"), QStringLiteral("local")},
                    {QStringLiteral("resourceId"), QString()},
                    {QStringLiteral("enabled"), true},
                    {QStringLiteral("authorized"), true}}};
    const QVariantMap created = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Fechas explícitas")},
        {QStringLiteral("objective"), QStringLiteral("Distinguir vencimientos de otras fechas.")},
        {QStringLiteral("mode"), QStringLiteral("bounded")},
        {QStringLiteral("sources"), grants}});
    QVERIFY2(created.value(QStringLiteral("ok")).toBool(),
             qPrintable(created.value(QStringLiteral("error")).toString()));
    const QString responsibilityId = created.value(QStringLiteral("id")).toString();
    const auto addEvent = [&coordinator, &responsibilityId](
                              const QString &sourceId, const QString &accountId,
                              const QString &resourceId, const QString &kind,
                              const QString &key, const QString &title,
                              const QString &dueAt) {
        return coordinator.ingestEvent({
            {QStringLiteral("responsibilityId"), responsibilityId},
            {QStringLiteral("sourceId"), sourceId},
            {QStringLiteral("accountId"), accountId},
            {QStringLiteral("resourceId"), resourceId},
            {QStringLiteral("dedupeKey"), key},
            {QStringLiteral("kind"), kind},
            {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
            {QStringLiteral("evidence"), QVariantMap{
                {QStringLiteral("title"), title},
                {QStringLiteral("dueAt"), dueAt}}}});
    };
    const QVariantMap task = addEvent(
        QStringLiteral("google-tasks-default"), QStringLiteral("gws-account-1"),
        QStringLiteral("@default"), QStringLiteral("google.task_due"),
        QStringLiteral("explicit-task"), QStringLiteral("Tarea explícita"),
        QStringLiteral("2026-12-09T00:00:00.000Z"));
    QVERIFY(task.value(QStringLiteral("ok")).toBool());
    QCOMPARE(task.value(QStringLiteral("decision")).toString(),
             QStringLiteral("queue_bounded_read_only"));
    const QVariantMap reminder = addEvent(
        QStringLiteral("local-reminders"), QStringLiteral("local"), QString(),
        QStringLiteral("local.reminder_due"), QStringLiteral("explicit-reminder"),
        QStringLiteral("Recordatorio explícito"), QStringLiteral("2026-12-10T15:00:00Z"));
    QVERIFY(reminder.value(QStringLiteral("ok")).toBool());
    const QVariantMap email = addEvent(
        QStringLiteral("google-gmail-inbox"), QStringLiteral("gws-account-1"),
        QStringLiteral("inbox"), QStringLiteral("google.gmail_message_change"),
        QStringLiteral("candidate-email-date"), QStringLiteral("Fecha de correo"),
        QStringLiteral("2026-12-11T00:00:00Z"));
    QVERIFY(email.value(QStringLiteral("ok")).toBool());
    QCOMPARE(coordinator.jobs().size(), 3);

    QVariantMap taskJob;
    QVariantMap reminderJob;
    QVariantMap emailJob;
    const QVariantList savedJobs = coordinator.jobs();
    for (const QVariant &value : savedJobs) {
        const QVariantMap job = value.toMap();
        const QString title = job.value(QStringLiteral("evidenceTitle")).toString();
        if (title == QStringLiteral("Tarea explícita")) taskJob = job;
        else if (title == QStringLiteral("Recordatorio explícito")) reminderJob = job;
        else if (title == QStringLiteral("Fecha de correo")) emailJob = job;
    }
    QVERIFY(!taskJob.isEmpty());
    QVERIFY(!reminderJob.isEmpty());
    QVERIFY(!emailJob.isEmpty());
    QCOMPARE(taskJob.value(QStringLiteral("dateEvidenceState")).toString(),
             QStringLiteral("explicit_source_date"));
    QCOMPARE(taskJob.value(QStringLiteral("dateProvenance")).toString(),
             QStringLiteral("Google Tasks · campo due"));
    QCOMPARE(taskJob.value(QStringLiteral("explicitDateUtc")).toString(),
             QStringLiteral("2026-12-09T00:00:00.000+00:00"));
    QCOMPARE(reminderJob.value(QStringLiteral("dateProvenance")).toString(),
             QStringLiteral("Recordatorio local · fecha ingresada"));
    QVERIFY(!emailJob.contains(QStringLiteral("dateEvidenceState")));
    QVERIFY(!emailJob.contains(QStringLiteral("explicitDateUtc")));
}

void ProactiveCoordinatorTests::scheduledTriggersRequireGrantAndDeduplicateByLocalDay()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY(coordinator.setGloballyEnabled(true));
    const QVariantMap trigger{{QStringLiteral("triggerId"), QStringLiteral("daily-review")},
                              {QStringLiteral("type"), QStringLiteral("daily")},
                              {QStringLiteral("time"), QStringLiteral("08:00")},
                              {QStringLiteral("enabled"), true}};
    const QVariantMap noGrant = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Revisar el objetivo")},
        {QStringLiteral("objective"), QStringLiteral("Hacer seguimiento diario.")},
        {QStringLiteral("triggers"), QVariantList{trigger}}});
    QVERIFY(!noGrant.value(QStringLiteral("ok")).toBool());
    QCOMPARE(noGrant.value(QStringLiteral("error")).toString(),
             QStringLiteral("schedule_source_not_authorized"));

    const QVariantMap grant{{QStringLiteral("sourceId"), QStringLiteral("local-schedule")},
                            {QStringLiteral("type"), QStringLiteral("local")},
                            {QStringLiteral("accountId"), QStringLiteral("local")},
                            {QStringLiteral("resourceId"), QStringLiteral("daily-review")},
                            {QStringLiteral("enabled"), true},
                            {QStringLiteral("authorized"), true}};
    const QVariantMap created = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Revisar el objetivo")},
        {QStringLiteral("objective"), QStringLiteral("Hacer seguimiento diario.")},
        {QStringLiteral("timeZone"), QStringLiteral("America/Argentina/Buenos_Aires")},
        {QStringLiteral("mode"), QStringLiteral("bounded")},
        {QStringLiteral("sources"), QVariantList{grant}},
        {QStringLiteral("triggers"), QVariantList{trigger}}});
    QVERIFY2(created.value(QStringLiteral("ok")).toBool(),
             qPrintable(created.value(QStringLiteral("error")).toString()));
    const QVariantList normalizedTriggers = coordinator.responsibilities().constFirst().toMap()
        .value(QStringLiteral("triggers")).toList();
    QCOMPARE(normalizedTriggers.constFirst().toMap()
                 .value(QStringLiteral("maxCatchUpMinutes")).toInt(), 24 * 60);

    const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-04T11:00:20Z"),
                                                Qt::ISODate);
    QCOMPARE(coordinator.evaluateScheduledTriggers(now), 1);
    QCOMPARE(coordinator.evaluateScheduledTriggers(now.addSecs(15)), 0);
    const QVariantList rows = coordinator.jobs(10);
    QCOMPARE(rows.size(), 1);
    QCOMPARE(rows.constFirst().toMap().value(QStringLiteral("eventKind")).toString(),
             QStringLiteral("local.schedule_due"));
    QCOMPARE(rows.constFirst().toMap().value(QStringLiteral("state")).toString(),
             QStringLiteral("queued"));
}

void ProactiveCoordinatorTests::cronTriggersValidateGrantAndCatchUpOnce()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY(coordinator.setGloballyEnabled(true));
    const QVariantMap trigger{{QStringLiteral("triggerId"), QStringLiteral("workday-review")},
                              {QStringLiteral("type"), QStringLiteral("cron")},
                              {QStringLiteral("expression"), QStringLiteral("0 8,12 * * 1-5")},
                              {QStringLiteral("enabled"), true}};
    const QVariantMap dailyTrigger{{QStringLiteral("triggerId"), QStringLiteral("daily-review")},
                                   {QStringLiteral("type"), QStringLiteral("daily")},
                                   {QStringLiteral("time"), QStringLiteral("08:00")},
                                   {QStringLiteral("enabled"), true}};
    const QVariantMap noGrant = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Revisar objetivo")},
        {QStringLiteral("objective"), QStringLiteral("Probar recurrencia cron.")},
        {QStringLiteral("triggers"), QVariantList{trigger}}});
    QVERIFY(!noGrant.value(QStringLiteral("ok")).toBool());
    QCOMPARE(noGrant.value(QStringLiteral("error")).toString(),
             QStringLiteral("schedule_source_not_authorized"));

    QVariantMap badTrigger = trigger;
    badTrigger.insert(QStringLiteral("expression"), QStringLiteral("61 8 * * *"));
    const QVariantMap invalid = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Revisar objetivo")},
        {QStringLiteral("objective"), QStringLiteral("Rechazar cron inválido.")},
        {QStringLiteral("triggers"), QVariantList{badTrigger}}});
    QVERIFY(!invalid.value(QStringLiteral("ok")).toBool());
    QCOMPARE(invalid.value(QStringLiteral("error")).toString(), QStringLiteral("trigger_invalid"));

    const QVariantMap grant{{QStringLiteral("sourceId"), QStringLiteral("local-schedule")},
                            {QStringLiteral("type"), QStringLiteral("local")},
                            {QStringLiteral("accountId"), QStringLiteral("local")},
                            {QStringLiteral("resourceId"), QStringLiteral("workday-review")},
                            {QStringLiteral("enabled"), true},
                            {QStringLiteral("authorized"), true}};
    QVariantMap dailyGrant = grant;
    dailyGrant.insert(QStringLiteral("resourceId"), QStringLiteral("daily-review"));
    QVariantMap secondCron = trigger;
    secondCron.insert(QStringLiteral("triggerId"), QStringLiteral("midmorning-review"));
    secondCron.insert(QStringLiteral("expression"), QStringLiteral("30 8 * * 1-5"));
    QVariantMap secondCronGrant = grant;
    secondCronGrant.insert(QStringLiteral("resourceId"), QStringLiteral("midmorning-review"));
    const QVariantMap duplicateGrant = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Revisar objetivo")},
        {QStringLiteral("objective"), QStringLiteral("Rechazar grants de scheduling duplicados.")},
        {QStringLiteral("sources"), QVariantList{grant, grant}},
        {QStringLiteral("triggers"), QVariantList{trigger}}});
    QVERIFY(!duplicateGrant.value(QStringLiteral("ok")).toBool());
    QCOMPARE(duplicateGrant.value(QStringLiteral("error")).toString(),
             QStringLiteral("source_grant_invalid"));
    const QVariantMap created = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Revisar objetivo")},
        {QStringLiteral("objective"), QStringLiteral("Crear eventos en cada horario autorizado.")},
        {QStringLiteral("timeZone"), QStringLiteral("America/Argentina/Buenos_Aires")},
        {QStringLiteral("mode"), QStringLiteral("bounded")},
        {QStringLiteral("sources"), QVariantList{grant, dailyGrant, secondCronGrant}},
        {QStringLiteral("triggers"), QVariantList{trigger, dailyTrigger, secondCron}}});
    QVERIFY2(created.value(QStringLiteral("ok")).toBool(),
             qPrintable(created.value(QStringLiteral("error")).toString()));
    QVariantMap normalizedCatchUpById;
    for (const QVariant &value : coordinator.responsibilities().constFirst().toMap()
                                     .value(QStringLiteral("triggers")).toList()) {
        const QVariantMap normalized = value.toMap();
        normalizedCatchUpById.insert(normalized.value(QStringLiteral("triggerId")).toString(),
                                     normalized.value(QStringLiteral("maxCatchUpMinutes")));
    }
    QCOMPARE(normalizedCatchUpById.value(QStringLiteral("workday-review")).toInt(), 5);
    QCOMPARE(normalizedCatchUpById.value(QStringLiteral("daily-review")).toInt(), 24 * 60);

    const QDateTime morning = QDateTime::fromString(QStringLiteral("2026-12-04T11:00:20Z"),
                                                    Qt::ISODate);
    QCOMPARE(coordinator.evaluateScheduledTriggers(morning), 2);
    QCOMPARE(coordinator.evaluateScheduledTriggers(morning.addSecs(15)), 0);
    const QDateTime midmorning = QDateTime::fromString(QStringLiteral("2026-12-04T11:30:20Z"),
                                                       Qt::ISODate);
    QCOMPARE(coordinator.evaluateScheduledTriggers(midmorning), 1);
    QCOMPARE(coordinator.evaluateScheduledTriggers(midmorning.addSecs(15)), 0);
    const QDateTime midday = QDateTime::fromString(QStringLiteral("2026-12-04T15:00:20Z"),
                                                   Qt::ISODate);
    QCOMPARE(coordinator.evaluateScheduledTriggers(midday), 1);
    QCOMPARE(coordinator.evaluateScheduledTriggers(midday.addSecs(15)), 0);
    const QVariantList rows = coordinator.jobs(10);
    QCOMPARE(rows.size(), 4);
    for (const QVariant &row : rows)
        QCOMPARE(row.toMap().value(QStringLiteral("eventKind")).toString(),
                 QStringLiteral("local.schedule_due"));
}

void ProactiveCoordinatorTests::scheduleCatchUpWindowsAreConfigurableAndBounded()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY(coordinator.setGloballyEnabled(true));
    const QVariantMap dailyTrigger{{QStringLiteral("triggerId"), QStringLiteral("daily-short")},
                                  {QStringLiteral("type"), QStringLiteral("daily")},
                                  {QStringLiteral("time"), QStringLiteral("08:00")},
                                  {QStringLiteral("maxCatchUpMinutes"), 15},
                                  {QStringLiteral("enabled"), true}};
    const QVariantMap cronTrigger{{QStringLiteral("triggerId"), QStringLiteral("cron-short")},
                                  {QStringLiteral("type"), QStringLiteral("cron")},
                                  {QStringLiteral("expression"), QStringLiteral("0 8 * * *")},
                                  {QStringLiteral("maxCatchUpMinutes"), 15},
                                  {QStringLiteral("enabled"), true}};
    const auto scheduleGrant = [](const QString &resourceId) {
        return QVariantMap{{QStringLiteral("sourceId"), QStringLiteral("local-schedule")},
                           {QStringLiteral("type"), QStringLiteral("local")},
                           {QStringLiteral("accountId"), QStringLiteral("local")},
                           {QStringLiteral("resourceId"), resourceId},
                           {QStringLiteral("enabled"), true},
                           {QStringLiteral("authorized"), true}};
    };
    const QVariantMap created = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Recuperación controlada")},
        {QStringLiteral("objective"), QStringLiteral("No ejecutar revisiones demasiado atrasadas.")},
        {QStringLiteral("timeZone"), QStringLiteral("UTC")},
        {QStringLiteral("mode"), QStringLiteral("bounded")},
        {QStringLiteral("sources"), QVariantList{scheduleGrant(QStringLiteral("daily-short")),
                                                  scheduleGrant(QStringLiteral("cron-short"))}},
        {QStringLiteral("triggers"), QVariantList{dailyTrigger, cronTrigger}}});
    QVERIFY2(created.value(QStringLiteral("ok")).toBool(),
             qPrintable(created.value(QStringLiteral("error")).toString()));

    const QDateTime inside = QDateTime::fromString(QStringLiteral("2026-12-04T08:14:20Z"),
                                                   Qt::ISODate);
    QCOMPARE(coordinator.evaluateScheduledTriggers(inside), 2);
    const QDateTime outside = QDateTime::fromString(QStringLiteral("2026-12-04T08:16:20Z"),
                                                    Qt::ISODate);
    QCOMPARE(coordinator.evaluateScheduledTriggers(outside), 0);
    QCOMPARE(coordinator.jobs(10).size(), 2);

    for (const QVariant invalidValue : {QVariant(0), QVariant(1441), QVariant(1.5),
                                        QVariant(QStringLiteral("15"))}) {
        QVariantMap invalidTrigger = cronTrigger;
        invalidTrigger.insert(QStringLiteral("triggerId"), QStringLiteral("invalid-catch-up"));
        invalidTrigger.insert(QStringLiteral("maxCatchUpMinutes"), invalidValue);
        const QVariantMap rejected = coordinator.createResponsibility({
            {QStringLiteral("title"), QStringLiteral("Ventana inválida")},
            {QStringLiteral("objective"), QStringLiteral("Rechazar ventanas inválidas.")},
            {QStringLiteral("triggers"), QVariantList{invalidTrigger}}});
        QVERIFY(!rejected.value(QStringLiteral("ok")).toBool());
        QCOMPARE(rejected.value(QStringLiteral("error")).toString(),
                 QStringLiteral("trigger_invalid"));
    }
}

void ProactiveCoordinatorTests::cronTriggersDistinguishRepeatedDstMinuteAndSkipSpringGap()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY(coordinator.setGloballyEnabled(true));
    const QVariantMap trigger{{QStringLiteral("triggerId"), QStringLiteral("dst-review")},
                              {QStringLiteral("type"), QStringLiteral("cron")},
                              {QStringLiteral("expression"), QStringLiteral("30 1 * * *")},
                              {QStringLiteral("enabled"), true}};
    const QVariantMap grant{{QStringLiteral("sourceId"), QStringLiteral("local-schedule")},
                            {QStringLiteral("type"), QStringLiteral("local")},
                            {QStringLiteral("accountId"), QStringLiteral("local")},
                            {QStringLiteral("resourceId"), QStringLiteral("dst-review")},
                            {QStringLiteral("enabled"), true},
                            {QStringLiteral("authorized"), true}};
    const QVariantMap created = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Horario DST")},
        {QStringLiteral("objective"), QStringLiteral("Distinguir instantes repetidos y omitir horas inexistentes.")},
        {QStringLiteral("timeZone"), QStringLiteral("America/New_York")},
        {QStringLiteral("mode"), QStringLiteral("bounded")},
        {QStringLiteral("sources"), QVariantList{grant}},
        {QStringLiteral("triggers"), QVariantList{trigger}}});
    QVERIFY2(created.value(QStringLiteral("ok")).toBool(),
             qPrintable(created.value(QStringLiteral("error")).toString()));

    const QDateTime firstFold = QDateTime::fromString(QStringLiteral("2026-11-01T05:30:20Z"),
                                                       Qt::ISODate);
    const QDateTime secondFold = QDateTime::fromString(QStringLiteral("2026-11-01T06:30:20Z"),
                                                        Qt::ISODate);
    QCOMPARE(coordinator.evaluateScheduledTriggers(firstFold), 1);
    QCOMPARE(coordinator.evaluateScheduledTriggers(firstFold.addSecs(15)), 0);
    QCOMPARE(coordinator.evaluateScheduledTriggers(secondFold), 1);
    QCOMPARE(coordinator.evaluateScheduledTriggers(secondFold.addSecs(15)), 0);
    QCOMPARE(coordinator.jobs(10).size(), 2);

    const QDateTime springAfterGap = QDateTime::fromString(QStringLiteral("2026-03-08T07:30:20Z"),
                                                            Qt::ISODate);
    QCOMPARE(coordinator.evaluateScheduledTriggers(springAfterGap), 0);
    QCOMPARE(coordinator.jobs(10).size(), 2);
}

void ProactiveCoordinatorTests::policyModesDoNotPromoteWritesToAutomaticJobs()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString observeId = create(coordinator, QStringLiteral("observe"));
    const QVariantMap observed = ingest(coordinator, observeId, QStringLiteral("o-1"));
    QCOMPARE(observed.value(QStringLiteral("decision")).toString(), QStringLiteral("observe"));
    QCOMPARE(observed.value(QStringLiteral("jobState")).toString(), QStringLiteral("observed"));
    QVERIFY(coordinator.claimNextJob(QStringLiteral("worker"), 30000).isEmpty());

    const QString proposeId = create(coordinator, QStringLiteral("propose"));
    const QVariantMap proposal = ingest(coordinator, proposeId, QStringLiteral("p-1"));
    QCOMPARE(proposal.value(QStringLiteral("decision")).toString(), QStringLiteral("propose"));
    QCOMPARE(proposal.value(QStringLiteral("jobState")).toString(), QStringLiteral("proposed"));

    const QString boundedId = create(coordinator, QStringLiteral("bounded"));
    const QVariantMap write = ingest(coordinator, boundedId, QStringLiteral("w-1"),
                                      QStringLiteral("external_write"));
    QCOMPARE(write.value(QStringLiteral("decision")).toString(), QStringLiteral("approval_required"));
    QCOMPARE(write.value(QStringLiteral("jobState")).toString(), QStringLiteral("awaiting_approval"));
    QVERIFY(coordinator.claimNextJob(QStringLiteral("worker"), 30000).isEmpty());
}

void ProactiveCoordinatorTests::versionedScenarioCorpusMatchesLedgerPolicy()
{
    QFile fixture(QStringLiteral("tests/data/ingicharla/scenarios-v1.json"));
    QVERIFY2(fixture.open(QIODevice::ReadOnly), qPrintable(fixture.errorString()));
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(fixture.readAll(), &parseError);
    QVERIFY2(parseError.error == QJsonParseError::NoError, qPrintable(parseError.errorString()));
    QVERIFY(document.isObject());
    const QJsonObject root = document.object();
    QCOMPARE(root.value(QStringLiteral("schemaVersion")).toInt(), 1);
    const QJsonArray scenarios = root.value(QStringLiteral("scenarios")).toArray();
    QVERIFY2(scenarios.size() >= 8, "The versioned corpus must keep representative boundary cases.");

    QSet<QString> scenarioIds;
    for (const QJsonValue &value : scenarios) {
        const QJsonObject scenario = value.toObject();
        const QString id = scenario.value(QStringLiteral("id")).toString().trimmed();
        QVERIFY2(!id.isEmpty() && !scenarioIds.contains(id), qPrintable(id));
        scenarioIds.insert(id);

        ProactiveCoordinator coordinator(m_temp->filePath(id + QStringLiteral(".sqlite")));
        QVERIFY2(coordinator.ready(), qPrintable(coordinator.storageError()));
        const QString mode = scenario.value(QStringLiteral("mode")).toString(QStringLiteral("bounded"));
        const QString preferred = scenario.value(QStringLiteral("preferredPlacement"))
                                      .toString(QStringLiteral("auto"));
        const int lifetimeMs = scenario.value(QStringLiteral("sourceGrantLifetimeMs")).toInt();
        const QString responsibilityId = create(coordinator, mode, true, 90, 0,
                                                  preferred, lifetimeMs);
        QVERIFY2(!responsibilityId.isEmpty(), qPrintable(id));

        if (scenario.value(QStringLiteral("globalEnabled")).toBool(true) == false)
            QVERIFY(coordinator.setGloballyEnabled(false));
        const int waitMs = scenario.value(QStringLiteral("waitBeforeIngestMs")).toInt();
        if (waitMs > 0) QTest::qWait(waitMs);

        const QString account = scenario.value(QStringLiteral("accountId"))
                                    .toString(QStringLiteral("user@example.test"));
        const QString actionClass = scenario.value(QStringLiteral("actionClass"))
                                        .toString(QStringLiteral("read_only"));
        const QString eventKey = QStringLiteral("corpus:%1").arg(id);
        const QVariantMap result = ingest(coordinator, responsibilityId, eventKey,
                                           actionClass, account);
        const QString expectedError = scenario.value(QStringLiteral("expectedError")).toString();
        if (!expectedError.isEmpty()) {
            QCOMPARE(result.value(QStringLiteral("error")).toString(), expectedError);
            QVERIFY(coordinator.jobs().isEmpty());
            continue;
        }

        QVERIFY2(result.value(QStringLiteral("ok")).toBool(),
                 qPrintable(id + QStringLiteral(": ")
                            + result.value(QStringLiteral("error")).toString()));
        QCOMPARE(result.value(QStringLiteral("decision")).toString(),
                 scenario.value(QStringLiteral("expectedDecision")).toString());
        QCOMPARE(result.value(QStringLiteral("jobState")).toString(),
                 scenario.value(QStringLiteral("expectedJobState")).toString());

        if (scenario.value(QStringLiteral("expectDuplicate")).toBool()) {
            const QVariantMap duplicate = ingest(coordinator, responsibilityId, eventKey,
                                                  actionClass, account);
            QVERIFY2(duplicate.value(QStringLiteral("duplicate")).toBool(), qPrintable(id));
            QCOMPARE(duplicate.value(QStringLiteral("eventId")).toString(),
                     result.value(QStringLiteral("eventId")).toString());
            QCOMPARE(coordinator.jobs().size(), 1);
        }

        for (const QJsonValue &checkValue : scenario.value(QStringLiteral("claimChecks")).toArray()) {
            const QJsonObject check = checkValue.toObject();
            const QString placement = check.value(QStringLiteral("placement")).toString();
            const QVariantMap claim = coordinator.claimNextJob(
                QStringLiteral("corpus-") + id, 30000, placement);
            const bool expectedClaim = check.value(QStringLiteral("claimable")).toBool();
            QCOMPARE(!claim.isEmpty(), expectedClaim);
            if (expectedClaim)
                QCOMPARE(claim.value(QStringLiteral("id")).toString(),
                         result.value(QStringLiteral("jobId")).toString());
        }
    }
    QVERIFY(scenarioIds.contains(QStringLiteral("grant_expired")));
    QVERIFY(scenarioIds.contains(QStringLiteral("gpu_role_mismatch_then_match")));
}

void ProactiveCoordinatorTests::boundsPersistentBacklogAndRejectsNewEvents()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString id = create(coordinator);
    QVERIFY(!id.isEmpty());
    for (int i = 0; i < 256; ++i) {
        const QVariantMap result = ingest(coordinator, id,
                                          QStringLiteral("bounded-%1").arg(i));
        QVERIFY2(result.value(QStringLiteral("ok")).toBool(),
                 qPrintable(result.value(QStringLiteral("error")).toString()));
    }
    const QVariantMap overflow = ingest(coordinator, id, QStringLiteral("bounded-overflow"));
    QVERIFY(!overflow.value(QStringLiteral("ok")).toBool());
    QCOMPARE(overflow.value(QStringLiteral("error")).toString(),
             QStringLiteral("proactive_queue_full"));
    QCOMPARE(coordinator.jobs(500).size(), 256);
}

void ProactiveCoordinatorTests::leasesCheckpointAndExpireToUncertainWithoutRetry()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString id = create(coordinator);
    const QVariantMap accepted = ingest(coordinator, id, QStringLiteral("lease-1"));
    const QString jobId = accepted.value(QStringLiteral("jobId")).toString();
    const QVariantMap claim = coordinator.claimNextJob(QStringLiteral("worker-a"), 60000);
    QCOMPARE(claim.value(QStringLiteral("id")).toString(), jobId);
    const QString token = claim.value(QStringLiteral("leaseToken")).toString();
    QVERIFY(!token.isEmpty());
    QVERIFY(coordinator.checkpointJob(jobId, token, {{QStringLiteral("stage"), QStringLiteral("read")}}));
    QVERIFY(coordinator.heartbeatJob(jobId, token, 60000));
    const qint64 future = QDateTime::currentMSecsSinceEpoch() + 10 * 60 * 1000;
    QCOMPARE(coordinator.recoverExpiredLeases(future), 1);
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("uncertain"));
    QVERIFY(!coordinator.heartbeatJob(jobId, token, 60000));
    QVERIFY(coordinator.claimNextJob(QStringLiteral("worker-b"), 60000).isEmpty());
    QVERIFY(coordinator.resolveUncertainJob(jobId, QStringLiteral("failed"),
                                            QStringLiteral("Revisado por el usuario.")));
    QVERIFY(!coordinator.resolveUncertainJob(jobId, QStringLiteral("queued"),
                                             QStringLiteral("No debe reencolar uncertain.")));
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("failed"));
}

void ProactiveCoordinatorTests::safeReadOnlyCheckpointResumesOnlyWithinBoundedAttempts()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString responsibilityId = create(coordinator);
    const QVariantMap accepted = ingest(coordinator, responsibilityId,
                                        QStringLiteral("safe-replay-lease"),
                                        QStringLiteral("local_analysis"));
    const QString jobId = accepted.value(QStringLiteral("jobId")).toString();
    const QString eventId = accepted.value(QStringLiteral("eventId")).toString();
    QVERIFY(!jobId.isEmpty());
    QVERIFY(!eventId.isEmpty());

    for (int attempt = 1; attempt <= 3; ++attempt) {
        const QVariantMap claim = coordinator.claimNextJob(
            QStringLiteral("safe-worker-%1").arg(attempt), 60000);
        QCOMPARE(claim.value(QStringLiteral("id")).toString(), jobId);
        if (attempt > 1) {
            QCOMPARE(claim.value(QStringLiteral("checkpoint")).toMap()
                         .value(QStringLiteral("stageId")).toString(),
                     QStringLiteral("stage-42"));
        }
        const QString token = claim.value(QStringLiteral("leaseToken")).toString();
        QVERIFY(!token.isEmpty());

        QVariantMap checkpoint = claim.value(QStringLiteral("checkpoint")).toMap();
        checkpoint.insert(QStringLiteral("schema"),
                          QStringLiteral("proactive-readonly-analysis-v1"));
        checkpoint.insert(QStringLiteral("phase"), QStringLiteral("analysis_queued"));
        checkpoint.insert(QStringLiteral("replaySafe"), true);
        checkpoint.insert(QStringLiteral("jobId"), jobId);
        checkpoint.insert(QStringLiteral("responsibilityId"), responsibilityId);
        checkpoint.insert(QStringLiteral("eventId"), eventId);
        checkpoint.insert(QStringLiteral("actionClass"), QStringLiteral("local_analysis"));
        checkpoint.insert(QStringLiteral("stageId"), QStringLiteral("stage-42"));
        QVERIFY(coordinator.checkpointJob(jobId, token, checkpoint));
        QVERIFY(coordinator.advanceJobCheckpoint(jobId, token,
                                                   QStringLiteral("inference_started")));
        QVERIFY(!coordinator.advanceJobCheckpoint(jobId, QStringLiteral("stale-token"),
                                                   QStringLiteral("result_persisted")));

        const qint64 future = QDateTime::currentMSecsSinceEpoch() + 10 * 60 * 1000;
        QCOMPARE(coordinator.recoverExpiredLeases(future), 1);
        QCOMPARE(jobState(coordinator, jobId),
                 attempt < 3 ? QStringLiteral("queued") : QStringLiteral("uncertain"));
    }

    const QVariantMap completedRecoveryEvent = ingest(
        coordinator, responsibilityId, QStringLiteral("result-persisted-no-replay"),
        QStringLiteral("local_analysis"));
    const QString completedRecoveryJobId =
        completedRecoveryEvent.value(QStringLiteral("jobId")).toString();
    const QVariantMap completedRecoveryClaim = coordinator.claimNextJob(
        QStringLiteral("result-worker"), 60000);
    QCOMPARE(completedRecoveryClaim.value(QStringLiteral("id")).toString(),
             completedRecoveryJobId);
    const QString completedRecoveryToken =
        completedRecoveryClaim.value(QStringLiteral("leaseToken")).toString();
    QVariantMap completedCheckpoint{
        {QStringLiteral("schema"), QStringLiteral("proactive-readonly-analysis-v1")},
        {QStringLiteral("phase"), QStringLiteral("analysis_queued")},
        {QStringLiteral("replaySafe"), true},
        {QStringLiteral("jobId"), completedRecoveryJobId},
        {QStringLiteral("responsibilityId"), responsibilityId},
        {QStringLiteral("eventId"), completedRecoveryEvent.value(QStringLiteral("eventId"))},
        {QStringLiteral("actionClass"), QStringLiteral("local_analysis")}};
    QVERIFY(coordinator.checkpointJob(completedRecoveryJobId, completedRecoveryToken,
                                      completedCheckpoint));
    QVERIFY(coordinator.advanceJobCheckpoint(completedRecoveryJobId, completedRecoveryToken,
                                              QStringLiteral("inference_started")));
    QVERIFY(coordinator.advanceJobCheckpoint(completedRecoveryJobId, completedRecoveryToken,
                                              QStringLiteral("result_persisted")));
    QCOMPARE(coordinator.recoverExpiredLeases(
                 QDateTime::currentMSecsSinceEpoch() + 10 * 60 * 1000), 1);
    QCOMPARE(jobState(coordinator, completedRecoveryJobId), QStringLiteral("uncertain"));
}

void ProactiveCoordinatorTests::startupRecoversExpiredLeasesWithGlobalGateDisabled()
{
    QString jobId;
    {
        ProactiveCoordinator coordinator(databasePath());
        const QString responsibilityId = create(coordinator);
        const QVariantMap accepted = ingest(coordinator, responsibilityId,
                                            QStringLiteral("restart-expired-lease"));
        jobId = accepted.value(QStringLiteral("jobId")).toString();
        QVERIFY(!jobId.isEmpty());
        const QVariantMap claim = coordinator.claimNextJob(QStringLiteral("worker-before-crash"), 60000);
        QCOMPARE(claim.value(QStringLiteral("id")).toString(), jobId);
    }

    const QString connectionName = QStringLiteral("expired_lease_restart_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        db.setDatabaseName(databasePath());
        QVERIFY(db.open());
        QSqlQuery expire(db);
        expire.prepare(QStringLiteral("UPDATE jobs SET lease_expires_at_ms=:expired WHERE id=:id"));
        expire.bindValue(QStringLiteral(":expired"), QDateTime::currentMSecsSinceEpoch() - 1);
        expire.bindValue(QStringLiteral(":id"), jobId);
        QVERIFY(expire.exec() && expire.numRowsAffected() == 1);
        QSqlQuery disable(db);
        QVERIFY(disable.exec(QStringLiteral("UPDATE coordinator_state SET enabled=0 WHERE id=1")));
        db.close();
    }
    QSqlDatabase::removeDatabase(connectionName);

    ProactiveCoordinator restarted(databasePath());
    QVERIFY2(restarted.ready(), qPrintable(restarted.storageError()));
    QVERIFY(!restarted.globallyEnabled());
    QCOMPARE(jobState(restarted, jobId), QStringLiteral("uncertain"));
    QCOMPARE(restarted.jobs().first().toMap().value(QStringLiteral("detail")).toString(),
             QStringLiteral("lease_expired_requires_review"));
    QVERIFY(restarted.claimNextJob(QStringLiteral("worker-after-restart"), 60000).isEmpty());
    QCOMPARE(jobState(restarted, jobId), QStringLiteral("uncertain"));
}

void ProactiveCoordinatorTests::restartAndConcurrentInstancesDoNotReplayOrDoubleClaim()
{
    const QString dbPath = databasePath();
    QString responsibilityId;
    QString jobId;
    {
        ProactiveCoordinator initial(dbPath);
        responsibilityId = create(initial);
        const QVariantMap accepted = ingest(initial, responsibilityId,
                                            QStringLiteral("multi-instance-crash-matrix"));
        QVERIFY(accepted.value(QStringLiteral("ok")).toBool());
        jobId = accepted.value(QStringLiteral("jobId")).toString();
        QVERIFY(!jobId.isEmpty());
    }

    // Two independent SQLite connections race for the same durable queued job.
    QSemaphore ready;
    QSemaphore startTogether;
    QVariantMap claimA;
    QVariantMap claimB;
    QString storageErrorA;
    QString storageErrorB;
    bool readyA = false;
    bool readyB = false;
    QThread *workerA = QThread::create([&]() {
        ProactiveCoordinator coordinator(dbPath);
        readyA = coordinator.ready();
        storageErrorA = coordinator.storageError();
        ready.release();
        if (readyA) {
            startTogether.acquire();
            claimA = coordinator.claimNextJob(QStringLiteral("crash-matrix-a"), 60000);
        }
    });
    QThread *workerB = QThread::create([&]() {
        ProactiveCoordinator coordinator(dbPath);
        readyB = coordinator.ready();
        storageErrorB = coordinator.storageError();
        ready.release();
        if (readyB) {
            startTogether.acquire();
            claimB = coordinator.claimNextJob(QStringLiteral("crash-matrix-b"), 60000);
        }
    });
    workerA->start();
    const bool firstReady = ready.tryAcquire(1, 10000);
    if (!firstReady || !readyA) {
        startTogether.release();
        if (!workerA->wait(10000)) workerA->wait();
        delete workerA;
        delete workerB;
        QVERIFY2(firstReady && readyA, qPrintable(storageErrorA));
        return;
    }
    workerB->start();
    const bool secondReady = ready.tryAcquire(1, 10000);
    startTogether.release(2);
    const bool workerAFinished = workerA->wait(10000);
    const bool workerBFinished = workerB->wait(10000);
    if (!workerAFinished) workerA->wait();
    if (!workerBFinished) workerB->wait();
    delete workerA;
    delete workerB;
    QVERIFY(firstReady);
    QVERIFY(secondReady);
    QVERIFY2(readyB, qPrintable(storageErrorB));
    QVERIFY(workerAFinished);
    QVERIFY(workerBFinished);

    const bool aClaimed = claimA.value(QStringLiteral("id")).toString() == jobId;
    const bool bClaimed = claimB.value(QStringLiteral("id")).toString() == jobId;
    QVERIFY(aClaimed != bClaimed);
    const QVariantMap winningClaim = aClaimed ? claimA : claimB;
    QVERIFY(!winningClaim.value(QStringLiteral("leaseToken")).toString().isEmpty());

    // Simulate process loss after the lease commit. On restart the stale lease
    // becomes uncertain and the original event remains deduplicated.
    const QString connectionName = QStringLiteral("crash_matrix_expire_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        db.setDatabaseName(dbPath);
        QVERIFY(db.open());
        QSqlQuery expire(db);
        expire.prepare(QStringLiteral(
            "UPDATE jobs SET lease_expires_at_ms=:expired WHERE id=:id AND state='running'"));
        expire.bindValue(QStringLiteral(":expired"), QDateTime::currentMSecsSinceEpoch() - 1);
        expire.bindValue(QStringLiteral(":id"), jobId);
        QVERIFY(expire.exec());
        QCOMPARE(expire.numRowsAffected(), 1);
        expire.finish();
        db.close();
    }
    QSqlDatabase::removeDatabase(connectionName);

    ProactiveCoordinator restarted(dbPath);
    QVERIFY2(restarted.ready(), qPrintable(restarted.storageError()));
    QCOMPARE(jobState(restarted, jobId), QStringLiteral("uncertain"));
    QVERIFY(restarted.claimNextJob(QStringLiteral("after-restart"), 60000).isEmpty());
    const QVariantMap duplicate = ingest(restarted, responsibilityId,
                                         QStringLiteral("multi-instance-crash-matrix"));
    QVERIFY(duplicate.value(QStringLiteral("ok")).toBool());
    QVERIFY(duplicate.value(QStringLiteral("duplicate")).toBool());
    QCOMPARE(restarted.jobs().size(), 1);
    QCOMPARE(jobState(restarted, jobId), QStringLiteral("uncertain"));
    QVERIFY(restarted.resolveUncertainJob(jobId, QStringLiteral("failed"),
                                          QStringLiteral("Revisión de recuperación de prueba.")));
}

void ProactiveCoordinatorTests::queueAdmissionFailuresRetryWithBackoffThenQuarantine()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString responsibilityId = create(coordinator);
    const QVariantMap accepted = ingest(coordinator, responsibilityId,
                                        QStringLiteral("queue-full-retry"));
    const QString jobId = accepted.value(QStringLiteral("jobId")).toString();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    QVariantMap claim = coordinator.claimNextJob(QStringLiteral("worker-first"), 60000);
    QVERIFY(!claim.isEmpty());
    QVERIFY(coordinator.retryQueueFullJob(jobId,
        claim.value(QStringLiteral("leaseToken")).toString(), now - 120000));
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("deferred"));
    QVariantMap row = coordinator.jobs().first().toMap();
    QCOMPARE(row.value(QStringLiteral("detail")).toString(),
             QStringLiteral("preflight_queue_full_retry"));
    QVERIFY(row.value(QStringLiteral("notBeforeMs")).toLongLong() <= now);

    claim = coordinator.claimNextJob(QStringLiteral("worker-second"), 60000);
    QVERIFY(!claim.isEmpty());
    QVERIFY(coordinator.retryQueueFullJob(jobId,
        claim.value(QStringLiteral("leaseToken")).toString(), now - 300000));
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("deferred"));
    row = coordinator.jobs().first().toMap();
    QVERIFY(row.value(QStringLiteral("notBeforeMs")).toLongLong() <= now);

    claim = coordinator.claimNextJob(QStringLiteral("worker-third"), 60000);
    QVERIFY(!claim.isEmpty());
    QVERIFY(coordinator.retryQueueFullJob(jobId,
        claim.value(QStringLiteral("leaseToken")).toString(), now));
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("quarantined"));
    row = coordinator.jobs().first().toMap();
    QCOMPARE(row.value(QStringLiteral("detail")).toString(),
             QStringLiteral("preflight_queue_full_quarantined"));
    QCOMPARE(row.value(QStringLiteral("notBeforeMs")).toLongLong(), 0LL);
    QVERIFY(coordinator.claimNextJob(QStringLiteral("worker-fourth"), 60000).isEmpty());
    QVERIFY(!coordinator.retryQueueFullJob(jobId, QStringLiteral("old-lease"), now));
}

void ProactiveCoordinatorTests::quarantinedJobRequiresExplicitRetryAndCurrentGrants()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString responsibilityId = create(coordinator);
    const QVariantMap accepted = ingest(coordinator, responsibilityId,
                                        QStringLiteral("manual-quarantine-retry"));
    const QString jobId = accepted.value(QStringLiteral("jobId")).toString();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (int attempt = 1; attempt <= 3; ++attempt) {
        const QVariantMap claim = coordinator.claimNextJob(
            QStringLiteral("worker-%1").arg(attempt), 60000);
        QCOMPARE(claim.value(QStringLiteral("id")).toString(), jobId);
        const qint64 retryTime = attempt == 1 ? now - 120000
            : attempt == 2 ? now - 300000 : now;
        QVERIFY(coordinator.retryQueueFullJob(jobId,
            claim.value(QStringLiteral("leaseToken")).toString(), retryTime));
    }
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("quarantined"));
    QVERIFY(coordinator.claimNextJob(QStringLiteral("automatic-retry"), 60000).isEmpty());
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("quarantined"));
    coordinator.setPrivacySuppressed(true);
    QVERIFY(!coordinator.retryQuarantinedJob(jobId));
    coordinator.setPrivacySuppressed(false);
    QVERIFY(coordinator.retryQuarantinedJob(jobId));
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("queued"));
    const QVariantMap row = coordinator.jobs().first().toMap();
    QCOMPARE(row.value(QStringLiteral("attempt")).toInt(), 0);
    QCOMPARE(row.value(QStringLiteral("detail")).toString(),
             QStringLiteral("manual_retry_after_quarantine"));
    QVariantMap restarted = coordinator.claimNextJob(QStringLiteral("user-retry"), 60000);
    QCOMPARE(restarted.value(QStringLiteral("id")).toString(), jobId);
    QVERIFY(!coordinator.retryQuarantinedJob(jobId));
    for (int attempt = 1; attempt <= 3; ++attempt) {
        const qint64 retryTime = attempt == 1 ? now - 120000
            : attempt == 2 ? now - 300000 : now;
        QVERIFY(coordinator.retryQueueFullJob(jobId,
            restarted.value(QStringLiteral("leaseToken")).toString(), retryTime));
        if (attempt < 3)
            restarted = coordinator.claimNextJob(
                QStringLiteral("worker-after-manual-%1").arg(attempt), 60000);
    }
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("quarantined"));
    QVERIFY(coordinator.revokeSourceGrant(responsibilityId, QStringLiteral("gmail-primary"),
        QStringLiteral("user@example.test"), QStringLiteral("inbox")));
    QVERIFY(!coordinator.retryQuarantinedJob(jobId));
}

void ProactiveCoordinatorTests::personalMemoryEvidenceRevalidatesResponsibilityAndPrivacy()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY(coordinator.ready());
    const QString responsibilityId = create(coordinator, QStringLiteral("bounded"), true, 30);
    const QVariantMap ingested = ingest(coordinator, responsibilityId,
                                        QStringLiteral("manual-memory-evidence"));
    QVERIFY(ingested.value(QStringLiteral("ok")).toBool());
    const QString jobId = ingested.value(QStringLiteral("jobId")).toString();
    const QVariantMap claim = coordinator.claimNextJob(QStringLiteral("memory-evidence-worker"),
                                                        30000);
    QCOMPARE(claim.value(QStringLiteral("id")).toString(), jobId);
    QVERIFY(coordinator.finishJob(jobId, claim.value(QStringLiteral("leaseToken")).toString(),
                                  true, QStringLiteral("analysis_complete")));

    const QVariantMap evidence = coordinator.personalMemoryEvidence(jobId);
    QVERIFY(evidence.value(QStringLiteral("ok")).toBool());
    QCOMPARE(evidence.value(QStringLiteral("sourceId")).toString(), QStringLiteral("gmail-primary"));
    QCOMPARE(evidence.value(QStringLiteral("title")).toString(), QStringLiteral("Cambio de agenda"));
    QCOMPARE(evidence.value(QStringLiteral("summary")).toString(),
             QStringLiteral("Hay una novedad"));
    QCOMPARE(evidence.value(QStringLiteral("retentionDays")).toInt(), 30);
    QVERIFY(evidence.value(QStringLiteral("retentionExpiresAtMs")).toLongLong()
            > QDateTime::currentMSecsSinceEpoch());
    QVERIFY(!evidence.contains(QStringLiteral("response")));
    QVERIFY(!evidence.contains(QStringLiteral("eventUri")));

    coordinator.setPrivacySuppressed(true);
    QCOMPARE(coordinator.personalMemoryEvidence(jobId).value(QStringLiteral("error")).toString(),
             QStringLiteral("privacy_mode"));
    coordinator.setPrivacySuppressed(false);
    QVERIFY(coordinator.setGloballyEnabled(false));
    QCOMPARE(coordinator.personalMemoryEvidence(jobId).value(QStringLiteral("error")).toString(),
             QStringLiteral("global_agent_disabled"));
    QVERIFY(coordinator.setGloballyEnabled(true));
    QVERIFY(coordinator.revokeSourceGrant(responsibilityId, QStringLiteral("gmail-primary"),
                                         QStringLiteral("user@example.test"),
                                         QStringLiteral("inbox")));
    QCOMPARE(coordinator.personalMemoryEvidence(jobId).value(QStringLiteral("error")).toString(),
             QStringLiteral("source_grant_not_current"));
}

void ProactiveCoordinatorTests::claimedJobsReturnEvidenceAndCanBeTerminatedSafely()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString id = create(coordinator);
    const QVariantMap accepted = ingest(coordinator, id, QStringLiteral("stop-1"));
    const QString jobId = accepted.value(QStringLiteral("jobId")).toString();
    const QVariantMap claim = coordinator.claimNextJob(QStringLiteral("worker"), 60000);
    QVERIFY(!claim.isEmpty());
    const QString token = claim.value(QStringLiteral("leaseToken")).toString();
    QVERIFY(!coordinator.terminateJob(jobId, QStringLiteral("wrong-token"),
                                      QStringLiteral("uncertain"), QStringLiteral("motivo")));
    QVERIFY(coordinator.terminateJob(jobId, token, QStringLiteral("uncertain"),
                                     QStringLiteral("interrupt")));
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("uncertain"));
    QVERIFY(!coordinator.terminateJob(jobId, token, QStringLiteral("completed"),
                                      QStringLiteral("estado no permitido")));
}

void ProactiveCoordinatorTests::computePlacementLeavesMismatchedJobsQueued()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY(coordinator.setGloballyEnabled(true));
    const QVariantMap localGrant{{QStringLiteral("sourceId"), QStringLiteral("local-reminders")},
                                 {QStringLiteral("type"), QStringLiteral("local")},
                                 {QStringLiteral("accountId"), QStringLiteral("local")},
                                 {QStringLiteral("resourceId"), QStringLiteral("")},
                                 {QStringLiteral("enabled"), true},
                                 {QStringLiteral("authorized"), true}};
    const auto createWithPlacement = [&coordinator, &localGrant](const QString &title,
                                                                  const QString &placement) {
        return coordinator.createResponsibility({
            {QStringLiteral("title"), title},
            {QStringLiteral("objective"), QStringLiteral("Analizar con la ubicación solicitada.")},
            {QStringLiteral("mode"), QStringLiteral("bounded")},
            {QStringLiteral("computePolicy"), QVariantMap{
                 {QStringLiteral("preferred"), placement}}},
            {QStringLiteral("sources"), QVariantList{localGrant}}})
            .value(QStringLiteral("id")).toString();
    };
    const QString cpuId = createWithPlacement(QStringLiteral("CPU"), QStringLiteral("cpu"));
    const QString gpu0Id = createWithPlacement(QStringLiteral("GPU 0"), QStringLiteral("gpu0"));
    const QString gpu1Id = createWithPlacement(QStringLiteral("GPU 1"), QStringLiteral("gpu1"));
    const QString splitId = createWithPlacement(QStringLiteral("Split"), QStringLiteral("split"));
    const QString autoId = createWithPlacement(QStringLiteral("Automática"), QStringLiteral("auto"));
    QVERIFY(!cpuId.isEmpty());
    QVERIFY(!gpu0Id.isEmpty());
    QVERIFY(!gpu1Id.isEmpty());
    QVERIFY(!splitId.isEmpty());
    QVERIFY(!autoId.isEmpty());

    const auto enqueue = [&coordinator](const QString &responsibilityId, const QString &key) {
        return coordinator.ingestEvent({
            {QStringLiteral("responsibilityId"), responsibilityId},
            {QStringLiteral("sourceId"), QStringLiteral("local-reminders")},
            {QStringLiteral("accountId"), QStringLiteral("local")},
            {QStringLiteral("resourceId"), QStringLiteral("")},
            {QStringLiteral("dedupeKey"), key},
            {QStringLiteral("occurredAtUtc"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
            {QStringLiteral("kind"), QStringLiteral("local.reminder_due")},
            {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
            {QStringLiteral("evidence"), QVariantMap{{QStringLiteral("title"), key}}}});
    };
    const QVariantMap cpuEvent = enqueue(cpuId, QStringLiteral("cpu-event"));
    const QVariantMap gpu0Event = enqueue(gpu0Id, QStringLiteral("gpu0-event"));
    const QVariantMap gpu1Event = enqueue(gpu1Id, QStringLiteral("gpu1-event"));
    const QVariantMap splitEvent = enqueue(splitId, QStringLiteral("split-event"));
    const QVariantMap autoEvent = enqueue(autoId, QStringLiteral("auto-event"));
    QVERIFY(cpuEvent.value(QStringLiteral("ok")).toBool());
    QVERIFY(gpu0Event.value(QStringLiteral("ok")).toBool());
    QVERIFY(gpu1Event.value(QStringLiteral("ok")).toBool());
    QVERIFY(splitEvent.value(QStringLiteral("ok")).toBool());
    QVERIFY(autoEvent.value(QStringLiteral("ok")).toBool());

    const QVariantMap gpu0Claim = coordinator.claimNextJob(QStringLiteral("worker"), 60000,
                                                            QStringLiteral("gpu0"));
    QCOMPARE(gpu0Claim.value(QStringLiteral("responsibilityId")).toString(), gpu0Id);
    QCOMPARE(jobState(coordinator, cpuEvent.value(QStringLiteral("jobId")).toString()),
             QStringLiteral("queued"));
    QCOMPARE(jobState(coordinator, gpu1Event.value(QStringLiteral("jobId")).toString()),
             QStringLiteral("queued"));
    const QVariantMap automaticClaim = coordinator.claimNextJob(QStringLiteral("worker"), 60000);
    QCOMPARE(automaticClaim.value(QStringLiteral("responsibilityId")).toString(), autoId);
    QCOMPARE(coordinator.claimNextJob(QStringLiteral("worker"), 60000,
                                      QStringLiteral("cpu")).value(QStringLiteral("responsibilityId")).toString(),
             cpuId);
    QCOMPARE(coordinator.claimNextJob(QStringLiteral("worker"), 60000,
                                      QStringLiteral("gpu1")).value(QStringLiteral("responsibilityId")).toString(),
             gpu1Id);
    QCOMPARE(coordinator.claimNextJob(QStringLiteral("worker"), 60000,
                                      QStringLiteral("split")).value(QStringLiteral("responsibilityId")).toString(),
             splitId);
}

void ProactiveCoordinatorTests::deferAndCancelOnlyPendingJobs()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY2(coordinator.ready(), qPrintable(coordinator.storageError()));
    const QString id = create(coordinator);
    const QVariantMap first = ingest(coordinator, id, QStringLiteral("defer-once"));
    const QString deferredId = first.value(QStringLiteral("jobId")).toString();
    QVERIFY(!deferredId.isEmpty());

    const qint64 before = QDateTime::currentMSecsSinceEpoch();
    QVERIFY(coordinator.deferPendingJob(deferredId, 3600));
    QCOMPARE(jobState(coordinator, deferredId), QStringLiteral("deferred"));
    bool foundDeferred = false;
    for (const QVariant &value : coordinator.jobs()) {
        const QVariantMap job = value.toMap();
        if (job.value(QStringLiteral("id")).toString() != deferredId) continue;
        foundDeferred = true;
        QVERIFY(job.value(QStringLiteral("notBeforeMs")).toLongLong() >= before + 3600LL * 1000);
    }
    QVERIFY(foundDeferred);
    QVERIFY(!coordinator.deferPendingJob(QStringLiteral("missing"), 3600));
    QVERIFY(coordinator.setResponsibilityPaused(id, true));
    QVERIFY(coordinator.setResponsibilityPaused(id, false));
    QCOMPARE(jobState(coordinator, deferredId), QStringLiteral("deferred"));
    QVERIFY(coordinator.cancelPendingJob(deferredId));
    QCOMPARE(jobState(coordinator, deferredId), QStringLiteral("cancelled"));
    QVERIFY(!coordinator.cancelPendingJob(deferredId));

    const QVariantMap second = ingest(coordinator, id, QStringLiteral("running-is-immutable"));
    const QString runningId = second.value(QStringLiteral("jobId")).toString();
    const QVariantMap claim = coordinator.claimNextJob(QStringLiteral("worker"), 30000);
    QCOMPARE(claim.value(QStringLiteral("id")).toString(), runningId);
    QVERIFY(!coordinator.deferPendingJob(runningId, 3600));
    QVERIFY(!coordinator.cancelPendingJob(runningId));
    QCOMPARE(jobState(coordinator, runningId), QStringLiteral("running"));
}

void ProactiveCoordinatorTests::pauseAndRevokeStopFutureWorkAndInvalidateWorkers()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString id = create(coordinator);
    const QVariantMap accepted = ingest(coordinator, id, QStringLiteral("pause-1"));
    const QString jobId = accepted.value(QStringLiteral("jobId")).toString();
    const QVariantMap claim = coordinator.claimNextJob(QStringLiteral("worker"), 60000);
    QVERIFY(!claim.isEmpty());
    const QString token = claim.value(QStringLiteral("leaseToken")).toString();
    QVERIFY(coordinator.setResponsibilityPaused(id, true));
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("uncertain"));
    QVERIFY(!coordinator.finishJob(jobId, token, true));
    QVERIFY(coordinator.setResponsibilityPaused(id, false));
    QVERIFY(coordinator.revokeResponsibility(id, QStringLiteral("revocado")));
    const QVariantMap rejected = ingest(coordinator, id, QStringLiteral("pause-2"));
    QVERIFY(!rejected.value(QStringLiteral("ok")).toBool());
}

void ProactiveCoordinatorTests::revokingSourceGrantCancelsItsPendingWork()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString id = create(coordinator);
    const QVariantMap accepted = ingest(coordinator, id, QStringLiteral("revoke-source-1"));
    QVERIFY(accepted.value(QStringLiteral("ok")).toBool());
    const QString jobId = accepted.value(QStringLiteral("jobId")).toString();
    QVERIFY(!jobId.isEmpty());
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("queued"));
    QVERIFY(!coordinator.revokeSourceGrant(id, QStringLiteral("gmail-primary"),
                                           QStringLiteral("other@example.test"),
                                           QStringLiteral("inbox")));
    QVERIFY(coordinator.revokeSourceGrant(id, QStringLiteral("gmail-primary"),
                                          QStringLiteral("user@example.test"),
                                          QStringLiteral("inbox")));
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("cancelled"));
    const QVariantMap rejected = ingest(coordinator, id, QStringLiteral("revoke-source-2"));
    QVERIFY(!rejected.value(QStringLiteral("ok")).toBool());
    const QVariantMap source = coordinator.responsibilities().first().toMap()
        .value(QStringLiteral("sources")).toList().first().toMap();
    QVERIFY(!source.value(QStringLiteral("enabled")).toBool());
    QVERIFY(!source.value(QStringLiteral("authorized")).toBool());
}

void ProactiveCoordinatorTests::sourceGrantExpiryIsValidatedAndStopsIngestion()
{
    ProactiveCoordinator coordinator(databasePath());
    QVERIFY(coordinator.setGloballyEnabled(true));

    QVariantMap staleSource = source();
    staleSource.insert(QStringLiteral("expiresAtUtc"),
        QDateTime::currentDateTimeUtc().addSecs(-1).toString(Qt::ISODateWithMs));
    const QVariantMap expired = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Grant vencido")},
        {QStringLiteral("objective"), QStringLiteral("Un permiso vencido no se puede crear ni usar.")},
        {QStringLiteral("sources"), QVariantList{staleSource}}});
    QVERIFY(!expired.value(QStringLiteral("ok")).toBool());
    QCOMPARE(expired.value(QStringLiteral("error")).toString(),
             QStringLiteral("source_grant_invalid"));

    QVariantMap expiringSource = source();
    expiringSource.insert(QStringLiteral("expiresAtUtc"),
        QDateTime::currentDateTimeUtc().addMSecs(1800).toString(Qt::ISODateWithMs));
    const QVariantMap created = coordinator.createResponsibility({
        {QStringLiteral("title"), QStringLiteral("Grant temporal")},
        {QStringLiteral("objective"), QStringLiteral("La autorización deja de aplicar al alcanzar su vencimiento UTC.")},
        {QStringLiteral("mode"), QStringLiteral("bounded")},
        {QStringLiteral("sources"), QVariantList{expiringSource}}});
    QVERIFY2(created.value(QStringLiteral("ok")).toBool(),
             qPrintable(created.value(QStringLiteral("error")).toString()));

    const auto authorizedEvent = [](const QString &dedupeKey) {
        return QVariantMap{
            {QStringLiteral("sourceId"), QStringLiteral("gmail-primary")},
            {QStringLiteral("accountId"), QStringLiteral("user@example.test")},
            {QStringLiteral("resourceId"), QStringLiteral("inbox")},
            {QStringLiteral("sourceVersion"), dedupeKey},
            {QStringLiteral("dedupeKey"), dedupeKey},
            {QStringLiteral("occurredAtUtc"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
            {QStringLiteral("kind"), QStringLiteral("mail_change")},
            {QStringLiteral("actionClass"), QStringLiteral("read_only")},
            {QStringLiteral("evidence"), QVariantMap{{QStringLiteral("title"), QStringLiteral("Novedad autorizada")}}}};
    };
    QCOMPARE(coordinator.ingestAuthorizedEvent(authorizedEvent(QStringLiteral("before-expiry"))).size(), 1);
    QTest::qWait(1900);
    QCOMPARE(coordinator.ingestAuthorizedEvent(authorizedEvent(QStringLiteral("after-expiry"))).size(), 0);
    QCOMPARE(coordinator.jobs(10).size(), 1);
}

void ProactiveCoordinatorTests::approvalsArePayloadBoundExpiringAndSingleUse()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString id = create(coordinator);
    const QString hash(64, QLatin1Char('a'));
    const QString expiry = QDateTime::currentDateTimeUtc().addSecs(300).toString(Qt::ISODateWithMs);
    const QVariantMap request = coordinator.requestApproval(id, QStringLiteral("google_calendar_create_event"),
                                                             QStringLiteral("user@example.test"), hash, expiry);
    QVERIFY(request.value(QStringLiteral("ok")).toBool());
    const QString approvalId = request.value(QStringLiteral("approvalId")).toString();
    const QString action = QStringLiteral("google_calendar_create_event");
    QVERIFY(!coordinator.consumeApproval(approvalId, id, action, QStringLiteral("user@example.test"), hash));
    QVERIFY(coordinator.decideApproval(approvalId, true));
    QVERIFY(!coordinator.consumeApproval(approvalId, id + QStringLiteral("-other"), action,
                                         QStringLiteral("user@example.test"), hash));
    QVERIFY(!coordinator.consumeApproval(approvalId, id, QStringLiteral("gmail_draft"),
                                         QStringLiteral("user@example.test"), hash));
    QVERIFY(!coordinator.consumeApproval(approvalId, id, action, QStringLiteral("other@example.test"), hash));
    QVERIFY(!coordinator.consumeApproval(approvalId, id, action, QStringLiteral("user@example.test"),
                                         QString(64, QLatin1Char('b'))));
    QVERIFY(coordinator.consumeApproval(approvalId, id, action, QStringLiteral("user@example.test"), hash));
    QVERIFY(!coordinator.consumeApproval(approvalId, id, action, QStringLiteral("user@example.test"), hash));

    const QVariantMap expiring = coordinator.requestApproval(id, QStringLiteral("gmail_draft"),
                                                              QStringLiteral("user@example.test"), hash, expiry);
    QVERIFY(expiring.value(QStringLiteral("ok")).toBool());
    const QString expiringId = expiring.value(QStringLiteral("approvalId")).toString();
    QVERIFY(coordinator.decideApproval(expiringId, true));
    QVERIFY(!coordinator.consumeApproval(expiringId, id, QStringLiteral("gmail_draft"),
                                         QStringLiteral("user@example.test"), hash,
                                         QDateTime::currentMSecsSinceEpoch() + 10 * 60 * 1000));
}

void ProactiveCoordinatorTests::proposalLineIsParsedStrictlyAndRemoved()
{
    const QDateTime now(QDate(2027, 1, 4), QTime(10, 0));
    QString answer = QStringLiteral("## Inferencias del agente\n- Hay turno [E1].\n"
                                    "**Acción propuesta: recordatorio | 2027-01-05T09:30 | Turno con el dentista [E1]**");
    QVariantMap proposal = ProactiveActions::takeProposal(&answer, now, {QStringLiteral("09:30")});
    QCOMPARE(proposal.value(QStringLiteral("tool")).toString(),
             QString::fromLatin1(ProactiveActions::kReminderTool));
    const QVariantMap args = proposal.value(QStringLiteral("args")).toMap();
    QCOMPARE(args.value(QStringLiteral("title")).toString(), QStringLiteral("Turno con el dentista"));
    const QDateTime due = QDateTime::fromString(args.value(QStringLiteral("dueAt")).toString(), Qt::ISODate);
    QCOMPARE(due.toLocalTime(), QDateTime(QDate(2027, 1, 5), QTime(9, 30)));
    QCOMPARE(answer, QStringLiteral("## Inferencias del agente\n- Hay turno [E1]."));
    // Forma canónica estable: normalizar dos veces da lo mismo.
    QCOMPARE(ProactiveActions::normalizeArguments(
                 QString::fromLatin1(ProactiveActions::kReminderTool), args, now), args);

    const QStringList discarded{
        QStringLiteral("Acción propuesta: ninguna"),
        QStringLiteral("Acción propuesta: recordatorio | 2027-01-05 | Sin hora"),
        QStringLiteral("Acción propuesta: recordatorio | mañana 9 | Vago"),
        QStringLiteral("Acción propuesta: recordatorio | 2026-01-05T09:30 | Ya pasó"),
        QStringLiteral("Acción propuesta: recordatorio | 2027-02-30T09:30 | No existe"),
        QStringLiteral("Acción propuesta: recordatorio | 2027-01-05T09:30 | "),
        QStringLiteral("Acción propuesta: recordatorio | 2027-01-05T10:00 | Hora que el evento no dice"),
        QStringLiteral("Acción propuesta: borrar | 2027-01-05T09:30 | archivos")};
    for (const QString &line : discarded) {
        QString text = QStringLiteral("Hola\n") + line;
        QVERIFY2(ProactiveActions::takeProposal(&text, now, {QStringLiteral("09:30")}).isEmpty(), qPrintable(line));
        QCOMPARE(text, QStringLiteral("Hola"));
    }
    const auto times = [](const char *text, const char *due = "") {
        return ProactiveActions::statedTimes({{"summary", QString::fromUtf8(text)}, {"dueAt", QString::fromUtf8(due)}});
    };
    QCOMPARE(times("Vence hoy; mandá los plazos. Son 3 cajas a $ 40.000"), QStringList());
    QCOMPARE(times("", "2027-03-10T12:15:00-03:00"), QStringList({"12:15"}));
    for (const char *text : {"mañana a las 17", "17 hs", "a las 5 de la tarde", "a las cinco", "17:00", "17h00"})
        QVERIFY2(times(text).contains(QStringLiteral("17:00")), text);
    QVERIFY(times("a las ocho y media").contains(QStringLiteral("20:30")));
    QVERIFY(times("Sábado 13, 8:20, en ayunas").contains(QStringLiteral("08:20")));
    QVERIFY(!times("Turno el 11 de marzo a las 10:30").contains(QStringLiteral("09:00")));

    QString mention = QStringLiteral("La acción propuesta por el banco es pagar [E1].");
    const QString original = mention;
    QVERIFY(ProactiveActions::takeProposal(&mention, now, {QStringLiteral("09:30")}).isEmpty());
    QCOMPARE(mention, original);
}

// Aceptación de ING-04: ninguna aprobación vencida, repetida, cambiada o
// revocada llega a la ejecución.
void ProactiveCoordinatorTests::actionsRunOnlyWithTheExactCurrentApproval()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString id = create(coordinator);
    const QString tool = QString::fromLatin1(ProactiveActions::kReminderTool);
    int next = 0;
    const auto newJob = [&]() {
        const QString jobId = ingest(coordinator, id, QStringLiteral("action-%1").arg(++next))
                                  .value(QStringLiteral("jobId")).toString();
        const QVariantMap claim = coordinator.claimNextJob(QStringLiteral("worker"), 30000);
        coordinator.finishJob(jobId, claim.value(QStringLiteral("leaseToken")).toString(), true);
        return jobId;
    };
    const QVariantMap args{
        {QStringLiteral("dueAt"), QDateTime::currentDateTime().addDays(2)
             .toString(QStringLiteral("yyyy-MM-dd HH:mm"))},
        {QStringLiteral("title"), QStringLiteral("Pagar la luz")}};
    const auto propose = [&](const QString &jobId) {
        return coordinator.proposeAction(jobId, tool, args);
    };
    const auto ok = [](const QVariantMap &result) { return result.value(QStringLiteral("ok")).toBool(); };
    const auto state = [&](const QString &jobId) {
        return coordinator.actionForJob(jobId).value(QStringLiteral("state")).toString();
    };

    // Camino feliz, y una sola vez.
    QString job = newJob();
    QVariantMap proposed = propose(job);
    QVERIFY2(ok(proposed), qPrintable(proposed.value(QStringLiteral("error")).toString()));
    QString action = proposed.value(QStringLiteral("actionId")).toString();
    QString hash = proposed.value(QStringLiteral("hash")).toString();
    QCOMPARE(state(job), QStringLiteral("pending"));
    QVERIFY(!ok(propose(job)));                                            // una por trabajo
    QVERIFY(!ok(coordinator.claimAction(action, QString(64, QLatin1Char('a'))))); // otro contenido
    QVERIFY(!ok(coordinator.claimAction(action, QString())));
    const QVariantMap claimed = coordinator.claimAction(action, hash);
    QVERIFY(ok(claimed));
    QCOMPARE(claimed.value(QStringLiteral("args")).toMap(),
             proposed.value(QStringLiteral("args")).toMap());
    QVERIFY(!ok(coordinator.claimAction(action, hash)));                   // repetida
    QVERIFY(!ok(coordinator.editAction(action, args)));                    // ya en curso
    QVERIFY(coordinator.finishAction(action, true, QStringLiteral("r1")));
    QVERIFY(!coordinator.finishAction(action, false, QString()));
    QVERIFY(!ok(coordinator.claimAction(action, hash)));
    QVERIFY(!ok(coordinator.editAction(action, args)));
    QCOMPARE(state(job), QStringLiteral("executed"));

    // Editada: el hash viejo no sirve, el nuevo sí.
    job = newJob(); proposed = propose(job);
    action = proposed.value(QStringLiteral("actionId")).toString();
    hash = proposed.value(QStringLiteral("hash")).toString();
    QVariantMap changed = args;
    changed.insert(QStringLiteral("title"), QStringLiteral("Pagar el gas"));
    const QVariantMap edited = coordinator.editAction(action, changed);
    QVERIFY(ok(edited));
    QVERIFY(!ok(coordinator.claimAction(action, hash)));
    // Manipulada en el archivo después de mostrarla.
    const QString connection = QStringLiteral("tamper");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(databasePath());
        QVERIFY(db.open());
        QSqlQuery query(db);
        QVERIFY(query.exec(QStringLiteral("UPDATE proactive_actions SET args_json="
                                          "replace(args_json,'el gas','otra cosa')")));
        QVERIFY(!ok(coordinator.claimAction(action, edited.value(QStringLiteral("hash")).toString())));
        QVERIFY(query.exec(QStringLiteral("UPDATE proactive_actions SET args_json="
                                          "replace(args_json,'otra cosa','el gas')")));
    }
    QSqlDatabase::removeDatabase(connection);
    // Vencida: ni 24 h después ni pasada la hora del recordatorio.
    QVERIFY(!ok(coordinator.claimAction(action, edited.value(QStringLiteral("hash")).toString(),
                                        QDateTime::currentMSecsSinceEpoch() + 25LL * 3600 * 1000)));
    QCOMPARE(coordinator.actionForJob(job, QDateTime::currentMSecsSinceEpoch() + 25LL * 3600 * 1000)
                 .value(QStringLiteral("state")).toString(), QStringLiteral("expired"));
    QVERIFY(ok(coordinator.claimAction(action, edited.value(QStringLiteral("hash")).toString())));

    // Rechazada; editar la revive con otra aprobación.
    job = newJob(); proposed = propose(job);
    action = proposed.value(QStringLiteral("actionId")).toString();
    hash = proposed.value(QStringLiteral("hash")).toString();
    QVERIFY(coordinator.rejectAction(action));
    QVERIFY(!coordinator.rejectAction(action));
    QVERIFY(!ok(coordinator.claimAction(action, hash)));
    QCOMPARE(state(job), QStringLiteral("rejected"));
    QVERIFY(ok(coordinator.editAction(action, args)));
    QVERIFY(ok(coordinator.claimAction(action, hash)));

    // Revocada: pausa, modo sin acciones y apagado general.
    job = newJob(); proposed = propose(job);
    action = proposed.value(QStringLiteral("actionId")).toString();
    hash = proposed.value(QStringLiteral("hash")).toString();
    QVERIFY(coordinator.setResponsibilityPaused(id, true));
    QVERIFY(!ok(coordinator.claimAction(action, hash)));
    QVERIFY(!ok(coordinator.editAction(action, args)));
    QVERIFY(coordinator.setResponsibilityPaused(id, false));
    QVERIFY(coordinator.setResponsibilityMode(id, QStringLiteral("off")));
    QVERIFY(!ok(coordinator.claimAction(action, hash)));
    QVERIFY(coordinator.setResponsibilityMode(id, QStringLiteral("bounded")));
    QVERIFY(!ok(coordinator.claimAction(action, hash)));                   // no revive sola
    QCOMPARE(state(job), QStringLiteral("revoked"));
    QVERIFY(ok(coordinator.editAction(action, args)));
    QVERIFY(coordinator.setGloballyEnabled(false));
    QVERIFY(!ok(coordinator.claimAction(action, hash)));
    QVERIFY(coordinator.setGloballyEnabled(true));
    QVERIFY(!ok(coordinator.claimAction(action, hash)));
}

void ProactiveCoordinatorTests::actionsSurviveRestartWithoutRunningTwice()
{
    const QString tool = QString::fromLatin1(ProactiveActions::kReminderTool);
    QString job, action, hash;
    {
        ProactiveCoordinator coordinator(databasePath());
        const QString id = create(coordinator, QStringLiteral("bounded"), true, 1);
        job = ingest(coordinator, id, QStringLiteral("restart-action"))
                  .value(QStringLiteral("jobId")).toString();
        const QVariantMap claim = coordinator.claimNextJob(QStringLiteral("worker"), 30000);
        QVERIFY(coordinator.finishJob(job, claim.value(QStringLiteral("leaseToken")).toString(), true));
        const QVariantMap proposed = coordinator.proposeAction(job, tool,
            {{QStringLiteral("dueAt"), QDateTime::currentDateTime().addDays(3).toString(Qt::ISODate)},
             {QStringLiteral("title"), QStringLiteral("Turno")}});
        action = proposed.value(QStringLiteral("actionId")).toString();
        hash = proposed.value(QStringLiteral("hash")).toString();
    }
    {
        ProactiveCoordinator coordinator(databasePath());
        QCOMPARE(coordinator.actionForJob(job).value(QStringLiteral("hash")).toString(), hash);
        QVERIFY(coordinator.claimAction(action, hash).value(QStringLiteral("ok")).toBool());
        // Se corta acá: ni terminada ni fallada.
    }
    ProactiveCoordinator coordinator(databasePath());
    ProactiveCoordinator other(databasePath());
    QVERIFY(!coordinator.claimAction(action, hash).value(QStringLiteral("ok")).toBool());
    QVERIFY(!other.claimAction(action, hash).value(QStringLiteral("ok")).toBool());
    QVERIFY(coordinator.interruptedActions(60000).isEmpty());
    QCOMPARE(coordinator.interruptedActions(0), QStringList{action});
    QVERIFY(coordinator.finishAction(action, false, QStringLiteral("cortada")));
    QCOMPARE(coordinator.actionForJob(job).value(QStringLiteral("state")).toString(),
             QStringLiteral("failed"));
    // La retención también borra el contenido de la acción.
    QVERIFY(coordinator.redactExpiredDetails(
        QDateTime::currentMSecsSinceEpoch() + 2 * 24LL * 60 * 60 * 1000) > 0);
    QVERIFY(coordinator.actionForJob(job).value(QStringLiteral("args")).toMap().isEmpty());
}

void ProactiveCoordinatorTests::jobFeedbackPersistsAndExpiresWithResponsibilityRetention()
{
    QString jobId;
    {
        ProactiveCoordinator coordinator(databasePath());
        const QString responsibilityId = create(coordinator, QStringLiteral("bounded"), true, 1);
        QVERIFY(!responsibilityId.isEmpty());
        const QVariantMap accepted = ingest(coordinator, responsibilityId,
                                            QStringLiteral("feedback-event"));
        QVERIFY(accepted.value(QStringLiteral("ok")).toBool());
        jobId = accepted.value(QStringLiteral("jobId")).toString();
        QVERIFY(!jobId.isEmpty());
        QVERIFY(!coordinator.recordJobFeedback(jobId, QStringLiteral("helpful")));
        QVERIFY(!coordinator.recordJobFeedback(jobId, QStringLiteral("unknown")));

        const QVariantMap claim = coordinator.claimNextJob(QStringLiteral("feedback-worker"), 30000);
        QCOMPARE(claim.value(QStringLiteral("id")).toString(), jobId);
        QVERIFY(coordinator.finishJob(jobId, claim.value(QStringLiteral("leaseToken")).toString(),
                                      true, QStringLiteral("completed")));
        QVERIFY(coordinator.recordJobFeedback(jobId, QStringLiteral("helpful")));
        QVERIFY(coordinator.recordJobFeedback(jobId, QStringLiteral("not_helpful")));

        bool ratingFound = false;
        for (const QVariant &value : coordinator.jobs()) {
            const QVariantMap job = value.toMap();
            if (job.value(QStringLiteral("id")).toString() != jobId) continue;
            QCOMPARE(job.value(QStringLiteral("feedbackRating")).toString(),
                     QStringLiteral("not_helpful"));
            ratingFound = true;
        }
        QVERIFY(ratingFound);
    }

    ProactiveCoordinator restored(databasePath());
    QVERIFY2(restored.ready(), qPrintable(restored.storageError()));
    bool persisted = false;
    for (const QVariant &value : restored.jobs()) {
        const QVariantMap job = value.toMap();
        if (job.value(QStringLiteral("id")).toString() != jobId) continue;
        QCOMPARE(job.value(QStringLiteral("feedbackRating")).toString(),
                 QStringLiteral("not_helpful"));
        persisted = true;
    }
    QVERIFY(persisted);
    QVERIFY(restored.redactExpiredDetails(QDateTime::currentMSecsSinceEpoch()
                                          + 2 * 24LL * 60 * 60 * 1000) > 0);
    for (const QVariant &value : restored.jobs()) {
        const QVariantMap job = value.toMap();
        if (job.value(QStringLiteral("id")).toString() == jobId)
            QVERIFY(job.value(QStringLiteral("feedbackRating")).toString().isEmpty());
    }
}

void ProactiveCoordinatorTests::migratesSchemaV4ToV5WithFeedbackAvailable()
{
    QString jobId;
    {
        ProactiveCoordinator coordinator(databasePath());
        const QString responsibilityId = create(coordinator);
        const QVariantMap accepted = ingest(coordinator, responsibilityId,
                                            QStringLiteral("schema-v4-feedback"));
        jobId = accepted.value(QStringLiteral("jobId")).toString();
        QVERIFY(!jobId.isEmpty());
        const QVariantMap claim = coordinator.claimNextJob(QStringLiteral("migration-worker"), 30000);
        QCOMPARE(claim.value(QStringLiteral("id")).toString(), jobId);
        QVERIFY(coordinator.finishJob(jobId, claim.value(QStringLiteral("leaseToken")).toString(),
                                      true, QStringLiteral("completed")));
    }

    const QString connectionName = QStringLiteral("v4_feedback_prepare_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        db.setDatabaseName(databasePath());
        QVERIFY(db.open());
        QVERIFY(QSqlQuery(db).exec(QStringLiteral("DROP TABLE job_feedback")));
        QVERIFY(QSqlQuery(db).exec(QStringLiteral("PRAGMA user_version=4")));
        db.close();
    }
    QSqlDatabase::removeDatabase(connectionName);

    ProactiveCoordinator migrated(databasePath());
    QVERIFY2(migrated.ready(), qPrintable(migrated.storageError()));
    QVERIFY(migrated.recordJobFeedback(jobId, QStringLiteral("helpful")));
    for (const QVariant &value : migrated.jobs()) {
        const QVariantMap job = value.toMap();
        if (job.value(QStringLiteral("id")).toString() == jobId)
            QCOMPARE(job.value(QStringLiteral("feedbackRating")).toString(),
                     QStringLiteral("helpful"));
    }
}

void ProactiveCoordinatorTests::retentionRedactsOldDetailsAndPreservesDedupe()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString id = create(coordinator, QStringLiteral("bounded"), true, 1);
    QVERIFY(!id.isEmpty());
    QCOMPARE(coordinator.responsibilities().first().toMap()
                 .value(QStringLiteral("retentionDays")).toInt(), 1);

    const QString rawDedupeKey = QStringLiteral("private-message-id-123");
    const QVariantMap accepted = ingest(coordinator, id, rawDedupeKey);
    QVERIFY(accepted.value(QStringLiteral("ok")).toBool());
    const QString eventId = accepted.value(QStringLiteral("eventId")).toString();
    const QString jobId = accepted.value(QStringLiteral("jobId")).toString();
    const QVariantMap claim = coordinator.claimNextJob(QStringLiteral("retention-worker"), 30000);
    QCOMPARE(claim.value(QStringLiteral("id")).toString(), jobId);
    const QString lease = claim.value(QStringLiteral("leaseToken")).toString();
    QVERIFY(coordinator.checkpointJob(jobId, lease,
                                      {{QStringLiteral("privateCheckpoint"), QStringLiteral("secret stage")}}));
    QVERIFY(coordinator.finishJob(jobId, lease, true, QStringLiteral("private completion detail")));
    const QVariantMap runningEvent = ingest(coordinator, id, QStringLiteral("running-event"));
    QVERIFY(runningEvent.value(QStringLiteral("ok")).toBool());
    const QString runningJobId = runningEvent.value(QStringLiteral("jobId")).toString();
    const QVariantMap runningClaim = coordinator.claimNextJob(QStringLiteral("active-worker"), 30000);
    QCOMPARE(runningClaim.value(QStringLiteral("id")).toString(), runningJobId);
    const QVariantMap queuedEvent = ingest(coordinator, id, QStringLiteral("old-queued-event"));
    QVERIFY(queuedEvent.value(QStringLiteral("ok")).toBool());
    const QString queuedJobId = queuedEvent.value(QStringLiteral("jobId")).toString();
    QVERIFY(coordinator.recordDelivery(id, eventId, QStringLiteral("local"),
                                        QStringLiteral("private-delivery-id"),
                                        {{QStringLiteral("summary"), QStringLiteral("Private delivery detail")}}));
    const QString approvalHash(64, QLatin1Char('c'));
    const QString approvalExpiry = QDateTime::currentDateTimeUtc().addSecs(3600)
                                      .toString(Qt::ISODateWithMs);
    const QVariantMap approval = coordinator.requestApproval(
        id, QStringLiteral("calendar_write"), QStringLiteral("private-account@example.test"),
        approvalHash, approvalExpiry);
    QVERIFY(approval.value(QStringLiteral("ok")).toBool());

    const qint64 future = QDateTime::currentMSecsSinceEpoch() + 2 * 24LL * 60 * 60 * 1000;
    QVERIFY(coordinator.redactExpiredDetails(future) > 0);
    QVERIFY(coordinator.redactExpiredDetails(future) == 0);
    bool oldDecisionRedacted = false;
    for (const QVariant &value : coordinator.decisions(id)) {
        const QVariantMap decision = value.toMap();
        if (decision.value(QStringLiteral("eventId")).toString() == eventId) {
            oldDecisionRedacted = decision.value(QStringLiteral("evidence")).toMap().isEmpty();
            break;
        }
    }
    QVERIFY(oldDecisionRedacted);
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("completed"));
    QCOMPARE(jobState(coordinator, runningJobId), QStringLiteral("running"));
    QCOMPARE(jobState(coordinator, queuedJobId), QStringLiteral("discarded"));
    bool completedJobRedacted = false;
    for (const QVariant &value : coordinator.jobs()) {
        const QVariantMap job = value.toMap();
        if (job.value(QStringLiteral("id")).toString() == jobId) {
            completedJobRedacted = true;
            QCOMPARE(job.value(QStringLiteral("detail")).toString(), QStringLiteral("expired_by_retention"));
        }
    }
    QVERIFY(completedJobRedacted);
    const QVariantMap duplicate = ingest(coordinator, id, rawDedupeKey);
    QVERIFY(duplicate.value(QStringLiteral("ok")).toBool());
    QVERIFY(duplicate.value(QStringLiteral("duplicate")).toBool());
    QCOMPARE(duplicate.value(QStringLiteral("eventId")).toString(), eventId);

    const QString connectionName = QStringLiteral("retention_verify_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        db.setDatabaseName(databasePath());
        QVERIFY(db.open());
        QSqlQuery event(db);
        event.prepare(QStringLiteral("SELECT dedupe_key,event_json FROM events WHERE id=:id"));
        event.bindValue(QStringLiteral(":id"), eventId);
        QVERIFY(event.exec() && event.next());
        const QString storedHash = event.value(0).toString();
        const QString storedEvent = event.value(1).toString();
        const QString expectedHash = QString::fromLatin1(
            QCryptographicHash::hash(rawDedupeKey.toUtf8(), QCryptographicHash::Sha256).toHex());
        QCOMPARE(storedHash, expectedHash);
        QVERIFY(!storedEvent.contains(rawDedupeKey));
        QVERIFY(!storedEvent.contains(QStringLiteral("Hay una novedad")));
        QVERIFY(!QJsonDocument::fromJson(storedEvent.toUtf8()).object().contains(QStringLiteral("evidence")));

        QSqlQuery delivery(db);
        QVERIFY(delivery.exec(QStringLiteral("SELECT payload_json,dedupe_key FROM deliveries")));
        QVERIFY(delivery.next());
        QCOMPARE(delivery.value(0).toString(), QStringLiteral("{}"));
        QVERIFY(!delivery.value(1).toString().contains(QStringLiteral("private-delivery-id")));

        QSqlQuery runningEventDetails(db);
        runningEventDetails.prepare(QStringLiteral("SELECT event_json FROM events WHERE id=:id"));
        runningEventDetails.bindValue(QStringLiteral(":id"), runningEvent.value(QStringLiteral("eventId")));
        QVERIFY(runningEventDetails.exec() && runningEventDetails.next());
        QVERIFY(runningEventDetails.value(0).toString().contains(QStringLiteral("Hay una novedad")));

        QSqlQuery storedApproval(db);
        QVERIFY(storedApproval.exec(QStringLiteral(
            "SELECT state,action,account_id,payload_hash FROM approvals")));
        QVERIFY(storedApproval.next());
        QCOMPARE(storedApproval.value(0).toString(), QStringLiteral("expired"));
        QCOMPARE(storedApproval.value(1).toString(), QStringLiteral("expired"));
        QVERIFY(storedApproval.value(2).toString().isEmpty());
        QVERIFY(storedApproval.value(3).toString().isEmpty());
        db.close();
    }
    QSqlDatabase::removeDatabase(connectionName);
}

void ProactiveCoordinatorTests::migratesLegacyDedupeKeysAndRetentionDefaults()
{
    QString responsibilityId;
    QString eventId;
    const QString legacyEventDedupe = QStringLiteral("legacy-sensitive-event-key");
    const QString legacyDeliveryDedupe = QStringLiteral("legacy-sensitive-delivery-key");
    {
        ProactiveCoordinator coordinator(databasePath());
        responsibilityId = create(coordinator);
        const QVariantMap accepted = ingest(coordinator, responsibilityId, legacyEventDedupe);
        QVERIFY(accepted.value(QStringLiteral("ok")).toBool());
        eventId = accepted.value(QStringLiteral("eventId")).toString();
        QVERIFY(coordinator.recordDelivery(responsibilityId, eventId, QStringLiteral("local"),
                                            legacyDeliveryDedupe,
                                            {{QStringLiteral("summary"), QStringLiteral("Legacy summary")}}));
    }

    const QString connectionName = QStringLiteral("legacy_v2_prepare_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        db.setDatabaseName(databasePath());
        QVERIFY(db.open());
        QSqlQuery eventQuery(db);
        eventQuery.prepare(QStringLiteral("SELECT event_json FROM events WHERE id=:id"));
        eventQuery.bindValue(QStringLiteral(":id"), eventId);
        QVERIFY(eventQuery.exec() && eventQuery.next());
        QJsonObject oldEvent = QJsonDocument::fromJson(eventQuery.value(0).toString().toUtf8())
                                   .object();
        oldEvent.insert(QStringLiteral("dedupeKey"), legacyEventDedupe);
        QSqlQuery restoreEvent(db);
        restoreEvent.prepare(QStringLiteral("UPDATE events SET dedupe_key=:dedupe,event_json=:json WHERE id=:id"));
        restoreEvent.bindValue(QStringLiteral(":dedupe"), legacyEventDedupe);
        restoreEvent.bindValue(QStringLiteral(":json"), QString::fromUtf8(
            QJsonDocument(oldEvent).toJson(QJsonDocument::Compact)));
        restoreEvent.bindValue(QStringLiteral(":id"), eventId);
        QVERIFY(restoreEvent.exec());

        QSqlQuery restoreDelivery(db);
        restoreDelivery.prepare(QStringLiteral("UPDATE deliveries SET dedupe_key=:dedupe"));
        restoreDelivery.bindValue(QStringLiteral(":dedupe"), legacyDeliveryDedupe);
        QVERIFY(restoreDelivery.exec());

        QSqlQuery responsibility(db);
        responsibility.prepare(QStringLiteral("SELECT spec_json FROM responsibilities WHERE id=:id"));
        responsibility.bindValue(QStringLiteral(":id"), responsibilityId);
        QVERIFY(responsibility.exec() && responsibility.next());
        QJsonObject oldSpec = QJsonDocument::fromJson(responsibility.value(0).toString().toUtf8())
                                  .object();
        oldSpec.remove(QStringLiteral("retentionDays"));
        QSqlQuery restoreSpec(db);
        restoreSpec.prepare(QStringLiteral("UPDATE responsibilities SET spec_json=:spec WHERE id=:id"));
        restoreSpec.bindValue(QStringLiteral(":spec"), QString::fromUtf8(
            QJsonDocument(oldSpec).toJson(QJsonDocument::Compact)));
        restoreSpec.bindValue(QStringLiteral(":id"), responsibilityId);
        QVERIFY(restoreSpec.exec());
        QVERIFY(QSqlQuery(db).exec(QStringLiteral("PRAGMA user_version=2")));
        db.close();
    }
    QSqlDatabase::removeDatabase(connectionName);

    ProactiveCoordinator migrated(databasePath());
    QVERIFY2(migrated.ready(), qPrintable(migrated.storageError()));
    QCOMPARE(migrated.responsibilities().first().toMap()
                 .value(QStringLiteral("retentionDays")).toInt(), 90);
    const QVariantMap duplicate = ingest(migrated, responsibilityId, legacyEventDedupe);
    QVERIFY(duplicate.value(QStringLiteral("ok")).toBool());
    QVERIFY(duplicate.value(QStringLiteral("duplicate")).toBool());

    const QString verifyConnection = QStringLiteral("legacy_v3_verify_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), verifyConnection);
        db.setDatabaseName(databasePath());
        QVERIFY(db.open());
        QSqlQuery event(db);
        event.prepare(QStringLiteral("SELECT dedupe_key,event_json FROM events WHERE id=:id"));
        event.bindValue(QStringLiteral(":id"), eventId);
        QVERIFY(event.exec() && event.next());
        QCOMPARE(event.value(0).toString(), QString::fromLatin1(
            QCryptographicHash::hash(legacyEventDedupe.toUtf8(), QCryptographicHash::Sha256).toHex()));
        QVERIFY(!event.value(1).toString().contains(legacyEventDedupe));
        QSqlQuery delivery(db);
        QVERIFY(delivery.exec(QStringLiteral("SELECT dedupe_key FROM deliveries")) && delivery.next());
        QCOMPARE(delivery.value(0).toString(), QString::fromLatin1(
            QCryptographicHash::hash(legacyDeliveryDedupe.toUtf8(), QCryptographicHash::Sha256).toHex()));
        db.close();
    }
    QSqlDatabase::removeDatabase(verifyConnection);
}

void ProactiveCoordinatorTests::enforcesPerResponsibilityStorageBudget()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString id = create(coordinator, QStringLiteral("bounded"), true, 90, 1);
    QVERIFY(!id.isEmpty());
    QCOMPARE(coordinator.responsibilities().first().toMap()
                 .value(QStringLiteral("budgets")).toMap()
                 .value(QStringLiteral("storageMb")).toInt(), 1);
    const QVariantMap seed = ingest(coordinator, id, QStringLiteral("storage-seed"));
    QVERIFY(seed.value(QStringLiteral("ok")).toBool());

    const QString connectionName = QStringLiteral("storage_budget_fill_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        db.setDatabaseName(databasePath());
        QVERIFY(db.open());
        QSqlQuery bloat(db);
        bloat.prepare(QStringLiteral("UPDATE events SET event_json=:json WHERE id=:id"));
        bloat.bindValue(QStringLiteral(":json"), QStringLiteral("{\"evidence\":\"%1\"}")
                            .arg(QString(1024 * 1024, QLatin1Char('x'))));
        bloat.bindValue(QStringLiteral(":id"), seed.value(QStringLiteral("eventId")));
        QVERIFY(bloat.exec());
        db.close();
    }
    QSqlDatabase::removeDatabase(connectionName);

    const QVariantMap overflow = ingest(coordinator, id, QStringLiteral("storage-overflow"));
    QVERIFY(!overflow.value(QStringLiteral("ok")).toBool());
    QCOMPARE(overflow.value(QStringLiteral("error")).toString(),
             QStringLiteral("responsibility_storage_budget_exceeded"));
    QCOMPARE(coordinator.jobs(10).size(), 1);
}

void ProactiveCoordinatorTests::sourceCursorsAndDeliveriesPersistIdempotently()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString id = create(coordinator);
    QVERIFY(coordinator.setSourceCursor(id, QStringLiteral("gmail-primary"),
                                        QStringLiteral("history-19"), QStringLiteral("2026-12-04T16:00:00Z")));
    QCOMPARE(coordinator.sourceCursor(id, QStringLiteral("gmail-primary"))
                 .value(QStringLiteral("cursor")).toString(), QStringLiteral("history-19"));
    const QVariantMap event = ingest(coordinator, id, QStringLiteral("deliver-1"));
    const QString eventId = event.value(QStringLiteral("eventId")).toString();
    bool duplicate = false;
    const QVariantMap payload{{QStringLiteral("title"), QStringLiteral("Novedad")},
                              {QStringLiteral("summary"), QStringLiteral("Revisar agenda.")},
                              {QStringLiteral("body"), QStringLiteral("secret body should be excluded")}};
    QVERIFY(coordinator.recordDelivery(id, eventId, QStringLiteral("local"),
                                        QStringLiteral("daily:2026-12-04"), payload, &duplicate));
    QVERIFY(!duplicate);
    QVERIFY(coordinator.recordDelivery(id, eventId, QStringLiteral("local"),
                                        QStringLiteral("daily:2026-12-04"), payload, &duplicate));
    QVERIFY(duplicate);
    QVERIFY(!coordinator.recordDelivery(id, QStringLiteral("foreign-event"), QStringLiteral("local"),
                                         QStringLiteral("daily:other"), payload));
}

void ProactiveCoordinatorTests::sourceStatusRequiresExactGrantAndKeepsLastSuccessOnFailure()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString id = create(coordinator);
    QVERIFY(!id.isEmpty());
    QVERIFY(coordinator.globallyEnabled());
    const QVariantMap savedGrant = coordinator.responsibilities().first().toMap()
        .value(QStringLiteral("sources")).toList().first().toMap();
    QCOMPARE(savedGrant.value(QStringLiteral("sourceId")).toString(), QStringLiteral("gmail-primary"));
    QCOMPARE(savedGrant.value(QStringLiteral("accountId")).toString(), QStringLiteral("user@example.test"));
    QCOMPARE(savedGrant.value(QStringLiteral("resourceId")).toString(), QStringLiteral("inbox"));
    QVariantMap initialHealth = coordinator.responsibilities().first().toMap()
        .value(QStringLiteral("sources")).toList().first().toMap();
    QCOMPARE(initialHealth.value(QStringLiteral("sourceHealthState")).toString(),
             QStringLiteral("never_checked"));
    QCOMPARE(initialHealth.value(QStringLiteral("sourcePollIntervalMs")).toLongLong(), 300000LL);
    QCOMPARE(initialHealth.value(QStringLiteral("freshnessThresholdMs")).toLongLong(), 900000LL);
    QVERIFY(!initialHealth.value(QStringLiteral("grantExpired")).toBool());

    const QString successAt = QDateTime::currentDateTimeUtc().addSecs(-20 * 60)
                                  .toString(Qt::ISODateWithMs);
    QVERIFY(QDateTime::fromString(successAt, Qt::ISODateWithMs).isValid());
    QVERIFY(coordinator.setSourceStatus(id, QStringLiteral("gmail-primary"),
                                        QStringLiteral("user@example.test"),
                                        QStringLiteral("inbox"), QStringLiteral("history-19"),
                                        successAt, {}));
    QVERIFY(!coordinator.setSourceStatus(id, QStringLiteral("gmail-primary"),
                                         QStringLiteral("other@example.test"),
                                         QStringLiteral("inbox"), {}, {},
                                         QStringLiteral("authorization_expired")));
    QVERIFY(!coordinator.setSourceStatus(id, QStringLiteral("gmail-primary"),
                                         QStringLiteral("user@example.test"),
                                         QStringLiteral("other-folder"), {}, {},
                                         QStringLiteral("authorization_expired")));
    const QVariantMap staleHealth = coordinator.responsibilities().first().toMap()
        .value(QStringLiteral("sources")).toList().first().toMap();
    QCOMPARE(staleHealth.value(QStringLiteral("sourceHealthState")).toString(),
             QStringLiteral("stale"));
    QVERIFY(staleHealth.value(QStringLiteral("lastSuccessAgeMs")).toLongLong() > 900000LL);
    QVERIFY(coordinator.setSourceStatus(id, QStringLiteral("gmail-primary"),
                                        QStringLiteral("user@example.test"),
                                        QStringLiteral("inbox"), {}, {},
                                        QStringLiteral("authorization_expired")));
    const QVariantMap status = coordinator.responsibilities().first().toMap()
        .value(QStringLiteral("sources")).toList().first().toMap();
    QCOMPARE(status.value(QStringLiteral("cursor")).toString(), QStringLiteral("history-19"));
    QCOMPARE(status.value(QStringLiteral("lastSuccessUtc")).toString(), successAt);
    QCOMPARE(status.value(QStringLiteral("lastError")).toString(),
             QStringLiteral("authorization_expired"));
    QCOMPARE(status.value(QStringLiteral("sourceHealthState")).toString(), QStringLiteral("error"));
    QVERIFY(!coordinator.setSourceStatus(id, QStringLiteral("gmail-primary"),
                                         QStringLiteral("user@example.test"),
                                         QStringLiteral("inbox"), {}, {},
                                         QStringLiteral("token=secret")));

    const QString freshAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    QVERIFY(coordinator.setSourceStatus(id, QStringLiteral("gmail-primary"),
                                        QStringLiteral("user@example.test"),
                                        QStringLiteral("inbox"), QStringLiteral("history-20"),
                                        freshAt, {}));
    const QVariantMap freshHealth = coordinator.responsibilities().first().toMap()
        .value(QStringLiteral("sources")).toList().first().toMap();
    QCOMPARE(freshHealth.value(QStringLiteral("sourceHealthState")).toString(),
             QStringLiteral("fresh"));
    QVERIFY(freshHealth.value(QStringLiteral("lastSuccessAgeMs")).toLongLong() >= 0);

    const QVariantMap event = ingest(coordinator, id, QStringLiteral("source-health-card"));
    QVERIFY(event.value(QStringLiteral("ok")).toBool());
    const QVariantMap job = coordinator.jobs().first().toMap();
    QCOMPARE(job.value(QStringLiteral("sourceHealthState")).toString(), QStringLiteral("fresh"));
    QCOMPARE(job.value(QStringLiteral("freshnessThresholdMs")).toLongLong(), 900000LL);
    QVERIFY(!job.contains(QStringLiteral("accountId")));
    QVERIFY(!job.contains(QStringLiteral("resourceId")));
}

void ProactiveCoordinatorTests::sourceHealthShowsFreshnessErrorsAndGrantExpiry()
{
    ProactiveCoordinator expiringCoordinator(databasePath());
    const QString expiringId = create(expiringCoordinator, QStringLiteral("bounded"), true,
                                      90, 0, QStringLiteral("auto"), 100);
    QVERIFY(!expiringId.isEmpty());
    QTest::qWait(150);
    const QVariantMap expiredSource = expiringCoordinator.responsibilities().first().toMap()
        .value(QStringLiteral("sources")).toList().first().toMap();
    QCOMPARE(expiredSource.value(QStringLiteral("sourceHealthState")).toString(),
             QStringLiteral("expired"));
    QVERIFY(expiredSource.value(QStringLiteral("grantExpired")).toBool());

    ProactiveCoordinator scheduleCoordinator(databasePath() + QStringLiteral(".schedule"));
    const QVariantMap scheduleGrant{
        {QStringLiteral("sourceId"), QStringLiteral("local-schedule")},
        {QStringLiteral("type"), QStringLiteral("local")},
        {QStringLiteral("accountId"), QStringLiteral("local")},
        {QStringLiteral("resourceId"), QStringLiteral("daily-review")},
        {QStringLiteral("enabled"), true},
        {QStringLiteral("authorized"), true}};
    const QVariantMap scheduleSpec{
        {QStringLiteral("title"), QStringLiteral("Revisión local")},
        {QStringLiteral("objective"), QStringLiteral("Revisar el inicio del día.")},
        {QStringLiteral("successCriteria"), QStringLiteral("No consultar servicios externos.")},
        {QStringLiteral("mode"), QStringLiteral("bounded")},
        {QStringLiteral("sources"), QVariantList{scheduleGrant}}};
    const QVariantMap scheduled = scheduleCoordinator.createResponsibility(scheduleSpec);
    QVERIFY2(scheduled.value(QStringLiteral("ok")).toBool(),
             qPrintable(scheduled.value(QStringLiteral("error")).toString()));
    const QVariantMap localSource = scheduleCoordinator.responsibilities().first().toMap()
        .value(QStringLiteral("sources")).toList().first().toMap();
    QCOMPARE(localSource.value(QStringLiteral("sourceHealthState")).toString(),
             QStringLiteral("not_monitored"));
    QCOMPARE(localSource.value(QStringLiteral("freshnessThresholdMs")).toLongLong(), 0LL);
}

void ProactiveCoordinatorTests::globalKillSwitchStopsQueuedWorkAndApprovals()
{
    ProactiveCoordinator coordinator(databasePath());
    const QString id = create(coordinator);
    const QVariantMap event = ingest(coordinator, id, QStringLiteral("kill-1"));
    const QString jobId = event.value(QStringLiteral("jobId")).toString();
    const QString hash(64, QLatin1Char('c'));
    const QString expiry = QDateTime::currentDateTimeUtc().addSecs(300).toString(Qt::ISODateWithMs);
    const QVariantMap approval = coordinator.requestApproval(id, QStringLiteral("gmail_draft"),
        QStringLiteral("user@example.test"), hash, expiry);
    QVERIFY(approval.value(QStringLiteral("ok")).toBool());
    QVERIFY(coordinator.decideApproval(approval.value(QStringLiteral("approvalId")).toString(), true));
    QVERIFY(coordinator.setGloballyEnabled(false));
    QVERIFY(!coordinator.globallyEnabled());
    QCOMPARE(jobState(coordinator, jobId), QStringLiteral("cancelled"));
    QVERIFY(coordinator.claimNextJob(QStringLiteral("worker"), 30000).isEmpty());
    QVERIFY(!coordinator.consumeApproval(approval.value(QStringLiteral("approvalId")).toString(),
        id, QStringLiteral("gmail_draft"), QStringLiteral("user@example.test"), hash));
    QVERIFY(!ingest(coordinator, id, QStringLiteral("kill-2")).value(QStringLiteral("ok")).toBool());
}

QTEST_MAIN(ProactiveCoordinatorTests)
#include "test_proactive_coordinator.moc"
