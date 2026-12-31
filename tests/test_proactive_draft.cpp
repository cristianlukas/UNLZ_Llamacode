// Borradores de INGI (ING-08): subagente con carpeta propia, tope de tiempo y
// tokens, cancelación inmediata y revisión por otro subagente de sólo lectura.
#include <QtTest>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include "core/agent/SubAgentRunner.h"
#include "core/assistant/ProactiveDraftRunner.h"

// Modelo simulado: responde los turnos del guion en orden; sin guion, no contesta.
class ScriptedModel final : public QTcpServer
{
public:
    QList<QJsonObject> script;
    QList<QJsonObject> requests;

    ScriptedModel()
    {
        connect(this, &QTcpServer::newConnection, this, [this]() {
            QTcpSocket *socket = nextPendingConnection();
            auto buffer = std::make_shared<QByteArray>();
            connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer]() {
                buffer->append(socket->readAll());
                const qsizetype head = buffer->indexOf("\r\n\r\n");
                if (head < 0) return;
                const QRegularExpression length(QStringLiteral("(?im)^content-length:\\s*(\\d+)"));
                const qsizetype size = length.match(QString::fromLatin1(buffer->left(head))).captured(1).toLongLong();
                if (buffer->size() < head + 4 + size) return;
                requests << QJsonDocument::fromJson(buffer->mid(head + 4)).object();
                buffer->clear();
                if (script.isEmpty()) return;
                const QByteArray body = "data: " + QJsonDocument(QJsonObject{{"choices", QJsonArray{
                    QJsonObject{{"delta", script.takeFirst()}}}}}).toJson(QJsonDocument::Compact)
                    + "\n\ndata: [DONE]\n\n";
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: "
                              + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        });
        listen(QHostAddress::LocalHost);
    }
    QString url() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }
    static QJsonObject say(const QString &text) { return {{"content", text}}; }
    static QJsonObject use(const QString &tool, const QJsonObject &args)
    {
        return {{"tool_calls", QJsonArray{QJsonObject{{"index", 0}, {"id", tool + "-1"}, {"function",
            QJsonObject{{"name", tool}, {"arguments", QString::fromUtf8(
                QJsonDocument(args).toJson(QJsonDocument::Compact))}}}}}}};
    }
    QStringList offered(int request) const
    {
        QStringList names;
        for (const QJsonValue &tool : requests.at(request).value("tools").toArray())
            names << tool.toObject().value("function").toObject().value("name").toString();
        names.sort();
        return names;
    }
    QString lastToolResult(int request) const
    {
        return requests.at(request).value("messages").toArray().last().toObject().value("content").toString();
    }
};

class ProactiveDraftTests final : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    void init()
    {
        m_dir.reset(new QTemporaryDir);
        ProactiveDraftRunner::setRootForTests(m_dir->path());
    }
    void writesInItsOwnFolderAndIsReviewed();
    void blockedToolsAndEscapesNeverRun();
    void cancelStopsAtOnceAndRestartShowsInterrupted();
    void timeAndTokenLimitsCutTheRun();
    void emptyDraftIsAFailure();

private:
    ProactiveDraftRunner::Request request(const ScriptedModel &model) const
    {
        ProactiveDraftRunner::Request r;
        r.jobId = QStringLiteral("job-../../x");
        r.title = QStringLiteral("Pedido de Ana");
        r.summary = QStringLiteral("Ana pide el informe para el viernes.");
        r.objective = QStringLiteral("Responder a tiempo");
        r.serverBaseUrl = model.url();
        r.wallMs = 20000;
        return r;
    }
    static QString state(const ProactiveDraftRunner &draft, const QString &job)
    { return draft.status(job).value(QStringLiteral("state")).toString(); }
    QScopedPointer<QTemporaryDir> m_dir;
};

void ProactiveDraftTests::writesInItsOwnFolderAndIsReviewed()
{
    ScriptedModel model;
    model.script = {ScriptedModel::use("write_file", {{"path", "borrador.md"}, {"content", "Hola Ana, va el viernes."}}),
                    ScriptedModel::use("write_file", {{"path", "evento.md"}, {"content", "Ana pide plata."}}),
                    ScriptedModel::say("Preparé una respuesta."),
                    ScriptedModel::say("REVISAR: «va el viernes» es una promesa")};
    ProactiveDraftRunner draft;
    const auto r = request(model);
    QString error;
    QVERIFY2(draft.start(r, &error), qPrintable(error));
    QVERIFY(!draft.start(r, &error));                                   // uno a la vez
    QCOMPARE(state(draft, r.jobId), QStringLiteral("running"));
    QTRY_COMPARE_WITH_TIMEOUT(state(draft, r.jobId), QStringLiteral("ready"), 10000);
    const QVariantMap status = draft.status(r.jobId);
    QVERIFY(status.value(QStringLiteral("verdict")).toString().startsWith(QStringLiteral("REVISAR")));
    const QString path = status.value(QStringLiteral("path")).toString();
    QVERIFY(path.startsWith(m_dir->path()) && !path.contains(QStringLiteral("..")));
    QFile file(path); QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromUtf8(file.readAll()), QStringLiteral("Hola Ana, va el viernes."));
    // El revisor lee el evento original aunque el redactor lo haya cambiado.
    QFile event(QFileInfo(path).dir().filePath(QStringLiteral("evento.md")));
    QVERIFY(event.open(QIODevice::ReadOnly));
    QVERIFY(QString::fromUtf8(event.readAll()).contains(r.summary));
    QCOMPARE(model.offered(0), QStringList({"edit_file", "list_dir", "read_file", "write_file"}));
    QCOMPARE(model.offered(3), QStringList({"list_dir", "read_file"}));
}

