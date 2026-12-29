#include <QSet>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include "core/google/GoogleWorkspaceApi.h"
#include "core/google/ProactiveDigest.h"

#include <QHostAddress>
#include <QStandardPaths>
#include <QTimer>
#include <QTimeZone>
#include <QElapsedTimer>
#include <QUrlQuery>
#include <QTcpServer>
#include <QTcpSocket>
#include <atomic>

using namespace GoogleWorkspaceSecurity;

class ApiEndpointStub : public QTcpServer
{
    Q_OBJECT
public:
    explicit ApiEndpointStub(QObject *parent = nullptr) : QTcpServer(parent)
    {
        connect(this, &QTcpServer::newConnection, this, [this]() {
            while (hasPendingConnections()) {
                QTcpSocket *socket = nextPendingConnection();
                connect(socket, &QTcpSocket::readyRead, this, [this, socket]() {
                    if (socket->property("responded").toBool()) return;
                    QByteArray request = socket->property("requestData").toByteArray();
                    request += socket->readAll();
                    socket->setProperty("requestData", request);
                    const qsizetype headerEnd = request.indexOf(QByteArrayLiteral("\r\n\r\n"));
                    if (headerEnd < 0) return;
                    int contentLength = 0;
                    const QList<QByteArray> headers = request.left(headerEnd).split('\n');
                    for (QByteArray header : headers) {
                        header = header.trimmed();
                        if (header.toLower().startsWith(QByteArrayLiteral("content-length:"))) {
                            contentLength = header.mid(header.indexOf(':') + 1).trimmed().toInt();
                            break;
                        }
                    }
                    const qsizetype fullLength = headerEnd + 4 + contentLength;
                    if (request.size() < fullLength) return;
                    socket->setProperty("responded", true);
                    m_lastRequest = request.left(fullLength);
                    const int responseIndex = m_responseIndex++;
                    const int lastResponseIndex = static_cast<int>(m_responses.size()) - 1;
                    const QPair<int, QByteArray> selected = m_responses.isEmpty()
                        ? qMakePair(m_status, m_response)
                        : m_responses.at(qMin(responseIndex, lastResponseIndex));
                    const int status = selected.first;
                    const QByteArray responseBody = selected.second;
                    const QByteArray reason = status == 200 ? QByteArrayLiteral("OK")
                        : status == 503 ? QByteArrayLiteral("Service Unavailable")
                        : status == 429 ? QByteArrayLiteral("Too Many Requests")
                                        : QByteArrayLiteral("Unauthorized");
                    const QByteArray response = QByteArrayLiteral("HTTP/1.1 ")
                        + QByteArray::number(status) + ' ' + reason
                        + QByteArrayLiteral("\r\nContent-Type: application/json")
                        + (m_retryAfter.isEmpty() ? QByteArray{}
                           : QByteArrayLiteral("\r\nRetry-After: ") + m_retryAfter)
                        + QByteArrayLiteral("\r\nConnection: close\r\nContent-Length: ")
                        + QByteArray::number(responseBody.size()) + QByteArrayLiteral("\r\n\r\n") + responseBody;
                    ++m_requestCount;
                    const auto respond = [this, socket, response]() {
                        if (!socket || socket->state() == QAbstractSocket::UnconnectedState) return;
                        socket->write(response);
                        socket->disconnectFromHost();
                        emit requestReceived();
                    };
                    if (m_responseDelayMs > 0)
                        QTimer::singleShot(m_responseDelayMs, socket, respond);
                    else
                        respond();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }

    void setResponse(int status, const QByteArray &body)
    { m_status = status; m_response = body; m_responses.clear(); m_responseIndex = 0; m_requestCount = 0; }
    void setRetryAfter(const QByteArray &value) { m_retryAfter = value; }
    void setResponseSequence(const QList<QPair<int, QByteArray>> &responses)
    { m_responses = responses; m_responseIndex = 0; m_requestCount = 0; }
    void setResponseDelay(int milliseconds) { m_responseDelayMs = milliseconds; }
    QByteArray lastRequest() const { return m_lastRequest; }
    int requestCount() const { return m_requestCount; }

signals:
    void requestReceived();

private:
    int m_status = 200;
    int m_responseDelayMs = 0;
    QByteArray m_response = QByteArrayLiteral("{}");
    QByteArray m_retryAfter;
    QList<QPair<int, QByteArray>> m_responses;
    int m_responseIndex = 0;
    int m_requestCount = 0;
    QByteArray m_lastRequest;
};

class GoogleWorkspaceApiTests : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void scopesAreCheckedBeforeNetworkRequest();
    void gmailSearchUsesSafeRequestAndPagination();
    void gmailHistoryUsesValidatedIncrementalCursor();
    void gmailMetadataReadDoesNotFetchMessageBody();
    void gmailDraftIsValidatedEncodedAndCreatedOnce();
    void gmailDraftDoesNotRetryAmbiguousFailures();
    void googleTaskCreateValidatesPayloadAndDoesNotRetry();
    void googleTaskPatchesUseNoRetryAndCanReopen();
    void calendarEventCreateValidatesTimeZoneAndDoesNotInviteOrRetry();
    void calendarAndTasksBuildReadOnlyRequests();
    void freeBusyUsesLeastPrivilegeAndPostsBoundedRequest();
    void apiRequestCanBeCancelled();
    void retriesTransientReadFailuresOnceAndCanCancelBackoff();
    void rejectsUnsafeIdsAndUnzonedTimes();
    void mapsAuthorizationErrorsWithoutReturningBody();
    void proactiveDigestBuildsAgendaTasksMailAndSuggestions();
    void proactiveDigestEmptyDayAndNoSuggestionsWithoutIds();
    void proactiveDigestSkipsRecentlyRejectedSuggestions();
    void proactiveDigestDismissedStoreExpires();
    void proactiveDigestCollectsThroughApi();
    void rfc3339AlwaysCarriesAZone();
    void proactiveDigestCollectSurvivesPartialFailures();

private:
    static QUrl baseFor(const ApiEndpointStub &server);
};

void GoogleWorkspaceApiTests::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
}

QUrl GoogleWorkspaceApiTests::baseFor(const ApiEndpointStub &server)
{
    return QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()));
}

void GoogleWorkspaceApiTests::scopesAreCheckedBeforeNetworkRequest()
{
    ApiEndpointStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(baseFor(server)));

    const ApiResult result = api.searchGmail(QStringLiteral("access-token"),
        scopesFor(Capability::TasksRead), QStringLiteral("is:unread"));
    QVERIFY(!result.ok);
    QVERIFY(result.error.contains(QStringLiteral("permiso")));
    QVERIFY(server.lastRequest().isEmpty());
}

void GoogleWorkspaceApiTests::gmailSearchUsesSafeRequestAndPagination()
{
    ApiEndpointStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setResponse(200, QByteArrayLiteral("{\"messages\":[{\"id\":\"m-1\"}],\"nextPageToken\":\"p/2==\"}"));
    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(baseFor(server)));

    const ApiResult result = api.searchGmail(QStringLiteral("access-token"),
        scopesFor(Capability::GmailRead), QStringLiteral("from:ada@example.com newer_than:7d"),
        QStringLiteral("p/1=="), 10);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.data.value(QStringLiteral("messages")).toArray().size(), 1);
    QVERIFY(result.data.value(QStringLiteral("nextPageToken")).toString().contains(QLatin1Char('/')));
    const QByteArray request = server.lastRequest();
    const QByteArray normalizedRequest = request.toLower();
    QVERIFY(request.startsWith(QByteArrayLiteral("GET /gmail/v1/users/me/messages?")));
    QVERIFY(normalizedRequest.contains(QByteArrayLiteral("authorization: bearer access-token")));
    const QByteArray requestLine = request.left(request.indexOf(QByteArrayLiteral("\r\n")));
    const QList<QByteArray> requestParts = requestLine.split(' ');
    QVERIFY(requestParts.size() >= 2);
    const QUrl requestUrl(QStringLiteral("http://localhost")
                          + QString::fromLatin1(requestParts.at(1)));
    const QUrlQuery query(requestUrl);
    QCOMPARE(query.queryItemValue(QStringLiteral("q")),
             QStringLiteral("from:ada@example.com newer_than:7d"));
    QCOMPARE(query.queryItemValue(QStringLiteral("pageToken")), QStringLiteral("p/1=="));
}

