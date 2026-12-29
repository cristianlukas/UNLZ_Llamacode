#include <QtTest>
#include <QFile>
#include <QStandardPaths>

#include "core/ModelRoleRegistry.h"

class ModelRoleRegistryTests : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();
    void exposesSafeDefaults();
    void resolvesPrimaryAndFallback();
    void persistsAllowedOverrides();
    void rejectsUnknownComputePlacement();
};

void ModelRoleRegistryTests::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    QFile::remove(ModelRoleRegistry::storagePath());
}

void ModelRoleRegistryTests::cleanupTestCase()
{
    QFile::remove(ModelRoleRegistry::storagePath());
}

void ModelRoleRegistryTests::exposesSafeDefaults()
{
    ModelRoleRegistry registry;
    const QVariantMap stt = registry.role(QStringLiteral("stt"));
    QVERIFY(!stt.isEmpty());
    QCOMPARE(stt.value(QStringLiteral("jobClass")).toString(), QStringLiteral("voice"));
    QVERIFY(stt.value(QStringLiteral("resourceKey")).toString() == QStringLiteral("stt"));
    QCOMPARE(stt.value(QStringLiteral("preferredDevice")).toString(), QStringLiteral("auto"));
    QCOMPARE(stt.value(QStringLiteral("minFreeVramMb")).toInt(), 2048);
    QCOMPARE(stt.value(QStringLiteral("maxGpuUtilPct")).toInt(), 95);
    QCOMPARE(stt.value(QStringLiteral("maxGpuTempC")).toInt(), 85);
    QCOMPARE(registry.schedulingHint(QStringLiteral("stt"))
                 .value(QStringLiteral("preferredDevice")).toString(), QStringLiteral("auto"));
    QCOMPARE(registry.schedulingHint(QStringLiteral("stt"))
                 .value(QStringLiteral("minFreeVramMb")).toInt(), 2048);
    const QVariantMap proactive = registry.role(QStringLiteral("proactive_analysis"));
    QVERIFY(!proactive.isEmpty());
    QCOMPARE(proactive.value(QStringLiteral("jobClass")).toString(),
             QStringLiteral("background_analysis"));
    QCOMPARE(proactive.value(QStringLiteral("resourceKey")).toString(),
             QStringLiteral("proactive_analysis"));
    QCOMPARE(proactive.value(QStringLiteral("priority")).toInt(), 25);
    QCOMPARE(proactive.value(QStringLiteral("maxConcurrency")).toInt(), 1);
    QCOMPARE(proactive.value(QStringLiteral("preferredDevice")).toString(), QStringLiteral("auto"));
    QCOMPARE(registry.schedulingHint(QStringLiteral("proactive_analysis"))
                 .value(QStringLiteral("preferredDevice")).toString(), QStringLiteral("auto"));
    const QVariantMap consolidation = registry.role(QStringLiteral("memory_consolidation"));
    QVERIFY(!consolidation.isEmpty());
    QCOMPARE(consolidation.value(QStringLiteral("preferredDevice")).toString(), QStringLiteral("cpu"));
    QCOMPARE(consolidation.value(QStringLiteral("priority")).toInt(), -100);
    QCOMPARE(consolidation.value(QStringLiteral("maxConcurrency")).toInt(), 1);
    QVERIFY(registry.role(QStringLiteral("unknown-app-widget")).isEmpty());
}

void ModelRoleRegistryTests::resolvesPrimaryAndFallback()
{
    ModelRoleRegistry registry;
    QVERIFY(registry.setRole(QStringLiteral("fast_agent"),
                             {{QStringLiteral("model"), QStringLiteral("fast.gguf")},
                              {QStringLiteral("fallbackModel"), QStringLiteral("fallback.gguf")}}));
    QCOMPARE(registry.resolveModel(QStringLiteral("fast_agent")), QStringLiteral("fast.gguf"));
    QVERIFY(registry.setRole(QStringLiteral("fast_agent"),
                             {{QStringLiteral("model"), QString()},
                              {QStringLiteral("fallbackModel"), QStringLiteral("fallback.gguf")}}));
    QCOMPARE(registry.resolveModel(QStringLiteral("fast_agent")), QStringLiteral("fallback.gguf"));
    QVERIFY(registry.setRole(QStringLiteral("fast_agent"),
                             {{QStringLiteral("enabled"), false}}));
    QVERIFY(registry.schedulingHint(QStringLiteral("fast_agent")).isEmpty());
    QVERIFY(registry.setRole(QStringLiteral("fast_agent"),
                             {{QStringLiteral("enabled"), true}}));
}

