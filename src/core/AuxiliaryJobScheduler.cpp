#include "AuxiliaryJobScheduler.h"

#include <QtGlobal>
#include <QtMath>
#include <QUuid>
#include <QVariantMap>

AuxiliaryJobScheduler::AuxiliaryJobScheduler(QObject *parent)
    : QObject(parent)
{
    m_classLimits.insert(QStringLiteral("interactive_text"), 1);
    m_classLimits.insert(QStringLiteral("agent_tool"), 2);
    m_classLimits.insert(QStringLiteral("voice"), 1);
    m_classLimits.insert(QStringLiteral("document"), 1);
    m_classLimits.insert(QStringLiteral("retrieval"), 1);
    m_classLimits.insert(QStringLiteral("verification"), 1);
    m_classLimits.insert(QStringLiteral("benchmark"), 1);
    m_classLimits.insert(QStringLiteral("background_maintenance"), 1);
}

void AuxiliaryJobScheduler::setClassLimit(const QString &jobClass, int limit)
{
    const int normalized = qMax(0, limit);
    if (m_classLimits.value(jobClass, 1) == normalized) return;
    m_classLimits.insert(jobClass, normalized);
    emit jobsChanged();
}

int AuxiliaryJobScheduler::classLimit(const QString &jobClass) const
{
    return m_classLimits.value(jobClass, 1);
}

QString AuxiliaryJobScheduler::enqueue(const QString &jobClass, const QString &resourceKey,
                                       int priority, const QString &detail,
                                       const QString &preferredDevice,
                                       int minFreeVramMb, int maxGpuUtilPct,
                                       int maxGpuTempC)
{
    const QString normalizedDevice = preferredDevice.trimmed().toLower();
    if (!isValidDevice(normalizedDevice)) return {};
    Job job;
    job.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    job.jobClass = jobClass;
    job.resourceKey = resourceKey;
    job.preferredDevice = normalizedDevice;
    job.assignedDevice = normalizedDevice == QLatin1String("auto")
        ? QStringLiteral("auto") : QString();
    job.minFreeVramMb = qBound(0, minFreeVramMb, 200000);
    job.maxGpuUtilPct = qBound(0, maxGpuUtilPct, 100);
    job.maxGpuTempC = qBound(20, maxGpuTempC, 120);
    job.priority = priority;
    job.detail = detail;
    job.sequence = m_nextSequence++;
    m_jobs.append(job);
    emit jobQueued(job.id);
    emit jobsChanged();
    return job.id;
}

bool AuxiliaryJobScheduler::startNext(QString *startedId)
{
    QString assignedDevice;
    const int index = bestQueuedIndex({}, &assignedDevice);
    if (index < 0) return false;
    m_jobs[index].state = JobState::Running;
    m_jobs[index].assignedDevice = assignedDevice;
    if (startedId) *startedId = m_jobs[index].id;
    emit jobStarted(m_jobs[index].id);
    emit jobsChanged();
    return true;
}

QVariantMap AuxiliaryJobScheduler::claimNextOnDevices(const QStringList &availableDevices,
                                                       const QString &jobClassPrefix,
                                                       const QVariantMap &telemetryByDevice)
{
    QString assignedDevice;
    const int index = bestQueuedIndex(availableDevices, &assignedDevice, jobClassPrefix,
                                      telemetryByDevice);
    if (index < 0) return {};
    m_jobs[index].state = JobState::Running;
    m_jobs[index].assignedDevice = assignedDevice;
    emit jobStarted(m_jobs[index].id);
    emit jobsChanged();
    return jobMap(m_jobs.at(index));
}

QString AuxiliaryJobScheduler::startNextJob()
{
    QString startedId;
    if (!startNext(&startedId)) return {};
    return startedId;
}

bool AuxiliaryJobScheduler::complete(const QString &id, bool ok, const QString &detail)
{
    Job *job = findJob(id);
    if (!job || job->state != JobState::Running) return false;
    job->state = ok ? JobState::Completed : JobState::Failed;
    job->detail = detail;
    emit jobFinished(id, ok);
    emit jobsChanged();
    return true;
}

