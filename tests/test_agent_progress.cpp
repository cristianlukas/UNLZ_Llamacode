#include <QtTest>
#include <QJsonDocument>
#include <QJsonObject>
#include "core/agent/AgentProgressGovernor.h"

class AgentProgressTests : public QObject
{
    Q_OBJECT
private slots:
    void semanticVariantsCollapse();
    void distinctRequestedArtifactsRemainDistinct();
    void progressRenewsBudget();
    void stagnantVariantsReplanThenStop();
    void explicitMultiLanguageTaskAllowsVariants();
    void namedArtifactTriggersEarlyClosureHint();
    void editingManyExistingFilesIsNotARenameLoop();
    void repeatedEditsToSameFileCanMakeProgress();
    void repeatedIdenticalWriteToSameFileIsNotProgress();
    void unchangedWritesInOneResponseCountOnce();
    void rescueGivesOneMoreRoundNotAnotherReplan();
    void repeatedIdenticalFailureCostsDouble();
    void sameContentUnderNewNameIsNotProgress();
    void renameLoopStopsAtDistinctWriteCeiling();
    void rereadsInOneResponseCountOnce();
    void rereadAfterContextLossIsNeutral();
    void contextThrashGetsItsOwnWarningThenStops();
    void differentEditsWithSameNoticeAreProgress();
    void commandVariantsReplanThenStop();
    void legitimateCommandSeriesKeepsGoing();
    void realChangeAfterReplanEarnsAnotherWarning();
    void alternatingMeasurementsReplanThenStop();
};

void AgentProgressTests::semanticVariantsCollapse()
{
    const QString py = AgentProgressGovernor::semanticKey(
        "write_file", R"({"path":"run_test.py"})");
    const QString cpp = AgentProgressGovernor::semanticKey(
        "write_file", R"({"path":"run_test.cpp"})");
    QCOMPARE(py, cpp);
}

void AgentProgressTests::distinctRequestedArtifactsRemainDistinct()
{
    QVERIFY(AgentProgressGovernor::semanticKey("write_file", R"({"path":"client.py"})")
            != AgentProgressGovernor::semanticKey("write_file", R"({"path":"server.cpp"})"));
}

void AgentProgressTests::progressRenewsBudget()
{
    AgentProgressGovernor g({4, 8, 3, 3});
    const auto first = g.record("write_file", R"({"path":"answer.py"})",
                                true, "[escrito 20 bytes]", true);
    QVERIFY(first.progress);
    QVERIFY(first.credits > 4);
    const auto read = g.record("read_file", R"({"path":"answer.py"})",
                               true, "def answer(): return 42", false);
    QVERIFY(read.progress);
    QCOMPARE(read.action, AgentProgressGovernor::Continue);
}

void AgentProgressTests::stagnantVariantsReplanThenStop()
{
    AgentProgressGovernor g({6, 10, 3, 3});
    QCOMPARE(g.record("write_file", R"({"path":"run_test.py"})",
                      true, "ok", true).action, AgentProgressGovernor::Continue);
    QCOMPARE(g.record("write_file", R"({"path":"run_test.cpp"})",
                      true, "ok2", true).action, AgentProgressGovernor::Continue);
    QCOMPARE(g.record("write_file", R"({"path":"run_test.go"})",
                      true, "ok3", true).action, AgentProgressGovernor::Continue);
    QCOMPARE(g.record("write_file", R"({"path":"run_test.java"})",
                      true, "ok4", true).action, AgentProgressGovernor::Replan);
    g.record("write_file", R"({"path":"run_test.js"})", true, "ok5", true);
    g.record("write_file", R"({"path":"run_test.rs"})", true, "ok6", true);
    QCOMPARE(g.record("write_file", R"({"path":"run_test.rb"})",
                      true, "ok7", true).action, AgentProgressGovernor::Stop);
}