void GoogleWorkspaceApiTests::gmailMetadataReadDoesNotFetchMessageBody()
{
    ApiEndpointStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setResponse(200, QByteArrayLiteral(
        "{\"id\":\"m-1\",\"snippet\":\"Only the snippet is exposed.\","
        "\"payload\":{\"headers\":[{\"name\":\"Subject\",\"value\":\"Hello\"}]}}"));
    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(baseFor(server)));

    const ApiResult result = api.readGmailMessageMetadata(
        QStringLiteral("access-token"), scopesFor(Capability::GmailRead), QStringLiteral("m-1"));
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.data.value(QStringLiteral("snippet")).toString(),
             QStringLiteral("Only the snippet is exposed."));
    const QByteArray request = server.lastRequest();
    QVERIFY(request.startsWith(QByteArrayLiteral("GET /gmail/v1/users/me/messages/m-1?")));
    const QByteArray firstLine = request.left(request.indexOf(QByteArrayLiteral("\r\n")));
    const QList<QByteArray> requestParts = firstLine.split(' ');
    QVERIFY(requestParts.size() >= 2);
    const QUrl requestUrl(QStringLiteral("http://localhost")
                          + QString::fromLatin1(requestParts.at(1)));
    const QUrlQuery query(requestUrl);
    QCOMPARE(query.queryItemValue(QStringLiteral("format")), QStringLiteral("metadata"));
    const QStringList headerNames = query.allQueryItemValues(QStringLiteral("metadataHeaders"));
    QCOMPARE(headerNames, QStringList({QStringLiteral("From"), QStringLiteral("Subject"),
                                       QStringLiteral("Date")}));
}

void GoogleWorkspaceApiTests::gmailHistoryUsesValidatedIncrementalCursor()
{
    ApiEndpointStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setResponse(200, QByteArrayLiteral("{\"historyId\":\"12345678901234567890\",\"history\":[]}"));
    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(baseFor(server)));

    const ApiResult result = api.listGmailHistory(QStringLiteral("access-token"),
        scopesFor(Capability::GmailRead), QStringLiteral("12345678901234567800"),
        QStringLiteral("page/2=="), 100);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.data.value(QStringLiteral("historyId")).toString(),
             QStringLiteral("12345678901234567890"));
    const QByteArray request = server.lastRequest();
    QVERIFY(request.startsWith(QByteArrayLiteral("GET /gmail/v1/users/me/history?")));
    const QList<QByteArray> parts = request.left(request.indexOf(QByteArrayLiteral("\r\n")))
                                        .split(' ');
    QVERIFY(parts.size() >= 2);
    const QUrl requestUrl(QStringLiteral("http://localhost") + QString::fromLatin1(parts.at(1)));
    const QUrlQuery query(requestUrl);
    QCOMPARE(query.queryItemValue(QStringLiteral("startHistoryId")),
             QStringLiteral("12345678901234567800"));
    QCOMPARE(query.queryItemValue(QStringLiteral("pageToken")), QStringLiteral("page/2=="));
    QCOMPARE(query.allQueryItemValues(QStringLiteral("historyTypes")),
             QStringList({QStringLiteral("messageAdded"), QStringLiteral("labelAdded")}));

    ApiEndpointStub invalidServer;
    QVERIFY(invalidServer.listen(QHostAddress::LocalHost, 0));
    GoogleWorkspaceApi invalidApi;
    QVERIFY(invalidApi.setApiBaseForTests(baseFor(invalidServer)));
    const ApiResult invalid = invalidApi.listGmailHistory(QStringLiteral("access-token"),
        scopesFor(Capability::GmailRead), QStringLiteral("12x"));
    QVERIFY(!invalid.ok);
    QVERIFY(invalidServer.lastRequest().isEmpty());
}

void GoogleWorkspaceApiTests::gmailDraftIsValidatedEncodedAndCreatedOnce()
{
    ApiEndpointStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setResponse(200, QByteArrayLiteral("{\"id\":\"draft-1\",\"message\":{\"id\":\"message-1\"}}"));
    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(baseFor(server)));

    const QString subject = QStringLiteral("Plan de Ingi: café");
    const QString body = QStringLiteral("Hola,\n\nTe comparto el borrador.\nSaludos.");
    const ApiResult result = api.createGmailDraft(
        QStringLiteral("compose-token"), scopesFor(Capability::GmailDraft),
        {QStringLiteral("ana@example.com")}, {QStringLiteral("leo@example.org")}, subject, body);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.data.value(QStringLiteral("id")).toString(), QStringLiteral("draft-1"));
    QCOMPARE(server.requestCount(), 1);
    const QByteArray request = server.lastRequest();
    QVERIFY(request.startsWith(QByteArrayLiteral("POST /gmail/v1/users/me/drafts ")));
    QVERIFY(request.toLower().contains(QByteArrayLiteral("authorization: bearer compose-token")));
    const qsizetype bodyStart = request.indexOf(QByteArrayLiteral("\r\n\r\n")) + 4;
    const QJsonObject requestBody = QJsonDocument::fromJson(request.mid(bodyStart)).object();
    const QString raw = requestBody.value(QStringLiteral("message")).toObject()
                            .value(QStringLiteral("raw")).toString();
    QVERIFY(!raw.isEmpty());
    const QByteArray mime = QByteArray::fromBase64(raw.toLatin1(), QByteArray::Base64UrlEncoding);
    QVERIFY(mime.contains(QByteArrayLiteral("To: ana@example.com\r\n")));
    QVERIFY(mime.contains(QByteArrayLiteral("Cc: leo@example.org\r\n")));
    QVERIFY(mime.contains(QByteArrayLiteral("Subject: =?UTF-8?B?")));
    QVERIFY(mime.contains(QByteArrayLiteral("Content-Type: text/plain; charset=UTF-8\r\n")));
    const qsizetype mimeBodyStart = mime.indexOf(QByteArrayLiteral("\r\n\r\n")) + 4;
    QByteArray encodedBody = mime.mid(mimeBodyStart);
    encodedBody.replace(QByteArrayLiteral("\r\n"), QByteArray());
    QCOMPARE(QByteArray::fromBase64(encodedBody), body.toUtf8());

    ApiEndpointStub deniedServer;
    QVERIFY(deniedServer.listen(QHostAddress::LocalHost, 0));
    GoogleWorkspaceApi deniedApi;
    QVERIFY(deniedApi.setApiBaseForTests(baseFor(deniedServer)));
    const ApiResult denied = deniedApi.createGmailDraft(
        QStringLiteral("token"), scopesFor(Capability::GmailRead),
        {QStringLiteral("ana@example.com")}, {}, QStringLiteral("Hola"), QStringLiteral("Texto"));
    QVERIFY(!denied.ok);
    QCOMPARE(deniedServer.requestCount(), 0);

    const ApiResult headerInjection = api.createGmailDraft(
        QStringLiteral("token"), scopesFor(Capability::GmailDraft),
        {QStringLiteral("ana@example.com\r\nBcc: attacker@example.net")}, {},
        QStringLiteral("Hola"), QStringLiteral("Texto"));
    QVERIFY(!headerInjection.ok);
    const ApiResult subjectInjection = api.createGmailDraft(
        QStringLiteral("token"), scopesFor(Capability::GmailDraft),
        {QStringLiteral("ana@example.com")}, {}, QStringLiteral("Hola\r\nBcc: attacker@example.net"),
        QStringLiteral("Texto"));
    QVERIFY(!subjectInjection.ok);
    QCOMPARE(server.requestCount(), 1);
}

