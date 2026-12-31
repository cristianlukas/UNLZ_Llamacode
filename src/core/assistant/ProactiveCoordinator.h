#pragma once

#include <QJsonObject>
#include <QDateTime>
#include <QObject>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

// Persistent, local ledger for INGI responsibilities, authorized events,
// deterministic policy decisions and jobs. It never invokes tools itself:
// dispatch remains behind the existing agent harness and approval gates.
class ProactiveCoordinator final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(QString storageError READ storageError NOTIFY changed)
    Q_PROPERTY(bool globallyEnabled READ globallyEnabled NOTIFY changed)
    Q_PROPERTY(QVariantList responsibilities READ responsibilities NOTIFY changed)
    Q_PROPERTY(QVariantList jobs READ jobs NOTIFY changed)
public:
    explicit ProactiveCoordinator(QObject *parent = nullptr);
    explicit ProactiveCoordinator(const QString &databasePath, QObject *parent = nullptr);
    ~ProactiveCoordinator() override;

    bool ready() const { return m_ready; }
    QString storageError() const { return m_storageError; }
    bool globallyEnabled() const { return m_globalEnabled; }
    void setPrivacySuppressed(bool suppressed);
    static QString defaultDatabasePath();
    // Conservatively estimate prompt tokens as UTF-8 bytes / 2 and cap output
    // so prompt estimate + requested output never exceeds the durable job cap.
    static QVariantMap allocateTokenBudget(const QString &prompt,
                                           int requestedOutputTokens,
                                           int totalTokenBudget);

    Q_INVOKABLE QVariantList responsibilities() const;
    Q_INVOKABLE QVariantMap localFileGrantForPath(const QString &directory) const;
    // Flat, revocable view of current source grants. Account/resource identifiers
    // are exposed only to this explicit permission catalog, never to job cards.
    Q_INVOKABLE QVariantList sourceGrantCatalog() const;
    Q_INVOKABLE QVariantList jobs(int limit = 100) const;
    // Análisis de sólo lectura todavía sin terminar en responsabilidades activas.
    int pendingAnalysisCount() const;
    // Returns only original evidence for a completed, currently authorized,
    // retained read-only job. It deliberately excludes model output and URIs.
    QVariantMap personalMemoryEvidence(const QString &jobId) const;
    Q_INVOKABLE QVariantList decisions(const QString &responsibilityId, int limit = 100) const;
    Q_INVOKABLE QVariantMap createResponsibility(const QVariantMap &spec);
    Q_INVOKABLE bool setResponsibilityMode(const QString &id, const QString &mode);
    Q_INVOKABLE bool setResponsibilityPaused(const QString &id, bool paused);
    Q_INVOKABLE bool setResponsibilityDeliveryChannels(const QString &id,
                                                       const QVariantMap &channels);
    Q_INVOKABLE bool deferPendingJob(const QString &jobId, int delaySeconds = 3600);
    Q_INVOKABLE bool cancelPendingJob(const QString &jobId);
    Q_INVOKABLE bool retryQuarantinedJob(const QString &jobId);
    Q_INVOKABLE bool updateProgress(const QString &id, const QString &progress,
                                    const QString &nextAction);
    // Saves user-authored responsibility stages using optimistic versioning.
    // Advancing requires explicit precondition evidence; completion requires
    // verification criteria and evidence. These are user attestations only.
    Q_INVOKABLE bool setResponsibilityPlanStages(const QString &id,
                                                 const QVariantList &stages,
                                                 int expectedVersion);
    Q_INVOKABLE bool setResponsibilityResponsePreferences(
        const QString &id, const QVariantMap &preferences, int expectedVersion);
    Q_INVOKABLE bool setResponsibilityContextGraph(
        const QString &id, const QVariantMap &graph, int expectedVersion);
    Q_INVOKABLE bool revokeResponsibility(const QString &id, const QString &reason);
    Q_INVOKABLE bool revokeSourceGrant(const QString &responsibilityId,
                                       const QString &sourceId,
                                       const QString &accountId,
                                       const QString &resourceId);
    Q_INVOKABLE bool setGloballyEnabled(bool enabled);

    // Internal event API used by authorized source adapters. The source must
    // exactly match an enabled grant in the responsibility, including empty
    // account/resource IDs; empty values never mean "all".
    Q_INVOKABLE QVariantMap ingestEvent(const QVariantMap &event);
    QVariantList ingestAuthorizedEvent(const QVariantMap &event);
    int evaluateScheduledTriggers(const QDateTime &nowUtc);
    QVariantMap claimNextJob(const QString &ownerId, qint64 leaseMs,
                             const QString &actualComputePlacement = QStringLiteral("unknown"),
                             const QString &preferredJobId = QString());
    bool heartbeatJob(const QString &jobId, const QString &leaseToken, qint64 leaseMs);
    bool checkpointJob(const QString &jobId, const QString &leaseToken,
                       const QVariantMap &checkpoint);
    bool advanceJobCheckpoint(const QString &jobId, const QString &leaseToken,
                              const QString &phase);
    bool finishJob(const QString &jobId, const QString &leaseToken, bool ok,
                   const QString &detail = QString());
    // Retries only a queue admission failure, which happens before inference or
    // any tool can run. Three total claims are allowed before quarantine.
    bool retryQueueFullJob(const QString &jobId, const QString &leaseToken,
                           qint64 nowMs = 0);
    bool terminateJob(const QString &jobId, const QString &leaseToken,
                      const QString &state, const QString &detail);
    int recoverExpiredLeases(qint64 nowMs = 0);
    bool resolveUncertainJob(const QString &jobId, const QString &resolution,
                             const QString &evidence);
    Q_INVOKABLE QVariantMap requestApproval(const QString &responsibilityId,
                                            const QString &action, const QString &accountId,
                                            const QString &payloadHash,
                                            const QString &expiresAtUtc);
    Q_INVOKABLE bool decideApproval(const QString &approvalId, bool approve);
    bool consumeApproval(const QString &approvalId, const QString &responsibilityId,
                         const QString &action, const QString &accountId,
                         const QString &payloadHash, qint64 nowMs = 0);
    // Acciones propuestas para un trabajo, una por trabajo. La aprobación queda
    // atada al hash exacto de lo que se mostró, vence a las 24 h y sirve una vez.
    QVariantMap proposeAction(const QString &jobId, const QString &tool,
                              const QVariantMap &arguments, qint64 nowMs = 0);
    // Editar reemplaza los argumentos y pide una aprobación nueva: la anterior
    // deja de valer. También revive una propuesta vencida o revocada.
    QVariantMap editAction(const QString &actionId, const QVariantMap &arguments,
                           qint64 nowMs = 0);
    Q_INVOKABLE bool rejectAction(const QString &actionId);
    // Único camino hacia la ejecución: aprueba y consume en el acto. Devuelve
    // {ok, tool, args} o el motivo por el que no se puede ejecutar.
    QVariantMap claimAction(const QString &actionId, const QString &shownHash,
                            qint64 nowMs = 0);
    bool finishAction(const QString &actionId, bool ok, const QString &detail);
    QVariantMap actionForJob(const QString &jobId, qint64 nowMs = 0) const;
    // Quedaron a mitad de camino (cierre inesperado) desde hace minAgeMs o más.
    QStringList interruptedActions(qint64 minAgeMs, qint64 nowMs = 0) const;
    // Redacts event detail after each responsibility's retention period while
    // retaining hashed dedupe keys and minimal job state for recovery/audit.
    int redactExpiredDetails(qint64 nowMs = 0);
    bool setSourceCursor(const QString &responsibilityId, const QString &sourceId,
                         const QString &cursor, const QString &lastSuccessUtc);
    bool setSourceStatus(const QString &responsibilityId, const QString &sourceId,
                         const QString &accountId, const QString &resourceId,
                         const QString &cursor, const QString &lastSuccessUtc,
                         const QString &error);
    QVariantMap sourceCursor(const QString &responsibilityId, const QString &sourceId) const;
    bool recordDelivery(const QString &responsibilityId, const QString &eventId,
                        const QString &channel, const QString &dedupeKey,
                        const QVariantMap &payload, bool *duplicate = nullptr);
    Q_INVOKABLE bool recordJobFeedback(const QString &jobId, const QString &rating);