void AgentProgressTests::explicitMultiLanguageTaskAllowsVariants()
{
    AgentProgressGovernor g({4, 8, 3, 3});
    g.reset(QStringLiteral("Create the example in multiple languages"));
    QVERIFY(g.record("write_file", R"({"path":"run_test.py"})", true, "py", true).progress);
    QVERIFY(g.record("write_file", R"({"path":"run_test.cpp"})", true, "cpp", true).progress);
}

void AgentProgressTests::namedArtifactTriggersEarlyClosureHint()
{
    AgentProgressGovernor g;
    g.reset(QStringLiteral("Create answer.py with the requested function"));
    const auto d = g.record("write_file", R"({"path":"answer.py"})",
                            true, "written", true);
    QVERIFY(d.objectiveSatisfied);
}

// Regresión medida en un benchmark real: una sola tarea generó 1.436 archivos .py
// (is_prime.py, prime_check.py, prime_checker.py, prime_checker_v10.py…) y otra 704
// con nombres ya degenerados (add.py, add_only.py, add_only_only.py). La clave
// semántica de una escritura incluye el path, así que alcanzaba con renombrar para
// que cada vuelta contara como evidencia nueva: reseteaba el estancamiento y encima
// sumaba créditos. El turno tardó 4.696 s en vez de ~400.
void AgentProgressTests::sameContentUnderNewNameIsNotProgress()
{
    AgentProgressGovernor g;
    auto writeArgs = [](const QString &path, const QString &content) {
        return QStringLiteral("{\"path\":\"%1\",\"content\":\"%2\"}").arg(path, content);
    };
    const QString body = QStringLiteral("def is_prime(n): return n > 1");

    QVERIFY(g.record("write_file", writeArgs("is_prime.py", body), true, "escrito", true).progress);

    // Mismo contenido, otro nombre: NO es progreso.
    const auto d = g.record("write_file", writeArgs("prime_check.py", body), true, "escrito", true);
    QVERIFY(!d.progress);
    QVERIFY(d.stagnant > 0);

    // Contenido realmente distinto en otro archivo sí sigue siendo progreso.
    QVERIFY(g.record("write_file",
                     writeArgs("merge_sort.py", QStringLiteral("def merge_sort(a): return sorted(a)")),
                     true, "escrito", true).progress);
}

// Red de seguridad para el caso que el chequeo de contenido no agarra: el modelo
// cambia una línea en cada vuelta, así que cada archivo es "nuevo" de verdad y el
// presupuesto elástico nunca cierra.
void AgentProgressTests::renameLoopStopsAtDistinctWriteCeiling()
{
    AgentProgressGovernor::Policy p;
    p.maxDistinctWrites = 5;
    AgentProgressGovernor g(p);
    auto renameArgs = [](int i) {
        return QStringLiteral("{\"path\":\"prime_v%1.py\",\"content\":\"def f(): return %1\"}").arg(i);
    };
    AgentProgressGovernor::Action last = AgentProgressGovernor::Continue;
    for (int i = 0; i < 40; ++i) {
        last = g.record("write_file", renameArgs(i), true,
                        QStringLiteral("escrito %1").arg(i), true).action;
        if (last == AgentProgressGovernor::Stop) break;
    }
    QCOMPARE(last, AgentProgressGovernor::Stop);

    // Con el techo por defecto, un puñado de archivos legítimos no se corta.
    AgentProgressGovernor ok;
    for (int i = 0; i < 6; ++i) {
        const QString args =
            QStringLiteral("{\"path\":\"mod%1.py\",\"content\":\"def f%1(): return %1\"}").arg(i);
        QVERIFY(ok.record("write_file", args, true, QStringLiteral("escrito %1").arg(i), true).action
                != AgentProgressGovernor::Stop);
    }
}

// T53 v2: un arreglo que tocó 25 archivos del proyecto se cortó como "bucle de renombres".
void AgentProgressTests::editingManyExistingFilesIsNotARenameLoop()
{
    AgentProgressGovernor g;
    for (int i = 0; i < 60; ++i) {
        const QString args = QStringLiteral("{\"path\":\"mod%1.py\",\"content\":\"v = %1\"}").arg(i);
        const auto d = g.record("write_file", args, true, QStringLiteral("escrito %1").arg(i),
                                true, false, false);
        QVERIFY2(d.action == AgentProgressGovernor::Continue && d.progress, qPrintable(d.reason));
    }
}

