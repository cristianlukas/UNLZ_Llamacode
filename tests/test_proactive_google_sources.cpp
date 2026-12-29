#include <QtTest>

#include "core/assistant/ProactiveGoogleSources.h"
#include "core/google/GoogleWorkspaceApi.h"

#include <QHostAddress>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrlQuery>
#include <functional>
#include <utility>

using namespace GoogleWorkspaceSecurity;

class ProactiveGoogleApiStub final : public QTcpServer
{
    Q_OBJECT
public:
    explicit ProactiveGoogleApiStub(QObject *parent = nullptr) : QTcpServer(parent)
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
                    socket->setProperty("responded", true);
                    request = request.left(headerEnd + 4);
                    m_requests.append(request);
                    const auto result = m_handler ? m_handler(request)
                                                  : qMakePair(500, QByteArrayLiteral("{}"));
                    const QByteArray reason = result.first == 200 ? QByteArrayLiteral("OK")
                        : result.first == 404 ? QByteArrayLiteral("Not Found")
                                              : QByteArrayLiteral("Internal Server Error");
                    const QByteArray response = QByteArrayLiteral("HTTP/1.1 ")
                        + QByteArray::number(result.first) + ' ' + reason
                        + QByteArrayLiteral("\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: ")
                        + QByteArray::number(result.second.size())
                        + QByteArrayLiteral("\r\n\r\n") + result.second;
                    socket->write(response);
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }

    void setHandler(std::function<QPair<int, QByteArray>(const QByteArray &)> handler)
    { m_handler = std::move(handler); }
    QUrl baseUrl() const
    { return QUrl(QStringLiteral("http://127.0.0.1:%1").arg(serverPort())); }
    QList<QByteArray> requests() const { return m_requests; }

private:
    std::function<QPair<int, QByteArray>(const QByteArray &)> m_handler;
    QList<QByteArray> m_requests;
};

static QByteArray requestTarget(const QByteArray &request)
{
    return request.left(request.indexOf(QByteArrayLiteral("\r\n"))).split(' ').value(1);
}

static QVariantMap gmailGrant(const QString &cursor = {})
{
    return {{QStringLiteral("sourceId"), QStringLiteral("google-gmail-inbox")},
            {QStringLiteral("resourceId"), QStringLiteral("inbox")},
            {QStringLiteral("accountId"), QStringLiteral("gws-account-1")},
            {QStringLiteral("enabled"), true},
            {QStringLiteral("authorized"), true},
            {QStringLiteral("cursor"), cursor}};
}

static QByteArray gmailMetadata(const QByteArray &labels, const QByteArray &id)
{
    return QByteArrayLiteral("{\"id\":\"") + id
        + QByteArrayLiteral("\",\"labelIds\":") + labels
        + QByteArrayLiteral(",\"snippet\":\"extracto seguro\",\"historyId\":\"109\",\"internalDate\":\"1796382000000\",\"payload\":{\"headers\":[{\"name\":\"From\",\"value\":\"ana@example.com\"},{\"name\":\"Subject\",\"value\":\"Informe\"}]}}");
}

class ProactiveGoogleSourcesTests final : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void findsOnlyRealCalendarOverlapsAndUsesStableKeys();
    void calendarAlternativesSkipBusyIntervalsAndRemainSuggestions();
    void supportsAllDayIntervalsAndSkipsInvalidRanges();
    void emitsOnlyOpenTasksDueWithinTheNextWeek();
    void pollDoesNotAccessResourcesWithoutExactGrant();
    void gmailBootstrapUsesOnlyInboxMetadataAndStoresHistoryCursor();
    void gmailHistoryPaginatesAndEmitsOnlyCurrentUnreadInboxMessages();
    void gmailHistoryPageCapResumesFromLastCompleteRecord();
    void expiredGmailHistoryCursorFallsBackToBoundedBootstrap();
};

