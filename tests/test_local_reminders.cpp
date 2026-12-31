#include <QtTest>

#include "core/tasks/CommitmentSuggestionStore.h"
#include "core/tasks/LocalReminderStore.h"

#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUuid>

class LocalReminderTests : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanup();
    void dueAtRequiresAnExplicitZoneAndFutureTime();
    void createPersistsDeduplicatesAndCancels();
    void commitmentStatesAndDeclaredSourcePersist();
    void schedulerDeliversDueReminderOnlyOnceAcrossRestart();
    void suggestedCommitmentsNeedATextualQuoteAndConfirmation();

private:
    QTemporaryDir m_dir;
};

void LocalReminderTests::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
}

void LocalReminderTests::init()
{
    QVERIFY(m_dir.isValid());
    const QString path = m_dir.filePath(QUuid::createUuid().toString(QUuid::WithoutBraces)
                                         + QStringLiteral(".json"));
    QVERIFY(LocalReminderStore::setFilePathForTests(path));
}

void LocalReminderTests::cleanup()
{
    QVERIFY(LocalReminderStore::setFilePathForTests(QString()));
}

void LocalReminderTests::dueAtRequiresAnExplicitZoneAndFutureTime()
{
    const QDateTime future = QDateTime::currentDateTimeUtc().addSecs(3600);
    const QString zoned = future.toOffsetFromUtc(-3 * 3600).toString(Qt::ISODateWithMs);
    QDateTime parsed;
    QString error;
    QVERIFY2(LocalReminderStore::parseDueAt(zoned, &parsed, &error), qPrintable(error));
    QCOMPARE(parsed.toMSecsSinceEpoch(), future.toMSecsSinceEpoch());
    QVERIFY(!LocalReminderStore::parseDueAt(
        future.toString(QStringLiteral("yyyy-MM-dd'T'HH:mm:ss")), nullptr, &error));
    QVERIFY(!LocalReminderStore::parseDueAt(
        QDateTime::currentDateTimeUtc().addSecs(-30).toString(Qt::ISODate), nullptr, &error));
}

void LocalReminderTests::createPersistsDeduplicatesAndCancels()
{
    const QDateTime due = QDateTime::currentDateTimeUtc().addSecs(3600);
    const QString dueAt = due.toString(Qt::ISODateWithMs);
    const QString key = QString(64, QLatin1Char('a'));
    QString error;
    bool duplicate = false;
    const QString id = LocalReminderStore::create(
        dueAt, QStringLiteral("Llamar a Ana"), QStringLiteral("Llevar el informe"),
        key, &duplicate, &error);
    QVERIFY2(!id.isEmpty(), qPrintable(error));
    QVERIFY(!duplicate);

    const QString repeated = LocalReminderStore::create(
        dueAt, QStringLiteral("Llamar a Ana"), QStringLiteral("Llevar el informe"),
        key, &duplicate, &error);
    QCOMPARE(repeated, id);
    QVERIFY(duplicate);
    QCOMPARE(LocalReminderStore::all().size(), 1);

    QVERIFY(LocalReminderStore::cancel(id, &error));
    QVERIFY(!LocalReminderStore::cancel(id, &error));
    const QVariantList rows = LocalReminderStore::all();
    QCOMPARE(rows.size(), 1);
    QCOMPARE(rows.constFirst().toMap().value(QStringLiteral("status")).toString(),
             QStringLiteral("cancelled"));
    QVERIFY(LocalReminderStore::takeDue(due.addSecs(1)).isEmpty());
}

