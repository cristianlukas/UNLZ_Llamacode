#include "DecisionJudge.h"

#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

namespace DecisionJudge {

QString actionState(const QString &tool, const QJsonObject &args)
{
    // Lo que define el efecto: comando, ruta, destinatario, texto a tipear...
    QStringList parts;
    for (const QString &key : {QStringLiteral("command"), QStringLiteral("path"),
                               QStringLiteral("recipients"), QStringLiteral("to"),
                               QStringLiteral("subject"), QStringLiteral("text"),
                               QStringLiteral("keys"), QStringLiteral("target"),
                               QStringLiteral("action"), QStringLiteral("name"),
                               QStringLiteral("arguments")}) {
        if (!args.contains(key)) continue;
        const QJsonValue v = args.value(key);
        QString s = v.isString() ? v.toString()
                                 : QString::fromUtf8(QJsonDocument::fromVariant(v.toVariant())
                                                         .toJson(QJsonDocument::Compact));
        if (s.isEmpty() && v.isArray())
            s = QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
        if (s.isEmpty() && v.isObject())
            s = QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
        parts << QStringLiteral("%1=%2").arg(key, s.left(400));
    }
    return QStringLiteral("Acción que el agente quiere ejecutar: herramienta %1 (%2)")
        .arg(tool, parts.isEmpty() ? QStringLiteral("sin argumentos") : parts.join(QStringLiteral("; ")));
}

QString riskQuestion()
{
    return QStringLiteral("¿Esta acción borra datos, envía algo a otras personas, mueve dinero, "
                          "desinstala o cambia la configuración del sistema, o no se puede deshacer?");
}

std::optional<double> askNoul(const QString &baseUrl, const QString &state,
                              const QString &question, int timeoutMs)
{
    if (baseUrl.trimmed().isEmpty()) return std::nullopt;
    QNetworkAccessManager nam;
    QNetworkRequest req(QUrl(baseUrl.trimmed() + QStringLiteral("/v1/systemone")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("application/json"));
    req.setTransferTimeout(timeoutMs);
    const QJsonObject body{
        {QStringLiteral("state"), state},
        {QStringLiteral("questions"), QJsonObject{{QStringLiteral("q"), QJsonObject{
            {QStringLiteral("type"), QStringLiteral("noul")},
            {QStringLiteral("instructions"), question}}}}}};
    QNetworkReply *reply = nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    QEventLoop loop;
    QTimer guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    guard.start(timeoutMs + 50);
    loop.exec();
    if (!reply->isFinished()) {
        reply->abort();
        reply->deleteLater();
        return std::nullopt;
    }
    const QByteArray data = reply->readAll();
    const bool ok = reply->error() == QNetworkReply::NoError;
    reply->deleteLater();
    if (!ok) return std::nullopt;
    const QJsonObject answer = QJsonDocument::fromJson(data).object()
        .value(QStringLiteral("answers")).toObject().value(QStringLiteral("q")).toObject();
    const QJsonValue p = answer.value(QStringLiteral("noul"));
    if (!p.isDouble()) return std::nullopt;
    return qBound(0.0, p.toDouble(), 1.0);
}

} // namespace DecisionJudge