void ProactiveGoogleSourcesTests::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
}

void ProactiveGoogleSourcesTests::findsOnlyRealCalendarOverlapsAndUsesStableKeys()
{
    const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-04T12:00:00Z"),
                                                 Qt::ISODate).toUTC();
    const QVariantMap first{
        {QStringLiteral("id"), QStringLiteral("event-a")},
        {QStringLiteral("summary"), QStringLiteral("Pericia")},
        {QStringLiteral("updated"), QStringLiteral("2026-12-01T10:00:00Z")},
        {QStringLiteral("start"), QVariantMap{{QStringLiteral("dateTime"),
                                                QStringLiteral("2026-12-04T13:00:00-03:00")}}},
        {QStringLiteral("end"), QVariantMap{{QStringLiteral("dateTime"),
                                              QStringLiteral("2026-12-04T14:30:00-03:00")}}}};
    const QVariantMap second{
        {QStringLiteral("id"), QStringLiteral("event-b")},
        {QStringLiteral("summary"), QStringLiteral("Audiencia")},
        {QStringLiteral("updated"), QStringLiteral("2026-12-02T11:00:00Z")},
        {QStringLiteral("start"), QVariantMap{{QStringLiteral("dateTime"),
                                                QStringLiteral("2026-12-04T14:00:00-03:00")}}},
        {QStringLiteral("end"), QVariantMap{{QStringLiteral("dateTime"),
                                              QStringLiteral("2026-12-04T15:00:00-03:00")}}}};
    const QVariantMap cancelled{
        {QStringLiteral("id"), QStringLiteral("event-cancelled")},
        {QStringLiteral("status"), QStringLiteral("cancelled")},
        {QStringLiteral("start"), QVariantMap{{QStringLiteral("dateTime"),
                                                QStringLiteral("2026-12-04T13:30:00-03:00")}}},
        {QStringLiteral("end"), QVariantMap{{QStringLiteral("dateTime"),
                                              QStringLiteral("2026-12-04T14:10:00-03:00")}}}};
    const QVariantList input{first, second, cancelled};
    const QVariantList conflicts = ProactiveGoogleSources::calendarConflicts(
        input, QStringLiteral("gws-account-1"), QStringLiteral("primary"), now);
    QCOMPARE(conflicts.size(), 1);
    const QVariantMap event = conflicts.constFirst().toMap();
    QCOMPARE(event.value(QStringLiteral("kind")).toString(),
             QStringLiteral("google.calendar_conflict"));
    QCOMPARE(event.value(QStringLiteral("accountId")).toString(), QStringLiteral("gws-account-1"));
    QCOMPARE(event.value(QStringLiteral("resourceId")).toString(), QStringLiteral("primary"));
    QVERIFY(event.value(QStringLiteral("dedupeKey")).toString().startsWith(
        QStringLiteral("calendar-conflict:")));
    const QVariantMap evidence = event.value(QStringLiteral("evidence")).toMap();
    QVERIFY(evidence.value(QStringLiteral("title")).toString().contains(QStringLiteral("Pericia")));
    QVERIFY(evidence.value(QStringLiteral("title")).toString().contains(QStringLiteral("Audiencia")));
    QVERIFY(evidence.value(QStringLiteral("summary")).toString().contains(QStringLiteral("superponen")));
    const QVariantList suggestions = evidence.value(QStringLiteral("suggestedSlots")).toList();
    QVERIFY(!suggestions.isEmpty());
    QVERIFY(suggestions.size() <= 3);
    QVERIFY(evidence.value(QStringLiteral("summary")).toString().contains(
        QStringLiteral("sin modificar Calendar")));
    QVERIFY(evidence.value(QStringLiteral("summary")).toString().contains(
        QStringLiteral("sin horario laboral")));

    QVariantList reversed{cancelled, second, first};
    const QVariantMap reversedEvent = ProactiveGoogleSources::calendarConflicts(
        reversed, QStringLiteral("gws-account-1"), QStringLiteral("primary"), now)
                                         .constFirst().toMap();
    QCOMPARE(reversedEvent.value(QStringLiteral("dedupeKey")).toString(),
             event.value(QStringLiteral("dedupeKey")).toString());
    QCOMPARE(reversedEvent.value(QStringLiteral("evidence")).toMap()
                 .value(QStringLiteral("suggestedSlots")),
             evidence.value(QStringLiteral("suggestedSlots")));
}

