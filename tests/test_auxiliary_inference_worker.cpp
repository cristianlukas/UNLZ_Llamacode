#include <QtTest>

#include <QJsonDocument>
#include <QJsonObject>
#include <QDateTime>
#include <QFile>
#include <QHostAddress>
#include <QPointer>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QStandardPaths>

#include "core/AuxiliaryInferenceWorker.h"
#include "core/AuxiliaryJobScheduler.h"
#include "core/ModelRoleRegistry.h"

class MockOpenAiServer final : public QTcpServer
{
public:
    bool holdResponse = false;
    int responseStatus = 200;
    QByteArray responseBody = R"({"choices":[{"message":{"content":"respuesta local"}}]})";
    QByteArray requestLine;
    QByteArray requestBody;

    MockOpenAiServer()
    {
        connect(this, &QTcpServer::newConnection, this, [this]() {
            while (hasPendingConnections()) {
                QTcpSocket *socket = nextPendingConnection();
                auto *buffer = new QByteArray;
                auto *handled = new bool(false);
                connect(socket, &QTcpSocket::readyRead, this,
                        [this, socket, buffer, handled]() {
                    buffer->append(socket->readAll());
                    if (*handled) return;
                    const qsizetype headerEnd = buffer->indexOf("\r\n\r\n");
                    if (headerEnd < 0) return;
                    const QByteArray headers = buffer->left(headerEnd);
                    const QRegularExpression lengthPattern(QStringLiteral("(?im)^content-length:\\s*(\\d+)"));
                    const auto match = lengthPattern.match(QString::fromLatin1(headers));
                    const qsizetype contentLength = match.hasMatch()
                        ? match.captured(1).toLongLong() : 0;
                    if (buffer->size() < headerEnd + 4 + contentLength) return;
                    *handled = true;
                    requestLine = headers.left(headers.indexOf("\r\n"));
                    requestBody = buffer->mid(headerEnd + 4, contentLength);
                    if (holdResponse) return;
                    const QByteArray reason = responseStatus == 200
                        ? QByteArrayLiteral("OK") : QByteArrayLiteral("Internal Server Error");
                    const QByteArray response = QByteArrayLiteral("HTTP/1.1 ")
                        + QByteArray::number(responseStatus) + QByteArrayLiteral(" ") + reason
                        + QByteArrayLiteral("\r\nContent-Type: application/json\r\nContent-Length: ")
                        + QByteArray::number(responseBody.size())
                        + QByteArrayLiteral("\r\nConnection: close\r\n\r\n") + responseBody;
                    socket->write(response);
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QObject::destroyed, this, [buffer, handled]() {
                    delete buffer;
                    delete handled;
                });
            }
        });
    }

    QString endpoint() const
    {
        return QStringLiteral("http://127.0.0.1:%1/v1").arg(serverPort());
    }
};

class AuxiliaryInferenceWorkerTests : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanup();
    void cleanupTestCase();
    void rejectsRemoteEndpointsAndOversizedPrompts();
    void sendsPromptToLocalRoleAndHidesItFromQueue();
    void memoryConsolidationUsesCpuLowPriorityRole();
    void gpuRoleRequiresFreshVramHeadroom();
    void failsHttpErrorWithoutReturningServerBody();
    void cancelsAnInFlightRequest();
    void boundsPendingQueue();
};

void AuxiliaryInferenceWorkerTests::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    QFile::remove(ModelRoleRegistry::storagePath());
}

void AuxiliaryInferenceWorkerTests::cleanupTestCase()
{
    QFile::remove(ModelRoleRegistry::storagePath());
}

void AuxiliaryInferenceWorkerTests::cleanup()
{
    QFile::remove(ModelRoleRegistry::storagePath());
}

