#include <QtTest>
#include <QSignalSpy>

#include "core/AuxiliaryJobScheduler.h"

class AuxiliaryJobSchedulerTests : public QObject
{
    Q_OBJECT
private slots:
    void startsHighestPriorityFirst();
    void equalPriorityIsFifo();
    void respectsClassLimit();
    void nonPositiveClassLimitBlocksOnlyThatClass();
    void blocksBusyResource();
    void cancellingRunningJobReleasesResource();
    void failedJobIsTerminal();
    void cancelQueuedJob();
    void explicitPlacementWaitsForAvailableDevice();
    void enforcesPerGpuMinimumFreeVram();
    void enforcesGpuLoadAndTemperatureBudgets();
    void automaticPlacementUsesCallerPreferenceOrder();
    void splitPlacementReservesBothGpus();
    void cancellingDeviceJobReleasesPlacement();
    void claimFiltersByWorkerClassPrefix();
    void rejectsUnknownPlacement();
    void lowPriorityMaintenanceIsClaimedOnCpu();
};

static QString stateFor(const QVariantList &rows, const QString &id)
{
    for (const QVariant &row : rows) {
        const QVariantMap m = row.toMap();
        if (m.value(QStringLiteral("id")).toString() == id)
            return m.value(QStringLiteral("state")).toString();
    }
    return {};
}

void AuxiliaryJobSchedulerTests::startsHighestPriorityFirst()
{
    AuxiliaryJobScheduler s;
    const QString low = s.enqueue(QStringLiteral("document"), {}, 1);
    const QString high = s.enqueue(QStringLiteral("voice"), {}, 10);

    QString started;
    QVERIFY(s.startNext(&started));
    QCOMPARE(started, high);
    QCOMPARE(stateFor(s.snapshot(), high), QStringLiteral("running"));
    QCOMPARE(stateFor(s.snapshot(), low), QStringLiteral("queued"));
}

void AuxiliaryJobSchedulerTests::equalPriorityIsFifo()
{
    AuxiliaryJobScheduler s;
    const QString first = s.enqueue(QStringLiteral("document"), {}, 3);
    const QString second = s.enqueue(QStringLiteral("document"), {}, 3);

    QString started;
    QVERIFY(s.startNext(&started));
    QCOMPARE(started, first);
    QVERIFY(s.complete(first));
    QVERIFY(s.startNext(&started));
    QCOMPARE(started, second);
}

void AuxiliaryJobSchedulerTests::respectsClassLimit()
{
    AuxiliaryJobScheduler s;
    s.setClassLimit(QStringLiteral("document"), 1);
    const QString first = s.enqueue(QStringLiteral("document"), {}, 5);
    const QString second = s.enqueue(QStringLiteral("document"), {}, 4);

    QString started;
    QVERIFY(s.startNext(&started));
    QCOMPARE(started, first);
    QVERIFY(!s.startNext(&started));

    QVERIFY(s.complete(first));
    QVERIFY(s.startNext(&started));
    QCOMPARE(started, second);
}

void AuxiliaryJobSchedulerTests::nonPositiveClassLimitBlocksOnlyThatClass()
{
    AuxiliaryJobScheduler s;
    s.setClassLimit(QStringLiteral("retrieval"), 0);
    s.setClassLimit(QStringLiteral("verification"), -4);
    const QString blockedRetrieval = s.enqueue(QStringLiteral("retrieval"), {}, 100);
    const QString blockedVerification = s.enqueue(QStringLiteral("verification"), {}, 99);
    const QString allowed = s.enqueue(QStringLiteral("document"), {}, 1);

    QString started;
    QVERIFY(s.startNext(&started));
    QCOMPARE(started, allowed);
    QVERIFY(!s.startNext(&started));
    QCOMPARE(stateFor(s.snapshot(), blockedRetrieval), QStringLiteral("queued"));
    QCOMPARE(stateFor(s.snapshot(), blockedVerification), QStringLiteral("queued"));
}

void AuxiliaryJobSchedulerTests::blocksBusyResource()
{
    AuxiliaryJobScheduler s;
    s.setClassLimit(QStringLiteral("voice"), 2);
    const QString gpuDoc = s.enqueue(QStringLiteral("document"), QStringLiteral("gpu"), 1);
    const QString gpuVoice = s.enqueue(QStringLiteral("voice"), QStringLiteral("gpu"), 10);
    const QString diskVoice = s.enqueue(QStringLiteral("voice"), QStringLiteral("disk"), 5);

    QString started;
    QVERIFY(s.startNext(&started));
    QCOMPARE(started, gpuVoice);
    QVERIFY(s.startNext(&started));
    QCOMPARE(started, diskVoice);
    QCOMPARE(stateFor(s.snapshot(), gpuDoc), QStringLiteral("queued"));
}

