#include "AuxiliaryInferenceWorker.h"

#include "AuxiliaryJobScheduler.h"
#include "ModelRoleRegistry.h"

#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QNetworkProxy>
#include <QDateTime>
#include <QRegularExpression>
#include <QUrl>
#include <QVariantMap>
#include <QTimer>
#include <QtMath>

namespace {
constexpr qsizetype kMaxPromptBytes = 64 * 1024;
constexpr qsizetype kMaxResponseBytes = 1024 * 1024;
constexpr qsizetype kMaxPendingRequests = 32;
constexpr int kRequestTimeoutMs = 180000;
constexpr qint64 kGpuTelemetryMaxAgeMs = 15000;
const QString kJobClassPrefix = QStringLiteral("model_inference:");

QString roleIdFromJob(const QVariantMap &job)
{
    const QString resource = job.value(QStringLiteral("resourceKey")).toString();
    const QString prefix = QStringLiteral("model-role:");
    return resource.startsWith(prefix) ? resource.mid(prefix.size()) : QString();
}

QString responseText(const QJsonObject &root)
{
    const QJsonArray choices = root.value(QStringLiteral("choices")).toArray();
    if (choices.isEmpty()) return {};
    const QJsonObject message = choices.first().toObject()
                                    .value(QStringLiteral("message")).toObject();
    const QJsonValue content = message.value(QStringLiteral("content"));
    if (content.isString()) return content.toString();
    if (!content.isArray()) return {};
    QString result;
    for (const QJsonValue &part : content.toArray()) {
        if (part.isString()) result += part.toString();
        else if (part.isObject()) result += part.toObject().value(QStringLiteral("text")).toString();
    }
    return result;
}
} // namespace

AuxiliaryInferenceWorker::AuxiliaryInferenceWorker(AuxiliaryJobScheduler *scheduler,
                                                   ModelRoleRegistry *roles,
                                                   QObject *parent)
    : QObject(parent),
      m_scheduler(scheduler),
      m_roles(roles),
      m_network(new QNetworkAccessManager(this))
{
    m_network->setProxy(QNetworkProxy::NoProxy);
    if (m_scheduler) {
        connect(m_scheduler, &AuxiliaryJobScheduler::jobsChanged,
                this, &AuxiliaryInferenceWorker::dispatch);
        connect(m_scheduler, &AuxiliaryJobScheduler::jobCancelled,
                this, &AuxiliaryInferenceWorker::abortCancelled);
    }
}

QString AuxiliaryInferenceWorker::submit(const QString &roleId, const QString &prompt)
{
    return submitWithTokenBudget(roleId, prompt, 1024);
}

