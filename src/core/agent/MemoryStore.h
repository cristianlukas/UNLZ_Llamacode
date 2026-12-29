#pragma once
#include <QJsonArray>
#include <QString>
#include <QStringList>
#include <QVector>

// Memoria PERSISTENTE por capas para el agente. Hechos atómicos con metadata,
// guardados como JSONL en <cwd>/.llamacode/memory.jsonl (un objeto por línea).
// Convive con el memory.md legacy de proyecto, que la tool `memory` mantiene
// como espejo compatible y puede reescribir al borrar; este store es la capa
// estructurada (scope/type/confidence + recall por relevancia).
//
// Capas (scope):
//   - "session"  : contexto de la sesión actual (volátil semánticamente).
//   - "project"  : reglas, arquitectura, decisiones, paths, bugs del repo.
//   - "personal" : preferencias/estilo del usuario (transversal a proyectos).
// type: preference | decision | fact | bug | skill | other. `skill` representa
// un procedimiento reutilizable aprendido tras resolver una dificultad real.
namespace MemoryStore {

// Resultado compartido por la tool `verify_claims` y el gate de consolidación.
// coverage es la proporción de términos de la afirmación encontrados en un
// único fragmento del repo o de la memoria estructurada.
struct ClaimEvidence {
    QString claim;
    QString status;       // accredited | partial | unaccredited
    QString where;
    double coverage = 0.0;
};

// Ruta del JSONL estructurado para un cwd dado.
QString jsonlPath(const QString &cwd);
// Ruta global para hechos `personal`, compartida entre proyectos del usuario.
QString personalJsonlPath();

// Guarda un hecho atómico. 'source' = PROVENANCE (de dónde salió el hecho:
// nombre de sesión/tarea, archivo, "user", etc.); opcional. Cada hecho recibe
// un 'id' corto estable. Devuelve un mensaje de estado para la tool.
QString save(const QString &cwd, const QString &content, const QString &scope,
             const QString &type, double confidence, const QString &source,
             double importance = 0.0, double surprise = 0.0,
             const QString &verification = QString(),
             const QString &supersedes = QString(), int retentionDays = 0,
             bool mirrorLegacy = false, bool *legacyMirrorFailed = nullptr,
             const QString &idempotencyKey = QString(),
             qint64 retentionExpiresAtMs = 0,
             const QString &episodeSessionId = QString());

// Hash de sesión opaco para asociar hechos del proyecto a un episodio sin
// incluir el ID de sesión en el contenido que se recupera para el modelo.
QString episodeKeyForSession(const QString &sessionId);
// Hechos seguros y activos de consolidaciones previas del proyecto. Sólo
// devuelve campos mínimos para el agrupador CPU; `episodeKey` se elimina de
// recallFacts para no filtrarlo a prompts normales.
QJsonArray episodeFactsForGrouping(const QString &cwd, int maxRows = 128);

// Espejo legacy visible para compatibilidad. El append comparte lock con
// forget(delete), que elimina de forma atómica las líneas coincidentes.
bool appendLegacy(const QString &cwd, const QString &content,
                  const QString &timestamp,
                  const QString &scope = QStringLiteral("project"));

// Redacta hechos cuyo plazo optativo venció. Una retención ausente conserva
// compatibilidad (sin vencimiento); el borrado físico explícito sigue en forget.
// nowMs permite pruebas con reloj determinista. Devuelve filas cambiadas o -1
// si la memoria no se pudo leer/escribir con seguridad.
int redactExpired(const QString &cwd, qint64 nowMs = 0,
                  const QString &scope = QString());

// Igual que recall(), pero conserva la metadata estructurada y el score de
// selección para que los ensambladores puedan separar decisiones vigentes de
// hechos de apoyo sin volver a parsear Markdown.
QJsonArray recallFacts(const QString &cwd, const QString &query,
                       const QString &scope, int k, int tokenBudget = 4096,
                       const QString &sourcePrefix = QString());

// Recupera hechos NO obsoletos. Si query != "", rankea por solapamiento de
// keywords + sesgo por confianza y recencia; si scope != "", filtra por capa.
// Devuelve top-k formateado (markdown) con id y provenance.
// tokenBudget usa una estimación conservadora (dos bytes UTF-8 por token) y
// sourcePrefix permite aislar episodios de una responsabilidad concreta.
QString recall(const QString &cwd, const QString &query, const QString &scope, int k,
               int tokenBudget = 4096, const QString &sourcePrefix = QString());

// Verifica afirmaciones contra el repo y, por defecto, la memoria. root puede
// limitar la búsqueda a un subdirectorio; vacío usa cwd. Las consolidaciones
// deben usar includeMemory=false para evitar que un recuerdo se autocertifique.
QVector<ClaimEvidence> verifyClaims(const QString &cwd, const QStringList &claims,
                                    const QString &root = QString(), int maxFiles = 8000,
                                    bool includeMemory = true);

// Devuelve una cita literal y acotada sólo si aparece en un mensaje del usuario.
// Se usa para que la consolidación pueda guardar declaraciones del usuario sin
// aceptar una etiqueta de verificación elegida por el modelo.
QString verifiedUserQuote(const QString &quote, const QStringList &userMessages);
bool isSafeConsolidationText(const QString &text);

// OLVIDO: marca como obsoletos (o borra) los hechos que matchean 'query'
// (keywords sobre content) y/o 'scope'. mode='stale' (default, conserva
// historial) o 'delete' (reescribe el JSONL sin ellos). Devuelve estado.
QString forget(const QString &cwd, const QString &query, const QString &scope,
               const QString &mode, int *structuredChanged = nullptr,
               int *legacyLinesChanged = nullptr);

// PODA anti-bloat (penaliza el peso, no sólo premia guardar). Inspirado en el
// gate MDL de "Self-Revising Discovery Systems": un hecho se conserva sólo si su
// VALOR (confianza · recencia · tipo) compensa su COSTO (largo en chars) y no es
// redundante con otro mejor. Marca stale (default) o borra (mode='delete') los
// hechos de menor valor por encima de 'maxKeep' y los casi-duplicados. Con
// dryRun=true sólo reporta sin tocar nada. scope opcional acota la capa.
QString prune(const QString &cwd, const QString &scope, int maxKeep,
              const QString &mode, bool dryRun);

// DECAIMIENTO conservador: marca stale hechos viejos, de bajo valor y no
// protegidos por verificación/importancia/uso. dryRun sólo informa candidatos.
QString decay(const QString &cwd, const QString &scope, int maxAgeDays = 90,
              double minValue = 0.28, bool dryRun = false);

// Mantenimiento automático acotado por tiempo. Se ejecuta como máximo una vez
// por intervalo para que el recall no convierta cada consulta en una reescritura.
QString maintain(const QString &cwd, const QString &scope = QString(),
                 int intervalHours = 24);

}  // namespace MemoryStore