void ModelRoleRegistryTests::persistsAllowedOverrides()
{
    ModelRoleRegistry first;
    QVERIFY(first.setRole(QStringLiteral("verifier"),
                          {{QStringLiteral("priority"), 77},
                           {QStringLiteral("maxConcurrency"), 2},
                           {QStringLiteral("model"), QStringLiteral("verifier-q4")},
                           {QStringLiteral("endpoint"), QStringLiteral("http://127.0.0.1:8081/v1")},
                           {QStringLiteral("preferredDevice"), QStringLiteral("gpu1")},
                           {QStringLiteral("minFreeVramMb"), 4096},
                           {QStringLiteral("maxGpuUtilPct"), 75},
                           {QStringLiteral("maxGpuTempC"), 78}}));
    QVERIFY(first.setRole(QStringLiteral("planner"),
                          {{QStringLiteral("preferredDevice"), QStringLiteral("cpu")}}));
    QVERIFY(first.setRole(QStringLiteral("vision"),
                          {{QStringLiteral("preferredDevice"), QStringLiteral("split")}}));
    ModelRoleRegistry second;
    QCOMPARE(second.role(QStringLiteral("verifier")).value(QStringLiteral("priority")).toInt(), 77);
    QCOMPARE(second.role(QStringLiteral("verifier")).value(QStringLiteral("maxConcurrency")).toInt(), 2);
    QCOMPARE(second.resolveModel(QStringLiteral("verifier")), QStringLiteral("verifier-q4"));
    QCOMPARE(second.role(QStringLiteral("verifier")).value(QStringLiteral("endpoint")).toString(),
             QStringLiteral("http://127.0.0.1:8081/v1"));
    QCOMPARE(second.role(QStringLiteral("verifier")).value(QStringLiteral("preferredDevice")).toString(),
             QStringLiteral("gpu1"));
    QCOMPARE(second.role(QStringLiteral("verifier")).value(QStringLiteral("minFreeVramMb")).toInt(),
             4096);
    QCOMPARE(second.role(QStringLiteral("verifier")).value(QStringLiteral("maxGpuUtilPct")).toInt(),
             75);
    QCOMPARE(second.role(QStringLiteral("verifier")).value(QStringLiteral("maxGpuTempC")).toInt(),
             78);
    QCOMPARE(second.role(QStringLiteral("planner")).value(QStringLiteral("preferredDevice")).toString(),
             QStringLiteral("cpu"));
    QCOMPARE(second.schedulingHint(QStringLiteral("vision"))
                 .value(QStringLiteral("preferredDevice")).toString(), QStringLiteral("split"));
    QVERIFY(first.resetRole(QStringLiteral("verifier")));
    QVERIFY(first.resetRole(QStringLiteral("planner")));
    QVERIFY(first.resetRole(QStringLiteral("vision")));
}

void ModelRoleRegistryTests::rejectsUnknownComputePlacement()
{
    ModelRoleRegistry registry;
    QVERIFY(!registry.setRole(QStringLiteral("planner"),
                              {{QStringLiteral("preferredDevice"), QStringLiteral("gpu9")}}));
    QVERIFY(!registry.setRole(QStringLiteral("planner"),
                              {{QStringLiteral("minFreeVramMb"), -1}}));
    QVERIFY(!registry.setRole(QStringLiteral("planner"),
                              {{QStringLiteral("minFreeVramMb"), 200001}}));
    QVERIFY(!registry.setRole(QStringLiteral("planner"),
                              {{QStringLiteral("maxGpuUtilPct"), 101}}));
    QVERIFY(!registry.setRole(QStringLiteral("planner"),
                              {{QStringLiteral("maxGpuTempC"), 19}}));
    QCOMPARE(registry.role(QStringLiteral("planner"))
                 .value(QStringLiteral("preferredDevice")).toString(), QStringLiteral("auto"));
}

QTEST_MAIN(ModelRoleRegistryTests)
#include "test_model_role_registry.moc"