QString AuxiliaryInferenceWorker::submitWithTokenBudget(const QString &roleId,
                                                          const QString &prompt,
                                                          int maxTokens)
{
    if (!m_scheduler || !m_roles) {
        emit jobRejected(roleId, QStringLiteral("El worker no está disponible."));
        return {};
    }
    if (m_pending.size() >= kMaxPendingRequests) {
        emit jobRejected(roleId, QStringLiteral("La cola de inferencia local está llena."));
        return {};
    }
    const QByteArray promptBytes = prompt.toUtf8();
    if (prompt.trimmed().isEmpty() || promptBytes.size() > kMaxPromptBytes) {
        emit jobRejected(roleId, QStringLiteral("El prompt está vacío o supera 64 KiB."));
        return {};
    }

    QVariantMap role;
    QUrl url;
    QString reason;
    if (!roleReady(roleId, &role, &url, &reason)) {
        emit jobRejected(roleId, reason);
        return {};
    }
    if (!roleHasRequiredGpuHeadroom(role)) {
        emit jobRejected(roleId, QStringLiteral(
            "La GPU asignada no tiene telemetría reciente o supera el límite de VRAM, uso o temperatura del rol."));
        return {};
    }

    const QString normalizedRole = role.value(QStringLiteral("id")).toString();
    const QString jobClass = kJobClassPrefix + normalizedRole;
    const int concurrency = qBound(0,
        role.value(QStringLiteral("maxConcurrency"), 1).toInt(), 128);
    if (concurrency == 0) {
        emit jobRejected(roleId, QStringLiteral("La concurrencia del rol está deshabilitada."));
        return {};
    }
    m_scheduler->setClassLimit(jobClass, concurrency);
    const QString configuredDevice = role.value(QStringLiteral("preferredDevice"),
                                                 QStringLiteral("auto")).toString();
    // `auto` no elige una GPU sin telemetría/capacidad efectiva. CPU es el
    // destino conservador; GPU0/GPU1/split requieren afinidad explícita.
    const QString preferredDevice = configuredDevice == QLatin1String("auto")
        ? QStringLiteral("cpu") : configuredDevice;
    const QString id = m_scheduler->enqueue(
        jobClass, QStringLiteral("model-role:") + normalizedRole,
        role.value(QStringLiteral("priority"), 0).toInt(),
        QStringLiteral("Solicitud local; prompt privado"), preferredDevice,
        role.value(QStringLiteral("minFreeVramMb"), 2048).toInt(),
        role.value(QStringLiteral("maxGpuUtilPct"), 95).toInt(),
        role.value(QStringLiteral("maxGpuTempC"), 85).toInt());
    if (id.isEmpty()) {
        emit jobRejected(roleId, QStringLiteral("No se pudo encolar la solicitud."));
        return {};
    }
    m_pending.insert(id, {normalizedRole, prompt, qBound(1, maxTokens, 1000000)});
    QTimer::singleShot(0, this, &AuxiliaryInferenceWorker::dispatch);
    return id;
}

bool AuxiliaryInferenceWorker::isRoleReady(const QString &roleId) const
{
    return roleReady(roleId, nullptr, nullptr, nullptr);
}

QString AuxiliaryInferenceWorker::computePlacementForRole(const QString &roleId) const
{
    QVariantMap role;
    if (!roleReady(roleId, &role, nullptr, nullptr)) return QStringLiteral("unknown");
    const QString configured = role.value(QStringLiteral("preferredDevice"),
                                           QStringLiteral("auto")).toString();
    const QString device = configured == QLatin1String("auto")
        ? QStringLiteral("cpu") : configured;
    static const QSet<QString> valid{QStringLiteral("cpu"), QStringLiteral("gpu0"),
        QStringLiteral("gpu1"), QStringLiteral("split")};
    return valid.contains(device) && roleHasRequiredGpuHeadroom(role)
        ? device : QStringLiteral("unknown");
}

void AuxiliaryInferenceWorker::setGpuTelemetry(const QVariantList &gpus, qint64 sampledAtMs)
{
    m_gpuTelemetry = gpus;
    m_gpuTelemetrySampledAtMs = sampledAtMs;
    dispatch();
}

QVariantMap AuxiliaryInferenceWorker::currentGpuTelemetryByDevice() const
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 age = now - m_gpuTelemetrySampledAtMs;
    if (m_gpuTelemetrySampledAtMs <= 0 || age < 0 || age > kGpuTelemetryMaxAgeMs)
        return {};
    QVariantMap telemetryByDevice;
    for (const QVariant &value : m_gpuTelemetry) {
        const QVariantMap gpu = value.toMap();
        const int index = gpu.value(QStringLiteral("index"), -1).toInt();
        if (index < 0 || index > 1) continue;
        bool ok = false;
        const double freeMb = gpu.value(QStringLiteral("freeMb")).toDouble(&ok);
        if (!ok || !qIsFinite(freeMb) || freeMb < 0.0) continue;
        bool utilOk = false;
        const double utilPct = gpu.value(QStringLiteral("util")).toDouble(&utilOk);
        bool tempOk = false;
        const double tempC = gpu.value(QStringLiteral("tempC")).toDouble(&tempOk);
        telemetryByDevice.insert(QStringLiteral("gpu%1").arg(index), QVariantMap{
            {QStringLiteral("freeMb"), freeMb},
            {QStringLiteral("util"), utilOk && qIsFinite(utilPct) ? utilPct : -1.0},
            {QStringLiteral("tempC"), tempOk && qIsFinite(tempC) ? tempC : -1.0}});
    }
    return telemetryByDevice;
}