void AuxiliaryJobSchedulerTests::cancellingRunningJobReleasesResource()
{
    AuxiliaryJobScheduler s;
    s.setClassLimit(QStringLiteral("retrieval"), 2);
    const QString first = s.enqueue(QStringLiteral("retrieval"), QStringLiteral("cpu"), 2);
    const QString second = s.enqueue(QStringLiteral("verification"), QStringLiteral("cpu"), 1);

    QSignalSpy startedSpy(&s, &AuxiliaryJobScheduler::jobStarted);
    QSignalSpy cancelledSpy(&s, &AuxiliaryJobScheduler::jobCancelled);
    QString started;
    QVERIFY(s.startNext(&started));
    QCOMPARE(started, first);
    QVERIFY(!s.startNext(&started));

    QVERIFY(s.cancel(first, QStringLiteral("preempted")));
    QCOMPARE(cancelledSpy.count(), 1);
    QVERIFY(s.startNext(&started));
    QCOMPARE(started, second);
    QCOMPARE(startedSpy.count(), 2);
    QCOMPARE(stateFor(s.snapshot(), first), QStringLiteral("cancelled"));
    QCOMPARE(stateFor(s.snapshot(), second), QStringLiteral("running"));
}

void AuxiliaryJobSchedulerTests::failedJobIsTerminal()
{
    AuxiliaryJobScheduler s;
    const QString id = s.enqueue(QStringLiteral("verification"));
    QString started;
    QVERIFY(s.startNext(&started));
    QCOMPARE(started, id);

    QSignalSpy finishedSpy(&s, &AuxiliaryJobScheduler::jobFinished);
    QVERIFY(s.complete(id, false, QStringLiteral("model unavailable")));
    QCOMPARE(finishedSpy.count(), 1);
    QCOMPARE(stateFor(s.snapshot(), id), QStringLiteral("failed"));
    QVERIFY(!s.complete(id));
    QVERIFY(!s.cancel(id));
    QVERIFY(!s.startNext());
}

void AuxiliaryJobSchedulerTests::cancelQueuedJob()
{
    AuxiliaryJobScheduler s;
    const QString id = s.enqueue(QStringLiteral("verification"));
    QVERIFY(s.cancel(id, QStringLiteral("user")));
    QCOMPARE(stateFor(s.snapshot(), id), QStringLiteral("cancelled"));
    QVERIFY(!s.startNext());
}

void AuxiliaryJobSchedulerTests::explicitPlacementWaitsForAvailableDevice()
{
    AuxiliaryJobScheduler s;
    s.setClassLimit(QStringLiteral("retrieval"), 2);
    const QString gpuJob = s.enqueue(QStringLiteral("retrieval"), {}, 10, {},
                                     QStringLiteral("gpu0"));
    const QString cpuJob = s.enqueue(QStringLiteral("retrieval"), {}, 5, {},
                                     QStringLiteral("cpu"));
    QVERIFY(!gpuJob.isEmpty());
    QVERIFY(!cpuJob.isEmpty());

    const QVariantMap cpuClaim = s.claimNextOnDevices({QStringLiteral("cpu")});
    QCOMPARE(cpuClaim.value(QStringLiteral("id")).toString(), cpuJob);
    QCOMPARE(cpuClaim.value(QStringLiteral("assignedDevice")).toString(), QStringLiteral("cpu"));
    QVERIFY(s.claimNextOnDevices({QStringLiteral("gpu1")}).isEmpty());
    QCOMPARE(stateFor(s.snapshot(), gpuJob), QStringLiteral("queued"));

    const QVariantMap gpuClaim = s.claimNextOnDevices({QStringLiteral("gpu0")});
    QCOMPARE(gpuClaim.value(QStringLiteral("id")).toString(), gpuJob);
    QCOMPARE(gpuClaim.value(QStringLiteral("assignedDevice")).toString(), QStringLiteral("gpu0"));
}

