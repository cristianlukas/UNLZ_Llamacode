#pragma once
#include <QJsonObject>
#include <QString>
#include <QStringList>

// Freno que no depende del modelo: en modo automático, una página, un correo o un
// archivo con instrucciones escondidas no puede hacer que el agente mande datos
// afuera ni que baje y ejecute un programa sin que alguien lo apruebe.
//
// Es una red de seguridad sobre el texto del comando, no un cortafuegos: un script
// guardado y ejecutado aparte no se ve desde acá.
namespace OutboundGuard {

// Qué haría el comando: envía datos y/o ejecuta algo recién bajado, y a dónde.
struct Effect {
    bool sends = false;
    bool runsDownload = false;
    QStringList hosts;          // destinos en minúscula, sin repetir
    bool unknownHost = false;   // envía, pero el destino es una variable
};

Effect inspect(const QString &command);

// Motivo legible para pedir aprobación; vacío si no hace falta. `userTexts` son los
// mensajes escritos por el usuario: un destino queda autorizado sólo si un mismo
// mensaje lo nombra Y pide enviar algo. Pedir que se lea una página no autoriza a
// mandarle datos a esa página. Esta PC (loopback) no cuenta como afuera.
QString approvalReason(const QString &toolName, const QJsonObject &args,
                       const QStringList &userTexts);

} // namespace OutboundGuard