void LocalReminderTests::commitmentStatesAndDeclaredSourcePersist()
{
    const QDateTime due = QDateTime::currentDateTimeUtc().addSecs(3600);
    QString error;
    const QString id = LocalReminderStore::create(
        due.toString(Qt::ISODateWithMs), QStringLiteral("Presentar pericia"),
        QStringLiteral("Revisar expediente"), QString(64, QLatin1Char('e')),
        nullptr, &error, QStringLiteral("Cédula recibida el 2/12"));
    QVERIFY2(!id.isEmpty(), qPrintable(error));

    QVariantMap row = LocalReminderStore::all(&error).constFirst().toMap();
    QCOMPARE(row.value(QStringLiteral("sourceLabel")).toString(),
             QStringLiteral("Cédula recibida el 2/12"));
    QCOMPARE(row.value(QStringLiteral("sourceLabelStatus")).toString(),
             QStringLiteral("declared_not_independently_verified"));
    QCOMPARE(row.value(QStringLiteral("commitmentState")).toString(), QStringLiteral("active"));

    QVERIFY2(LocalReminderStore::complete(id, QStringLiteral("Borrador presentado"), &error),
             qPrintable(error));
    row = LocalReminderStore::all(&error).constFirst().toMap();
    QCOMPARE(row.value(QStringLiteral("commitmentState")).toString(), QStringLiteral("completed"));
    QCOMPARE(row.value(QStringLiteral("completionNote")).toString(),
             QStringLiteral("Borrador presentado"));
    QCOMPARE(row.value(QStringLiteral("status")).toString(), QStringLiteral("cancelled"));
    QVERIFY(row.contains(QStringLiteral("completedAt")));
    QVERIFY(LocalReminderStore::takeDue(due.addSecs(1), &error).isEmpty());
    QVERIFY(LocalReminderStore::complete(id, QStringLiteral("nota repetida"), &error));
    QVERIFY(!LocalReminderStore::dismiss(id, QStringLiteral("cambio de plan"), &error));

    const QString secondId = LocalReminderStore::create(
        due.toString(Qt::ISODateWithMs), QStringLiteral("Cobrar honorarios"), QString(),
        QString(64, QLatin1Char('f')), nullptr, &error);
    QVERIFY2(!secondId.isEmpty(), qPrintable(error));
    QVERIFY(LocalReminderStore::dismiss(secondId, QStringLiteral("Ya se cobró"), &error));
    row = LocalReminderStore::all(&error).at(1).toMap();
    QCOMPARE(row.value(QStringLiteral("commitmentState")).toString(), QStringLiteral("dismissed"));
    QCOMPARE(row.value(QStringLiteral("sourceLabelStatus")).toString(), QStringLiteral("unspecified"));
    QCOMPARE(row.value(QStringLiteral("status")).toString(), QStringLiteral("cancelled"));

    QString longSource(121, QLatin1Char('x'));
    QVERIFY(LocalReminderStore::create(due.toString(Qt::ISODateWithMs),
        QStringLiteral("Inválido"), QString(), QString(64, QLatin1Char('1')),
        nullptr, &error, longSource).isEmpty());
}

void LocalReminderTests::schedulerDeliversDueReminderOnlyOnceAcrossRestart()
{
    const QDateTime due = QDateTime::currentDateTimeUtc().addSecs(60);
    const QString key = QString(64, QLatin1Char('b'));
    QString error;
    const QString id = LocalReminderStore::create(due.toString(Qt::ISODateWithMs),
        QStringLiteral("Reunión"), QString(), key, nullptr, &error);
    QVERIFY2(!id.isEmpty(), qPrintable(error));

    LocalReminderScheduler scheduler;
    QSignalSpy dueSpy(&scheduler, &LocalReminderScheduler::reminderDue);
    scheduler.setEnabled(true);
    scheduler.evaluate(due.addSecs(1));
    QCOMPARE(dueSpy.size(), 1);
    scheduler.evaluate(due.addSecs(2));
    QCOMPARE(dueSpy.size(), 1);
    QCOMPARE(LocalReminderStore::all().constFirst().toMap()
                 .value(QStringLiteral("status")).toString(), QStringLiteral("dispatching"));
    QVERIFY(scheduler.acknowledge(id));
    scheduler.evaluate(due.addSecs(2));
    QCOMPARE(dueSpy.size(), 1);

    LocalReminderScheduler afterRestart;
    QSignalSpy restartSpy(&afterRestart, &LocalReminderScheduler::reminderDue);
    afterRestart.setEnabled(true);
    afterRestart.evaluate(due.addSecs(3));
    QCOMPARE(restartSpy.size(), 0);
    QCOMPARE(LocalReminderStore::all().constFirst().toMap()
                 .value(QStringLiteral("status")).toString(), QStringLiteral("delivered"));
    QCOMPARE(LocalReminderStore::all().constFirst().toMap()
                 .value(QStringLiteral("commitmentState")).toString(), QStringLiteral("active"));
    QVERIFY(LocalReminderStore::complete(id, QStringLiteral("Hecho"), &error));
    QCOMPARE(LocalReminderStore::all().constFirst().toMap()
                 .value(QStringLiteral("status")).toString(), QStringLiteral("delivered"));

    const QDateTime dueAfterCrash = QDateTime::currentDateTimeUtc().addSecs(60);
    const QString crashId = LocalReminderStore::create(
        dueAfterCrash.toString(Qt::ISODateWithMs), QStringLiteral("Recuperación"),
        QString(), QString(64, QLatin1Char('c')), nullptr, &error);
    QVERIFY2(!crashId.isEmpty(), qPrintable(error));
    scheduler.evaluate(dueAfterCrash.addSecs(1));
    QCOMPARE(dueSpy.size(), 2);
    LocalReminderScheduler recoveryScheduler;
    QSignalSpy recoverySpy(&recoveryScheduler, &LocalReminderScheduler::reminderDue);
    recoveryScheduler.setEnabled(true);
    recoveryScheduler.evaluate(dueAfterCrash.addSecs(2));
    QCOMPARE(recoverySpy.size(), 1);
    QVERIFY(recoveryScheduler.acknowledge(crashId));
}