void ProactiveGoogleSourcesTests::calendarAlternativesSkipBusyIntervalsAndRemainSuggestions()
{
    const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-04T12:00:00Z"), Qt::ISODate);
    const auto event = [](const QString &id, const QString &title,
                          const QString &start, const QString &end) {
        return QVariantMap{
            {QStringLiteral("id"), id},
            {QStringLiteral("summary"), title},
            {QStringLiteral("updated"), QStringLiteral("2026-12-01T10:00:00Z")},
            {QStringLiteral("start"), QVariantMap{{QStringLiteral("dateTime"), start}}},
            {QStringLiteral("end"), QVariantMap{{QStringLiteral("dateTime"), end}}}};
    };
    const QVariantList calendar{
        event(QStringLiteral("event-a"), QStringLiteral("Revisión A"),
              QStringLiteral("2026-12-04T17:00:00Z"), QStringLiteral("2026-12-04T18:00:00Z")),
        event(QStringLiteral("event-b"), QStringLiteral("Revisión B"),
              QStringLiteral("2026-12-04T17:30:00Z"), QStringLiteral("2026-12-04T18:30:00Z")),
        event(QStringLiteral("busy-before"), QStringLiteral("Bloque anterior"),
              QStringLiteral("2026-12-04T16:30:00Z"), QStringLiteral("2026-12-04T17:30:00Z")),
        event(QStringLiteral("busy-after"), QStringLiteral("Bloque posterior"),
              QStringLiteral("2026-12-04T18:30:00Z"), QStringLiteral("2026-12-04T19:30:00Z"))};
    const QVariantList conflicts = ProactiveGoogleSources::calendarConflicts(
        calendar, QStringLiteral("gws-account-1"), QStringLiteral("primary"), now);
    QVariantMap targetConflict;
    for (const QVariant &value : conflicts) {
        const QVariantMap evidence = value.toMap().value(QStringLiteral("evidence")).toMap();
        if (evidence.value(QStringLiteral("eventId")).toString()
            == QStringLiteral("event-a|event-b")) {
            targetConflict = value.toMap();
            break;
        }
    }
    QVERIFY(!targetConflict.isEmpty());
    const QVariantMap evidence = targetConflict.value(QStringLiteral("evidence")).toMap();
    const QVariantList suggestions = evidence.value(QStringLiteral("suggestedSlots")).toList();
    QVERIFY(!suggestions.isEmpty());
    QVERIFY(suggestions.constFirst().toString().contains(QStringLiteral("2026-12-05")));
    for (const QVariant &suggestion : suggestions) {
        QVERIFY(!suggestion.toString().contains(QStringLiteral("2026-12-04")));
    }
}

