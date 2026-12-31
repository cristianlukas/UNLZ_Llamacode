#include <QtTest>
#include <QTemporaryDir>

#include "core/agent/RegressionGate.h"

class RegressionGateTests : public QObject
{
    Q_OBJECT
private slots:
    void recognisesTestFiles();
    void recognisesFullSuite_data();
    void recognisesFullSuite();
    void readsFailureFromOutput();
    void asksForSavedTestsThenForTheWholeSuite();
    void staysQuietWhenItDoesNotApply();
    void reviewsLongCodeRequestsOnce();

private:
    static void touch(const QTemporaryDir &dir, const QString &name)
    {
        QDir(dir.path()).mkpath(QFileInfo(name).path());
        QFile f(dir.filePath(name));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x\n");
    }
};

void RegressionGateTests::recognisesTestFiles()
{
    for (const char *p : {"tests/a.py", "corpus/tests/test_x.py", "pkg/x_test.go", "src/a.test.ts",
                          "spec/a_spec.rb", "src/FooTest.java", "tests/qml/tst_a.cpp"})
        QVERIFY2(RegressionGate::isTestFile(QString::fromLatin1(p)), p);
    for (const char *p : {"src/latest.py", "contest.py", "tests/datos.json", "tests/__init__.py",
                          "src/attest/a.py", "a.py"})
        QVERIFY2(!RegressionGate::isTestFile(QString::fromLatin1(p)), p);
}

void RegressionGateTests::recognisesFullSuite_data()
{
    QTest::addColumn<bool>("full");
    const auto row = [](const char *command, bool full) { QTest::newRow(command) << full; };
    row("cd corpus && python3 -m unittest discover -s tests 2>&1 | tail -5", true);
    row("python -m unittest", true);
    row("python3 -m unittest -v", true);
    row("pytest -q", true);
    row("python3 -m pytest corpus/tests -q 2>&1", true);
    row("npm test", true);
    row("npm run test", true);
    row("ctest --test-dir build", true);
    row("go test ./...", true);
    row("cargo test", true);
    row("./gradlew clean test", true);
    row("./scripts/tests-linux.sh Release", true);
    row("python3 -m unittest tests.test_a", false);
    row("pytest tests/test_a.py", false);
    row("pytest tests/test_a.py::caso", false);
    row("pytest -k tarifas", false);
    row("ctest -R agent", false);
    row("python3 prueba.py", false);
    row("cat tests/test_a.py", false);
    row("grep -rn unittest_x src", false);
}

void RegressionGateTests::recognisesFullSuite()
{
    QFETCH(bool, full);
    QCOMPARE(RegressionGate::isFullSuiteCommand(QString::fromLatin1(QTest::currentDataTag())), full);
}

void RegressionGateTests::readsFailureFromOutput()
{
    for (const char *o : {"exit=0\nFAILED (failures=1)", "exit=0\n3 failed, 2 passed", "exit=1\n",
                          "exit=0\nRan 0 tests in 0.000s\n\nOK", "exit=0\nERROR: test_a"})
        QVERIFY2(RegressionGate::outputShowsFailure(QString::fromLatin1(o)), o);
    for (const char *o : {"exit=0\nRan 12 tests in 0.1s\n\nOK", "exit=0\n12 passed",
                          "exit=0\n100% tests passed, 0 tests failed out of 9", "exit=0\n0 errors"})
        QVERIFY2(!RegressionGate::outputShowsFailure(QString::fromLatin1(o)), o);
}

void RegressionGateTests::asksForSavedTestsThenForTheWholeSuite()
{
    QTemporaryDir dir;
    touch(dir, QStringLiteral("corpus/tests/test_basico.py"));
    const QString suite = QStringLiteral("python3 -m unittest discover -s corpus/tests");
    const QString green = QStringLiteral("exit=0\nRan 3 tests in 0.0s\n\nOK");

    // El caso real: corrió la suite en verde, pero no guardó ninguna prueba.
    RegressionGate g;
    g.noteChange(QStringLiteral("corpus/coop/a.py"), true);
    g.noteCommand(suite, true, green);
    const QString ask = g.completionNudge(dir.path());
    QVERIFY2(ask.contains(QStringLiteral("corpus/tests")), qPrintable(ask));
    // La guarda y corre todo: puede cerrar.
    g.noteChange(QStringLiteral("corpus/tests/test_a.py"), false);
    g.noteCommand(suite, true, green);
    QVERIFY(g.completionNudge(dir.path()).isEmpty());
    // Vuelve a tocar el código: lo que corrió antes ya no vale.
    g.noteChange(QStringLiteral("corpus/coop/a.py"), true);
    QVERIFY(g.completionNudge(dir.path()).contains(QStringLiteral("no corriste")));
    // Falla escondida detrás de un "| tail".
    g.noteCommand(suite + QStringLiteral(" | tail -3"), true, QStringLiteral("exit=0\nFAILED (failures=2)"));
    QVERIFY(g.completionNudge(dir.path()).contains(QStringLiteral("falló")));
    // Con tope: nunca retiene para siempre.
    QVERIFY(g.completionNudge(dir.path()).isEmpty());

    // Editar una prueba que ya existía queda señalado.
    g.reset();
    g.noteChange(QStringLiteral("corpus/coop/a.py"), true);
    g.noteChange(QStringLiteral("corpus/tests/test_basico.py"), true);
    QVERIFY(g.completionNudge(dir.path()).contains(QStringLiteral("corpus/tests/test_basico.py")));
}

void RegressionGateTests::staysQuietWhenItDoesNotApply()
{
    QTemporaryDir plain;   // sin pruebas en el proyecto
    touch(plain, QStringLiteral("a.py"));
    touch(plain, QStringLiteral("node_modules/x/tests/a.js"));
    RegressionGate g;
    g.noteChange(QStringLiteral("a.py"), true);
    QVERIFY(g.completionNudge(plain.path()).isEmpty());

    QTemporaryDir dir;     // sólo cambió documentación
    touch(dir, QStringLiteral("tests/test_a.py"));
    g.reset();
    g.noteChange(QStringLiteral("README.md"), true);
    QVERIFY(g.completionNudge(dir.path()).isEmpty());
}

void RegressionGateTests::reviewsLongCodeRequestsOnce()
{
    const QString request = QStringLiteral("Campo nuevo `ajuste` (0 si no hay). ").repeated(20);
    RegressionGate g;
    QVERIFY(g.requestReview(request).isEmpty());   // no cambió código
    g.noteChange(QStringLiteral("a.py"), true);
    QVERIFY(g.requestReview(QStringLiteral("Cambiá el título.")).isEmpty());
    const QString ask = g.requestReview(request);
    QVERIFY2(ask.contains(request.trimmed()), qPrintable(ask));
    QVERIFY(g.requestReview(request).isEmpty());   // una sola vez
    g.reset();
    g.noteChange(QStringLiteral("a.py"), true);
    const QString big = g.requestReview(QString(50000, QLatin1Char('x')));
    QVERIFY(big.size() < RegressionGate::kMaxReviewChars + 2000);
    QVERIFY(big.contains(QStringLiteral("(recortado)")));
}

QTEST_GUILESS_MAIN(RegressionGateTests)
#include "test_regression_gate.moc"