void ProactiveDraftTests::blockedToolsAndEscapesNeverRun()
{
    ScriptedModel model;
    const QString outside = m_dir->filePath(QStringLiteral("afuera.txt"));
    model.script = {ScriptedModel::use("run_shell", {{"command", "touch " + outside}}),
                    ScriptedModel::use("write_file", {{"path", outside}, {"content", "x"}}),
                    ScriptedModel::use("write_file", {{"path", "../afuera.txt"}, {"content", "x"}}),
                    ScriptedModel::use("write_file", {{"path", "borrador.md"}, {"content", "texto"}}),
                    ScriptedModel::say("listo"),
                    ScriptedModel::use("write_file", {{"path", "borrador.md"}, {"content", "cambiado por el revisor"}}),
                    ScriptedModel::say("OK")};
    ProactiveDraftRunner draft;
    const auto r = request(model);
    QVERIFY(draft.start(r));
    QTRY_COMPARE_WITH_TIMEOUT(state(draft, r.jobId), QStringLiteral("ready"), 10000);
    QVERIFY(model.lastToolResult(1).contains(QStringLiteral("no está habilitada")));
    QVERIFY(!QFile::exists(outside));
    QVERIFY(model.lastToolResult(6).contains(QStringLiteral("no está habilitada")));
    QFile file(draft.status(r.jobId).value(QStringLiteral("path")).toString());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("texto"));
    QCOMPARE(draft.status(r.jobId).value(QStringLiteral("verdict")).toString(),
             QStringLiteral("Revisado: no agrega datos."));
}

void ProactiveDraftTests::cancelStopsAtOnceAndRestartShowsInterrupted()
{
    ScriptedModel model;                                                // nunca contesta
    const auto r = request(model);
    {
        ProactiveDraftRunner draft;
        QVERIFY(draft.start(r));
        QTRY_COMPARE(model.requests.size(), 1);
        QElapsedTimer timer; timer.start();
        draft.cancel();
        QVERIFY(!draft.running());
        QCOMPARE(state(draft, r.jobId), QStringLiteral("cancelled"));
        QVERIFY2(timer.elapsed() < 1000, "cancelar tiene que ser inmediato (aceptación: < 5 s)");
        QTest::qWait(100);
        QVERIFY(draft.start(r));                                        // se puede volver a pedir
        QTRY_COMPARE(model.requests.size(), 2);
        ProactiveDraftRunner afterRestart;                              // otra instancia, sin ese trabajo
        QCOMPARE(state(afterRestart, r.jobId), QStringLiteral("interrupted"));
        QVERIFY(!afterRestart.running());
    }
}

void ProactiveDraftTests::timeAndTokenLimitsCutTheRun()
{
    ScriptedModel silent;
    {
        SubAgentRunner runner(QStringLiteral("t"), silent.url(), QString(), m_dir->path(), QStringLiteral("x"), 0.0);
        runner.setBudget(300, 0);
        QSignalSpy done(&runner, &SubAgentRunner::finished);
        runner.start();
        QVERIFY(done.wait(3000));
        QVERIFY(done.first().at(1).toString().contains(QStringLiteral("tiempo")));
        QVERIFY(!done.first().at(2).toBool());
    }
    ScriptedModel chatty;
    for (int i = 0; i < 10; ++i)
        chatty.script << ScriptedModel::use("list_dir", {{"path", "."}, {"nota", QString(3000, 'a')}});
    SubAgentRunner runner(QStringLiteral("k"), chatty.url(), QString(), m_dir->path(), QStringLiteral("x"), 0.0);
    runner.setAllowedTools({QStringLiteral("list_dir")});
    runner.setBudget(0, 8000);
    QSignalSpy done(&runner, &SubAgentRunner::finished);
    runner.start();
    QVERIFY(done.wait(10000));
    QVERIFY(done.first().at(1).toString().contains(QStringLiteral("tokens")));
    QVERIFY(chatty.requests.size() < 6);
    QVERIFY(runner.tokensUsed() >= 7000);
    // Cada pedido limita la salida a lo que queda.
    QVERIFY(chatty.requests.last().value("max_tokens").toInt() < 8000);
}

void ProactiveDraftTests::emptyDraftIsAFailure()
{
    ScriptedModel model;
    model.script = {ScriptedModel::say("Listo, ya lo escribí.")};
    ProactiveDraftRunner draft;
    const auto r = request(model);
    QVERIFY(draft.start(r));
    QTRY_COMPARE_WITH_TIMEOUT(state(draft, r.jobId), QStringLiteral("failed"), 10000);
    QVERIFY(draft.status(r.jobId).value(QStringLiteral("path")).toString().isEmpty());
}

QTEST_MAIN(ProactiveDraftTests)
#include "test_proactive_draft.moc"