void GoogleWorkspaceApiTests::gmailDraftDoesNotRetryAmbiguousFailures()
{
    ApiEndpointStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setResponseSequence({{503, QByteArrayLiteral("{\"error\":\"temporary\"}")},
                                {200, QByteArrayLiteral("{\"id\":\"draft-2\"}")}});
    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(baseFor(server)));
    const ApiResult result = api.createGmailDraft(
        QStringLiteral("token"), scopesFor(Capability::GmailDraft),
        {QStringLiteral("ana@example.com")}, {}, QStringLiteral("Reunión"), QStringLiteral("Confirmo."));
    QVERIFY(!result.ok);
    QCOMPARE(result.httpStatus, 503);
    QVERIFY(result.error.contains(QStringLiteral("Borradores")));
    QCOMPARE(server.requestCount(), 1);

    ApiEndpointStub cancelledServer;
    QVERIFY(cancelledServer.listen(QHostAddress::LocalHost, 0));
    cancelledServer.setResponse(200, QByteArrayLiteral("{\"id\":\"draft-3\"}"));
    cancelledServer.setResponseDelay(500);
    GoogleWorkspaceApi cancelledApi;
    QVERIFY(cancelledApi.setApiBaseForTests(baseFor(cancelledServer)));
    std::atomic_bool cancelled{false};
    cancelledApi.setCancellationFlag(&cancelled);
    QTimer::singleShot(80, [&cancelled]() {
        cancelled.store(true, std::memory_order_relaxed);
    });
    const ApiResult cancelledResult = cancelledApi.createGmailDraft(
        QStringLiteral("token"), scopesFor(Capability::GmailDraft),
        {QStringLiteral("ana@example.com")}, {}, QStringLiteral("Reunión"), QStringLiteral("Confirmo."));
    QVERIFY(!cancelledResult.ok);
    QVERIFY(cancelledResult.error.contains(QStringLiteral("Borradores")));
    QCOMPARE(cancelledServer.requestCount(), 1);
}

void GoogleWorkspaceApiTests::googleTaskCreateValidatesPayloadAndDoesNotRetry()
{
    ApiEndpointStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setResponse(200, QByteArrayLiteral("{\"id\":\"task-1\",\"title\":\"Enviar informe\"}"));
    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(baseFor(server)));
    const ApiResult created = api.createTask(
        QStringLiteral("tasks-token"), scopesFor(Capability::TasksWrite),
        QStringLiteral("list-1"), QStringLiteral("  Enviar informe  "),
        QStringLiteral("Revisar versión final"), QStringLiteral("2026-11-20"));
    QVERIFY2(created.ok, qPrintable(created.error));
    QCOMPARE(created.data.value(QStringLiteral("id")).toString(), QStringLiteral("task-1"));
    QCOMPARE(server.requestCount(), 1);
    const QByteArray request = server.lastRequest();
    QVERIFY(request.startsWith(QByteArrayLiteral("POST /tasks/v1/lists/list-1/tasks ")));
    QVERIFY(request.toLower().contains(QByteArrayLiteral("authorization: bearer tasks-token")));
    const qsizetype bodyStart = request.indexOf(QByteArrayLiteral("\r\n\r\n")) + 4;
    const QJsonObject payload = QJsonDocument::fromJson(request.mid(bodyStart)).object();
    QCOMPARE(payload.value(QStringLiteral("title")).toString(), QStringLiteral("Enviar informe"));
    QCOMPARE(payload.value(QStringLiteral("notes")).toString(), QStringLiteral("Revisar versión final"));
    QCOMPARE(payload.value(QStringLiteral("due")).toString(), QStringLiteral("2026-11-20T00:00:00.000Z"));

    const ApiResult deniedScope = api.createTask(
        QStringLiteral("token"), scopesFor(Capability::TasksRead), QStringLiteral("list-1"),
        QStringLiteral("Tarea"), {}, {});
    QVERIFY(!deniedScope.ok);
    const ApiResult invalidId = api.createTask(
        QStringLiteral("token"), scopesFor(Capability::TasksWrite), QStringLiteral("../list"),
        QStringLiteral("Tarea"), {}, {});
    QVERIFY(!invalidId.ok);
    const ApiResult invalidDate = api.createTask(
        QStringLiteral("token"), scopesFor(Capability::TasksWrite), QStringLiteral("list-1"),
        QStringLiteral("Tarea"), {}, QStringLiteral("2026-02-30"));
    QVERIFY(!invalidDate.ok);
    QCOMPARE(server.requestCount(), 1);

    ApiEndpointStub ambiguousServer;
    QVERIFY(ambiguousServer.listen(QHostAddress::LocalHost, 0));
    ambiguousServer.setResponseSequence({{503, QByteArrayLiteral("{\"error\":\"temporary\"}")},
                                         {200, QByteArrayLiteral("{\"id\":\"task-2\"}")}});
    GoogleWorkspaceApi ambiguousApi;
    QVERIFY(ambiguousApi.setApiBaseForTests(baseFor(ambiguousServer)));
    const ApiResult uncertain = ambiguousApi.createTask(
        QStringLiteral("token"), scopesFor(Capability::TasksWrite), QStringLiteral("list-1"),
        QStringLiteral("Tarea"), {}, {});
    QVERIFY(!uncertain.ok);
    QVERIFY(uncertain.error.contains(QStringLiteral("Revisá la lista de tareas")));
    QCOMPARE(ambiguousServer.requestCount(), 1);
}

void GoogleWorkspaceApiTests::calendarEventCreateValidatesTimeZoneAndDoesNotInviteOrRetry()
{
    ApiEndpointStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setResponse(200, QByteArrayLiteral("{\"id\":\"event-1\",\"summary\":\"Plan\"}"));
    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(baseFor(server)));
    const ApiResult created = api.createCalendarEvent(
        QStringLiteral("calendar-token"), scopesFor(Capability::CalendarEventWrite),
        QStringLiteral("primary"), QStringLiteral(" Plan "), QStringLiteral("Revisar roadmap"),
        QStringLiteral("2026-11-20T10:00:00-03:00"),
        QStringLiteral("2026-11-20T10:30:00-03:00"),
        QStringLiteral("America/Argentina/Buenos_Aires"));
    QVERIFY2(created.ok, qPrintable(created.error));
    QCOMPARE(server.requestCount(), 1);
    const QByteArray request = server.lastRequest();
    QVERIFY(request.startsWith(
        QByteArrayLiteral("POST /calendar/v3/calendars/primary/events ")));
    const qsizetype bodyStart = request.indexOf(QByteArrayLiteral("\r\n\r\n")) + 4;
    const QJsonObject payload = QJsonDocument::fromJson(request.mid(bodyStart)).object();
    QCOMPARE(payload.value(QStringLiteral("summary")).toString(), QStringLiteral("Plan"));
    QCOMPARE(payload.value(QStringLiteral("start")).toObject()
                 .value(QStringLiteral("timeZone")).toString(),
             QStringLiteral("America/Argentina/Buenos_Aires"));
    QCOMPARE(payload.value(QStringLiteral("end")).toObject()
                 .value(QStringLiteral("dateTime")).toString(),
             QStringLiteral("2026-11-20T10:30:00-03:00"));
    QVERIFY(!payload.contains(QStringLiteral("attendees")));

    const ApiResult invalidRange = api.createCalendarEvent(
        QStringLiteral("token"), scopesFor(Capability::CalendarEventWrite),
        QStringLiteral("primary"), QStringLiteral("Plan"), {},
        QStringLiteral("2026-11-20T11:00:00-03:00"),
        QStringLiteral("2026-11-20T10:00:00-03:00"),
        QStringLiteral("America/Argentina/Buenos_Aires"));
    QVERIFY(!invalidRange.ok);
    const ApiResult invalidZone = api.createCalendarEvent(
        QStringLiteral("token"), scopesFor(Capability::CalendarEventWrite),
        QStringLiteral("primary"), QStringLiteral("Plan"), {},
        QStringLiteral("2026-11-20T10:00:00-03:00"),
        QStringLiteral("2026-11-20T11:00:00-03:00"), QStringLiteral("Not/AZone"));
    QVERIFY(!invalidZone.ok);
    const ApiResult conflictingZone = api.createCalendarEvent(
        QStringLiteral("token"), scopesFor(Capability::CalendarEventWrite),
        QStringLiteral("primary"), QStringLiteral("Plan"), {},
        QStringLiteral("2026-11-20T10:00:00-03:00"),
        QStringLiteral("2026-11-20T11:00:00-03:00"), QStringLiteral("Europe/London"));
    QVERIFY(!conflictingZone.ok);
    QCOMPARE(server.requestCount(), 1);

    ApiEndpointStub ambiguousServer;
    QVERIFY(ambiguousServer.listen(QHostAddress::LocalHost, 0));
    ambiguousServer.setResponseSequence({{503, QByteArrayLiteral("{\"error\":\"temporary\"}")},
                                         {200, QByteArrayLiteral("{\"id\":\"event-2\"}")}});
    GoogleWorkspaceApi ambiguousApi;
    QVERIFY(ambiguousApi.setApiBaseForTests(baseFor(ambiguousServer)));
    const ApiResult uncertain = ambiguousApi.createCalendarEvent(
        QStringLiteral("token"), scopesFor(Capability::CalendarEventWrite),
        QStringLiteral("primary"), QStringLiteral("Plan"), {},
        QStringLiteral("2026-11-20T10:00:00-03:00"),
        QStringLiteral("2026-11-20T11:00:00-03:00"),
        QStringLiteral("America/Argentina/Buenos_Aires"));
    QVERIFY(!uncertain.ok);
    QVERIFY(uncertain.error.contains(QStringLiteral("Revisá el calendario")));
    QCOMPARE(ambiguousServer.requestCount(), 1);
}

