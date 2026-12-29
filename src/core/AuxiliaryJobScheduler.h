#pragma once

#include <QObject>
#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVector>

// Scheduler liviano para operaciones auxiliares: no dispara cron ni inicia
// procesos de inferencia. Mantiene colas por clase/recurso, prioridad, afinidad
// y reservas lógicas de dispositivo para que un worker pueda orquestar sin
// bloquear el chat/agente interactivo.
class AuxiliaryJobScheduler : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList jobs READ snapshot NOTIFY jobsChanged)
public:
    enum class JobState { Queued, Running, Completed, Failed, Cancelled };
    Q_ENUM(JobState)

    struct Job
    {
        QString id;
        QString jobClass;
        QString resourceKey;
        QString preferredDevice = QStringLiteral("auto");
        QString assignedDevice = QStringLiteral("auto");
        int minFreeVramMb = 0;
        int maxGpuUtilPct = 100;
        int maxGpuTempC = 120;
        int priority = 0;
        JobState state = JobState::Queued;
        QString detail;
        quint64 sequence = 0;
    };

    explicit AuxiliaryJobScheduler(QObject *parent = nullptr);

    Q_INVOKABLE void setClassLimit(const QString &jobClass, int limit);
    Q_INVOKABLE int classLimit(const QString &jobClass) const;

    Q_INVOKABLE QString enqueue(const QString &jobClass, const QString &resourceKey = {},
                                int priority = 0, const QString &detail = {},
                                const QString &preferredDevice = QStringLiteral("auto"),
                                int minFreeVramMb = 0, int maxGpuUtilPct = 100,
                                int maxGpuTempC = 120);
    bool startNext(QString *startedId = nullptr);
    Q_INVOKABLE QString startNextJob();
    // Claims the highest-priority compatible job. For `auto`, availableDevices
    // is an ordered preference list chosen by the caller from live telemetry.
    Q_INVOKABLE QVariantMap claimNextOnDevices(const QStringList &availableDevices,
                                                const QString &jobClassPrefix = {},
                                                const QVariantMap &freeVramMbByDevice = {});
    Q_INVOKABLE bool complete(const QString &id, bool ok = true,
                              const QString &detail = {});
    Q_INVOKABLE bool cancel(const QString &id, const QString &detail = {});

    Q_INVOKABLE QVariantList snapshot() const;
    static QString stateName(JobState state);

signals:
    void jobQueued(const QString &id);
    void jobStarted(const QString &id);
    void jobFinished(const QString &id, bool ok);
    void jobCancelled(const QString &id);
    void jobsChanged();

private:
    int runningCountForClass(const QString &jobClass) const;
    bool resourceBusy(const QString &resourceKey) const;
    int bestQueuedIndex(const QStringList &availableDevices,
                        QString *assignedDevice = nullptr,
                        const QString &jobClassPrefix = {},
                        const QVariantMap &telemetryByDevice = {}) const;
    bool deviceBusy(const QString &placement) const;
    static bool hasMemoryForPlacement(const QString &placement, int requiredFreeMb,
                                      int maxGpuUtilPct, int maxGpuTempC,
                                      const QVariantMap &telemetryByDevice);
    static bool isValidDevice(const QString &placement);
    static bool placementsOverlap(const QString &left, const QString &right);
    static QVariantMap jobMap(const Job &job);
    Job *findJob(const QString &id);
    const Job *findJob(const QString &id) const;

    QVector<Job> m_jobs;
    QHash<QString, int> m_classLimits;
    quint64 m_nextSequence = 1;
};