void AuxiliaryJobSchedulerTests::enforcesPerGpuMinimumFreeVram()
{
    AuxiliaryJobScheduler s;
    s.setClassLimit(QStringLiteral("model_inference:test"), 2);
    const QString gpu0 = s.enqueue(QStringLiteral("model_inference:test"), {}, 10, {},
                                   QStringLiteral("gpu0"), 2048);
    const QString split = s.enqueue(QStringLiteral("model_inference:test"), {}, 5, {},
                                    QStringLiteral("split"), 4096);
    const QStringList devices{QStringLiteral("gpu0"), QStringLiteral("gpu1"),
                              QStringLiteral("split")};

    QVERIFY(s.claimNextOnDevices(devices, {}, {
        {QStringLiteral("gpu0"), QVariantMap{{QStringLiteral("freeMb"), 1024},
                                            {QStringLiteral("util"), 20},
                                            {QStringLiteral("tempC"), 55}}},
        {QStringLiteral("gpu1"), QVariantMap{{QStringLiteral("freeMb"), 8192},
                                            {QStringLiteral("util"), 20},
                                            {QStringLiteral("tempC"), 55}}}}).isEmpty());
    QCOMPARE(stateFor(s.snapshot(), gpu0), QStringLiteral("queued"));
    QCOMPARE(stateFor(s.snapshot(), split), QStringLiteral("queued"));

    const QVariantMap enoughForGpu0{
        {QStringLiteral("gpu0"), QVariantMap{{QStringLiteral("freeMb"), 4096},
                                            {QStringLiteral("util"), 20},
                                            {QStringLiteral("tempC"), 55}}},
        {QStringLiteral("gpu1"), QVariantMap{{QStringLiteral("freeMb"), 3072},
                                            {QStringLiteral("util"), 20},
                                            {QStringLiteral("tempC"), 55}}}};
    const QVariantMap gpuClaim = s.claimNextOnDevices(devices, {}, enoughForGpu0);
    QCOMPARE(gpuClaim.value(QStringLiteral("id")).toString(), gpu0);
    QCOMPARE(gpuClaim.value(QStringLiteral("minFreeVramMb")).toInt(), 2048);
    QVERIFY(s.claimNextOnDevices(devices, {}, enoughForGpu0).isEmpty());

    QVERIFY(s.complete(gpu0));
    QVERIFY(s.claimNextOnDevices(devices, {}, enoughForGpu0).isEmpty());
    const QVariantMap enoughForSplit{
        {QStringLiteral("gpu0"), QVariantMap{{QStringLiteral("freeMb"), 4096},
                                            {QStringLiteral("util"), 20},
                                            {QStringLiteral("tempC"), 55}}},
        {QStringLiteral("gpu1"), QVariantMap{{QStringLiteral("freeMb"), 4096},
                                            {QStringLiteral("util"), 20},
                                            {QStringLiteral("tempC"), 55}}}};
    QCOMPARE(s.claimNextOnDevices(devices, {}, enoughForSplit)
                 .value(QStringLiteral("id")).toString(), split);
}

void AuxiliaryJobSchedulerTests::enforcesGpuLoadAndTemperatureBudgets()
{
    AuxiliaryJobScheduler s;
    const QString id = s.enqueue(QStringLiteral("model_inference:test"), {}, 10, {},
                                 QStringLiteral("gpu1"), 1024, 70, 80);
    const QStringList devices{QStringLiteral("gpu1")};
    const QVariantMap overloaded{{QStringLiteral("gpu1"), QVariantMap{
        {QStringLiteral("freeMb"), 4096}, {QStringLiteral("util"), 90},
        {QStringLiteral("tempC"), 60}}}};
    QVERIFY(s.claimNextOnDevices(devices, {}, overloaded).isEmpty());

    const QVariantMap overheated{{QStringLiteral("gpu1"), QVariantMap{
        {QStringLiteral("freeMb"), 4096}, {QStringLiteral("util"), 50},
        {QStringLiteral("tempC"), 83}}}};
    QVERIFY(s.claimNextOnDevices(devices, {}, overheated).isEmpty());

    const QVariantMap available{{QStringLiteral("gpu1"), QVariantMap{
        {QStringLiteral("freeMb"), 4096}, {QStringLiteral("util"), 50},
        {QStringLiteral("tempC"), 75}}}};
    const QVariantMap claim = s.claimNextOnDevices(devices, {}, available);
    QCOMPARE(claim.value(QStringLiteral("id")).toString(), id);
    QCOMPARE(claim.value(QStringLiteral("maxGpuUtilPct")).toInt(), 70);
    QCOMPARE(claim.value(QStringLiteral("maxGpuTempC")).toInt(), 80);
}

void AuxiliaryJobSchedulerTests::automaticPlacementUsesCallerPreferenceOrder()
{
    AuxiliaryJobScheduler s;
    const QString id = s.enqueue(QStringLiteral("document"), {}, 1, {},
                                 QStringLiteral("auto"));
    const QVariantMap claim = s.claimNextOnDevices({QStringLiteral("gpu1"), QStringLiteral("cpu")});
    QCOMPARE(claim.value(QStringLiteral("id")).toString(), id);
    QCOMPARE(claim.value(QStringLiteral("assignedDevice")).toString(), QStringLiteral("gpu1"));
}