void AgentProgressTests::repeatedEditsToSameFileCanMakeProgress()
{
    AgentProgressGovernor g;
    QVERIFY(g.record("edit_file", R"({"path":"app.cpp"})", true, "diff one", true).progress);
    QVERIFY(g.record("edit_file", R"({"path":"app.cpp"})", true, "diff two", true).progress);
}

void AgentProgressTests::repeatedIdenticalWriteToSameFileIsNotProgress()
{
    AgentProgressGovernor g;
    const QString args = R"({"path":"solution.py","content":"def f(): return 1"})";
    QVERIFY(g.record("write_file", args, true, "escrito", true).progress);
    const auto repeated = g.record("write_file", args, true, "escrito", true);
    QVERIFY(!repeated.progress);
    QVERIFY(repeated.stagnant > 0);
}

// T53 v2: cinco archivos reescritos iguales en una sola respuesta gastaron todo el margen
// y el turno se cortó. Es un paso sin avance, no cinco.
void AgentProgressTests::unchangedWritesInOneResponseCountOnce()
{
    AgentProgressGovernor g({8, 16, 3, 4});
    const auto writeAll = [&] {
        AgentProgressGovernor::Decision last;
        g.beginBatch();
        for (const char *f : {"a", "b", "c", "d", "e"})
            last = g.record("write_file", QStringLiteral(R"({"path":"%1.py","content":"x"})")
                                              .arg(QLatin1String(f)),
                            true, "[sin cambios]", true, false, false, true);
        return last;
    };
    const auto first = writeAll();
    QVERIFY(!first.progress);                 // tampoco la primera vez: no cambió nada
    QCOMPARE(first.stagnant, 1);
    QCOMPARE(first.action, AgentProgressGovernor::Continue);
    QCOMPARE(writeAll().stagnant, 2);
    QCOMPARE(writeAll().stagnant, 0);         // replanteo: repetirlo sí es un bucle
}

void AgentProgressTests::rescueGivesOneMoreRoundNotAnotherReplan()
{
    AgentProgressGovernor g({8, 16, 3, 4});
    const auto read = [&] {
        g.beginBatch();
        return g.record("read_file", R"({"path":"a.py"})", true, "igual", false).action;
    };
    int turns = 1;
    while (read() != AgentProgressGovernor::Stop) QVERIFY(++turns < 30);
    g.grantRescue();
    for (int i = 0; i < 3; ++i) QCOMPARE(read(), AgentProgressGovernor::Continue);
    QCOMPARE(read(), AgentProgressGovernor::Stop);
}

// El bucle clasico: list_dir ".." rechazado una y otra vez. Cada repeticion
// identica cuesta doble para llegar al replanteo sin gastar diez turnos.
void AgentProgressTests::repeatedIdenticalFailureCostsDouble()
{
    AgentProgressGovernor g({8, 16, 99, 99});
    const char *args = R"({"path":".."})";
    const QString refusal = QStringLiteral("[ruta fuera del proyecto: ...]");
    const auto first = g.record("list_dir", args, false, refusal, false);
    QVERIFY(!first.repeatedFailure);
    QCOMPARE(first.credits, 7);
    const auto second = g.record("list_dir", args, false, refusal, false);
    QVERIFY(second.repeatedFailure);
    QCOMPARE(second.credits, 5);
    QCOMPARE(g.record("list_dir", args, false, refusal, false).credits, 3);
    QCOMPARE(g.record("list_dir", args, false, refusal, false).credits, 1);
    QCOMPARE(g.record("list_dir", args, false, refusal, false).action,
             AgentProgressGovernor::Replan);
}