void GoogleWorkspaceApiTests::googleTaskPatchesUseNoRetryAndCanReopen()
{
    ApiEndpointStub updateServer;
    QVERIFY(updateServer.listen(QHostAddress::LocalHost, 0));
    updateServer.setResponse(200, QByteArrayLiteral("{\"id\":\"task-1\",\"title\":\"Informe final\"}"));
    GoogleWorkspaceApi updateApi;
    QVERIFY(updateApi.setApiBaseForTests(baseFor(updateServer)));
    const QJsonObject fields{
        {QStringLiteral("title"), QStringLiteral("Informe final")},
        {QStringLiteral("notes"), QString()},
        {QStringLiteral("due_date"), QStringLiteral("2026-11-24")}};
    const ApiResult updated = updateApi.updateTask(
        QStringLiteral("tasks-token"), scopesFor(Capability::TasksWrite),
        QStringLiteral("list-1"), QStringLiteral("task-1"), fields);
    QVERIFY2(updated.ok, qPrintable(updated.error));
    QCOMPARE(updateServer.requestCount(), 1);
    const QByteArray updateRequest = updateServer.lastRequest();
    QVERIFY(updateRequest.startsWith(
        QByteArrayLiteral("PATCH /tasks/v1/lists/list-1/tasks/task-1 ")));
    const qsizetype updateBodyStart = updateRequest.indexOf(QByteArrayLiteral("\r\n\r\n")) + 4;
    const QJsonObject updateBody = QJsonDocument::fromJson(updateRequest.mid(updateBodyStart)).object();
    QCOMPARE(updateBody.value(QStringLiteral("title")).toString(), QStringLiteral("Informe final"));
    QVERIFY(updateBody.contains(QStringLiteral("notes")));
    QCOMPARE(updateBody.value(QStringLiteral("notes")).toString(), QString());
    QCOMPARE(updateBody.value(QStringLiteral("due")).toString(), QStringLiteral("2026-11-24T00:00:00.000Z"));

    const ApiResult clearedDue = updateApi.updateTask(
        QStringLiteral("tasks-token"), scopesFor(Capability::TasksWrite),
        QStringLiteral("list-1"), QStringLiteral("task-1"),
        QJsonObject{{QStringLiteral("due_date"), QString()}});
    QVERIFY2(clearedDue.ok, qPrintable(clearedDue.error));
    QCOMPARE(updateServer.requestCount(), 2);
    const QByteArray clearDueRequest = updateServer.lastRequest();
    const qsizetype clearDueBodyStart = clearDueRequest.indexOf(QByteArrayLiteral("\r\n\r\n")) + 4;
    const QJsonObject clearDueBody = QJsonDocument::fromJson(clearDueRequest.mid(clearDueBodyStart)).object();
    QVERIFY(clearDueBody.contains(QStringLiteral("due")));
    QVERIFY(clearDueBody.value(QStringLiteral("due")).isNull());

    const ApiResult invalidEmpty = updateApi.updateTask(
        QStringLiteral("token"), scopesFor(Capability::TasksWrite),
        QStringLiteral("list-1"), QStringLiteral("task-1"), {});
    QVERIFY(!invalidEmpty.ok);
    const ApiResult invalidField = updateApi.updateTask(
        QStringLiteral("token"), scopesFor(Capability::TasksWrite),
        QStringLiteral("list-1"), QStringLiteral("task-1"),
        QJsonObject{{QStringLiteral("status"), QStringLiteral("completed")}});
    QVERIFY(!invalidField.ok);
    const ApiResult wrongScope = updateApi.completeTask(
        QStringLiteral("token"), scopesFor(Capability::TasksRead),
        QStringLiteral("list-1"), QStringLiteral("task-1"));
    QVERIFY(!wrongScope.ok);
    QCOMPARE(updateServer.requestCount(), 2);

    ApiEndpointStub completeServer;
    QVERIFY(completeServer.listen(QHostAddress::LocalHost, 0));
    completeServer.setResponseSequence({{503, QByteArrayLiteral("{\"error\":\"temporary\"}")},
                                        {200, QByteArrayLiteral("{\"id\":\"task-2\",\"status\":\"completed\"}")}});
    GoogleWorkspaceApi completeApi;
    QVERIFY(completeApi.setApiBaseForTests(baseFor(completeServer)));
    const ApiResult completed = completeApi.completeTask(
        QStringLiteral("tasks-token"), scopesFor(Capability::TasksWrite),
        QStringLiteral("list-1"), QStringLiteral("task-2"));
    QVERIFY(!completed.ok);
    QVERIFY(completed.error.contains(QStringLiteral("Revisá la lista de tareas")));
    QCOMPARE(completeServer.requestCount(), 1);
    const QByteArray completeRequest = completeServer.lastRequest();
    QVERIFY(completeRequest.startsWith(
        QByteArrayLiteral("PATCH /tasks/v1/lists/list-1/tasks/task-2 ")));
    const qsizetype completeBodyStart = completeRequest.indexOf(QByteArrayLiteral("\r\n\r\n")) + 4;
    const QJsonObject completeBody = QJsonDocument::fromJson(completeRequest.mid(completeBodyStart)).object();
    QCOMPARE(completeBody.value(QStringLiteral("status")).toString(), QStringLiteral("completed"));

    ApiEndpointStub successfulReopenServer;
    QVERIFY(successfulReopenServer.listen(QHostAddress::LocalHost, 0));
    successfulReopenServer.setResponse(200, QByteArrayLiteral("{\"id\":\"task-3\",\"status\":\"needsAction\"}"));
    GoogleWorkspaceApi successfulReopenApi;
    QVERIFY(successfulReopenApi.setApiBaseForTests(baseFor(successfulReopenServer)));
    const ApiResult successfulReopen = successfulReopenApi.reopenTask(
        QStringLiteral("tasks-token"), scopesFor(Capability::TasksWrite),
        QStringLiteral("list-1"), QStringLiteral("task-3"));
    QVERIFY2(successfulReopen.ok, qPrintable(successfulReopen.error));
    QCOMPARE(successfulReopenServer.requestCount(), 1);

    ApiEndpointStub reopenServer;
    QVERIFY(reopenServer.listen(QHostAddress::LocalHost, 0));
    reopenServer.setResponseSequence({{503, QByteArrayLiteral("{\"error\":\"temporary\"}")},
                                      {200, QByteArrayLiteral("{\"id\":\"task-3\",\"status\":\"needsAction\"}")}});
    GoogleWorkspaceApi reopenApi;
    QVERIFY(reopenApi.setApiBaseForTests(baseFor(reopenServer)));
    const ApiResult reopened = reopenApi.reopenTask(
        QStringLiteral("tasks-token"), scopesFor(Capability::TasksWrite),
        QStringLiteral("list-1"), QStringLiteral("task-3"));
    QVERIFY(!reopened.ok);
    QVERIFY(reopened.error.contains(QStringLiteral("Revisá la lista de tareas")));
    QCOMPARE(reopenServer.requestCount(), 1);
    const QByteArray reopenRequest = reopenServer.lastRequest();
    QVERIFY(reopenRequest.startsWith(
        QByteArrayLiteral("PATCH /tasks/v1/lists/list-1/tasks/task-3 ")));
    const qsizetype reopenBodyStart = reopenRequest.indexOf(QByteArrayLiteral("\r\n\r\n")) + 4;
    const QJsonObject reopenBody = QJsonDocument::fromJson(reopenRequest.mid(reopenBodyStart)).object();
    QCOMPARE(reopenBody.value(QStringLiteral("status")).toString(), QStringLiteral("needsAction"));
}

