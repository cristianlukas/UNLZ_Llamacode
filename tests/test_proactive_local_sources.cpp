#include <QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include "core/assistant/ProactiveLocalSources.h"

class ProactiveLocalSourcesTests final : public QObject
{
    Q_OBJECT
private slots:
    void scansBoundedMetadataWithoutReturningFileContent();
    void establishesBaselineAndEmitsOnlyDeduplicatedReadOnlyChanges();
    void rejectsInvalidGrantsAndPreservesCursorAfterScanFailure();
};

void ProactiveLocalSourcesTests::scansBoundedMetadataWithoutReturningFileContent()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString source = QDir(temporary.path()).filePath(QStringLiteral("src"));
    const QString ignoredGit = QDir(source).filePath(QStringLiteral(".git/objects"));
    const QString ignoredBuild = QDir(source).filePath(QStringLiteral("build/generated"));
    QVERIFY(QDir().mkpath(ignoredGit));
    QVERIFY(QDir().mkpath(ignoredBuild));
    QFile tracked(QDir(source).filePath(QStringLiteral("main.cpp")));
    QVERIFY(tracked.open(QIODevice::WriteOnly));
    QCOMPARE(tracked.write(QByteArrayLiteral("private code")), qint64(12));
    tracked.close();
    QFile gitObject(QDir(ignoredGit).filePath(QStringLiteral("object")));
    QVERIFY(gitObject.open(QIODevice::WriteOnly));
    QCOMPARE(gitObject.write(QByteArrayLiteral("ignored")), qint64(7));
    gitObject.close();
    QFile buildOutput(QDir(ignoredBuild).filePath(QStringLiteral("generated.cpp")));
    QVERIFY(buildOutput.open(QIODevice::WriteOnly));
    QCOMPARE(buildOutput.write(QByteArrayLiteral("ignored")), qint64(7));
    buildOutput.close();

    const QVariantMap snapshot = ProactiveLocalSources::scanDirectorySnapshot(source);
    QVERIFY(snapshot.value(QStringLiteral("ok")).toBool());
    QCOMPARE(snapshot.value(QStringLiteral("fileCount")).toInt(), 1);
    const QString digest = snapshot.value(QStringLiteral("digest")).toString();
    QCOMPARE(digest.size(), 64);
    QVERIFY(!snapshot.contains(QStringLiteral("content")));
    QVERIFY(!snapshot.contains(QStringLiteral("fileNames")));

    QVERIFY(tracked.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(tracked.write(QByteArrayLiteral("private code changed")), qint64(20));
    tracked.close();
    const QVariantMap changed = ProactiveLocalSources::scanDirectorySnapshot(source);
    QVERIFY(changed.value(QStringLiteral("ok")).toBool());
    QVERIFY(changed.value(QStringLiteral("digest")).toString() != digest);

    const QVariantMap root = ProactiveLocalSources::scanDirectorySnapshot(QDir::rootPath());
    QVERIFY(!root.value(QStringLiteral("ok")).toBool());
    QCOMPARE(root.value(QStringLiteral("error")).toString(),
             QStringLiteral("directory_unavailable"));
}