void ProactiveGoogleSourcesTests::supportsAllDayIntervalsAndSkipsInvalidRanges()
{
    const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-04T12:00:00Z"),
                                                 Qt::ISODate).toUTC();
    const QVariantMap allDay{
        {QStringLiteral("id"), QStringLiteral("all-day")},
        {QStringLiteral("summary"), QStringLiteral("Día completo")},
        {QStringLiteral("start"), QVariantMap{{QStringLiteral("date"), QStringLiteral("2026-12-04")}}},
        {QStringLiteral("end"), QVariantMap{{QStringLiteral("date"), QStringLiteral("2026-12-05")}}}};
    const QVariantMap badRange{
        {QStringLiteral("id"), QStringLiteral("bad-range")},
        {QStringLiteral("start"), QVariantMap{{QStringLiteral("dateTime"), QStringLiteral("not-a-time")}}},
        {QStringLiteral("end"), QVariantMap{{QStringLiteral("dateTime"), QStringLiteral("2026-12-04T18:00:00Z")}}}};
    const QVariantMap timed{
        {QStringLiteral("id"), QStringLiteral("timed")},
        {QStringLiteral("summary"), QStringLiteral("Turno")},
        {QStringLiteral("start"), QVariantMap{{QStringLiteral("dateTime"), QStringLiteral("2026-12-04T15:00:00Z")}}},
        {QStringLiteral("end"), QVariantMap{{QStringLiteral("dateTime"), QStringLiteral("2026-12-04T16:00:00Z")}}}};

    const QVariantList conflicts = ProactiveGoogleSources::calendarConflicts(
        {allDay, badRange, timed}, QStringLiteral("gws-account-2"),
        QStringLiteral("primary"), now);
    QCOMPARE(conflicts.size(), 1);
    QVERIFY(conflicts.constFirst().toMap().value(QStringLiteral("evidence")).toMap()
                .value(QStringLiteral("title")).toString().contains(QStringLiteral("Día completo")));
}

void ProactiveGoogleSourcesTests::emitsOnlyOpenTasksDueWithinTheNextWeek()
{
    const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-04T12:00:00Z"),
                                                 Qt::ISODate).toUTC();
    const QVariantMap overdue{
        {QStringLiteral("id"), QStringLiteral("task-overdue")},
        {QStringLiteral("title"), QStringLiteral("Presentar pericia")},
        {QStringLiteral("notes"), QStringLiteral("Adjuntar el informe")},
        {QStringLiteral("status"), QStringLiteral("needsAction")},
        {QStringLiteral("due"), QStringLiteral("2026-12-03T00:00:00.000Z")},
        {QStringLiteral("updated"), QStringLiteral("2026-12-01T10:00:00.000Z")}};
    const QVariantMap upcoming{
        {QStringLiteral("id"), QStringLiteral("task-upcoming")},
        {QStringLiteral("title"), QStringLiteral("Preparar reunión")},
        {QStringLiteral("status"), QStringLiteral("needsAction")},
        {QStringLiteral("due"), QStringLiteral("2026-12-10T00:00:00.000Z")}};
    const QVariantMap tooFar{
        {QStringLiteral("id"), QStringLiteral("task-too-far")},
        {QStringLiteral("title"), QStringLiteral("Más adelante")},
        {QStringLiteral("status"), QStringLiteral("needsAction")},
        {QStringLiteral("due"), QStringLiteral("2026-12-12T00:00:00.000Z")}};
    const QVariantMap complete{
        {QStringLiteral("id"), QStringLiteral("task-complete")},
        {QStringLiteral("title"), QStringLiteral("Cerrada")},
        {QStringLiteral("status"), QStringLiteral("completed")},
        {QStringLiteral("due"), QStringLiteral("2026-12-03T00:00:00.000Z")}};
    const QVariantList tasks{overdue, upcoming, tooFar, complete};
    const QVariantList events = ProactiveGoogleSources::dueTaskEvents(
        tasks, QStringLiteral("gws-account-4"), QStringLiteral("@default"), now);
    QCOMPARE(events.size(), 2);
    const QVariantMap event = events.first().toMap();
    QCOMPARE(event.value(QStringLiteral("sourceId")).toString(),
             QStringLiteral("google-tasks-default"));
    QCOMPARE(event.value(QStringLiteral("accountId")).toString(), QStringLiteral("gws-account-4"));
    QCOMPARE(event.value(QStringLiteral("resourceId")).toString(), QStringLiteral("@default"));
    QCOMPARE(event.value(QStringLiteral("kind")).toString(), QStringLiteral("google.task_due"));
    QCOMPARE(event.value(QStringLiteral("actionClass")).toString(), QStringLiteral("local_analysis"));
    const QVariantMap evidence = event.value(QStringLiteral("evidence")).toMap();
    QCOMPARE(evidence.value(QStringLiteral("title")).toString(), QStringLiteral("Presentar pericia"));
    QVERIFY(evidence.value(QStringLiteral("summary")).toString().contains(QStringLiteral("Adjuntar")));
    QCOMPARE(ProactiveGoogleSources::dueTaskEvents(
                 {upcoming, overdue}, QStringLiteral("gws-account-4"),
                 QStringLiteral("@default"), now).last().toMap()
                 .value(QStringLiteral("dedupeKey")).toString(),
             events.first().toMap().value(QStringLiteral("dedupeKey")).toString());
}

