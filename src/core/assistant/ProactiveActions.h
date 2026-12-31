#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// Acciones que INGI puede proponer y que sólo corren con la aprobación del
// usuario. Hoy hay una: crear un recordatorio local. Funciones puras; el estado
// vive en ProactiveCoordinator y la ejecución en AppController.
namespace ProactiveActions {

inline constexpr char kReminderTool[] = "local_reminder_create";

// Pide una línea final "Acción propuesta: recordatorio | AAAA-MM-DDTHH:MM | título".
QString proposalInstruction(const QDateTime &localNow, bool english);

// La evidencia guarda las fechas en UTC. El modelo compara y copia horas, así que
// recibe hora local con zona ("12:15-03:00", no "15:15Z"). Una tarea de Google sólo
// tiene día (llega como medianoche UTC): va la fecha sola.
QVariantMap localizeEventTimes(const QVariantMap &evidence, const QString &kind);

// Horas ("HH:MM") que el evento dice de verdad, en su texto o en sus fechas. Medido:
// sin hora en el evento, el modelo a veces proponía "ahora" o una inventada.
QStringList statedTimes(const QVariantMap &localizedEvidence);

// Quita toda línea "Acción propuesta" y devuelve {tool, args} de la primera
// válida, o un mapa vacío. Lo que no se entiende, o propone una hora que no está en
// `times`, se descarta: nunca se adivina.
QVariantMap takeProposal(QString *response, const QDateTime &now, const QStringList &times);

// Deja los argumentos en forma canónica (dueAt con zona explícita, title, note)
// o devuelve un mapa vacío con el motivo. Una hora sin zona es hora local.
QVariantMap normalizeArguments(const QString &tool, const QVariantMap &arguments,
                               const QDateTime &now, QString *error = nullptr);

// SHA-256 de herramienta + argumentos canónicos: lo que el usuario ve y aprueba.
QString payloadHash(const QString &tool, const QVariantMap &arguments);
// Clave estable por propuesta: aunque la ejecución se repita, crea uno solo.
QString idempotencyKey(const QString &actionId);

} // namespace ProactiveActions