void GoogleWorkspaceApiTests::calendarAndTasksBuildReadOnlyRequests()
{
    ApiEndpointStub calendarServer;
    QVERIFY(calendarServer.listen(QHostAddress::LocalHost, 0));
    calendarServer.setResponse(200, QByteArrayLiteral("{\"items\":[]}"));
    GoogleWorkspaceApi calendarApi;
    QVERIFY(calendarApi.setApiBaseForTests(baseFor(calendarServer)));
    const ApiResult events = calendarApi.listCalendarEvents(
        QStringLiteral("calendar-token"), scopesFor(Capability::CalendarEventsRead),
        QStringLiteral("primary"), QStringLiteral("2026-11-17T00:00:00-03:00"),
        QStringLiteral("2026-11-18T00:00:00-03:00"));
    QVERIFY2(events.ok, qPrintable(events.error));
    QVERIFY(calendarServer.lastRequest().startsWith(
        QByteArrayLiteral("GET /calendar/v3/calendars/primary/events?")));
    QVERIFY(calendarServer.lastRequest().contains(QByteArrayLiteral("singleEvents=true")));
    QVERIFY(calendarServer.lastRequest().toLower().contains(
        QByteArrayLiteral("authorization: bearer calendar-token")));

    ApiEndpointStub tasksServer;
    QVERIFY(tasksServer.listen(QHostAddress::LocalHost, 0));
    tasksServer.setResponse(200, QByteArrayLiteral("{\"items\":[{\"id\":\"t1\"}]}"));
    GoogleWorkspaceApi tasksApi;
    QVERIFY(tasksApi.setApiBaseForTests(baseFor(tasksServer)));
    const ApiResult tasks = tasksApi.listTasks(QStringLiteral("tasks-token"),
        scopesFor(Capability::TasksRead), QStringLiteral("list_1"));
    QVERIFY2(tasks.ok, qPrintable(tasks.error));
    QVERIFY(tasksServer.lastRequest().startsWith(QByteArrayLiteral("GET /tasks/v1/lists/list_1/tasks?")));
    QVERIFY(tasksServer.lastRequest().contains(QByteArrayLiteral("showCompleted=true")));
}

void GoogleWorkspaceApiTests::freeBusyUsesLeastPrivilegeAndPostsBoundedRequest()
{
    ApiEndpointStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setResponse(200, QByteArrayLiteral(
        "{\"calendars\":{\"primary\":{\"busy\":[{\"start\":\"2026-11-18T10:00:00-03:00\","
        "\"end\":\"2026-11-18T11:00:00-03:00\"}]},\"team@example.com\":{\"busy\":[]}}}"));
    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(baseFor(server)));
    const ApiResult result = api.queryCalendarFreeBusy(
        QStringLiteral("calendar-token"), scopesFor(Capability::CalendarFreeBusy),
        {QStringLiteral("primary"), QStringLiteral("team@example.com")},
        QStringLiteral("2026-11-18T09:00:00-03:00"),
        QStringLiteral("2026-11-18T12:00:00-03:00"));
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.data.value(QStringLiteral("calendars")).toObject()
                 .value(QStringLiteral("primary")).toObject()
                 .value(QStringLiteral("busy")).toArray().size(), 1);
    const QByteArray request = server.lastRequest();
    QVERIFY(request.startsWith(QByteArrayLiteral("POST /calendar/v3/freeBusy ")));
    QVERIFY(request.toLower().contains(QByteArrayLiteral("authorization: bearer calendar-token")));
    QVERIFY(request.toLower().contains(QByteArrayLiteral("content-type: application/json")));
    const qsizetype bodyStart = request.indexOf(QByteArrayLiteral("\r\n\r\n")) + 4;
    const QJsonObject body = QJsonDocument::fromJson(request.mid(bodyStart)).object();
    QCOMPARE(body.value(QStringLiteral("timeMin")).toString(),
             QStringLiteral("2026-11-18T09:00:00-03:00"));
    QCOMPARE(body.value(QStringLiteral("timeMax")).toString(),
             QStringLiteral("2026-11-18T12:00:00-03:00"));
    QCOMPARE(body.value(QStringLiteral("calendarExpansionMax")).toInt(), 2);
    QCOMPARE(body.value(QStringLiteral("items")).toArray().at(1).toObject()
                 .value(QStringLiteral("id")).toString(), QStringLiteral("team@example.com"));

    ApiEndpointStub deniedServer;
    QVERIFY(deniedServer.listen(QHostAddress::LocalHost, 0));
    GoogleWorkspaceApi deniedApi;
    QVERIFY(deniedApi.setApiBaseForTests(baseFor(deniedServer)));
    const ApiResult denied = deniedApi.queryCalendarFreeBusy(
        QStringLiteral("calendar-token"), scopesFor(Capability::CalendarEventsRead),
        {QStringLiteral("primary")}, QStringLiteral("2026-11-18T09:00:00Z"),
        QStringLiteral("2026-11-18T10:00:00Z"));
    QVERIFY(!denied.ok);
    QVERIFY(deniedServer.lastRequest().isEmpty());
}

void GoogleWorkspaceApiTests::apiRequestCanBeCancelled()
{
    ApiEndpointStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setResponseDelay(2000);
    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(baseFor(server)));
    std::atomic_bool cancelled{false};
    api.setCancellationFlag(&cancelled);
    QTimer::singleShot(100, [&cancelled]() {
        cancelled.store(true, std::memory_order_relaxed);
    });
    QElapsedTimer elapsed;
    elapsed.start();
    const ApiResult result = api.searchGmail(QStringLiteral("calendar-token"),
        scopesFor(Capability::GmailRead), QStringLiteral("is:unread"));
    QVERIFY(!result.ok);
    QVERIFY(result.error.contains(QStringLiteral("cancelada")));
    QVERIFY(!server.lastRequest().isEmpty());
    QVERIFY2(elapsed.elapsed() < 1000, "The API call waited for its delayed response instead of cancelling");
}