void ProactiveGoogleSourcesTests::pollDoesNotAccessResourcesWithoutExactGrant()
{
    const auto emptyPoll = ProactiveGoogleSources::poll(
        {}, {}, QStringLiteral("gws-account-3"), {}, QDateTime::currentDateTimeUtc());
    QVERIFY(emptyPoll.value(QStringLiteral("events")).toList().isEmpty());
    QVERIFY(emptyPoll.value(QStringLiteral("polls")).toList().isEmpty());

    const QVariantMap otherAccount{{QStringLiteral("sourceId"), QStringLiteral("google-gmail-inbox")},
                                   {QStringLiteral("type"), QStringLiteral("gmail")},
                                   {QStringLiteral("accountId"), QStringLiteral("another-account")},
                                   {QStringLiteral("resourceId"), QStringLiteral("inbox")},
                                   {QStringLiteral("enabled"), true},
                                   {QStringLiteral("authorized"), true}};
    const QVariantMap otherTasks{{QStringLiteral("sourceId"), QStringLiteral("google-tasks-default")},
                                 {QStringLiteral("type"), QStringLiteral("google_tasks")},
                                 {QStringLiteral("accountId"), QStringLiteral("another-account")},
                                 {QStringLiteral("resourceId"), QStringLiteral("@default")},
                                 {QStringLiteral("enabled"), true},
                                 {QStringLiteral("authorized"), true}};
    const auto filteredPoll = ProactiveGoogleSources::poll(
        QStringLiteral("unused-token"), {}, QStringLiteral("gws-account-3"),
        {otherAccount, otherTasks}, QDateTime::currentDateTimeUtc());
    QVERIFY(filteredPoll.value(QStringLiteral("events")).toList().isEmpty());
    QVERIFY(filteredPoll.value(QStringLiteral("polls")).toList().isEmpty());
}