signals:
    void changed();
    void storageFailed(const QString &message);

private:
    QVariantMap requestActionApproval(const QString &actionId, const QString &responsibilityId,
                                      const QString &tool, const QVariantMap &arguments,
                                      qint64 nowMs);
    bool open(const QString &databasePath);
    bool initializeSchema();
    bool execute(const QString &sql, QString *error = nullptr) const;
    void setError(const QString &error);
    QJsonObject responsibilityJson(const QString &id) const;
    bool updateResponsibilityJson(const QString &id, QJsonObject spec,
                                  const QString &status, const QString &mode);
    bool authorizedSource(const QJsonObject &spec, const QString &sourceId,
                          const QString &accountId, const QString &resourceId) const;
    static bool validMode(const QString &mode);
    static bool safeEvidence(const QJsonObject &input, QJsonObject *output);
    static QString jsonText(const QJsonObject &object);
    static QJsonObject parseObject(const QString &text, bool *ok = nullptr);
    static QString newId(const QString &prefix);
    static QString utcNow();

    QSqlDatabase m_db;
    QString m_connectionName;
    QString m_databasePath;
    QString m_storageError;
    QTimer *m_retentionTimer = nullptr;
    bool m_ready = false;
    bool m_globalEnabled = false;
    bool m_privacySuppressed = false;
};