void GoogleWorkspaceApiTests::retriesTransientReadFailuresOnceAndCanCancelBackoff()
{
    ApiEndpointStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setResponseSequence({
        {503, QByteArrayLiteral("{}")},
        {200, QByteArrayLiteral("{\"messages\":[]}")}});
    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(baseFor(server)));
    const ApiResult result = api.searchGmail(QStringLiteral("token"),
        scopesFor(Capability::GmailRead), QStringLiteral("is:unread"));
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(server.requestCount(), 2);

    ApiEndpointStub cancelledServer;
    QVERIFY(cancelledServer.listen(QHostAddress::LocalHost, 0));
    cancelledServer.setResponseSequence({
        {503, QByteArrayLiteral("{}")},
        {200, QByteArrayLiteral("{\"messages\":[]}")}});
    GoogleWorkspaceApi cancelledApi;
    QVERIFY(cancelledApi.setApiBaseForTests(baseFor(cancelledServer)));
    std::atomic_bool cancelled{false};
    cancelledApi.setCancellationFlag(&cancelled);
    QTimer::singleShot(100, [&cancelled]() {
        cancelled.store(true, std::memory_order_relaxed);
    });
    const ApiResult cancelledResult = cancelledApi.searchGmail(QStringLiteral("token"),
        scopesFor(Capability::GmailRead), QStringLiteral("is:unread"));
    QVERIFY(!cancelledResult.ok);
    QVERIFY(cancelledResult.error.contains(QStringLiteral("cancelada")));
    QCOMPARE(cancelledServer.requestCount(), 1);

    ApiEndpointStub exhaustedServer;
    QVERIFY(exhaustedServer.listen(QHostAddress::LocalHost, 0));
    exhaustedServer.setResponse(503, QByteArrayLiteral("{}"));
    GoogleWorkspaceApi exhaustedApi;
    QVERIFY(exhaustedApi.setApiBaseForTests(baseFor(exhaustedServer)));
    const ApiResult exhausted = exhaustedApi.searchGmail(QStringLiteral("token"),
        scopesFor(Capability::GmailRead), QStringLiteral("is:unread"));
    QVERIFY(!exhausted.ok);
    QCOMPARE(exhausted.httpStatus, 503);
    QCOMPARE(exhaustedServer.requestCount(), 2);

    ApiEndpointStub deferredServer;
    QVERIFY(deferredServer.listen(QHostAddress::LocalHost, 0));
    deferredServer.setResponse(503, QByteArrayLiteral("{}"));
    deferredServer.setRetryAfter(QByteArrayLiteral("2"));
    GoogleWorkspaceApi deferredApi;
    QVERIFY(deferredApi.setApiBaseForTests(baseFor(deferredServer)));
    const ApiResult deferred = deferredApi.searchGmail(QStringLiteral("token"),
        scopesFor(Capability::GmailRead), QStringLiteral("is:unread"));
    QVERIFY(!deferred.ok);
    QCOMPARE(deferred.httpStatus, 503);
    QCOMPARE(deferredServer.requestCount(), 1);
}

void GoogleWorkspaceApiTests::rejectsUnsafeIdsAndUnzonedTimes()
{
    GoogleWorkspaceApi api;
    const QStringList grants = scopesFor(Capability::CalendarEventsRead);
    QVERIFY(!api.listCalendarEvents(QStringLiteral("token"), grants, QStringLiteral("../other"),
        QStringLiteral("2026-11-17T00:00:00Z"), QStringLiteral("2026-11-18T00:00:00Z")).ok);
    QVERIFY(!api.listCalendarEvents(QStringLiteral("token"), grants, QStringLiteral("primary"),
        QStringLiteral("2026-11-17T00:00:00"), QStringLiteral("2026-11-18T00:00:00Z")).ok);
    QVERIFY(!api.listTasks(QStringLiteral("token"), scopesFor(Capability::TasksRead),
                           QStringLiteral("../../settings")).ok);
    QVERIFY(!api.readGmailMessage(QStringLiteral("token"), scopesFor(Capability::GmailRead),
                                  QStringLiteral("id/../../other")).ok);
    const QStringList validCalendars{QStringLiteral("primary")};
    const QString timeMin = QStringLiteral("2026-11-17T09:00:00Z");
    const QString timeMax = QStringLiteral("2026-11-17T10:00:00Z");
    const QStringList freeBusyGrants = scopesFor(Capability::CalendarFreeBusy);
    QVERIFY(!api.queryCalendarFreeBusy(QStringLiteral("token"), freeBusyGrants,
        {QStringLiteral("../other")}, timeMin, timeMax).ok);
    QVERIFY(!api.queryCalendarFreeBusy(QStringLiteral("token"), freeBusyGrants,
        {QStringLiteral("primary"), QStringLiteral("primary")}, timeMin, timeMax).ok);
    QVERIFY(!api.queryCalendarFreeBusy(QStringLiteral("token"), freeBusyGrants,
        validCalendars, timeMax, timeMin).ok);
    QVERIFY(!api.queryCalendarFreeBusy(QStringLiteral("token"), freeBusyGrants,
        {}, timeMin, timeMax).ok);
    QStringList tooManyCalendars;
    for (int i = 0; i < 51; ++i) tooManyCalendars << QStringLiteral("cal-%1").arg(i);
    QVERIFY(!api.queryCalendarFreeBusy(QStringLiteral("token"), freeBusyGrants,
        tooManyCalendars, timeMin, timeMax).ok);
}

void GoogleWorkspaceApiTests::mapsAuthorizationErrorsWithoutReturningBody()
{
    ApiEndpointStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setResponse(401, QByteArrayLiteral("{\"error\":\"secret server detail\"}"));
    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(baseFor(server)));
    const ApiResult result = api.searchGmail(QStringLiteral("expired-token"),
        scopesFor(Capability::GmailRead), QStringLiteral("is:unread"));
    QVERIFY(!result.ok);
    QCOMPARE(result.httpStatus, 401);
    QVERIFY(result.error.contains(QStringLiteral("venció")));
    QVERIFY(!result.error.contains(QStringLiteral("secret server detail")));
    QVERIFY(result.data.isEmpty());
}

void GoogleWorkspaceApiTests::proactiveDigestCollectsThroughApi()
{
    // El camino real de la tool google_daily_digest: agenda, listas, tareas,
    // búsqueda de no leídos y lectura de cabeceras, en ese orden, por HTTP.
    ApiEndpointStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setResponseSequence({
        {200, R"({"items":[{"summary":"Dentista","start":{"dateTime":"2026-11-30T11:00:00-03:00"},"end":{"dateTime":"2026-11-30T12:00:00-03:00"}}]})"},
        {200, R"({"items":[{"id":"L1","title":"Mis tareas"}]})"},
        {200, R"({"items":[{"id":"t1","title":"Pagar luz","status":"needsAction","due":"2026-11-28T00:00:00.000Z"}]})"},
        {200, R"({"messages":[{"id":"m1"},{"id":"m2"}],"resultSizeEstimate":7})"},
        {200, R"({"id":"m1","payload":{"headers":[{"name":"From","value":"Banco <b@x.com>"},{"name":"Subject","value":"Resumen de cuenta"}]}})"},
        {200, R"({"id":"m2","payload":{"headers":[{"name":"From","value":"Ana"},{"name":"Subject","value":"Cena"}]}})"}});
    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(baseFor(server)));
    const QTimeZone tz(QByteArrayLiteral("America/Argentina/Buenos_Aires"));
    const QDateTime now(QDate(2026, 11, 30), QTime(9, 0), tz);
    const auto c = ProactiveDigest::collect(api, QStringLiteral("access-token"),
        scopesFor({Capability::CalendarEventsRead, Capability::TasksRead, Capability::GmailRead}), now);
    QVERIFY2(c.ok, qPrintable(c.output));
    QVERIFY(c.output.startsWith(QStringLiteral("Resumen del día")));
    QVERIFY(c.output.contains(QStringLiteral("11:00 Dentista")));
    QVERIFY(c.output.contains(QStringLiteral("Pagar luz")));
    QVERIFY(c.output.contains(QStringLiteral("Resumen de cuenta")));
    QVERIFY(c.output.contains(QStringLiteral("Cena")));
    QCOMPARE(c.digest.unreadMails, 7);
    QCOMPARE(c.digest.overdueTasks, 1);
    // Sugerencia de reprogramar con el task_list_id que vino de la lista leída.
    bool reschedule = false;
    for (const QJsonValue &v : c.digest.suggestions) {
        const QJsonObject s = v.toObject();
        if (s.value(QStringLiteral("tool")).toString() == QLatin1String("google_tasks_update"))
            reschedule = s.value(QStringLiteral("args")).toObject()
                             .value(QStringLiteral("task_list_id")).toString() == QLatin1String("L1");
    }
    QVERIFY(reschedule);
    // La última pedida fue la lectura del segundo correo, sólo de lectura.
    QVERIFY(server.lastRequest().startsWith(QByteArrayLiteral("GET /gmail/v1/users/me/messages/m2")));
}

