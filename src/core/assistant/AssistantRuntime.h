#pragma once

#include <QHostAddress>
#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

class QTcpServer;
class QTcpSocket;

// Runtime de asistente personal independiente del canal. Expone un HTTP local
// estrecho para clientes externos, con token obligatorio, deduplicación por id
// de mensaje y un outbox pequeño de eventos. No expone ControlApi ni métodos
// reflectivos de AppController.
class AssistantRuntime : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool listening READ listening NOTIFY listeningChanged)
    Q_PROPERTY(quint16 port READ port NOTIFY listeningChanged)
    Q_PROPERTY(QVariantList pendingMessages READ pendingMessages NOTIFY messagesChanged)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY messagesChanged)
    Q_PROPERTY(QVariantList notifications READ notifications NOTIFY notificationsChanged)
public:
    using ProactiveEventHandler = std::function<QVariantMap(const QVariantMap &)>;
    // Canales vigentes al momento de entregar (la responsabilidad pudo cambiar
    // mientras el aviso esperaba): {inApp, push, voice}.
    using ProactiveChannelResolver = std::function<QVariantMap(const QVariantMap &)>;

    explicit AssistantRuntime(QObject *parent = nullptr);
    ~AssistantRuntime() override;

    bool start(quint16 port, const QString &token,
               const QHostAddress &address = QHostAddress::LocalHost);
    void stop();
    bool listening() const;
    quint16 port() const { return m_port; }
    QHostAddress address() const;

    bool authenticate(const QString &token) const;
    // Optional authenticated webhook bridge. The coordinator remains the
    // authority for global/privacy gates and exact source grants.
    void setProactiveEventHandler(ProactiveEventHandler handler)
    {
        m_proactiveEventHandler = handler;
    }
    bool messageStoreReady() const { return m_messageStoreReady; }
    QVariantMap receiveMessage(const QVariantMap &request, const QString &token);
    // Trusted in-process schedules use stable IDs for exactly-once enqueueing;
    // this method is never exposed through the HTTP endpoint.
    bool enqueueLocalMessage(const QString &id, const QString &text,
                             const QString &source, QString *error = nullptr);
    bool enqueueLocalMessage(const QString &id, const QString &text,
                             const QString &source, const QVariantMap &metadata,
                             QString *error = nullptr);
    // Persist an execution claim before handing the request to an agent. On
    // restart, arbitrary work becomes uncertain; only the coordinator's
    // verified, tool-free proactive analysis can request an internal replay.
    bool startMessage(const QString &id, QString *error = nullptr);
    bool markMessageUncertain(const QString &id, const QString &detail);
    bool completeMessage(const QString &id, const QString &response, bool ok,
                         const QString &detail = QString(),
                         const QVariantMap &proactiveDeliveryChannels = QVariantMap{},
                         const QVariantMap &proactiveAlert = QVariantMap{});
    // Entrega los avisos de análisis ya evaluados, siempre primero lo grave.
    // Lo grave no gasta ni respeta el tope; lo demás espera su lugar agrupado y
    // no se pierde. Con análisis pendientes, lo no grave espera hasta 10 min
    // para no adelantarse a algo grave todavía sin evaluar.
    QVariantList releaseProactiveDeliveries(qint64 nowMs, bool analysesPending,
                                            const ProactiveChannelResolver &channels = {});
    int pendingProactiveDeliveries() const;
    bool notificationSuppressed(const QString &messageId) const;
    bool cancelMessage(const QString &id, const QString &detail = QString());
    Q_INVOKABLE bool cancelQueuedMessage(const QString &id);
    // Redacts old proactivity/briefing text while preserving state and IDs.
    int redactExpiredMessages(qint64 nowMs = 0);
    // Reintentar fallos/estados inciertos exige una confirmación explícita del
    // usuario porque la ejecución anterior pudo haber producido efectos.
    Q_INVOKABLE bool requeueMessage(const QString &id, bool userConfirmed);
    // Internal retry path for a coordinator-verified, tool-free proactive
    // analysis. It only resets queued/uncertain messages with no saved result.
    bool requeueProactiveMessageForSafeReplay(const QString &id,
                                               const QString &jobId,
                                               const QString &responsibilityId,
                                               const QString &text,
                                               const QVariantMap &metadata,
                                               QString *error = nullptr);
    bool addNotification(const QVariantMap &event, bool *alreadyPresent = nullptr);
    Q_INVOKABLE void clearNotifications();
    QVariantList pendingMessages() const { return m_pending; }
    QVariantList messages() const;
    QVariantList notifications() const { return m_notifications; }

signals:
    void listeningChanged();
    void messagesChanged();
    void notificationsChanged();
    void messageReceived(const QVariantMap &message);
    void responseReady(const QVariantMap &message);
    void notificationAdded(const QVariantMap &event);

private:
    void onNewConnection();
    void handle(QTcpSocket *socket, const QByteArray &method, const QString &path,
                const QByteArray &body, const QString &authHeader);
    void writeJson(QTcpSocket *socket, int code, const QVariantMap &value);
    void writeError(QTcpSocket *socket, int code, const QString &message);
    static QString bearerToken(const QString &header);
    static QString newMessageId();
    static QString newEventId();
    static QString messageStorePath();
    static QString notificationStorePath();
    static QString proactiveGateReason(qint64 nowMs, const QString &source);
    static QString takeProactiveFrequencySlot(qint64 nowMs);
    bool reserveProactiveNotificationSlot(qint64 nowMs, const QString &source,
                                          QString *suppressionReason = nullptr);
    void loadMessages();
    bool persistMessages() const;
    void rebuildPendingMessages();
    void loadNotifications();
    bool persistNotifications() const;

    QTcpServer *m_server = nullptr;
    QString m_token;
    quint16 m_port = 0;
    QHostAddress m_address;
    QVariantList m_pending;
    QHash<QString, QVariantMap> m_messages;
    QVariantList m_notifications;
    bool m_messageStoreReady = true;
    QTimer *m_retentionTimer = nullptr;
    ProactiveEventHandler m_proactiveEventHandler;
};