void AuxiliaryInferenceWorkerTests::rejectsRemoteEndpointsAndOversizedPrompts()
{
    ModelRoleRegistry roles;
    AuxiliaryJobScheduler scheduler;
    AuxiliaryInferenceWorker worker(&scheduler, &roles);
    QSignalSpy rejected(&worker, &AuxiliaryInferenceWorker::jobRejected);

    QVERIFY(roles.setRole(QStringLiteral("planner"), {
        {QStringLiteral("model"), QStringLiteral("planner-local")},
        {QStringLiteral("endpoint"), QStringLiteral("http://192.0.2.10:8080/v1")},
        {QStringLiteral("preferredDevice"), QStringLiteral("cpu")}}));
    QVERIFY(worker.submit(QStringLiteral("planner"), QStringLiteral("dato privado")).isEmpty());
    QCOMPARE(rejected.count(), 1);
    QVERIFY(rejected.takeFirst().at(1).toString().contains(QStringLiteral("loopback")));
    QVERIFY(scheduler.snapshot().isEmpty());

    QVERIFY(roles.setRole(QStringLiteral("planner"), {
        {QStringLiteral("endpoint"), QStringLiteral("http://localhost:8080/v1")}}));
    QVERIFY(worker.submit(QStringLiteral("planner"), QStringLiteral("dato privado")).isEmpty());
    QCOMPARE(rejected.count(), 1);
    rejected.clear();

    QVERIFY(roles.setRole(QStringLiteral("planner"), {
        {QStringLiteral("endpoint"), QStringLiteral("http://user@127.0.0.1:8080/v1")}}));
    QVERIFY(worker.submit(QStringLiteral("planner"), QStringLiteral("dato privado")).isEmpty());
    QCOMPARE(rejected.count(), 1);
    rejected.clear();

    QVERIFY(roles.setRole(QStringLiteral("planner"), {
        {QStringLiteral("endpoint"), QStringLiteral("http://127.0.0.1:8080/v1")}}));
    QVERIFY(worker.submit(QStringLiteral("planner"), QString(64 * 1024 + 1, QLatin1Char('x'))).isEmpty());
    QCOMPARE(rejected.count(), 1);
    rejected.clear();
    QVERIFY(roles.setRole(QStringLiteral("planner"), {
        {QStringLiteral("maxConcurrency"), 0}}));
    QVERIFY(worker.submit(QStringLiteral("planner"), QStringLiteral("dato privado")).isEmpty());
    QCOMPARE(rejected.count(), 1);
    QVERIFY(scheduler.snapshot().isEmpty());
}

void AuxiliaryInferenceWorkerTests::sendsPromptToLocalRoleAndHidesItFromQueue()
{
    MockOpenAiServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ModelRoleRegistry roles;
    QVERIFY(roles.setRole(QStringLiteral("vision"), {
        {QStringLiteral("model"), QStringLiteral("vision-local")},
        {QStringLiteral("endpoint"), server.endpoint()},
        {QStringLiteral("preferredDevice"), QStringLiteral("cpu")}}));
    AuxiliaryJobScheduler scheduler;
    AuxiliaryInferenceWorker worker(&scheduler, &roles);
    QSignalSpy completed(&worker, &AuxiliaryInferenceWorker::jobCompleted);

    const QString privatePrompt = QStringLiteral("Revisá esta información personal confidencial.");
    const QString id = worker.submit(QStringLiteral("vision"), privatePrompt);
    QVERIFY(!id.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!server.requestBody.isEmpty(), 3000);

    QCOMPARE(server.requestLine, QByteArrayLiteral("POST /v1/chat/completions HTTP/1.1"));
    const QJsonObject request = QJsonDocument::fromJson(server.requestBody).object();
    QCOMPARE(request.value(QStringLiteral("model")).toString(), QStringLiteral("vision-local"));
    QCOMPARE(request.value(QStringLiteral("messages")).toArray().first().toObject()
                 .value(QStringLiteral("content")).toString(), privatePrompt);

    const QList<QVariant> args = completed.takeFirst();
    QCOMPARE(args.at(0).toString(), id);
    QCOMPARE(args.at(1).toString(), QStringLiteral("vision"));
    QCOMPARE(args.at(2).toString(), QStringLiteral("respuesta local"));
    bool found = false;
    for (const QVariant &value : scheduler.snapshot()) {
        const QVariantMap job = value.toMap();
        if (job.value(QStringLiteral("id")).toString() != id) continue;
        found = true;
        QCOMPARE(job.value(QStringLiteral("assignedDevice")).toString(), QStringLiteral("cpu"));
        QVERIFY(!job.value(QStringLiteral("detail")).toString().contains(privatePrompt));
        QCOMPARE(job.value(QStringLiteral("state")).toString(), QStringLiteral("completed"));
    }
    QVERIFY(found);
}

void AuxiliaryInferenceWorkerTests::memoryConsolidationUsesCpuLowPriorityRole()
{
    MockOpenAiServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ModelRoleRegistry roles;
    QVERIFY(roles.setRole(QStringLiteral("memory_consolidation"), {
        {QStringLiteral("model"), QStringLiteral("memory-local")},
        {QStringLiteral("endpoint"), server.endpoint()}}));
    const QVariantMap role = roles.role(QStringLiteral("memory_consolidation"));
    QCOMPARE(role.value(QStringLiteral("preferredDevice")).toString(), QStringLiteral("cpu"));
    QCOMPARE(role.value(QStringLiteral("priority")).toInt(), -100);

    AuxiliaryJobScheduler scheduler;
    AuxiliaryInferenceWorker worker(&scheduler, &roles);
    QSignalSpy completed(&worker, &AuxiliaryInferenceWorker::jobCompleted);
    const QString id = worker.submit(QStringLiteral("memory_consolidation"),
                                     QStringLiteral("Consolidá la memoria durable."));
    QVERIFY(!id.isEmpty());
    const QVariantList snapshot = scheduler.snapshot();
    QCOMPARE(snapshot.size(), 1);
    QCOMPARE(snapshot.first().toMap().value(QStringLiteral("priority")).toInt(), -100);
    QCOMPARE(snapshot.first().toMap().value(QStringLiteral("preferredDevice")).toString(),
             QStringLiteral("cpu"));
    QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 3000);
    const QJsonObject request = QJsonDocument::fromJson(server.requestBody).object();
    QCOMPARE(request.value(QStringLiteral("model")).toString(), QStringLiteral("memory-local"));
    QCOMPARE(completed.first().at(0).toString(), id);
}