void GoogleWorkspaceApiTests::rfc3339AlwaysCarriesAZone()
{
    // google_calendar_events sin time_min/time_max arma "hoy" en hora local;
    // sin zona, Calendar lo rechazaba siempre.
    const QDateTime local(QDate(2026, 11, 30), QTime(0, 0), Qt::LocalTime);
    const QString s = rfc3339(local);
    QVERIFY2(s.endsWith(QLatin1Char('Z')) || s.contains(QLatin1Char('+'))
                 || s.lastIndexOf(QLatin1Char('-')) > 9, qPrintable(s));
    QCOMPARE(QDateTime::fromString(s, Qt::ISODateWithMs).toUTC(), local.toUTC());
    const QTimeZone tz(QByteArrayLiteral("America/Argentina/Buenos_Aires"));
    QCOMPARE(rfc3339(QDateTime(QDate(2026, 11, 30), QTime(9, 0), tz)),
             QStringLiteral("2026-11-30T09:00:00.000-03:00"));

    // Y llega al servidor: la pedida lleva la zona.
    ApiEndpointStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setResponse(200, QByteArrayLiteral("{\"items\":[]}"));
    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(baseFor(server)));
    const ApiResult r = api.listCalendarEvents(QStringLiteral("access-token"),
        scopesFor(Capability::CalendarEventsRead), QStringLiteral("primary"),
        rfc3339(local), rfc3339(local.addDays(1)));
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(server.lastRequest().contains("timeMin="));
}

void GoogleWorkspaceApiTests::proactiveDigestCollectSurvivesPartialFailures()
{
    // Calendario con error HTTP y Gmail sin permiso: el resumen sale igual con
    // lo que se pudo leer y deja anotado qué faltó.
    ApiEndpointStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setResponseSequence({
        {403, R"({"error":{"message":"forbidden"}})"},
        {200, R"({"items":[]})"}});
    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(baseFor(server)));
    const QDateTime now = QDateTime::currentDateTime();
    const auto c = ProactiveDigest::collect(api, QStringLiteral("access-token"),
        scopesFor({Capability::CalendarEventsRead, Capability::TasksRead}), now);
    QVERIFY2(c.ok, qPrintable(c.output));
    // El 403 es del servidor: la hora local de ahora (sin zona en Qt 6) tiene que
    // salir con offset explícito y llegar al servidor, no cortarse antes.
    QVERIFY(c.output.contains(QStringLiteral("Calendario no disponible")));
    QVERIFY(!c.output.contains(QStringLiteral("fechas u opciones")));
    QVERIFY(c.output.contains(QStringLiteral("Gmail no disponible")));
    QVERIFY(!c.output.contains(QStringLiteral("Tareas no disponibles")));

    // Sin ningún permiso: error real, ni una sola pedida de red.
    ApiEndpointStub silent;
    QVERIFY(silent.listen(QHostAddress::LocalHost, 0));
    GoogleWorkspaceApi api2;
    QVERIFY(api2.setApiBaseForTests(baseFor(silent)));
    const auto none = ProactiveDigest::collect(api2, QStringLiteral("access-token"), {}, now);
    QVERIFY(!none.ok);
    QVERIFY(!none.output.isEmpty());
    QVERIFY(silent.lastRequest().isEmpty());
}

QTEST_MAIN(GoogleWorkspaceApiTests)
void GoogleWorkspaceApiTests::proactiveDigestBuildsAgendaTasksMailAndSuggestions()
{
    const QTimeZone tz(QByteArrayLiteral("America/Argentina/Buenos_Aires"));
    const QDateTime now(QDate(2026, 11, 30), QTime(9, 0), tz);
    auto ev = [](const QString &title, const QString &start, const QString &end) {
        return QJsonObject{{"summary", title},
                           {"start", QJsonObject{{"dateTime", start}}},
                           {"end", QJsonObject{{"dateTime", end}}}};
    };
    const QJsonArray events{
        ev("Dentista", "2026-11-30T11:00:00-03:00", "2026-11-30T12:00:00-03:00"),
        ev("Daily", "2026-11-30T08:30:00-03:00", "2026-11-30T09:15:00-03:00"),   // en curso
        ev("Almuerzo", "2026-11-30T11:30:00-03:00", "2026-11-30T12:30:00-03:00"), // se pisa con Dentista
        ev("Ayer", "2026-11-29T10:00:00-03:00", "2026-11-29T11:00:00-03:00"),     // ya pasó
        QJsonObject{{"summary", "Feriado"}, {"start", QJsonObject{{"date", "2026-11-30"}}},
                    {"end", QJsonObject{{"date", "2026-12-01"}}}},
        QJsonObject{{"summary", "Cancelado"}, {"status", "cancelled"},
                    {"start", QJsonObject{{"dateTime", "2026-11-30T10:00:00-03:00"}}}}};
    const QJsonArray tasks{
        QJsonObject{{"id", "t1"}, {"_list_id", "L1"}, {"title", "Pagar luz"},
                    {"status", "needsAction"}, {"due", "2026-11-28T00:00:00.000Z"}},
        QJsonObject{{"id", "t2"}, {"_list_id", "L1"}, {"title", "Llamar a Ana"},
                    {"status", "needsAction"}, {"due", "2026-11-30T00:00:00.000Z"}},
        QJsonObject{{"id", "t3"}, {"_list_id", "L1"}, {"title", "Hecha"},
                    {"status", "completed"}, {"due", "2026-11-20T00:00:00.000Z"}},
        QJsonObject{{"id", "t4"}, {"title", "Sin fecha"}, {"status", "needsAction"}}};
    const QList<ProactiveDigest::Mail> mails{{"Banco <b@x.com>", "Resumen de cuenta"}};

    const ProactiveDigest::Result r = ProactiveDigest::build(events, tasks, mails, 7, now);
    QCOMPARE(r.upcomingEvents, 4);   // Daily en curso, Dentista, Almuerzo, Feriado
    QCOMPARE(r.overdueTasks, 1);
    QCOMPARE(r.dueTodayTasks, 1);
    QCOMPARE(r.unreadMails, 7);
    QVERIFY(r.text.contains(QStringLiteral("En curso hasta las 09:15: Daily")));
    QVERIFY(r.text.contains(QStringLiteral("11:00 Dentista (en 2 h)")));
    QVERIFY(r.text.contains(QStringLiteral("Todo el día: Feriado")));
    QVERIFY(!r.text.contains(QStringLiteral("Ayer")));
    QVERIFY(!r.text.contains(QStringLiteral("Cancelado")));
    QVERIFY(r.text.indexOf(QStringLiteral("Dentista")) < r.text.indexOf(QStringLiteral("Almuerzo")));
    QVERIFY(r.text.contains(QStringLiteral("Pagar luz (vencía el 28/11)")));
    QVERIFY(r.text.contains(QStringLiteral("Llamar a Ana")));
    QVERIFY(!r.text.contains(QStringLiteral("Hecha")));
    QVERIFY(r.text.contains(QStringLiteral("Banco <b@x.com> — Resumen de cuenta")));
    QVERIFY(r.text.contains(QStringLiteral("ninguna se ejecuta sin que el usuario la apruebe")));

    QStringList kinds;
    for (const QJsonValue &v : r.suggestions) kinds << v.toObject().value("kind").toString();
    QCOMPARE(kinds, (QStringList{"conflict", "reminder", "reschedule"}));
    const QJsonObject reminder = r.suggestions.at(1).toObject();
    QCOMPARE(reminder.value("tool").toString(), QStringLiteral("local_reminder_create"));
    // 10 min antes del próximo evento, con offset explícito (lo exige la tool).
    QCOMPARE(reminder.value("args").toObject().value("due_at").toString(),
             QStringLiteral("2026-11-30T10:50:00-03:00"));
    const QJsonObject resched = r.suggestions.at(2).toObject().value("args").toObject();
    QCOMPARE(resched.value("task_list_id").toString(), QStringLiteral("L1"));
    QCOMPARE(resched.value("task_id").toString(), QStringLiteral("t1"));
    QCOMPARE(resched.value("due_date").toString(), QStringLiteral("2026-12-01"));
}