void ProactiveGoogleSourcesTests::gmailBootstrapUsesOnlyInboxMetadataAndStoresHistoryCursor()
{
    ProactiveGoogleApiStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setHandler([](const QByteArray &request) {
        const QByteArray target = requestTarget(request);
        const QUrl url(QStringLiteral("http://localhost") + QString::fromLatin1(target));
        if (url.path() == QLatin1String("/gmail/v1/users/me/profile"))
            return qMakePair(200, QByteArrayLiteral("{\"historyId\":\"1000\"}"));
        if (url.path() == QLatin1String("/gmail/v1/users/me/messages"))
            return qMakePair(200, QByteArrayLiteral("{\"messages\":[{\"id\":\"m1\"},{\"id\":\"m2\"}]}"));
        if (url.path() == QLatin1String("/gmail/v1/users/me/messages/m1"))
            return qMakePair(200, gmailMetadata(QByteArrayLiteral("[\"INBOX\",\"UNREAD\"]"),
                                                QByteArrayLiteral("m1")));
        if (url.path() == QLatin1String("/gmail/v1/users/me/messages/m2"))
            return qMakePair(200, gmailMetadata(QByteArrayLiteral("[\"UNREAD\"]"),
                                                QByteArrayLiteral("m2")));
        return qMakePair(404, QByteArrayLiteral("{}"));
    });

    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(server.baseUrl()));
    const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-04T12:00:00Z"),
                                                 Qt::ISODate).toUTC();
    const QVariantMap result = ProactiveGoogleSources::pollUsingApi(
        QStringLiteral("test-token"), scopesFor(Capability::GmailRead),
        QStringLiteral("gws-account-1"), {gmailGrant()}, now, api);

    const QVariantList events = result.value(QStringLiteral("events")).toList();
    const QVariantList polls = result.value(QStringLiteral("polls")).toList();
    QCOMPARE(events.size(), 1);
    QCOMPARE(polls.size(), 1);
    QVERIFY(polls.constFirst().toMap().value(QStringLiteral("ok")).toBool());
    QCOMPARE(polls.constFirst().toMap().value(QStringLiteral("cursor")).toString(),
             QStringLiteral("1000"));
    QCOMPARE(events.constFirst().toMap().value(QStringLiteral("dedupeKey")).toString(),
             QStringLiteral("gmail:m1"));
    QCOMPARE(server.requests().size(), 4);
    QVERIFY(requestTarget(server.requests().at(0)).startsWith(
        QByteArrayLiteral("/gmail/v1/users/me/profile")));
    const QByteArray searchTarget = requestTarget(server.requests().at(1));
    QVERIFY(searchTarget.startsWith(QByteArrayLiteral("/gmail/v1/users/me/messages?")));
    const QUrlQuery searchQuery(QUrl(QStringLiteral("http://localhost")
                                     + QString::fromLatin1(searchTarget)));
    QCOMPARE(searchQuery.queryItemValue(QStringLiteral("q")),
             QStringLiteral("is:unread in:inbox newer_than:7d"));
    QVERIFY(requestTarget(server.requests().at(2)).contains(QByteArrayLiteral("format=metadata")));
    QVERIFY(requestTarget(server.requests().at(3)).contains(QByteArrayLiteral("format=metadata")));
}