void AuxiliaryInferenceWorkerTests::failsHttpErrorWithoutReturningServerBody()
{
    MockOpenAiServer server;
    server.responseStatus = 500;
    server.responseBody = QByteArrayLiteral("secret server internals");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ModelRoleRegistry roles;
    QVERIFY(roles.setRole(QStringLiteral("verifier"), {
        {QStringLiteral("model"), QStringLiteral("verify-local")},
        {QStringLiteral("endpoint"), server.endpoint()},
        {QStringLiteral("preferredDevice"), QStringLiteral("gpu1")}}));
    AuxiliaryJobScheduler scheduler;
    AuxiliaryInferenceWorker worker(&scheduler, &roles);
    QSignalSpy failed(&worker, &AuxiliaryInferenceWorker::jobFailed);
    worker.setGpuTelemetry({QVariantMap{{QStringLiteral("index"), 1},
                                       {QStringLiteral("freeMb"), 8192},
                                       {QStringLiteral("util"), 15},
                                       {QStringLiteral("tempC"), 60}}},
                           QDateTime::currentMSecsSinceEpoch());

    const QString id = worker.submit(QStringLiteral("verifier"), QStringLiteral("verificar"));
    QVERIFY(!id.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 3000);
    const QList<QVariant> args = failed.takeFirst();
    QCOMPARE(args.at(0).toString(), id);
    QVERIFY(args.at(2).toString().contains(QStringLiteral("HTTP 500")));
    QVERIFY(!args.at(2).toString().contains(QStringLiteral("secret server internals")));
    const QVariantMap job = scheduler.snapshot().first().toMap();
    QCOMPARE(job.value(QStringLiteral("assignedDevice")).toString(), QStringLiteral("gpu1"));
    QCOMPARE(job.value(QStringLiteral("state")).toString(), QStringLiteral("failed"));
}

void AuxiliaryInferenceWorkerTests::gpuRoleRequiresFreshVramHeadroom()
{
    MockOpenAiServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ModelRoleRegistry roles;
    QVERIFY(roles.setRole(QStringLiteral("vision"), {
        {QStringLiteral("model"), QStringLiteral("vision-local")},
        {QStringLiteral("endpoint"), server.endpoint()},
        {QStringLiteral("preferredDevice"), QStringLiteral("gpu0")},
        {QStringLiteral("minFreeVramMb"), 2048},
        {QStringLiteral("maxGpuUtilPct"), 75},
        {QStringLiteral("maxGpuTempC"), 80}}));
    AuxiliaryJobScheduler scheduler;
    AuxiliaryInferenceWorker worker(&scheduler, &roles);
    QSignalSpy rejected(&worker, &AuxiliaryInferenceWorker::jobRejected);
    QSignalSpy completed(&worker, &AuxiliaryInferenceWorker::jobCompleted);

    worker.setGpuTelemetry({QVariantMap{{QStringLiteral("index"), 0},
                                       {QStringLiteral("freeMb"), 8192},
                                       {QStringLiteral("util"), 30},
                                       {QStringLiteral("tempC"), 65}}},
                           QDateTime::currentMSecsSinceEpoch() - 16000);
    QCOMPARE(worker.computePlacementForRole(QStringLiteral("vision")), QStringLiteral("unknown"));
    QVERIFY(worker.submit(QStringLiteral("vision"), QStringLiteral("stale sample")).isEmpty());
    QCOMPARE(rejected.count(), 1);
    QVERIFY(scheduler.snapshot().isEmpty());

    worker.setGpuTelemetry({QVariantMap{{QStringLiteral("index"), 0},
                                       {QStringLiteral("freeMb"), 1024},
                                       {QStringLiteral("util"), 30},
                                       {QStringLiteral("tempC"), 65}}},
                           QDateTime::currentMSecsSinceEpoch());
    QCOMPARE(worker.computePlacementForRole(QStringLiteral("vision")), QStringLiteral("unknown"));
    QVERIFY(worker.submit(QStringLiteral("vision"), QStringLiteral("low headroom")).isEmpty());
    QCOMPARE(rejected.count(), 2);
    QVERIFY(scheduler.snapshot().isEmpty());

    worker.setGpuTelemetry({QVariantMap{{QStringLiteral("index"), 0},
                                       {QStringLiteral("freeMb"), 4096},
                                       {QStringLiteral("util"), 90},
                                       {QStringLiteral("tempC"), 65}}},
                           QDateTime::currentMSecsSinceEpoch());
    QVERIFY(worker.submit(QStringLiteral("vision"), QStringLiteral("busy gpu")).isEmpty());
    QCOMPARE(rejected.count(), 3);

    worker.setGpuTelemetry({QVariantMap{{QStringLiteral("index"), 0},
                                       {QStringLiteral("freeMb"), 4096},
                                       {QStringLiteral("util"), 50},
                                       {QStringLiteral("tempC"), 90}}},
                           QDateTime::currentMSecsSinceEpoch());
    QVERIFY(worker.submit(QStringLiteral("vision"), QStringLiteral("hot gpu")).isEmpty());
    QCOMPARE(rejected.count(), 4);

    worker.setGpuTelemetry({QVariantMap{{QStringLiteral("index"), 0},
                                       {QStringLiteral("freeMb"), 4096},
                                       {QStringLiteral("util"), 50},
                                       {QStringLiteral("tempC"), 70}}},
                           QDateTime::currentMSecsSinceEpoch());
    QCOMPARE(worker.computePlacementForRole(QStringLiteral("vision")), QStringLiteral("gpu0"));
    const QString id = worker.submit(QStringLiteral("vision"), QStringLiteral("sufficient headroom"));
    QVERIFY(!id.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 3000);
    const QVariantMap job = scheduler.snapshot().first().toMap();
    QCOMPARE(job.value(QStringLiteral("id")).toString(), id);
    QCOMPARE(job.value(QStringLiteral("assignedDevice")).toString(), QStringLiteral("gpu0"));
    QCOMPARE(job.value(QStringLiteral("minFreeVramMb")).toInt(), 2048);
    QCOMPARE(job.value(QStringLiteral("maxGpuUtilPct")).toInt(), 75);
    QCOMPARE(job.value(QStringLiteral("maxGpuTempC")).toInt(), 80);
}