bool AuxiliaryInferenceWorker::roleHasRequiredGpuHeadroom(const QVariantMap &role) const
{
    const QString configured = role.value(QStringLiteral("preferredDevice"),
                                           QStringLiteral("auto")).toString();
    const QString device = configured == QLatin1String("auto")
        ? QStringLiteral("cpu") : configured;
    if (device == QLatin1String("cpu")) return true;
    const int minimumFreeMb = qBound(0,
        role.value(QStringLiteral("minFreeVramMb"), 2048).toInt(), 200000);
    const int maxUtilPct = qBound(0,
        role.value(QStringLiteral("maxGpuUtilPct"), 95).toInt(), 100);
    const int maxTempC = qBound(20,
        role.value(QStringLiteral("maxGpuTempC"), 85).toInt(), 120);
    const QVariantMap telemetryByDevice = currentGpuTelemetryByDevice();
    const auto hasHeadroom = [&telemetryByDevice, minimumFreeMb,
                              maxUtilPct, maxTempC](const QString &key) {
        const QVariantMap sample = telemetryByDevice.value(key).toMap();
        bool freeOk = false;
        const double freeMb = sample.value(QStringLiteral("freeMb")).toDouble(&freeOk);
        bool utilOk = false;
        const double utilPct = sample.value(QStringLiteral("util")).toDouble(&utilOk);
        bool tempOk = false;
        const double tempC = sample.value(QStringLiteral("tempC")).toDouble(&tempOk);
        return freeOk && freeMb >= minimumFreeMb
            && utilOk && utilPct >= 0.0 && utilPct <= maxUtilPct
            && tempOk && tempC >= 0.0 && tempC <= maxTempC;
    };
    if (device == QLatin1String("gpu0")) return hasHeadroom(QStringLiteral("gpu0"));
    if (device == QLatin1String("gpu1")) return hasHeadroom(QStringLiteral("gpu1"));
    if (device == QLatin1String("split"))
        return hasHeadroom(QStringLiteral("gpu0")) && hasHeadroom(QStringLiteral("gpu1"));
    return false;
}

bool AuxiliaryInferenceWorker::cancel(const QString &jobId)
{
    if (!m_scheduler || !m_scheduler->cancel(jobId, QStringLiteral("Cancelado por el usuario.")))
        return false;
    return true;
}

void AuxiliaryInferenceWorker::cancelAll(const QString &reason)
{
    if (!m_scheduler) return;
    const QStringList ids = m_pending.keys();
    for (const QString &id : ids) m_scheduler->cancel(id, reason);
}

QUrl AuxiliaryInferenceWorker::chatCompletionsUrl(const QString &endpoint)
{
    const QUrl base(endpoint.trimmed(), QUrl::StrictMode);
    if (!base.isValid() || base.scheme().compare(QStringLiteral("http"), Qt::CaseInsensitive) != 0
        || !base.userInfo().isEmpty() || base.hasQuery() || base.hasFragment()
        || base.port(-1) < 1 || base.host().isEmpty())
        return {};

    QHostAddress address;
    if (!address.setAddress(base.host()) || !address.isLoopback()) return {};

    QString path = base.path();
    if (path.contains(QStringLiteral(".."))
        || !QRegularExpression(QStringLiteral("^[A-Za-z0-9._~/-]*$")).match(path).hasMatch())
        return {};
    while (path.endsWith(QLatin1Char('/'))) path.chop(1);
    if (path.endsWith(QStringLiteral("/v1/chat/completions"))) {
        // Ya es el endpoint completo.
    } else if (path.endsWith(QStringLiteral("/v1"))) {
        path += QStringLiteral("/chat/completions");
    } else {
        path += QStringLiteral("/v1/chat/completions");
    }
    QUrl result = base;
    result.setPath(path);
    return result;
}