// Releer varios archivos juntos antes de editar es UN paso, no uno por archivo;
// hacerlo respuesta tras respuesta sí es un bucle.
void AgentProgressTests::rereadsInOneResponseCountOnce()
{
    AgentProgressGovernor g({8, 16, 3, 4});
    const QList<QByteArray> files{"a", "b", "c", "d", "e"};
    auto readAll = [&](AgentProgressGovernor::Action &worst) {
        int stagnant = 0;
        worst = AgentProgressGovernor::Continue;
        g.beginBatch();
        for (const QByteArray &f : files) {
            const auto d = g.record("read_file", "{\"path\":\"" + f + ".py\"}",
                                    true, "contenido " + f, false);
            worst = qMax(worst, d.action);
            stagnant = d.stagnant;
        }
        return stagnant;
    };
    AgentProgressGovernor::Action worst;
    QCOMPARE(readAll(worst), 0);                       // primera lectura: evidencia
    QCOMPARE(readAll(worst), 1);
    QCOMPARE(worst, AgentProgressGovernor::Continue);  // antes ya replanteaba acá
    readAll(worst);
    QCOMPARE(worst, AgentProgressGovernor::Continue);
    readAll(worst);
    QCOMPARE(worst, AgentProgressGovernor::Replan);
    for (int i = 0; i < 3; ++i) {
        readAll(worst);
        QCOMPARE(worst, AgentProgressGovernor::Continue);
    }
    readAll(worst);
    QCOMPARE(worst, AgentProgressGovernor::Stop);

    // Los fallos y las escrituras repetidas siguen contando uno por uno.
    AgentProgressGovernor w({8, 16, 3, 4});
    w.beginBatch();
    w.record("list_dir", R"({"path":".."})", false, "[fuera del proyecto]", false);
    QCOMPARE(w.record("list_dir", R"({"path":".."})", false, "[fuera del proyecto]", false).stagnant, 2);
}

void AgentProgressTests::rereadAfterContextLossIsNeutral()
{
    AgentProgressGovernor g({8, 16, 3, 4});
    auto read = [&](bool lost) {
        g.beginBatch();
        return g.record("read_file", R"({"path":"a.py"})", true, "contenido", false, lost);
    };
    const int credits = read(false).credits;
    for (int i = 0; i < 2; ++i) {
        const auto d = read(true);
        QCOMPARE(d.stagnant, 0);
        QCOMPARE(d.credits, credits);
        QVERIFY(!d.progress);
    }
    QCOMPARE(read(true).stagnant, 1);   // tope: compactar y releer no es infinito
    g.record("edit_file", R"({"path":"b.py","old_string":"x","new_string":"y"})",
             true, "[editado]", true);
    QCOMPARE(read(true).stagnant, 0);   // hubo un cambio real: se renueva
    QCOMPARE(read(false).stagnant, 1);  // si sigue a la vista, cuenta como siempre
}

// T53 v2: el proyecto no entraba en el contexto; el modelo releía lo que el resumen borraba
// y se lo cortaba con el aviso genérico. Ahora recibe uno propio, y el bucle igual termina.
void AgentProgressTests::contextThrashGetsItsOwnWarningThenStops()
{
    using G = AgentProgressGovernor;
    G g({8, 16, 3, 4});
    auto read = [&](bool lost) {
        g.beginBatch();
        return g.record("read_file", R"({"path":"a.py"})", true, "contenido", false, lost);
    };
    auto until = [&](bool lost, G::Action action) {
        for (int i = 1; i <= 40; ++i) {
            const auto d = read(lost);
            if (d.action == action) return qMakePair(i, d.contextThrash);
            if (d.action != G::Continue) return qMakePair(-i, d.contextThrash);
        }
        return qMakePair(0, false);
    };
    read(false);
    // Bucle común primero: aviso genérico.
    QCOMPARE(until(false, G::Replan), qMakePair(3, false));
    // Después relee por falta de lugar: un aviso propio (2 neutras + 4) y, si sigue, corte.
    QCOMPARE(until(true, G::Replan), qMakePair(6, true));
    QCOMPARE(until(true, G::Stop).first, 4);

    // Si el primer aviso ya fue el propio, no hay otro gratis.
    g.reset();
    read(false);
    QCOMPARE(until(true, G::Replan), qMakePair(5, true));
    QCOMPARE(until(true, G::Stop).first, 4);
}

