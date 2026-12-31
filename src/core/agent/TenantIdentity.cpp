#include "TenantIdentity.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMessageAuthenticationCode>
#include <QUuid>

namespace TenantIdentity {
namespace {

constexpr auto kBase64 = QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals;

// El dominio separa pedidos de pruebas: devolver el token recibido no sirve de prueba.
QByteArray sign(const QByteArray &key, const QByteArray &domain, const QByteArray &payload)
{
    return QMessageAuthenticationCode::hash(domain + '.' + payload, key,
                                            QCryptographicHash::Sha256).toBase64(kBase64);
}

bool sameBytes(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size()) return false;
    int difference = 0;
    for (int i = 0; i < a.size(); ++i) difference |= a.at(i) ^ b.at(i);
    return difference == 0;
}

bool valueMatches(const QJsonValue &value, const QString &tenant)
{
    if (value.isArray()) {
        const QJsonArray entries = value.toArray();
        for (const QJsonValue &entry : entries)
            if (!valueMatches(entry, tenant)) return false;
        return !entries.isEmpty();
    }
    return value.isString() && value.toString() == tenant;
}

bool nestedMatch(const QJsonValue &value, const QString &tenant)
{
    if (value.isArray()) {
        for (const QJsonValue &entry : value.toArray())
            if (!nestedMatch(entry, tenant)) return false;
    } else if (value.isObject()) {
        return selectorsMatch(value.toObject(), tenant);
    }
    return true;
}

} // namespace

QString newNonce()
{
    return QUuid::createUuid().toString(QUuid::Id128) + QUuid::createUuid().toString(QUuid::Id128);
}

QString requestToken(const Binding &binding, const QJsonObject &principal,
                     const QString &server, const QString &tool,
                     const QJsonObject &arguments, const QString &nonce, qint64 nowSecs)
{
    if (!binding.valid()) return {};
    const QByteArray payload = QJsonDocument(QJsonObject{
        {QStringLiteral("v"), 1},
        {QStringLiteral("tenant"), binding.tenant},
        {QStringLiteral("sub"), principal.value(QStringLiteral("subjectId"))},
        {QStringLiteral("workspace"), principal.value(QStringLiteral("workspaceId"))},
        {QStringLiteral("aud"), server},
        {QStringLiteral("tool"), tool},
        // Los argumentos van adentro: un token no sirve para otra acción.
        {QStringLiteral("args"), arguments},
        {QStringLiteral("nonce"), nonce},
        {QStringLiteral("iat"), nowSecs},
        {QStringLiteral("exp"), nowSecs + kTokenSeconds}}).toJson(QJsonDocument::Compact).toBase64(kBase64);
    return QString::fromLatin1(payload + '.' + sign(binding.key, "llamacode-request-v1", payload));
}

bool verifyProof(const Binding &binding, const QString &proof,
                 const QString &server, const QString &nonce)
{
    if (!binding.valid() || nonce.isEmpty()) return false;
    const QList<QByteArray> parts = proof.toLatin1().split('.');
    if (parts.size() != 2
        || !sameBytes(parts.at(1), sign(binding.key, "llamacode-proof-v1", parts.at(0))))
        return false;
    const QJsonObject claims = QJsonDocument::fromJson(
        QByteArray::fromBase64(parts.at(0), QByteArray::Base64UrlEncoding)).object();
    return claims.value(QStringLiteral("nonce")).toString() == nonce
        && claims.value(QStringLiteral("tenant")).toString() == binding.tenant
        && claims.value(QStringLiteral("aud")).toString() == server;
}

bool selectorsMatch(const QJsonObject &arguments, const QString &tenant)
{
    for (auto it = arguments.constBegin(); it != arguments.constEnd(); ++it) {
        QString key = it.key().toLower();
        key.remove(QLatin1Char('_'));
        key.remove(QLatin1Char('-'));
        const bool selector = key == QLatin1String("tenant") || key == QLatin1String("tenantid")
            || key == QLatin1String("organizationid") || key == QLatin1String("orgid");
        if (selector ? !valueMatches(it.value(), tenant) : !nestedMatch(it.value(), tenant))
            return false;
    }
    return true;
}

} // namespace TenantIdentity
