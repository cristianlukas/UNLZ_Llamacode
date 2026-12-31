#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QString>

// Identidad de cuenta (tenant) para servidores MCP. El usuario fija en LlamaCode
// qué cuenta usa cada servidor y comparte con él una clave; nunca sale del modelo,
// de un archivo del proyecto ni de lo que diga el servidor. Cada llamada lleva un
// token firmado y sólo se acepta una respuesta que demuestre haberlo verificado.
// La autorización por recurso la aplica el servidor: ver docs/mcp-identidad.md y
// tools/mcp/llamacode_identity.py.
namespace TenantIdentity {

constexpr int kMinKeyBytes = 32;
constexpr int kTokenSeconds = 60;

struct Binding {
    bool required = false;   // el usuario fijó una cuenta para este servidor
    QString tenant;          // vacío si no se puede usar (ver error)
    QByteArray key;
    QString error;           // por qué no se puede usar
    bool valid() const { return !tenant.isEmpty() && key.size() >= kMinKeyBytes; }
};

QString newNonce();
// Token de pedido: base64url(JSON) + "." + base64url(HMAC-SHA256).
QString requestToken(const Binding &binding, const QJsonObject &principal,
                     const QString &server, const QString &tool,
                     const QJsonObject &arguments, const QString &nonce, qint64 nowSecs);
// ¿La prueba es del dueño de la clave, para este pedido y esta cuenta?
bool verifyProof(const Binding &binding, const QString &proof,
                 const QString &server, const QString &nonce);
// Los selectores de cuenta de los argumentos tienen que ser los de la cuenta fijada.
bool selectorsMatch(const QJsonObject &arguments, const QString &tenant);

} // namespace TenantIdentity
