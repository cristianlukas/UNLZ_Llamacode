#pragma once

#include <QDateTime>
#include <QTimeZone>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QStringList>

namespace GoogleWorkspaceSecurity { class GoogleWorkspaceApi; }

// Ingi Proactivo: arma el "resumen del día" a partir de lo que ya leen las
// tools de Google (eventos, tareas, correos sin leer) y propone acciones.
//
// Es puro (sin red ni reloj propio) para poder testearlo. Las sugerencias son
// PROPUESTAS: llevan la tool y los argumentos que el agente pasaría, pero esa
// llamada atraviesa el gate de aprobación de siempre (las escrituras de Google
// exigen aprobación incluso en modos automáticos). Nada se ejecuta acá.
namespace ProactiveDigest {

struct Mail {
    QString from;
    QString subject;
};

struct Result {
    QString text;              // resumen legible (el agente lo dice/reformula)
    QJsonArray suggestions;    // [{kind, text, tool?, args?}]
    int upcomingEvents = 0;
    int overdueTasks = 0;
    int dueTodayTasks = 0;
    int unreadMails = 0;
    int omittedSuggestions = 0; // rechazadas hace poco: no se vuelven a proponer
};

// events: items de Calendar (start/end con dateTime o date).
// tasks: items de Tasks; cada uno puede traer "_list_id" para poder proponer
//        una actualización con el task_list_id correcto.
// unreadTotal: cantidad de no leídos (puede ser > mails.size()).
// dismissed: claves (suggestionKey) que el usuario rechazó hace poco; esas
// sugerencias no se proponen y el texto avisa cuántas se omitieron.
Result build(const QJsonArray &events, const QJsonArray &tasks,
             const QList<Mail> &mails, int unreadTotal, const QDateTime &now,
             const QSet<QString> &dismissed = {});

// Lo que corre la tool `google_daily_digest`: lee agenda (now-1h..+24h), hasta
// 5 listas de tareas y los no leídos de 2 días (cabeceras de hasta 5), y arma
// el resumen. Cada servicio es opcional: si uno falla (scope ausente, error
// HTTP) se anota y se sigue. Devuelve ok=false sólo si fallan los tres.
struct Collected {
    bool ok = false;
    QString output;   // texto para el modelo (o el error si ok=false)
    Result digest;
};
Collected collect(const GoogleWorkspaceSecurity::GoogleWorkspaceApi &api,
                  const QString &accessToken, const QStringList &grantedScopes,
                  const QDateTime &now, const QSet<QString> &dismissed = {});

// ── Sugerencias rechazadas (idea de OpenJarvis, fila 153) ─────────────────
// Sin esto, si el usuario dice "no" a "Pasar X a mañana", el resumen del día
// siguiente vuelve a proponer lo mismo (con otra fecha) todos los días. Un
// rechazo se recuerda kDismissDays días por clave estable: la tarea (task_id)
// o el recordatorio (título), no los argumentos exactos.
constexpr int kDismissDays = 7;
// Clave de una sugerencia del resumen; "" si no se recuerda (avisos informativos).
QString suggestionKey(const QJsonObject &suggestion);
// Clave de una tool call rechazada que coincide con una sugerencia: reprogramar
// una tarea (google_tasks_update con due_date) o un recordatorio local. "" si no.
QString suggestionKeyForCall(const QString &tool, const QJsonObject &args);
// AppLocalData/ingi/digest_dismissed.json
QString dismissedStorePath();
// Claves rechazadas dentro de los últimos `days` días (las viejas se ignoran).
QSet<QString> loadDismissed(const QString &path, const QDateTime &now, int days = kDismissDays);
// Anota el rechazo (y poda lo vencido). Clave vacía: no hace nada.
void recordDismissed(const QString &path, const QString &key, const QDateTime &now);

} // namespace ProactiveDigest
