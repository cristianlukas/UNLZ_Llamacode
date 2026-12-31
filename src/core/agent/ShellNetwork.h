#pragma once
#include <QString>
#include <QStringList>

// Corte de red para lo que el agente ejecuta sin que nadie lo apruebe. OutboundGuard
// mira el texto del comando; un script guardado y ejecutado aparte no se ve en ese
// texto, así que lo que corre código local va en un espacio de red propio: sólo
// tiene su loopback, sin internet ni los servicios de esta PC.
//
// Límite conocido: no es una jaula para malware. No tapa los sockets de archivo
// (docker, D-Bus) ni el código que corren los gestores de paquetes al instalar.
namespace ShellNetwork {

struct Plan {
    bool runsLocalCode = false;   // python x.py, ./x.sh, make, npm test, pytest...
    bool admin = false;           // con sudo: no se puede aislar
    bool leavesServer = false;    // queda corriendo al terminar el comando
};
Plan inspect(const QString &command);

// Motivo para pedir aprobación (la aprobación humana da red); vacío si puede
// correr aislado o si no hace falta aislarlo.
QString approvalReason(const QString &command, bool wantsNetwork);

// ¿Este sistema puede aislar? Linux con bwrap andando; se prueba una sola vez.
bool available();
// Programa y argumentos para correr `sh -c command` sin red y/o sin ver las rutas
// de `hiddenPaths` (archivos como vacíos, carpetas como vacías).
QStringList isolatedCommand(const QString &command, bool withoutNetwork = true,
                            const QStringList &hiddenPaths = {});
// Aviso para el modelo si la salida muestra que faltó red; vacío si no.
QString missingNetworkNote(const QString &output);

} // namespace ShellNetwork