void AuxiliaryInferenceWorkerTests::cancelsAnInFlightRequest()
{
    MockOpenAiServer server;
    server.holdResponse = true;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ModelRoleRegistry roles;
    QVERIFY(roles.setRole(QStringLiteral("planner"), {
        {QStringLiteral("model"), QStringLiteral("planner-local")},
        {QStringLiteral("endpoint"), server.endpoint()},
        {QStringLiteral("preferredDevice"), QStringLiteral("cpu")}}));
    AuxiliaryJobScheduler scheduler;
    AuxiliaryInferenceWorker worker(&scheduler, &roles);

    const QString id = worker.submit(QStringLiteral("planner"), QStringLiteral("continuar"));
    QVERIFY(!id.isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(!server.requestBody.isEmpty(), 3000);
    QCOMPARE(scheduler.snapshot().first().toMap().value(QStringLiteral("state")).toString(),
             QStringLiteral("running"));
    QVERIFY(worker.cancel(id));
    QTRY_COMPARE_WITH_TIMEOUT(scheduler.snapshot().first().toMap()
                                  .value(QStringLiteral("state")).toString(),
                              QStringLiteral("cancelled"), 3000);
}

void AuxiliaryInferenceWorkerTests::boundsPendingQueue()
{
    MockOpenAiServer server;
    server.holdResponse = true;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ModelRoleRegistry roles;
    QVERIFY(roles.setRole(QStringLiteral("planner"), {
        {QStringLiteral("model"), QStringLiteral("planner-local")},
        {QStringLiteral("endpoint"), server.endpoint()},
        {QStringLiteral("preferredDevice"), QStringLiteral("cpu")}}));
    AuxiliaryJobScheduler scheduler;
    AuxiliaryInferenceWorker worker(&scheduler, &roles);
    QSignalSpy rejected(&worker, &AuxiliaryInferenceWorker::jobRejected);

    for (int i = 0; i < 32; ++i)
        QVERIFY(!worker.submit(QStringLiteral("planner"), QStringLiteral("prompt")).isEmpty());
    QVERIFY(worker.submit(QStringLiteral("planner"), QStringLiteral("overflow")).isEmpty());
    QCOMPARE(rejected.count(), 1);
    QCOMPARE(scheduler.snapshot().size(), 32);
    worker.cancelAll(QStringLiteral("test cleanup"));
    for (const QVariant &value : scheduler.snapshot())
        QCOMPARE(value.toMap().value(QStringLiteral("state")).toString(),
                 QStringLiteral("cancelled"));
}

QTEST_GUILESS_MAIN(AuxiliaryInferenceWorkerTests)
#include "test_auxiliary_inference_worker.moc"
