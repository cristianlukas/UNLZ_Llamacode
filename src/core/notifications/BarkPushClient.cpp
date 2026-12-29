#include "BarkPushClient.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

namespace {
QString clipped(const QString &value, int max)
{
    return value.trimmed().left(max);
}

bool localHost(const QString &host)
{
    const QString normalized = host.trimmed().toLower();
    return normalized == QLatin1String("localhost")
        || normalized == QLatin1String("127.0.0.1")
        || normalized == QLatin1String("::1")
        || normalized == QLatin1String("[::1]");
}
} // namespace

BarkPushClient::BarkPushClient(QObject *parent)
    : QObject(parent), m_network(new QNetworkAccessManager(this))
{
}

bool BarkPushClient::validateEndpoint(const QString &rawEndpoint, QString *error)
{
    const QUrl url(rawEndpoint.trimmed(), QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || !url.userName().isEmpty()
        || !url.password().isEmpty() || !url.query().isEmpty() || !url.fragment().isEmpty()) {
        if (error) *error = QStringLiteral("Ingresá un endpoint Bark válido, sin credenciales en la URL.");
        return false;
    }
    const QString scheme = url.scheme().toLower();
    if (scheme != QLatin1String("https")
        && !(scheme == QLatin1String("http") && localHost(url.host()))) {
        if (error) *error = QStringLiteral("Bark requiere HTTPS; HTTP sólo se permite en loopback local.");
        return false;
    }
    if (!url.path().endsWith(QLatin1String("/push"))) {
        if (error) *error = QStringLiteral("El endpoint debe terminar en /push.");
        return false;
    }
    if (error) error->clear();
    return true;
}

bool BarkPushClient::sendNotification(const QString &endpoint, const QString &deviceKey,
                                      const QString &title, const QString &body,
                                      bool includeContent, QString *error)
{
    QString validationError;
    if (!validateEndpoint(endpoint, &validationError)) {
        if (error) *error = validationError;
        emit failed(validationError);
        return false;
    }
    const QString key = clipped(deviceKey, 256);
    if (key.isEmpty() || key.contains(QChar::fromLatin1('\n'))
        || key.contains(QChar::fromLatin1('\r'))) {
        const QString message = QStringLiteral("Falta una clave Bark válida.");
        if (error) *error = message;
        emit failed(message);
        return false;
    }

    const QString safeTitle = includeContent
        ? clipped(title, 180) : QStringLiteral("LlamaCode");
    const QString safeBody = includeContent
        ? clipped(body, 4096)
        : QStringLiteral("Tenés una novedad. Abrí LlamaCode para ver el detalle.");
    const QJsonObject payload{
        {QStringLiteral("device_key"), key},
        {QStringLiteral("title"), safeTitle},
        {QStringLiteral("body"), safeBody},
        {QStringLiteral("group"), QStringLiteral("LlamaCode")}};

    QNetworkRequest request{QUrl(endpoint.trimmed())};
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/json; charset=utf-8"));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    QNetworkReply *reply = m_network->post(
        request, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    reply->setReadBufferSize(4096);
    connect(reply, &QIODevice::readyRead, reply, [reply]() { reply->readAll(); });
    QTimer::singleShot(5000, reply, [reply]() {
        if (reply->isRunning()) reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool ok = reply->error() == QNetworkReply::NoError
            && status >= 200 && status < 300;
        reply->deleteLater();
        if (ok) {
            emit delivered();
        } else {
            // Do not surface response bodies, which may echo device identifiers.
            const QString safeError = status > 0
                ? QStringLiteral("El servidor Bark respondió HTTP %1.").arg(status)
                : QStringLiteral("No se pudo conectar con el servidor Bark.");
            emit failed(safeError);
        }
    });
    if (error) error->clear();
    return true;
}