bool AuxiliaryJobScheduler::cancel(const QString &id, const QString &detail)
{
    Job *job = findJob(id);
    if (!job || job->state == JobState::Completed || job->state == JobState::Failed
        || job->state == JobState::Cancelled) {
        return false;
    }
    job->state = JobState::Cancelled;
    job->detail = detail;
    emit jobCancelled(id);
    emit jobsChanged();
    return true;
}

QVariantList AuxiliaryJobScheduler::snapshot() const
{
    QVariantList rows;
    for (const Job &job : m_jobs) rows << jobMap(job);
    return rows;
}

QString AuxiliaryJobScheduler::stateName(JobState state)
{
    switch (state) {
    case JobState::Queued: return QStringLiteral("queued");
    case JobState::Running: return QStringLiteral("running");
    case JobState::Completed: return QStringLiteral("completed");
    case JobState::Failed: return QStringLiteral("failed");
    case JobState::Cancelled: return QStringLiteral("cancelled");
    }
    return QStringLiteral("unknown");
}

int AuxiliaryJobScheduler::runningCountForClass(const QString &jobClass) const
{
    int count = 0;
    for (const Job &job : m_jobs)
        if (job.state == JobState::Running && job.jobClass == jobClass)
            ++count;
    return count;
}

bool AuxiliaryJobScheduler::resourceBusy(const QString &resourceKey) const
{
    if (resourceKey.isEmpty()) return false;
    for (const Job &job : m_jobs)
        if (job.state == JobState::Running && job.resourceKey == resourceKey)
            return true;
    return false;
}

int AuxiliaryJobScheduler::bestQueuedIndex(const QStringList &availableDevices,
                                            QString *assignedDevice,
                                            const QString &jobClassPrefix,
                                            const QVariantMap &telemetryByDevice) const
{
    int best = -1;
    QString bestDevice;
    QStringList normalizedAvailable;
    for (const QString &value : availableDevices) {
        const QString device = value.trimmed().toLower();
        if (isValidDevice(device) && device != QLatin1String("auto")
            && !normalizedAvailable.contains(device))
            normalizedAvailable.append(device);
    }
    for (int i = 0; i < m_jobs.size(); ++i) {
        const Job &job = m_jobs.at(i);
        if (job.state != JobState::Queued) continue;
        if (!jobClassPrefix.isEmpty() && !job.jobClass.startsWith(jobClassPrefix)) continue;
        if (runningCountForClass(job.jobClass) >= classLimit(job.jobClass)) continue;
        if (resourceBusy(job.resourceKey)) continue;
        QString placement;
        if (job.preferredDevice == QLatin1String("auto")) {
            if (normalizedAvailable.isEmpty()) {
                placement = QStringLiteral("auto");
            } else {
                for (const QString &candidate : normalizedAvailable) {
                    if (!deviceBusy(candidate)) {
                        placement = candidate;
                        break;
                    }
                }
            }
        } else if (normalizedAvailable.contains(job.preferredDevice)
                   && !deviceBusy(job.preferredDevice)) {
            placement = job.preferredDevice;
        }
        if (placement.isEmpty()) continue;
        if (!hasMemoryForPlacement(placement, job.minFreeVramMb, job.maxGpuUtilPct,
                                   job.maxGpuTempC, telemetryByDevice))
            continue;
        if (best < 0 || job.priority > m_jobs.at(best).priority
            || (job.priority == m_jobs.at(best).priority
                && job.sequence < m_jobs.at(best).sequence)) {
            best = i;
            bestDevice = placement;
        }
    }
    if (assignedDevice) *assignedDevice = bestDevice;
    return best;
}