void ProactiveGoogleSourcesTests::gmailHistoryPaginatesAndEmitsOnlyCurrentUnreadInboxMessages()
{
    ProactiveGoogleApiStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setHandler([](const QByteArray &request) {
        const QByteArray target = requestTarget(request);
        const QUrl url(QStringLiteral("http://localhost") + QString::fromLatin1(target));
        if (url.path() == QLatin1String("/gmail/v1/users/me/history")) {
            const QUrlQuery query(url);
            if (query.queryItemValue(QStringLiteral("pageToken")) == QLatin1String("page-2"))
                return qMakePair(200, QByteArrayLiteral(
                    "{\"historyId\":\"110\",\"history\":[{\"id\":\"110\",\"labelsAdded\":["
                    "{\"message\":{\"id\":\"m-hidden\"},\"labelIds\":[\"UNREAD\"]},"
                    "{\"message\":{\"id\":\"m-visible\"},\"labelIds\":[\"INBOX\",\"UNREAD\"]}]}]}"));
            return qMakePair(200, QByteArrayLiteral(
                "{\"historyId\":\"110\",\"nextPageToken\":\"page-2\",\"history\":["
                "{\"id\":\"105\",\"messagesAdded\":[{\"message\":{\"id\":\"m-new\"}}]},"
                "{\"id\":\"106\",\"labelsAdded\":[{\"message\":{\"id\":\"m-new\"},\"labelIds\":[\"UNREAD\"]}]}]}"));
        }
        if (url.path() == QLatin1String("/gmail/v1/users/me/messages/m-new"))
            return qMakePair(200, gmailMetadata(QByteArrayLiteral("[\"INBOX\",\"UNREAD\"]"),
                                                QByteArrayLiteral("m-new")));
        if (url.path() == QLatin1String("/gmail/v1/users/me/messages/m-hidden"))
            return qMakePair(200, gmailMetadata(QByteArrayLiteral("[\"UNREAD\"]"),
                                                QByteArrayLiteral("m-hidden")));
        if (url.path() == QLatin1String("/gmail/v1/users/me/messages/m-visible"))
            return qMakePair(200, gmailMetadata(QByteArrayLiteral("[\"INBOX\",\"UNREAD\"]"),
                                                QByteArrayLiteral("m-visible")));
        return qMakePair(404, QByteArrayLiteral("{}"));
    });

    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(server.baseUrl()));
    const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-04T12:00:00Z"),
                                                 Qt::ISODate).toUTC();
    const QVariantMap result = ProactiveGoogleSources::pollUsingApi(
        QStringLiteral("test-token"), scopesFor(Capability::GmailRead),
        QStringLiteral("gws-account-1"), {gmailGrant(QStringLiteral("100"))}, now, api);

    const QVariantList events = result.value(QStringLiteral("events")).toList();
    const QVariantList polls = result.value(QStringLiteral("polls")).toList();
    QCOMPARE(events.size(), 2);
    QCOMPARE(polls.size(), 1);
    QVERIFY(polls.constFirst().toMap().value(QStringLiteral("ok")).toBool());
    QCOMPARE(polls.constFirst().toMap().value(QStringLiteral("cursor")).toString(),
             QStringLiteral("110"));
    QSet<QString> dedupeKeys;
    for (const QVariant &value : events)
        dedupeKeys.insert(value.toMap().value(QStringLiteral("dedupeKey")).toString());
    const QSet<QString> expectedKeys{QStringLiteral("gmail:m-new"),
                                    QStringLiteral("gmail:m-visible")};
    QCOMPARE(dedupeKeys, expectedKeys);
    QCOMPARE(server.requests().size(), 5);
    const QByteArray secondHistoryTarget = requestTarget(server.requests().at(2));
    QVERIFY(secondHistoryTarget.contains(QByteArrayLiteral("startHistoryId=100")));
    QVERIFY(secondHistoryTarget.contains(QByteArrayLiteral("pageToken=page-2")));
}

void ProactiveGoogleSourcesTests::gmailHistoryPageCapResumesFromLastCompleteRecord()
{
    ProactiveGoogleApiStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setHandler([](const QByteArray &request) {
        const QUrl url(QStringLiteral("http://localhost")
                       + QString::fromLatin1(requestTarget(request)));
        if (url.path() != QLatin1String("/gmail/v1/users/me/history"))
            return qMakePair(404, QByteArrayLiteral("{}"));
        const QUrlQuery query(url);
        if (query.queryItemValue(QStringLiteral("startHistoryId")) == QLatin1String("55"))
            return qMakePair(200, QByteArrayLiteral(
                "{\"historyId\":\"60\",\"history\":[{\"id\":\"60\"}]}"));
        const QString pageToken = query.queryItemValue(QStringLiteral("pageToken"));
        const int page = pageToken.isEmpty() ? 1
            : pageToken.mid(QStringLiteral("page-").size()).toInt();
        const QString nextPageToken = QStringLiteral("page-%1").arg(page + 1);
        const QByteArray body = QByteArrayLiteral("{\"historyId\":\"999\",\"nextPageToken\":\"")
            + nextPageToken.toUtf8() + QByteArrayLiteral("\",\"history\":[{\"id\":\"")
            + QByteArray::number(50 + page) + QByteArrayLiteral("\"}]}" );
        return qMakePair(200, body);
    });

    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(server.baseUrl()));
    const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-04T12:00:00Z"),
                                                 Qt::ISODate).toUTC();
    const QVariantMap first = ProactiveGoogleSources::pollUsingApi(
        QStringLiteral("test-token"), scopesFor(Capability::GmailRead),
        QStringLiteral("gws-account-1"), {gmailGrant(QStringLiteral("50"))}, now, api);
    QCOMPARE(first.value(QStringLiteral("polls")).toList().constFirst().toMap()
                 .value(QStringLiteral("cursor")).toString(), QStringLiteral("55"));
    QCOMPARE(server.requests().size(), 5);
    for (int i = 0; i < 5; ++i) {
        const QUrl url(QStringLiteral("http://localhost")
                       + QString::fromLatin1(requestTarget(server.requests().at(i))));
        const QUrlQuery query(url);
        QCOMPARE(query.queryItemValue(QStringLiteral("startHistoryId")), QStringLiteral("50"));
    }

    const QVariantMap second = ProactiveGoogleSources::pollUsingApi(
        QStringLiteral("test-token"), scopesFor(Capability::GmailRead),
        QStringLiteral("gws-account-1"), {gmailGrant(QStringLiteral("55"))}, now, api);
    QCOMPARE(second.value(QStringLiteral("polls")).toList().constFirst().toMap()
                 .value(QStringLiteral("cursor")).toString(), QStringLiteral("60"));
    QCOMPARE(server.requests().size(), 6);
    const QUrl resumedUrl(QStringLiteral("http://localhost")
                          + QString::fromLatin1(requestTarget(server.requests().constLast())));
    const QUrlQuery resumedQuery(resumedUrl);
    QCOMPARE(resumedQuery.queryItemValue(QStringLiteral("startHistoryId")), QStringLiteral("55"));
    QVERIFY(resumedQuery.queryItemValue(QStringLiteral("pageToken")).isEmpty());
}

