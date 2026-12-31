#include "RegressionGate.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>

void RegressionGate::reset()
{
    *this = RegressionGate();
}

bool RegressionGate::isCodeFile(const QString &path)
{
    static const QSet<QString> ext{
        QStringLiteral("py"), QStringLiteral("js"), QStringLiteral("mjs"), QStringLiteral("cjs"),
        QStringLiteral("jsx"), QStringLiteral("ts"), QStringLiteral("tsx"), QStringLiteral("c"),
        QStringLiteral("cc"), QStringLiteral("cpp"), QStringLiteral("cxx"), QStringLiteral("h"),
        QStringLiteral("hpp"), QStringLiteral("cs"), QStringLiteral("java"), QStringLiteral("kt"),
        QStringLiteral("go"), QStringLiteral("rs"), QStringLiteral("rb"), QStringLiteral("php"),
        QStringLiteral("swift"), QStringLiteral("dart"), QStringLiteral("lua")};
    return ext.contains(QFileInfo(path).suffix().toLower());
}

bool RegressionGate::isTestFile(const QString &path)
{
    if (!isCodeFile(path)) return false;
    static const QRegularExpression folder(
        QStringLiteral(R"((?:^|/)(?:tests?|__tests__|specs?)/)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression name(
        QStringLiteral(R"((?:^|/)(?:(?:test|tst)_[^/]*|[^/]*(?:_test|_spec|\.test|\.spec)\.[^./]+|[^/]*Tests?\.(?:java|kt|cs|swift))$)"));
    const QString p = QDir::fromNativeSeparators(path);
    if (QFileInfo(p).fileName() == QLatin1String("__init__.py")) return false;
    return folder.match(p).hasMatch() || name.match(p).hasMatch();
}

bool RegressionGate::isFullSuiteCommand(const QString &command)
{
    // Cada parte de "a && b; c | d" se mira por separado.
    static const QRegularExpression split(QStringLiteral(R"(&&|\|\||[;|\n])"));
    static const QRegularExpression direct(QStringLiteral(
        R"((?:^|[\s/\\])(?:ctest|tests\.bat|test\.sh|tests-linux\.sh|tox)(?:\s|$)|(?:^|\s)(?:npm|pnpm|yarn|bun)\s+(?:run\s+)?test(?:\s|$)|(?:^|\s)(?:go\s+test\s+\./\.\.\.|cargo\s+test|dotnet\s+test|mvn\s+(?:\S+\s+)*test|(?:\./)?gradlew?\s+(?:\S+\s+)*test|make\s+(?:test|check))(?:\s|$))"));
    static const QRegularExpression pyRunner(
        QStringLiteral(R"((?:^|\s|/)(?:pytest|py\.test|unittest)(?:\s+(.*))?$)"));
    // Filtros que dejan afuera parte del conjunto.
    static const QRegularExpression filter(
        QStringLiteral(R"((?:^|\s)(?:-k|-m|-R|-E|-L|--filter|--tests|--lf|--last-failed|-t|--testNamePattern)(?:[\s=]|$))"));
    for (const QString &part : command.split(split, Qt::SkipEmptyParts)) {
        const QString text = part.trimmed();
        if (direct.match(text).hasMatch()) {
            if (!filter.match(text).hasMatch()) return true;
            continue;
        }
        const auto m = pyRunner.match(text);
        if (!m.hasMatch()) continue;
        const QString args = m.captured(1);
        if (filter.match(args).hasMatch()) continue;
        if (args.contains(QStringLiteral("discover"))) return true;
        bool narrowed = false;
        for (const QString &arg : args.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            if (arg.startsWith(QLatin1Char('-')) || arg.contains(QLatin1Char('>'))) continue;
            // "tests" o "corpus/tests" es todo; "tests.test_a", "a.py" o "a.py::caso", no.
            if (arg.contains(QLatin1String(".py")) || arg.contains(QLatin1String("::"))
                || (text.contains(QLatin1String("unittest")) && arg.contains(QLatin1Char('.'))
                    && !arg.contains(QLatin1Char('/'))))
                narrowed = true;
        }
        if (!narrowed) return true;
    }
    return false;
}

bool RegressionGate::outputShowsFailure(const QString &output)
{
    // Con "| tail" o "|| true" el código de salida dice que anduvo aunque haya fallado.
    static const QRegularExpression failed(QStringLiteral(
        R"((?:^|\n)(?:exit=[1-9]|FAILED|FAIL(?:\s|:)|ERROR:)|\b[1-9]\d*\s+(?:failed|failing|errors?)\b|\bRan 0 tests\b|\bno tests (?:ran|found|were found)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    return failed.match(output).hasMatch();
}

QStringList RegressionGate::findTests(const QString &cwd, int max)
{
    static const QRegularExpression skip(QStringLiteral(
        R"((?:^|/)(?:\.[^/]+|node_modules|vendor|third_party|build[^/]*|dist|target|venv|env|site-packages|__pycache__)(?:/|$))"));
    QStringList out;
    if (cwd.isEmpty()) return out;
    const QDir base(cwd);
    QDirIterator it(cwd, QDir::Files, QDirIterator::Subdirectories);
    for (int seen = 0; it.hasNext() && seen < 20000 && out.size() < max; ++seen) {
        const QString rel = base.relativeFilePath(it.next());
        if (!skip.match(rel).hasMatch() && isTestFile(rel)) out << rel;
    }
    out.sort();
    return out;
}

void RegressionGate::noteChange(const QString &path, bool existed)
{
    const QString p = QDir::cleanPath(QDir::fromNativeSeparators(path));
    if (!isCodeFile(p)) return;
    m_suite = NotRun;   // lo que corrió antes ya no prueba este código
    if (!isTestFile(p)) {
        m_changed.insert(p);
        return;
    }
    if (existed && !m_newOrEditedTests.contains(p)) m_editedOldTests << p;
    m_newOrEditedTests.insert(p);
}

void RegressionGate::noteCommand(const QString &command, bool ok, const QString &output)
{
    if (isFullSuiteCommand(command))
        m_suite = ok && !outputShowsFailure(output) ? Passed : Failed;
}

QString RegressionGate::completionNudge(const QString &cwd)
{
    if (m_changed.isEmpty() || m_nudges >= kMaxNudges) return {};
    const bool missingTests = m_newOrEditedTests.isEmpty() && !m_askedForTests;
    if (!missingTests && m_suite == Passed) return {};
    const QStringList tests = findTests(cwd);
    if (tests.isEmpty()) return {};
    ++m_nudges;

    QString text;
    if (missingTests) {
        m_askedForTests = true;
        text = QStringLiteral(
            "Todavía no termines: cambiaste código y no quedó ninguna prueba guardada. Las "
            "comprobaciones que hiciste a mano se pierden y nadie va a notar si un cambio "
            "futuro rompe esto.\n"
            "1) Guardá en %1 pruebas de lo que pidió este pedido, con entradas y respuestas "
            "exactas: incluí al menos un caso de error y el formato completo de la respuesta, "
            "tal como lo define la documentación del proyecto.\n"
            "2) Corré el conjunto completo de pruebas, no sólo las nuevas.\n")
                   .arg(QFileInfo(tests.first()).path());
    } else if (m_suite == Failed) {
        text = QStringLiteral(
            "Todavía no termines: la última corrida de las pruebas del proyecto falló. Si algo "
            "que antes andaba dejó de andar, corregí el código. Después corré otra vez el "
            "conjunto completo.\n");
    } else {
        text = QStringLiteral(
            "Todavía no termines: no corriste el conjunto completo de pruebas del proyecto "
            "después del último cambio. Corrélo ahora (no un solo archivo) y corregí lo que "
            "falle.\n");
    }
    text += QStringLiteral(
        "No cambies lo que espera una prueba que ya existía, salvo que este pedido cambie esa "
        "regla.");
    if (!m_editedOldTests.isEmpty())
        text += QStringLiteral(" Tocaste estas, que ya existían: %1. Revisá que sigan "
                               "comprobando lo mismo.").arg(m_editedOldTests.join(QStringLiteral(", ")));
    return text;
}

QString RegressionGate::requestReview(const QString &request)
{
    const QString text = request.trimmed();
    if (m_reviewed || m_changed.isEmpty() || text.size() < kMinReviewChars) return {};
    m_reviewed = true;
    // Un pedido enorme no puede ocupar el contexto que hace falta para corregir.
    const bool cut = text.size() > kMaxReviewChars;
    return QStringLiteral(
               "Antes de terminar, compará lo que hiciste con el pedido, frase por frase. Éste es "
               "el pedido textual%1:\n<pedido>\n%2\n</pedido>\n"
               "Que tus pruebas pasen no alcanza: pueden repetir el mismo error. Por cada orden, "
               "campo, valor y error que nombra el pedido, ejecutá el código y mirá la salida "
               "real:\n"
               "- los nombres son exactamente los pedidos;\n"
               "- están todos los campos, también los que valen 0 o quedan vacíos, y no hay "
               "ninguno que no se haya pedido;\n"
               "- lo que tenía que seguir igual sigue igual.\n"
               "Si algo no coincide, corregilo, agregá la prueba que lo habría detectado y corré "
               "otra vez el conjunto completo. Si todo coincide, terminá.")
        .arg(cut ? QStringLiteral(" (recortado)") : QString(), text.left(kMaxReviewChars));
}