void AuxiliaryJobSchedulerTests::splitPlacementReservesBothGpus()
{
    AuxiliaryJobScheduler s;
    s.setClassLimit(QStringLiteral("retrieval"), 3);
    const QString gpu0 = s.enqueue(QStringLiteral("retrieval"), {}, 10, {}, QStringLiteral("gpu0"));
    const QString split = s.enqueue(QStringLiteral("retrieval"), {}, 8, {}, QStringLiteral("split"));
    const QString gpu1 = s.enqueue(QStringLiteral("retrieval"), {}, 7, {}, QStringLiteral("gpu1"));
    const QStringList inventory{QStringLiteral("gpu0"), QStringLiteral("gpu1"),
                                QStringLiteral("split")};

    QCOMPARE(s.claimNextOnDevices(inventory).value(QStringLiteral("id")).toString(), gpu0);
    QCOMPARE(s.claimNextOnDevices(inventory).value(QStringLiteral("id")).toString(), gpu1);
    QVERIFY(s.claimNextOnDevices(inventory).isEmpty());
    QVERIFY(s.complete(gpu0));
    QVERIFY(s.claimNextOnDevices(inventory).isEmpty());
    QVERIFY(s.complete(gpu1));
    QCOMPARE(s.claimNextOnDevices(inventory).value(QStringLiteral("id")).toString(), split);
}

void AuxiliaryJobSchedulerTests::cancellingDeviceJobReleasesPlacement()
{
    AuxiliaryJobScheduler s;
    s.setClassLimit(QStringLiteral("retrieval"), 2);
    const QString first = s.enqueue(QStringLiteral("retrieval"), {}, 2, {}, QStringLiteral("gpu0"));
    const QString second = s.enqueue(QStringLiteral("retrieval"), {}, 1, {}, QStringLiteral("gpu0"));
    const QStringList inventory{QStringLiteral("gpu0")};

    QCOMPARE(s.claimNextOnDevices(inventory).value(QStringLiteral("id")).toString(), first);
    QVERIFY(s.claimNextOnDevices(inventory).isEmpty());
    QVERIFY(s.cancel(first, QStringLiteral("worker stopped")));
    QCOMPARE(s.claimNextOnDevices(inventory).value(QStringLiteral("id")).toString(), second);
}

void AuxiliaryJobSchedulerTests::claimFiltersByWorkerClassPrefix()
{
    AuxiliaryJobScheduler s;
    const QString generic = s.enqueue(QStringLiteral("verification"), {}, 100);
    const QString inference = s.enqueue(QStringLiteral("model_inference:vision"), {}, 10,
                                        {}, QStringLiteral("cpu"));

    const QVariantMap claim = s.claimNextOnDevices(
        {QStringLiteral("cpu")}, QStringLiteral("model_inference:"));
    QCOMPARE(claim.value(QStringLiteral("id")).toString(), inference);
    QCOMPARE(stateFor(s.snapshot(), generic), QStringLiteral("queued"));
}

void AuxiliaryJobSchedulerTests::rejectsUnknownPlacement()
{
    AuxiliaryJobScheduler s;
    QVERIFY(s.enqueue(QStringLiteral("retrieval"), {}, 1, {}, QStringLiteral("gpu9")).isEmpty());
    QVERIFY(s.snapshot().isEmpty());
}

void AuxiliaryJobSchedulerTests::lowPriorityMaintenanceIsClaimedOnCpu()
{
    AuxiliaryJobScheduler s;
    const QString id = s.enqueue(QStringLiteral("background_maintenance"),
                                 QStringLiteral("agent-memory-maintenance"), -100,
                                 QStringLiteral("local maintenance"), QStringLiteral("cpu"));
    QVERIFY(!id.isEmpty());
    QVERIFY(s.claimNextOnDevices({QStringLiteral("gpu0")},
                                  QStringLiteral("background_maintenance")).isEmpty());
    QCOMPARE(stateFor(s.snapshot(), id), QStringLiteral("queued"));

    const QVariantMap claim = s.claimNextOnDevices(
        {QStringLiteral("cpu")}, QStringLiteral("background_maintenance"));
    QCOMPARE(claim.value(QStringLiteral("id")).toString(), id);
    QCOMPARE(claim.value(QStringLiteral("preferredDevice")).toString(), QStringLiteral("cpu"));
    QCOMPARE(claim.value(QStringLiteral("assignedDevice")).toString(), QStringLiteral("cpu"));
    QCOMPARE(claim.value(QStringLiteral("priority")).toInt(), -100);
    QVERIFY(s.complete(id));
    QCOMPARE(stateFor(s.snapshot(), id), QStringLiteral("completed"));
}

QTEST_MAIN(AuxiliaryJobSchedulerTests)
#include "test_auxiliary_job_scheduler.moc"