bool AuxiliaryJobScheduler::hasMemoryForPlacement(
    const QString &placement, int requiredFreeMb,
    int maxGpuUtilPct, int maxGpuTempC, const QVariantMap &telemetryByDevice)
{
    if (placement == QLatin1String("cpu") || placement == QLatin1String("auto"))
        return true;
    if (requiredFreeMb <= 0 && maxGpuUtilPct >= 100 && maxGpuTempC >= 120)
        return true;
    const auto hasHeadroom = [&telemetryByDevice, requiredFreeMb,
                              maxGpuUtilPct, maxGpuTempC](const QString &device) {
        const QVariantMap sample = telemetryByDevice.value(device).toMap();
        bool freeOk = false;
        const double freeMb = sample.value(QStringLiteral("freeMb")).toDouble(&freeOk);
        bool utilOk = false;
        const double utilPct = sample.value(QStringLiteral("util")).toDouble(&utilOk);
        bool tempOk = false;
        const double tempC = sample.value(QStringLiteral("tempC")).toDouble(&tempOk);
        return freeOk && qIsFinite(freeMb) && freeMb >= requiredFreeMb
            && utilOk && qIsFinite(utilPct) && utilPct >= 0.0
            && utilPct <= maxGpuUtilPct
            && tempOk && qIsFinite(tempC) && tempC >= 0.0
            && tempC <= maxGpuTempC;
    };
    if (placement == QLatin1String("gpu0")) return hasHeadroom(QStringLiteral("gpu0"));
    if (placement == QLatin1String("gpu1")) return hasHeadroom(QStringLiteral("gpu1"));
    if (placement == QLatin1String("split"))
        return hasHeadroom(QStringLiteral("gpu0")) && hasHeadroom(QStringLiteral("gpu1"));
    return false;
}

bool AuxiliaryJobScheduler::deviceBusy(const QString &placement) const
{
    for (const Job &job : m_jobs) {
        if (job.state == JobState::Running
            && placementsOverlap(job.assignedDevice, placement))
            return true;
    }
    return false;
}

bool AuxiliaryJobScheduler::isValidDevice(const QString &placement)
{
    return placement == QLatin1String("auto") || placement == QLatin1String("cpu")
        || placement == QLatin1String("gpu0") || placement == QLatin1String("gpu1")
        || placement == QLatin1String("split");
}

bool AuxiliaryJobScheduler::placementsOverlap(const QString &left, const QString &right)
{
    if (left.isEmpty() || right.isEmpty() || left == QLatin1String("auto")
        || right == QLatin1String("auto"))
        return false;
    if (left == right) return true;
    if (left == QLatin1String("split"))
        return right == QLatin1String("gpu0") || right == QLatin1String("gpu1");
    if (right == QLatin1String("split"))
        return left == QLatin1String("gpu0") || left == QLatin1String("gpu1");
    return false;
}

QVariantMap AuxiliaryJobScheduler::jobMap(const Job &job)
{
    return {
        {QStringLiteral("id"), job.id},
        {QStringLiteral("class"), job.jobClass},
        {QStringLiteral("resourceKey"), job.resourceKey},
        {QStringLiteral("preferredDevice"), job.preferredDevice},
        {QStringLiteral("assignedDevice"), job.assignedDevice},
        {QStringLiteral("minFreeVramMb"), job.minFreeVramMb},
        {QStringLiteral("maxGpuUtilPct"), job.maxGpuUtilPct},
        {QStringLiteral("maxGpuTempC"), job.maxGpuTempC},
        {QStringLiteral("priority"), job.priority},
        {QStringLiteral("state"), stateName(job.state)},
        {QStringLiteral("detail"), job.detail},
        {QStringLiteral("sequence"), QVariant::fromValue<qulonglong>(job.sequence)},
    };
}

AuxiliaryJobScheduler::Job *AuxiliaryJobScheduler::findJob(const QString &id)
{
    for (Job &job : m_jobs)
        if (job.id == id) return &job;
    return nullptr;
}

const AuxiliaryJobScheduler::Job *AuxiliaryJobScheduler::findJob(const QString &id) const
{
    for (const Job &job : m_jobs)
        if (job.id == id) return &job;
    return nullptr;
}