void AgentProgressTests::differentEditsWithSameNoticeAreProgress()
{
    AgentProgressGovernor g({8, 16, 3, 4});
    auto edit = [&](const char *from, const char *to, const char *sha) {
        return g.record("edit_file",
                        QStringLiteral(R"({"path":"a.py","old_string":"%1","new_string":"%2","expected_sha256":"%3"})")
                            .arg(from, to, sha),
                        true, "[editado 1 reemplazo(s) en a.py]", true);
    };
    QVERIFY(edit("a", "b", "1").progress);
    QVERIFY(edit("c", "d", "2").progress);
    QVERIFY(edit("e", "f", "3").progress);
    // Ir y volver con el mismo cambio sigue siendo un bucle.
    QCOMPARE(edit("a", "b", "4").stagnant, 1);
    QCOMPARE(edit("c", "d", "5").stagnant, 2);
    QCOMPARE(edit("e", "f", "6").action, AgentProgressGovernor::Replan);
}

static QString shellArgs(const QString &command)
{
    return QString::fromUtf8(QJsonDocument(QJsonObject{{"command", command}})
                                 .toJson(QJsonDocument::Compact));
}

// Dos bucles reales de T52 (29/12/2026): cada comando y cada salida eran distintos.
void AgentProgressTests::commandVariantsReplanThenStop()
{
    using G = AgentProgressGovernor;
    auto stopsAt = [](auto step) {
        G g;
        bool replanned = false;
        for (int i = 1; i <= 349; ++i) {
            g.beginBatch();
            const G::Action a = step(g, i).action;
            if (a == G::Replan) replanned = true;
            if (a == G::Stop) return replanned ? i : -i;
        }
        return 0;
    };
    const int separator = stopsAt([](G &g, int i) {
        const QString mark(20 + i, QLatin1Char('>'));
        return g.record("run_shell",
                        shellArgs(QStringLiteral("cd corpus && sed -n '42,53p' depo/repositorio.py | sed -e 's/^/%1/'").arg(mark)),
                        true, QStringLiteral("exit=0\n%1    def guardar(self, pedido):\n").arg(mark), false);
    });
    QVERIFY2(separator > 0 && separator < 15, qPrintable(QString::number(separator)));
    const int range = stopsAt([](G &g, int i) {
        return g.record("run_shell",
                        shellArgs(QStringLiteral("python3 -c \"for i in range(%1, 151): print(i, lines[i])\"").arg(400 - i)),
                        true, QStringLiteral("exit=0\n%1 'linea'\n").arg(400 - i), false);
    });
    QVERIFY2(range > 0 && range < 20, qPrintable(QString::number(range)));
}

// T52 v2 (Basalt, etapa 4): editó de verdad después del aviso y el turno se cortó
// igual en la siguiente racha, sin segundo aviso.
void AgentProgressTests::realChangeAfterReplanEarnsAnotherWarning()
{
    using G = AgentProgressGovernor;
    const auto run = [](bool edits) {
        G g({8, 16, 3, 4});
        g.record("read_file", R"({"path":"a.py"})", true, "contenido", false);
        int replans = 0;
        for (int i = 1; i <= 100; ++i) {
            const auto a = g.record("read_file", R"({"path":"a.py"})", true, "contenido", false).action;
            if (a == G::Stop) return replans;
            if (a != G::Replan) continue;
            ++replans;
            if (edits)
                g.record("edit_file",
                         QStringLiteral(R"({"path":"a.py","old_string":"v%1","new_string":"w%1"})").arg(i),
                         true, "[editado 1 reemplazo(s) en a.py]", true);
        }
        return -1;   // nunca cortó
    };
    QCOMPARE(run(false), 1);   // sin cambios reales corta como siempre
    QCOMPARE(run(true), 3);    // con cambios avisa de nuevo, pero termina
}

