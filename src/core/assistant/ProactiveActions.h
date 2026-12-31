#pragma once

#include <QDateTime>
#include <QString>
#include <QVariantMap>

// Acciones que INGI puede proponer y que sólo corren con la aprobación del
// usuario. Hoy hay una: crear un recordatorio local. Funciones puras; el estado
// vive en ProactiveCoordinator y la ejecución en AppController.
namespace ProactiveActions {

inline constexpr char kReminderTool[] = "local_reminder_create";

// Pide una línea final "Acción propuesta: recordatorio | AAAA-MM-DDTHH:MM | título".
QString proposalInstruction(const QDateTime &localNow, bool english);

// Quita toda línea "Acción propuesta" y devuelve {tool, args} de la primera
// válida, o un mapa vacío. Lo que no se entiende se descarta: nunca se adivina.
QVariantMap takeProposal(QString *response, const QDateTime &now);

// Deja los argumentos en forma canónica (dueAt con zona explícita, title, note)
// o devuelve un mapa vacío con el motivo. Una hora sin zona es hora local.
QVariantMap normalizeArguments(const QString &tool, const QVariantMap &arguments,
                               const QDateTime &now, QString *error = nullptr);

// SHA-256 de herramienta + argumentos canónicos: lo que el usuario ve y aprueba.
QString payloadHash(const QString &tool, const QVariantMap &arguments);
// Clave estable por propuesta: aunque la ejecución se repita, crea uno solo.
QString idempotencyKey(const QString &actionId);

} // namespace ProactiveActions