bool AuxiliaryInferenceWorker::roleReady(const QString &roleId, QVariantMap *role,
                                         QUrl *url, QString *reason) const
{
    if (!m_roles) {
        if (reason) *reason = QStringLiteral("No hay catálogo de roles disponible.");
        return false;
    }
    const QVariantMap configured = m_roles->role(roleId);
    if (configured.isEmpty() || !configured.value(QStringLiteral("enabled"), true).toBool()) {
        if (reason) *reason = QStringLiteral("El rol no existe o está deshabilitado.");
        return false;
    }
    if (m_roles->resolveModel(roleId).trimmed().isEmpty()) {
        if (reason) *reason = QStringLiteral("El rol no tiene un modelo configurado.");
        return false;
    }
    const QUrl endpoint = chatCompletionsUrl(
        configured.value(QStringLiteral("endpoint")).toString());
    if (!endpoint.isValid()) {
        if (reason) *reason = QStringLiteral("Configurá una IP HTTP loopback literal, sin credenciales ni query.");
        return false;
    }
    if (role) *role = configured;
    if (url) *url = endpoint;
    return true;
}

QStringList AuxiliaryInferenceWorker::availableDevices() const
{
    QStringList devices;
    if (!m_roles) return devices;
    const QVariantMap telemetry = currentGpuTelemetryByDevice();
    for (const QVariant &value : m_roles->snapshot()) {
        const QVariantMap role = value.toMap();
        const QString roleId = role.value(QStringLiteral("id")).toString();
        QUrl url;
        QString reason;
        if (!roleReady(roleId, nullptr, &url, &reason)) continue;
        const QString configured = role.value(QStringLiteral("preferredDevice"),
                                               QStringLiteral("auto")).toString();
        const QString device = configured == QLatin1String("auto")
            ? QStringLiteral("cpu") : configured;
        if (device == QLatin1String("cpu") && !devices.contains(device))
            devices.append(device);
        else if ((device == QLatin1String("gpu0") || device == QLatin1String("gpu1"))
                 && telemetry.contains(device) && !devices.contains(device))
            devices.append(device);
        else if (device == QLatin1String("split") && telemetry.contains(QStringLiteral("gpu0"))
                 && telemetry.contains(QStringLiteral("gpu1")) && !devices.contains(device))
            devices.append(device);
    }
    return devices;
}

void AuxiliaryInferenceWorker::dispatch()
{
    if (m_dispatching || !m_scheduler || !m_roles || m_pending.isEmpty()) return;
    m_dispatching = true;

    // Cambios del catálogo después del enqueue fallan cerrados; no se manda el
    // prompt si el endpoint deja de cumplir la política local.
    const QStringList pendingIds = m_pending.keys();
    for (const QString &id : pendingIds) {
        if (m_replies.contains(id)) continue;
        const RequestData data = m_pending.value(id);
        QVariantMap role;
        QUrl url;
        QString reason;
        if (roleReady(data.roleId, &role, &url, &reason)) continue;
        const bool stillQueued = [&]() {
            for (const QVariant &value : m_scheduler->snapshot()) {
                const QVariantMap job = value.toMap();
                if (job.value(QStringLiteral("id")).toString() == id)
                    return job.value(QStringLiteral("state")).toString() == QLatin1String("queued");
            }
            return false;
        }();
        if (!stillQueued) continue;
        m_scheduler->cancel(id, QStringLiteral("Rol local no disponible."));
        m_pending.remove(id);
        emit jobFailed(id, data.roleId, reason);
    }

    const QStringList devices = availableDevices();
    const QVariantMap telemetryByDevice = currentGpuTelemetryByDevice();
    while (!devices.isEmpty()) {
        const QVariantMap claim = m_scheduler->claimNextOnDevices(
            devices, kJobClassPrefix, telemetryByDevice);
        if (claim.isEmpty()) break;
        const QString id = claim.value(QStringLiteral("id")).toString();
        const QString roleId = roleIdFromJob(claim);
        if (id.isEmpty() || !m_pending.contains(id)) {
            m_scheduler->complete(id, false, QStringLiteral("Solicitud auxiliar sin payload privado."));
            continue;
        }
        const RequestData data = m_pending.value(id);
        QVariantMap role;
        QUrl url;
        QString reason;
        if (roleId != data.roleId || !roleReady(roleId, &role, &url, &reason)) {
            m_scheduler->complete(id, false, QStringLiteral("Rol local no disponible."));
            m_pending.remove(id);
            emit jobFailed(id, data.roleId, reason.isEmpty()
                ? QStringLiteral("La asociación del rol cambió antes del despacho.") : reason);
            continue;
        }

        const QString model = m_roles->resolveModel(roleId);
        const QJsonObject body{
            {QStringLiteral("model"), model},
            {QStringLiteral("messages"), QJsonArray{
                QJsonObject{{QStringLiteral("role"), QStringLiteral("user")},
                            {QStringLiteral("content"), data.prompt}}}},
            {QStringLiteral("stream"), false},
            {QStringLiteral("max_tokens"), data.maxTokens},
            {QStringLiteral("temperature"), 0.6},
            {QStringLiteral("top_p"), 0.95},
            {QStringLiteral("top_k"), 20},
            {QStringLiteral("min_p"), 0.0},
            {QStringLiteral("repeat_penalty"), 1.0},
            {QStringLiteral("presence_penalty"), 0.0},
        };
        QNetworkRequest request(url);
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                             QNetworkRequest::ManualRedirectPolicy);
        request.setTransferTimeout(kRequestTimeoutMs);
        QNetworkReply *reply = m_network->post(
            request, QJsonDocument(body).toJson(QJsonDocument::Compact));
        m_replies.insert(id, reply);
        connect(reply, &QNetworkReply::readyRead, this, [this, id, reply]() {
            if (reply->bytesAvailable() <= kMaxResponseBytes) return;
            m_cancelled.insert(id);
            reply->abort();
        });
        connect(reply, &QNetworkReply::finished, this,
                [this, id, reply]() { finishReply(id, reply); });
    }
    m_dispatching = false;
}