void AgentProgressTests::legitimateCommandSeriesKeepsGoing()
{
    using G = AgentProgressGovernor;
    G files, edits, wait, pages;
    for (int i = 0; i < 30; ++i) {
        // Treinta archivos distintos.
        const QString name = QString(QChar('a' + i % 26)) + QChar('a' + i / 26);
        QCOMPARE(files.record("run_shell", shellArgs("cat src/" + name + ".py"), true,
                              "exit=0\nclass " + name, false).action, G::Continue);
        // Editar y volver a correr las mismas pruebas.
        QCOMPARE(edits.record("edit_file",
                              QStringLiteral(R"({"path":"a.py","old_string":"v%1","new_string":"w%1"})").arg(i),
                              true, "[editado 1 reemplazo(s) en a.py]", true).action, G::Continue);
        QCOMPARE(edits.record("run_shell", shellArgs("python3 -m unittest"), true,
                              QStringLiteral("exit=0\nRan 12 tests in 0.%1s").arg(i), false).action, G::Continue);
        // Esperar un proceso largo con el mismo comando.
        QCOMPARE(wait.record("run_shell", shellArgs("sleep 30; tail -1 build.log"), true,
                             QStringLiteral("exit=0\n[%1/900] Building").arg(i * 30), false).action, G::Continue);
    }
    // Leer un archivo largo de a páginas.
    for (int i = 0; i < 8; ++i)
        QVERIFY(pages.record("run_shell",
                             shellArgs(QStringLiteral("sed -n '%1,%2p' largo.cpp").arg(i * 200 + 1).arg(i * 200 + 200)),
                             true, QStringLiteral("exit=0\ntramo %1").arg(i), false).progress);
}

// T53 v2, Glimmer: tres mediciones de tiempo en ronda, 279 vueltas y más de 5 horas. Las
// milésimas cambiaban y cada salida contaba como evidencia nueva.
void AgentProgressTests::alternatingMeasurementsReplanThenStop()
{
    using G = AgentProgressGovernor;
    auto measure = [](G &g, int i, const QString &exit = QStringLiteral("exit=0")) {
        return g.record("run_shell", shellArgs(QString("python3 medir_%1.py").arg(QChar('a' + i % 3))),
                        true, exit + QStringLiteral("\nlote 0 0.%1 s\nlote 1 0.%2 s").arg(361 + i).arg(900 - i),
                        false);
    };
    G loop;
    int replans = 0, turns = 0;
    for (G::Action a = G::Continue; a != G::Stop; ++turns) {
        QVERIFY(turns < 40);
        a = measure(loop, turns).action;
        replans += a == G::Replan;
    }
    QCOMPARE(replans, 1);

    // Repetir una medición para confirmarla, o medir después de cada cambio, es trabajo.
    G confirm, tuning;
    for (int i = 0; i < 12; ++i) QVERIFY(measure(confirm, i).progress);
    for (int i = 0; i < 60; ++i) {
        if (i % 3 == 0)
            tuning.record("edit_file", QStringLiteral(R"({"path":"a.py","old_string":"v%1","new_string":"w%1"})").arg(i),
                          true, "[editado 1 reemplazo(s) en a.py]", true);
        QCOMPARE(measure(tuning, i).action, G::Continue);
    }
    // El código de salida no es una medición.
    QVERIFY(measure(confirm, 12, QStringLiteral("exit=1")).progress);

    // Esperar con pausa, mirando dos cosas por turno, sigue valiendo.
    G wait;
    for (int i = 0; i < 40; ++i)
        QVERIFY(wait.record("run_shell", shellArgs(i % 2 ? "sleep 30; tail -1 a.log" : "sleep 30; tail -1 b.log"),
                            true, QStringLiteral("exit=0\npaso %1 de 900").arg(i), false).progress);
}

QTEST_MAIN(AgentProgressTests)
#include "test_agent_progress.moc"