// Idea de OpenJarvis (fila 153): un "no" a una sugerencia del resumen no se
// vuelve a proponer al día siguiente (antes volvía todos los días con otra fecha).
void GoogleWorkspaceApiTests::proactiveDigestSkipsRecentlyRejectedSuggestions()
{
    const QTimeZone tz(QByteArrayLiteral("America/Argentina/Buenos_Aires"));
    const QDateTime now(QDate(2026, 11, 30), QTime(9, 0), tz);
    const QJsonArray events{QJsonObject{{"summary", "Dentista"},
        {"start", QJsonObject{{"dateTime", "2026-11-30T11:00:00-03:00"}}},
        {"end", QJsonObject{{"dateTime", "2026-11-30T12:00:00-03:00"}}}}};
    const QJsonArray tasks{QJsonObject{{"id", "t1"}, {"_list_id", "L1"}, {"title", "Pagar luz"},
        {"status", "needsAction"}, {"due", "2026-11-28T00:00:00.000Z"}}};

    const ProactiveDigest::Result all = ProactiveDigest::build(events, tasks, {}, 0, now);
    QCOMPARE(all.suggestions.size(), 2);
    QCOMPARE(all.omittedSuggestions, 0);

    // La clave de la tool call que el usuario rechazó coincide con la de la
    // sugerencia aunque al día siguiente cambie la fecha propuesta.
    const QJsonObject resched = all.suggestions.at(1).toObject();
    QCOMPARE(resched.value("kind").toString(), QStringLiteral("reschedule"));
    QJsonObject nextDayArgs = resched.value("args").toObject();
    nextDayArgs.insert("due_date", "2026-12-02");
    const QString key = ProactiveDigest::suggestionKeyForCall(resched.value("tool").toString(), nextDayArgs);
    QCOMPARE(key, QStringLiteral("task:t1"));
    QCOMPARE(ProactiveDigest::suggestionKey(resched), key);
    // Editar otra cosa de la tarea (sin due_date) no es rechazar la sugerencia.
    QVERIFY(ProactiveDigest::suggestionKeyForCall("google_tasks_update",
        QJsonObject{{"task_id", "t1"}, {"title", "otro"}}).isEmpty());
    QVERIFY(ProactiveDigest::suggestionKeyForCall("run_shell", QJsonObject{{"command", "ls"}}).isEmpty());
    // Los avisos de superposición no llevan clave: no se recuerdan.
    QVERIFY(ProactiveDigest::suggestionKey(QJsonObject{{"kind", "conflict"}, {"text", "x"}}).isEmpty());

    const ProactiveDigest::Result filtered =
        ProactiveDigest::build(events, tasks, {}, 0, now, QSet<QString>{key});
    QCOMPARE(filtered.suggestions.size(), 1);
    QCOMPARE(filtered.suggestions.at(0).toObject().value("kind").toString(), QStringLiteral("reminder"));
    QCOMPARE(filtered.omittedSuggestions, 1);
    QCOMPARE(filtered.overdueTasks, 1);                       // la tarea se sigue informando
    QVERIFY(filtered.text.contains(QStringLiteral("Pagar luz (vencía el 28/11)")));
    QVERIFY(!filtered.text.contains(QStringLiteral("Pasar \"Pagar luz\" a mañana")));
    QVERIFY(filtered.text.contains(QStringLiteral("no las vuelvas a proponer")));
}

void GoogleWorkspaceApiTests::proactiveDigestDismissedStoreExpires()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("ingi/digest_dismissed.json"));
    const QDateTime t0(QDate(2026, 11, 30), QTime(9, 0), QTimeZone::utc());

    QVERIFY(ProactiveDigest::loadDismissed(path, t0).isEmpty());   // sin archivo
    ProactiveDigest::recordDismissed(path, QString(), t0);         // clave vacía: nada
    QVERIFY(!QFile::exists(path));

    ProactiveDigest::recordDismissed(path, QStringLiteral("task:t1"), t0);
    QVERIFY(QFile::exists(path));
    QVERIFY(ProactiveDigest::loadDismissed(path, t0.addDays(6)).contains(QStringLiteral("task:t1")));
    QVERIFY(!ProactiveDigest::loadDismissed(path, t0.addDays(8)).contains(QStringLiteral("task:t1")));

    // Un rechazo nuevo poda los vencidos y conserva los vigentes.
    ProactiveDigest::recordDismissed(path, QStringLiteral("reminder:En 10 min: Dentista"), t0.addDays(5));
    ProactiveDigest::recordDismissed(path, QStringLiteral("task:t9"), t0.addDays(9));
    const QSet<QString> now = ProactiveDigest::loadDismissed(path, t0.addDays(9));
    QCOMPARE(now, (QSet<QString>{QStringLiteral("reminder:En 10 min: Dentista"), QStringLiteral("task:t9")}));
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QVERIFY(!f.readAll().contains("task:t1"));
}

void GoogleWorkspaceApiTests::proactiveDigestEmptyDayAndNoSuggestionsWithoutIds()
{
    const QDateTime now(QDate(2026, 11, 30), QTime(9, 0),
                        QTimeZone(QByteArrayLiteral("America/Argentina/Buenos_Aires")));
    const ProactiveDigest::Result empty = ProactiveDigest::build({}, {}, {}, 0, now);
    QVERIFY(empty.text.contains(QStringLiteral("No hay eventos")));
    QVERIFY(empty.suggestions.isEmpty());

    // Vencida sin task_list_id: se informa, pero no se propone una escritura
    // con argumentos incompletos. Evento a 5 min: muy cerca para un aviso.
    const ProactiveDigest::Result r = ProactiveDigest::build(
        QJsonArray{QJsonObject{{"summary", "Ya"},
                               {"start", QJsonObject{{"dateTime", "2026-11-30T09:05:00-03:00"}}},
                               {"end", QJsonObject{{"dateTime", "2026-11-30T09:30:00-03:00"}}}}},
        QJsonArray{QJsonObject{{"id", "t1"}, {"title", "X"}, {"status", "needsAction"},
                               {"due", "2026-11-01T00:00:00.000Z"}}},
        {}, 0, now);
    QCOMPARE(r.overdueTasks, 1);
    QVERIFY(r.suggestions.isEmpty());
    QVERIFY(!r.text.contains(QStringLiteral("Sugerencias")));
}

#include "test_google_workspace_api.moc"
