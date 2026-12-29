#include <QtTest>

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QRegularExpression>
#include <QSharedPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QVector>

#include "core/notifications/BarkPushClient.h"

class BarkPushClientTests final : public QObject
{
    Q_OBJECT
private slots:
    void validatesEndpointTransportAndPath();
    void sendsGenericOrExplicitNotificationContent();
};

void BarkPushClientTests::validatesEndpointTransportAndPath()
{
    QString error;
    QVERIFY(BarkPushClient::validateEndpoint(QStringLiteral("https://push.example/push"),
                                             &error));
    QVERIFY(error.isEmpty());
    QVERIFY(BarkPushClient::validateEndpoint(QStringLiteral("http://127.0.0.1:8080/push")));
    QVERIFY(!BarkPushClient::validateEndpoint(QStringLiteral("http://push.example/push"),
                                              &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!BarkPushClient::validateEndpoint(QStringLiteral("https://push.example/")));
    QVERIFY(!BarkPushClient::validateEndpoint(
        QStringLiteral("https://user:secret@push.example/push")));
    QVERIFY(!BarkPushClient::validateEndpoint(
        QStringLiteral("https://push.example/push?device_key=secret")));
}

void BarkPushClientTests::sendsGenericOrExplicitNotificationContent()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QVector<QJsonObject> payloads;
    connect(&server, &QTcpServer::newConnection, &server, [&]() {
        QTcpSocket *socket = server.nextPendingConnection();
        const auto buffer = QSharedPointer<QByteArray>::create();
        const auto handled = QSharedPointer<bool>::create(false);
        connect(socket, &QTcpSocket::readyRead, socket, [socket, buffer, handled, &payloads]() {
            if (*handled) return;
            *buffer += socket->readAll();
            const int headerEnd = buffer->indexOf("\r\n\r\n");
            if (headerEnd < 0) return;
            const QByteArray headers = buffer->left(headerEnd).toLower();
            const QRegularExpression lengthPattern(QStringLiteral("content-length:\\s*(\\d+)"));
            const QRegularExpressionMatch match = lengthPattern.match(
                QString::fromLatin1(headers));
            if (!match.hasMatch()) return;
            const int contentLength = match.captured(1).toInt();
            const int bodyOffset = headerEnd + 4;
            if (buffer->size() < bodyOffset + contentLength) return;
            payloads.append(QJsonDocument::fromJson(
                buffer->mid(bodyOffset, contentLength)).object());
            *handled = true;
            socket->write("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\n{}");
            socket->disconnectFromHost();
        });
    });

    BarkPushClient client;
    QSignalSpy delivered(&client, &BarkPushClient::delivered);
    QSignalSpy failed(&client, &BarkPushClient::failed);
    const QString endpoint = QStringLiteral("http://127.0.0.1:%1/push").arg(server.serverPort());
    QVERIFY(client.sendNotification(endpoint, QStringLiteral("device-secret"),
                                    QStringLiteral("Caso privado"),
                                    QStringLiteral("Hay una pericia pendiente"), false));
    QTRY_COMPARE(delivered.count(), 1);
    QCOMPARE(failed.count(), 0);
    QCOMPARE(payloads.size(), 1);
    QCOMPARE(payloads.constFirst().value(QStringLiteral("device_key")).toString(),
             QStringLiteral("device-secret"));
    QCOMPARE(payloads.constFirst().value(QStringLiteral("title")).toString(),
             QStringLiteral("LlamaCode"));
    QCOMPARE(payloads.constFirst().value(QStringLiteral("body")).toString(),
             QStringLiteral("Tenés una novedad. Abrí LlamaCode para ver el detalle."));
    QCOMPARE(payloads.constFirst().value(QStringLiteral("group")).toString(),
             QStringLiteral("LlamaCode"));

    QVERIFY(client.sendNotification(endpoint, QStringLiteral("device-secret"),
                                    QStringLiteral("Caso privado"),
                                    QStringLiteral("Hay una pericia pendiente"), true));
    QTRY_COMPARE(delivered.count(), 2);
    QCOMPARE(payloads.size(), 2);
    QCOMPARE(payloads.constLast().value(QStringLiteral("title")).toString(),
             QStringLiteral("Caso privado"));
    QCOMPARE(payloads.constLast().value(QStringLiteral("body")).toString(),
             QStringLiteral("Hay una pericia pendiente"));
}

QTEST_GUILESS_MAIN(BarkPushClientTests)
#include "test_bark_push_client.moc"