void AuxiliaryInferenceWorker::finishReply(const QString &jobId, QNetworkReply *reply)
{
    const bool cancelled = m_cancelled.remove(jobId);
    const QByteArray bytes = cancelled ? QByteArray() : reply->readAll();
    const QNetworkReply::NetworkError networkError = reply->error();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    m_replies.remove(jobId);
    const RequestData data = m_pending.take(jobId);
    reply->deleteLater();

    if (cancelled || data.roleId.isEmpty()) {
        QTimer::singleShot(0, this, &AuxiliaryInferenceWorker::dispatch);
        return;
    }

    QString reason;
    QString response;
    if (bytes.size() > kMaxResponseBytes) {
        reason = QStringLiteral("La respuesta local supera 1 MiB.");
    } else if (status >= 400) {
        reason = QStringLiteral("El endpoint local respondió HTTP %1.").arg(status);
    } else if (networkError != QNetworkReply::NoError) {
        reason = QStringLiteral("No se pudo completar la solicitud al endpoint local.");
    } else if (status < 200 || status >= 300) {
        reason = QStringLiteral("El endpoint local respondió con un estado HTTP inválido.");
    } else {
        QJsonParseError parseError{};
        const QJsonDocument document = QJsonDocument::fromJson(bytes, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject())
            reason = QStringLiteral("El endpoint local devolvió JSON inválido.");
        else
            response = responseText(document.object());
        if (reason.isEmpty() && response.trimmed().isEmpty())
            reason = QStringLiteral("La respuesta local no contiene texto.");
    }

    if (reason.isEmpty()) {
        m_scheduler->complete(jobId, true, QStringLiteral("Respuesta local disponible."));
        emit jobCompleted(jobId, data.roleId, response);
    } else {
        m_scheduler->complete(jobId, false, reason);
        emit jobFailed(jobId, data.roleId, reason);
    }
    QTimer::singleShot(0, this, &AuxiliaryInferenceWorker::dispatch);
}

void AuxiliaryInferenceWorker::abortCancelled(const QString &jobId)
{
    m_pending.remove(jobId);
    const auto it = m_replies.constFind(jobId);
    if (it == m_replies.cend() || it.value().isNull()) return;
    m_cancelled.insert(jobId);
    it.value()->abort();
}