void LocalReminderTests::suggestedCommitmentsNeedATextualQuoteAndConfirmation()
{
    CommitmentSuggestionStore::setFilePathForTests(m_dir.filePath(QStringLiteral("suggestions.json")));
    const auto reset = qScopeGuard([] { CommitmentSuggestionStore::setFilePathForTests(QString()); });
    const QString said = QStringLiteral("Hola.  Mañana le mando\nel informe a Pérez, ¿ok?");
    const QString quote = QStringLiteral("mañana le mando el informe a Pérez");
    const QString title = QStringLiteral("Mandar el informe a Pérez");
    const QString due = QDateTime::currentDateTime().addDays(1).toString(QStringLiteral("yyyy-MM-ddTHH:mm"));
    QString error;
    // Cita inventada, demasiado corta o vacía: no entra.
    for (const QString &bad : {QStringLiteral("le prometí plata a Pérez"), QStringLiteral("informe"), QString()})
        QVERIFY(CommitmentSuggestionStore::suggest(bad, title, due, said, &error).isEmpty());
    QVERIFY(!error.isEmpty());
    QVERIFY(CommitmentSuggestionStore::suggest(quote, title, QStringLiteral("2020-01-01T10:00"), said).isEmpty());
    QVERIFY(CommitmentSuggestionStore::pending().isEmpty());

    const QString id = CommitmentSuggestionStore::suggest(quote, title, due, said, &error);
    QVERIFY2(!id.isEmpty(), qPrintable(error));
    QCOMPARE(CommitmentSuggestionStore::suggest(quote, QStringLiteral("Otro título"), QString(), said), id);
    QCOMPARE(CommitmentSuggestionStore::pending().size(), 1);          // sobrevive y no se duplica
    QVERIFY(LocalReminderStore::all().isEmpty());                      // nada guardado sin confirmar

    QVERIFY(CommitmentSuggestionStore::confirm(id, QString(), title, &error).isEmpty());
    const QString reminder = CommitmentSuggestionStore::confirm(id, due, title, &error);
    QVERIFY2(!reminder.isEmpty(), qPrintable(error));
    QVERIFY(CommitmentSuggestionStore::confirm(id, due, title, &error).isEmpty());
    QVERIFY(CommitmentSuggestionStore::pending().isEmpty());
    QCOMPARE(LocalReminderStore::all().size(), 1);
    QVERIFY(LocalReminderStore::all().first().toMap().value(QStringLiteral("note")).toString().contains(quote));

    // Lo descartado no vuelve a aparecer aunque se mencione otra vez.
    const QString other = QStringLiteral("tengo que llamar al contador");
    const QString dismissed = CommitmentSuggestionStore::suggest(other, QStringLiteral("Llamar"), QString(), other);
    QVERIFY(CommitmentSuggestionStore::dismiss(dismissed));
    QCOMPARE(CommitmentSuggestionStore::suggest(other, QStringLiteral("Llamar"), QString(), other), dismissed);
    QVERIFY(CommitmentSuggestionStore::pending().isEmpty());
    QCOMPARE(LocalReminderStore::all().size(), 1);

    // Un archivo dañado no se pisa.
    QFile broken(m_dir.filePath(QStringLiteral("suggestions.json")));
    QVERIFY(broken.open(QIODevice::WriteOnly)); broken.write("{roto"); broken.close();
    QVERIFY(CommitmentSuggestionStore::suggest(quote, title, due, said, &error).isEmpty());
    QVERIFY(broken.open(QIODevice::ReadOnly)); QCOMPARE(broken.readAll(), QByteArray("{roto"));
}

QTEST_GUILESS_MAIN(LocalReminderTests)
#include "test_local_reminders.moc"
