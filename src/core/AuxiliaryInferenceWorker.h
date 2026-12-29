#pragma once

#include <QObject>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantMap>

class AuxiliaryJobScheduler;
class ModelRoleRegistry;
class QNetworkAccessManager;
class QNetworkReply;

// Ejecuta solicitudes auxiliares sin tocar el servidor de chat activo. Sólo
// acepta endpoints HTTP loopback configurados explícitamente por rol y nunca
// sigue redirects. La afinidad es una reserva lógica; el endpoint debe apuntar
// al servidor/modelo ya levantado en el dispositivo declarado por la persona.
class AuxiliaryInferenceWorker : public QObject
{
    Q_OBJECT
public:
    explicit AuxiliaryInferenceWorker(AuxiliaryJobScheduler *scheduler,
                                      ModelRoleRegistry *roles,
                                      QObject *parent = nullptr);

    Q_INVOKABLE QString submit(const QString &roleId, const QString &prompt);
    Q_INVOKABLE bool cancel(const QString &jobId);
    void cancelAll(const QString &reason);
    QString submitWithTokenBudget(const QString &roleId, const QString &prompt,
                                  int maxTokens);
    bool isRoleReady(const QString &roleId) const;
    QString computePlacementForRole(const QString &roleId) const;
    void setGpuTelemetry(const QVariantList &gpus, qint64 sampledAtMs);

signals:
    void jobCompleted(const QString &jobId, const QString &roleId,
                      const QString &response);
    void jobFailed(const QString &jobId, const QString &roleId,
                   const QString &reason);
    void jobRejected(const QString &roleId, const QString &reason);

private:
    struct RequestData {
        QString roleId;
        QString prompt;
        int maxTokens = 1024;
    };

    static QUrl chatCompletionsUrl(const QString &endpoint);
    bool roleReady(const QString &roleId, QVariantMap *role,
                   QUrl *url, QString *reason) const;
    QStringList availableDevices() const;
    QVariantMap currentGpuTelemetryByDevice() const;
    bool roleHasRequiredGpuHeadroom(const QVariantMap &role) const;
    void dispatch();
    void finishReply(const QString &jobId, QNetworkReply *reply);
    void abortCancelled(const QString &jobId);

    AuxiliaryJobScheduler *m_scheduler = nullptr;
    ModelRoleRegistry *m_roles = nullptr;
    QNetworkAccessManager *m_network = nullptr;
    QHash<QString, RequestData> m_pending;
    QHash<QString, QPointer<QNetworkReply>> m_replies;
    QSet<QString> m_cancelled;
    QVariantList m_gpuTelemetry;
    qint64 m_gpuTelemetrySampledAtMs = 0;
    bool m_dispatching = false;
};