void ProactiveGoogleSourcesTests::expiredGmailHistoryCursorFallsBackToBoundedBootstrap()
{
    ProactiveGoogleApiStub server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.setHandler([](const QByteArray &request) {
        const QByteArray target = requestTarget(request);
        const QUrl url(QStringLiteral("http://localhost") + QString::fromLatin1(target));
        if (url.path() == QLatin1String("/gmail/v1/users/me/history"))
            return qMakePair(404, QByteArrayLiteral("{\"error\":{\"code\":404}}"));
        if (url.path() == QLatin1String("/gmail/v1/users/me/profile"))
            return qMakePair(200, QByteArrayLiteral("{\"historyId\":\"120\"}"));
        if (url.path() == QLatin1String("/gmail/v1/users/me/messages"))
            return qMakePair(200, QByteArrayLiteral("{\"messages\":[]}"));
        return qMakePair(404, QByteArrayLiteral("{}"));
    });

    GoogleWorkspaceApi api;
    QVERIFY(api.setApiBaseForTests(server.baseUrl()));
    const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-04T12:00:00Z"),
                                                 Qt::ISODate).toUTC();
    const QVariantMap result = ProactiveGoogleSources::pollUsingApi(
        QStringLiteral("test-token"), scopesFor(Capability::GmailRead),
        QStringLiteral("gws-account-1"), {gmailGrant(QStringLiteral("1"))}, now, api);

    const QVariantList polls = result.value(QStringLiteral("polls")).toList();
    QCOMPARE(polls.size(), 1);
    QVERIFY(polls.constFirst().toMap().value(QStringLiteral("ok")).toBool());
    QCOMPARE(polls.constFirst().toMap().value(QStringLiteral("cursor")).toString(),
             QStringLiteral("120"));
    QVERIFY(result.value(QStringLiteral("events")).toList().isEmpty());
    QCOMPARE(server.requests().size(), 3);
    QVERIFY(requestTarget(server.requests().at(0)).startsWith(
        QByteArrayLiteral("/gmail/v1/users/me/history?")));
    QVERIFY(requestTarget(server.requests().at(1)).startsWith(
        QByteArrayLiteral("/gmail/v1/users/me/profile")));
}

QTEST_GUILESS_MAIN(ProactiveGoogleSourcesTests)
#include "test_proactive_google_sources.moc"