void ProactiveLocalSourcesTests::establishesBaselineAndEmitsOnlyDeduplicatedReadOnlyChanges()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = QFileInfo(temporary.path()).canonicalFilePath();
    const QString sourceId = ProactiveLocalSources::sourceIdForDirectory(path);
    const QVariantMap grant{{QStringLiteral("responsibilityId"), QStringLiteral("resp-1")},
                            {QStringLiteral("sourceId"), sourceId},
                            {QStringLiteral("type"), QStringLiteral("local_files")},
                            {QStringLiteral("accountId"), QStringLiteral("local")},
                            {QStringLiteral("resourceId"), path},
                            {QStringLiteral("enabled"), true},
                            {QStringLiteral("authorized"), true}};
    const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-05T12:00:00Z"),
                                                Qt::ISODate);
    QVERIFY(now.isValid());
    QVariantMap snapshot{{QStringLiteral("ok"), true},
                         {QStringLiteral("digest"), QString(64, QLatin1Char('a'))},
                         {QStringLiteral("fileCount"), 2}};
    int scanCount = 0;
    const auto scanner = [&snapshot, &scanCount](const QString &) {
        ++scanCount;
        return snapshot;
    };
    const QString cursorKey = QStringLiteral("resp-1\n%1").arg(sourceId);

    const QVariantMap baseline = ProactiveLocalSources::pollUsingScanner(
        {grant}, {}, now, scanner);
    QCOMPARE(baseline.value(QStringLiteral("events")).toList().size(), 0);
    const QVariantList baselinePolls = baseline.value(QStringLiteral("polls")).toList();
    QCOMPARE(baselinePolls.size(), 1);
    const QVariantMap firstPoll = baselinePolls.constFirst().toMap();
    QVERIFY(firstPoll.value(QStringLiteral("ok")).toBool());
    QCOMPARE(firstPoll.value(QStringLiteral("pollIntervalMs")).toInt(), 5 * 60 * 1000);
    const QString cursor = firstPoll.value(QStringLiteral("cursor")).toString();

    const QVariantMap unchanged = ProactiveLocalSources::pollUsingScanner(
        {grant}, {{cursorKey, cursor}}, now.addSecs(300), scanner);
    QCOMPARE(unchanged.value(QStringLiteral("events")).toList().size(), 0);

    snapshot[QStringLiteral("digest")] = QString(64, QLatin1Char('b'));
    snapshot[QStringLiteral("fileCount")] = 3;
    const QVariantMap changed = ProactiveLocalSources::pollUsingScanner(
        {grant}, {{cursorKey, cursor}}, now.addSecs(600), scanner);
    const QVariantList events = changed.value(QStringLiteral("events")).toList();
    QCOMPARE(events.size(), 1);
    const QVariantMap event = events.constFirst().toMap();
    QCOMPARE(event.value(QStringLiteral("sourceId")).toString(), sourceId);
    QCOMPARE(event.value(QStringLiteral("resourceId")).toString(), path);
    QCOMPARE(event.value(QStringLiteral("kind")).toString(), QStringLiteral("local.files_changed"));
    QCOMPARE(event.value(QStringLiteral("actionClass")).toString(), QStringLiteral("local_analysis"));
    QCOMPARE(event.value(QStringLiteral("dedupeKey")).toString(),
             QStringLiteral("files:%1").arg(QString(64, QLatin1Char('b'))));
    const QVariantMap evidence = event.value(QStringLiteral("evidence")).toMap();
    QVERIFY(!evidence.value(QStringLiteral("summary")).toString().contains(path));
    QVERIFY(evidence.value(QStringLiteral("summary")).toString().contains(
        QStringLiteral("No se leyó el contenido")));
    const QString changedCursor = changed.value(QStringLiteral("polls")).toList().constFirst()
                                     .toMap().value(QStringLiteral("cursor")).toString();
    QVERIFY(changedCursor != cursor);

    const QVariantMap repeated = ProactiveLocalSources::pollUsingScanner(
        {grant}, {{cursorKey, changedCursor}}, now.addSecs(900), scanner);
    QCOMPARE(repeated.value(QStringLiteral("events")).toList().size(), 0);
    QCOMPARE(scanCount, 4);
}

void ProactiveLocalSourcesTests::rejectsInvalidGrantsAndPreservesCursorAfterScanFailure()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = QFileInfo(temporary.path()).canonicalFilePath();
    QVariantMap grant{{QStringLiteral("responsibilityId"), QStringLiteral("resp-1")},
                      {QStringLiteral("sourceId"), QStringLiteral("local-files:wrong")},
                      {QStringLiteral("type"), QStringLiteral("local_files")},
                      {QStringLiteral("accountId"), QStringLiteral("local")},
                      {QStringLiteral("resourceId"), path},
                      {QStringLiteral("enabled"), true},
                      {QStringLiteral("authorized"), true}};
    const QDateTime now = QDateTime::currentDateTimeUtc();
    int scanCount = 0;
    const auto scanner = [&scanCount](const QString &) {
        ++scanCount;
        return QVariantMap{{QStringLiteral("ok"), false},
                           {QStringLiteral("error"), QStringLiteral("directory_not_readable")}};
    };
    const QVariantMap invalid = ProactiveLocalSources::pollUsingScanner(
        {grant}, {}, now, scanner);
    QCOMPARE(invalid.value(QStringLiteral("events")).toList().size(), 0);
    QCOMPARE(invalid.value(QStringLiteral("polls")).toList().constFirst().toMap()
                 .value(QStringLiteral("error")).toString(), QStringLiteral("invalid_source_grant"));
    QCOMPARE(scanCount, 0);

    grant[QStringLiteral("sourceId")] = ProactiveLocalSources::sourceIdForDirectory(path);
    const QString cursorKey = QStringLiteral("resp-1\n%1").arg(grant.value(QStringLiteral("sourceId")).toString());
    const QVariantMap failed = ProactiveLocalSources::pollUsingScanner(
        {grant}, {{cursorKey, QStringLiteral("v1:%1:1").arg(QString(64, QLatin1Char('a')))}},
        now, scanner);
    QCOMPARE(failed.value(QStringLiteral("events")).toList().size(), 0);
    const QVariantMap failedPoll = failed.value(QStringLiteral("polls")).toList().constFirst().toMap();
    QVERIFY(!failedPoll.value(QStringLiteral("ok")).toBool());
    QCOMPARE(failedPoll.value(QStringLiteral("error")).toString(),
             QStringLiteral("directory_not_readable"));
    QVERIFY(!failedPoll.contains(QStringLiteral("cursor")));
    QCOMPARE(scanCount, 1);
}

QTEST_MAIN(ProactiveLocalSourcesTests)
#include "test_proactive_local_sources.moc"
