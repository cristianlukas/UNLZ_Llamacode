#include "AssistantRuntime.h"
#include "ProactiveAlertPolicy.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>
#include <QRegularExpression>
#include <QSettings>
#include <QSet>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <algorithm>
#include <utility>

namespace {
constexpr int kMaxBodyBytes = 256 * 1024;
constexpr int kMaxProactiveWebhookBytes = 16 * 1024;
constexpr int kMaxPending = 128;
constexpr int kMaxNotifications = 256;
constexpr int kMaxStoredMessages = 128;
constexpr int kDefaultProactiveRetentionDays = 90;
constexpr qint64 kDayMs = 24LL * 60 * 60 * 1000;
constexpr qint64 kMaxAlertHoldMs = 10LL * 60 * 1000;
const QString kRedactedMessageText = QStringLiteral("[Contenido redactado por retención]");

QString clipped(const QString &value, int max)
{
    return value.trimmed().left(max);
}

bool constantTimeEqual(const QString &left, const QString &right)
{
    const QByteArray a = left.toUtf8();
    const QByteArray b = right.toUtf8();
    const int n = qMax(a.size(), b.size());
    unsigned char diff = static_cast<unsigned char>(a.size() ^ b.size());
    for (int i = 0; i < n; ++i) {
        const unsigned char av = i < a.size() ? static_cast<unsigned char>(a.at(i)) : 0;
        const unsigned char bv = i < b.size() ? static_cast<unsigned char>(b.at(i)) : 0;
        diff = static_cast<unsigned char>(diff | (av ^ bv));
    }
    return diff == 0;
}
} // namespace

AssistantRuntime::AssistantRuntime(QObject *parent) : QObject(parent)
{
    loadMessages();
    loadNotifications();
    if (!m_messageStoreReady || redactExpiredMessages() < 0) return;
    m_retentionTimer = new QTimer(this);
    m_retentionTimer->setInterval(6 * 60 * 60 * 1000);
    connect(m_retentionTimer, &QTimer::timeout, this, [this]() {
        if (redactExpiredMessages() < 0) {
            m_messageStoreReady = false;
            m_retentionTimer->stop();
            emit messagesChanged();
        }
    });
    m_retentionTimer->start();
}

AssistantRuntime::~AssistantRuntime()
{
    stop();
}

bool AssistantRuntime::start(quint16 port, const QString &token,
                             const QHostAddress &address)
{
    stop();
    if (port == 0 || token.trimmed().isEmpty()) return false;
    m_token = token.trimmed();
    m_address = address;
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection,
            this, &AssistantRuntime::onNewConnection);
    if (!m_server->listen(address, port)) {
        m_server->deleteLater();
        m_server = nullptr;
        m_token.clear();
        return false;
    }
    m_port = m_server->serverPort();
    emit listeningChanged();
    return true;
}

void AssistantRuntime::stop()
{
    if (m_server) {
        m_server->close();
        m_server->deleteLater();
        m_server = nullptr;
    }
    m_token.clear();
    m_port = 0;
    m_address = QHostAddress();
    emit listeningChanged();
}

bool AssistantRuntime::listening() const
{
    return m_server && m_server->isListening();
}

QHostAddress AssistantRuntime::address() const
{
    return m_server ? m_server->serverAddress() : m_address;
}

bool AssistantRuntime::authenticate(const QString &token) const
{
    return !m_token.isEmpty() && constantTimeEqual(m_token, token.trimmed());
}

QString AssistantRuntime::newMessageId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString AssistantRuntime::newEventId()
{
    return QStringLiteral("evt-")
        + QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QVariantMap AssistantRuntime::receiveMessage(const QVariantMap &request,
                                              const QString &token)
{
    if (!authenticate(token))
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("unauthorized")}};
    if (!m_messageStoreReady)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("storage_unavailable")}};
    const QString text = clipped(request.value(QStringLiteral("text")).toString(), 65536);
    if (text.isEmpty())
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("text_required")}};
    QString id = clipped(request.value(QStringLiteral("id")).toString(), 128);
    if (id.isEmpty()) id = newMessageId();

    if (m_messages.contains(id)) {
        QVariantMap duplicate = m_messages.value(id);
        duplicate[QStringLiteral("duplicate")] = true;
        duplicate[QStringLiteral("ok")] = true;
        return duplicate;
    }

    if (m_pending.size() >= kMaxPending)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("queue_full")}};

    QString prunedId;
    QVariantMap prunedMessage;
    if (m_messages.size() >= kMaxStoredMessages) {
        const QVariantList ordered = messages();
        for (const QVariant &value : ordered) {
            const QVariantMap candidate = value.toMap();
            const QString status = candidate.value(QStringLiteral("status")).toString();
            if (status != QLatin1String("completed") && status != QLatin1String("failed")
                && status != QLatin1String("cancelled"))
                continue;
            // Un aviso que todavía espera su lugar no se puede perder.
            if (candidate.value(QStringLiteral("proactiveDeliveryState")).toString()
                == QLatin1String("pending"))
                continue;
            prunedId = candidate.value(QStringLiteral("id")).toString();
            prunedMessage = candidate;
            m_messages.remove(prunedId);
            break;
        }
        if (m_messages.size() >= kMaxStoredMessages)
            return {{QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("queue_full")}};
    }

    QVariantMap message{
        {QStringLiteral("id"), id},
        {QStringLiteral("channel"), clipped(request.value(QStringLiteral("channel"))
                                               .toString(), 64)},
        {QStringLiteral("sender"), clipped(request.value(QStringLiteral("sender"))
                                              .toString(), 128)},
        {QStringLiteral("agentId"), clipped(request.value(QStringLiteral("agentId"))
                                              .toString(), 128)},
        {QStringLiteral("text"), text},
        {QStringLiteral("status"), QStringLiteral("queued")},
        {QStringLiteral("receivedAt"),
         static_cast<double>(QDateTime::currentMSecsSinceEpoch())}};
    qint64 sequence = 1;
    for (const QVariantMap &stored : m_messages)
        sequence = qMax(sequence, stored.value(QStringLiteral("sequence")).toLongLong() + 1);
    message[QStringLiteral("sequence")] = sequence;
    if (message.value(QStringLiteral("channel")).toString().isEmpty())
        message[QStringLiteral("channel")] = QStringLiteral("local");
    if (message.value(QStringLiteral("sender")).toString().isEmpty())
        message[QStringLiteral("sender")] = QStringLiteral("unknown");

    m_messages.insert(id, message);
    m_pending.append(message);
    if (!persistMessages()) {
        m_messages.remove(id);
        if (!prunedId.isEmpty()) m_messages.insert(prunedId, prunedMessage);
        rebuildPendingMessages();
        m_messageStoreReady = false;
        emit messagesChanged();
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("storage_unavailable")}};
    }
    emit messagesChanged();
    emit messageReceived(message);

    QVariantMap result = message;
    result[QStringLiteral("ok")] = true;
    return result;
}

bool AssistantRuntime::enqueueLocalMessage(const QString &rawId, const QString &rawText,
                                            const QString &rawSource, QString *error)
{
    return enqueueLocalMessage(rawId, rawText, rawSource, QVariantMap{}, error);
}

bool AssistantRuntime::enqueueLocalMessage(const QString &rawId, const QString &rawText,
                                            const QString &rawSource,
                                            const QVariantMap &metadata, QString *error)
{
    const QString id = clipped(rawId, 128);
    const QString text = clipped(rawText, 65536);
    const QString source = clipped(rawSource, 64);
    if (!m_messageStoreReady) {
        if (error) *error = QStringLiteral("storage_unavailable");
        return false;
    }
    if (id.isEmpty() || text.isEmpty() || source.isEmpty()) {
        if (error) *error = QStringLiteral("id_text_and_source_required");
        return false;
    }
    static const QSet<QString> proactiveKeys{
        QStringLiteral("proactiveJobId"), QStringLiteral("proactiveResponsibilityId"),
        QStringLiteral("proactiveWallBudgetMs"), QStringLiteral("proactiveTokenBudget"),
        QStringLiteral("proactiveInputTokenEstimate"),
        QStringLiteral("proactiveTotalTokenBudget"),
        QStringLiteral("proactiveRetentionDays"), QStringLiteral("proactiveDeliveryChannels"),
        QStringLiteral("proactiveModelRole"), QStringLiteral("proactiveComputePlacement"),
        QStringLiteral("proactiveEventTitle"), QStringLiteral("proactiveEventSummary"),
        QStringLiteral("proactiveMutedTopics"), QStringLiteral("proactiveEventTimes")};
    if (!metadata.isEmpty()) {
        if (source != QLatin1String("proactive-analysis") || metadata.size() < 2
            || metadata.size() > proactiveKeys.size()
            || !metadata.contains(QStringLiteral("proactiveJobId"))
            || !metadata.contains(QStringLiteral("proactiveResponsibilityId"))) {
            if (error) *error = QStringLiteral("metadata_not_allowed_for_source");
            return false;
        }
        for (auto it = metadata.cbegin(); it != metadata.cend(); ++it) {
            if (!proactiveKeys.contains(it.key())) {
                if (error) *error = QStringLiteral("proactive_metadata_invalid");
                return false;
            }
            if (it.key() == QLatin1String("proactiveJobId")
                || it.key() == QLatin1String("proactiveResponsibilityId")) {
                const QString value = it.value().toString().trimmed();
                if (value.isEmpty() || value.size() > 256) {
                    if (error) *error = QStringLiteral("proactive_metadata_invalid");
                    return false;
                }
                continue;
            }
            if (it.key() == QLatin1String("proactiveEventTitle")
                || it.key() == QLatin1String("proactiveEventSummary")) {
                if (it.value().metaType().id() != QMetaType::QString
                    || it.value().toString().size() > 1024) {
                    if (error) *error = QStringLiteral("proactive_metadata_invalid");
                    return false;
                }
                continue;
            }
            if (it.key() == QLatin1String("proactiveMutedTopics")
                || it.key() == QLatin1String("proactiveEventTimes")) {
                if (it.value().metaType().id() != QMetaType::QStringList
                    || it.value().toStringList().size() > 64) {
                    if (error) *error = QStringLiteral("proactive_metadata_invalid");
                    return false;
                }
                continue;
            }
            if (it.key() == QLatin1String("proactiveDeliveryChannels")) {
                if (it.value().metaType().id() != QMetaType::QVariantMap) {
                    if (error) *error = QStringLiteral("proactive_metadata_invalid");
                    return false;
                }
                const QVariantMap channels = it.value().toMap();
                static const QSet<QString> allowedChannels{
                    QStringLiteral("inApp"), QStringLiteral("push"), QStringLiteral("voice")};
                if (channels.size() != allowedChannels.size()) {
                    if (error) *error = QStringLiteral("proactive_metadata_invalid");
                    return false;
                }
                for (auto channel = channels.cbegin(); channel != channels.cend(); ++channel) {
                    if (!allowedChannels.contains(channel.key())
                        || channel.value().metaType().id() != QMetaType::Bool) {
                        if (error) *error = QStringLiteral("proactive_metadata_invalid");
                        return false;
                    }
                }
                continue;
            }
            if (it.key() == QLatin1String("proactiveModelRole")) {
                static const QSet<QString> allowedRoles{
                    QStringLiteral("proactive_analysis"), QStringLiteral("primary_agent"),
                    QStringLiteral("llama_agent_backend")};
                if (it.value().metaType().id() != QMetaType::QString
                    || !allowedRoles.contains(it.value().toString())) {
                    if (error) *error = QStringLiteral("proactive_metadata_invalid");
                    return false;
                }
                continue;
            }
            if (it.key() == QLatin1String("proactiveComputePlacement")) {
                static const QSet<QString> allowedPlacements{
                    QStringLiteral("cpu"), QStringLiteral("gpu0"), QStringLiteral("gpu1"),
                    QStringLiteral("split"), QStringLiteral("unknown")};
                if (it.value().metaType().id() != QMetaType::QString
                    || !allowedPlacements.contains(it.value().toString())) {
                    if (error) *error = QStringLiteral("proactive_metadata_invalid");
                    return false;
                }
                continue;
            }
            bool validNumber = false;
            const int number = it.value().toInt(&validNumber);
            const bool validRange = it.key() == QLatin1String("proactiveWallBudgetMs")
                ? number >= 1000 && number <= 24 * 60 * 60 * 1000
                : it.key() == QLatin1String("proactiveTokenBudget")
                    ? number >= 0 && number <= 1000000
                    : it.key() == QLatin1String("proactiveInputTokenEstimate")
                        ? number >= 0 && number <= 1000000
                        : it.key() == QLatin1String("proactiveTotalTokenBudget")
                            ? number >= 1024 && number <= 1000000
                    : number >= 1 && number <= 3650;
            if (!validNumber || !validRange) {
                if (error) *error = QStringLiteral("proactive_metadata_invalid");
                return false;
            }
        }
    }
    // A stable ID makes a crash between queue persistence and scheduler state
    // persistence safe: the next scheduler pass sees this row and does not
    // create a second run.
    if (m_messages.contains(id)) {
        if (error) error->clear();
        return true;
    }
    if (m_pending.size() >= kMaxPending) {
        if (error) *error = QStringLiteral("queue_full");
        return false;
    }

    QString prunedId;
    QVariantMap prunedMessage;
    if (m_messages.size() >= kMaxStoredMessages) {
        for (const QVariant &value : messages()) {
            const QVariantMap candidate = value.toMap();
            const QString status = candidate.value(QStringLiteral("status")).toString();
            if (status != QLatin1String("completed") && status != QLatin1String("failed")
                && status != QLatin1String("cancelled"))
                continue;
            // Un aviso que todavía espera su lugar no se puede perder.
            if (candidate.value(QStringLiteral("proactiveDeliveryState")).toString()
                == QLatin1String("pending"))
                continue;
            prunedId = candidate.value(QStringLiteral("id")).toString();
            prunedMessage = candidate;
            m_messages.remove(prunedId);
            break;
        }
        if (m_messages.size() >= kMaxStoredMessages) {
            if (error) *error = QStringLiteral("queue_full");
            return false;
        }
    }

    qint64 sequence = 1;
    for (const QVariantMap &stored : m_messages)
        sequence = qMax(sequence, stored.value(QStringLiteral("sequence")).toLongLong() + 1);
    QVariantMap message{
        {QStringLiteral("id"), id},
        {QStringLiteral("channel"), QStringLiteral("local")},
        {QStringLiteral("sender"), QStringLiteral("INGI-Charla")},
        {QStringLiteral("source"), source},
        {QStringLiteral("text"), text},
        {QStringLiteral("status"), QStringLiteral("queued")},
        {QStringLiteral("receivedAt"),
         static_cast<double>(QDateTime::currentMSecsSinceEpoch())},
        {QStringLiteral("sequence"), sequence}};
    for (auto it = metadata.cbegin(); it != metadata.cend(); ++it)
        message.insert(it.key(), it.value());
    m_messages.insert(id, message);
    m_pending.append(message);
    if (!persistMessages()) {
        m_messages.remove(id);
        if (!prunedId.isEmpty()) m_messages.insert(prunedId, prunedMessage);
        rebuildPendingMessages();
        m_messageStoreReady = false;
        emit messagesChanged();
        if (error) *error = QStringLiteral("storage_unavailable");
        return false;
    }
    emit messagesChanged();
    emit messageReceived(message);
    if (error) error->clear();
    return true;
}

bool AssistantRuntime::startMessage(const QString &id, QString *error)
{
    if (!m_messageStoreReady) {
        if (error) *error = QStringLiteral("storage_unavailable");
        return false;
    }
    auto it = m_messages.find(id);
    if (it == m_messages.end() || it->value(QStringLiteral("status")).toString()
                                      != QLatin1String("queued")) {
        if (error) *error = QStringLiteral("message_not_queued");
        return false;
    }

    const QVariantMap previous = it.value();
    it->insert(QStringLiteral("status"), QStringLiteral("running"));
    it->insert(QStringLiteral("startedAt"),
               static_cast<double>(QDateTime::currentMSecsSinceEpoch()));
    rebuildPendingMessages();
    if (!persistMessages()) {
        m_messages.insert(id, previous);
        rebuildPendingMessages();
        m_messageStoreReady = false;
        emit messagesChanged();
        if (error) *error = QStringLiteral("storage_unavailable");
        return false;
    }
    emit messagesChanged();
    if (error) error->clear();
    return true;
}

bool AssistantRuntime::markMessageUncertain(const QString &id, const QString &detail)
{
    if (!m_messageStoreReady) return false;
    const QVariantMap previous = m_messages.value(id);
    if (previous.isEmpty()
        || previous.value(QStringLiteral("status")).toString() != QLatin1String("running"))
        return false;
    QVariantMap message = previous;
    message[QStringLiteral("status")] = QStringLiteral("uncertain");
    message[QStringLiteral("detail")] = clipped(detail, 4096);
    message[QStringLiteral("uncertainAt")] =
        static_cast<double>(QDateTime::currentMSecsSinceEpoch());
    m_messages.insert(id, message);
    rebuildPendingMessages();
    if (!persistMessages()) {
        m_messages.insert(id, previous);
        rebuildPendingMessages();
        m_messageStoreReady = false;
        emit messagesChanged();
        return false;
    }
    emit messagesChanged();
    emit responseReady(message);
    addNotification({{QStringLiteral("eventId"), QStringLiteral("assistant-uncertain-%1").arg(id)},
                     {QStringLiteral("type"), QStringLiteral("assistant.message_uncertain")},
                     {QStringLiteral("messageId"), id},
                     {QStringLiteral("severity"), QStringLiteral("warning")},
                     {QStringLiteral("text"), message.value(QStringLiteral("detail"))}});
    return true;
}

bool AssistantRuntime::completeMessage(const QString &id, const QString &response,
                                       bool ok, const QString &detail,
                                       const QVariantMap &proactiveDeliveryChannels,
                                       const QVariantMap &proactiveAlert)
{
    if (!m_messageStoreReady) return false;
    if (!m_messages.contains(id)) return false;
    const QVariantMap previous = m_messages.value(id);
    if (!proactiveDeliveryChannels.isEmpty()) {
        static const QSet<QString> allowedChannels{
            QStringLiteral("inApp"), QStringLiteral("push"), QStringLiteral("voice")};
        if (previous.value(QStringLiteral("source")).toString()
            != QLatin1String("proactive-analysis")
            || proactiveDeliveryChannels.size() != allowedChannels.size())
            return false;
        for (auto it = proactiveDeliveryChannels.cbegin();
             it != proactiveDeliveryChannels.cend(); ++it) {
            if (!allowedChannels.contains(it.key())
                || it.value().metaType().id() != QMetaType::Bool)
                return false;
        }
    }
    QVariantMap message = previous;
    const QString previousStatus = message.value(QStringLiteral("status")).toString();
    if (previousStatus == QLatin1String("completed")
        || previousStatus == QLatin1String("failed")
        || previousStatus == QLatin1String("cancelled")
        || previousStatus == QLatin1String("uncertain"))
        return false;
    message[QStringLiteral("status")] = ok ? QStringLiteral("completed")
                                            : QStringLiteral("failed");
    message[QStringLiteral("response")] = clipped(response, 256 * 1024);
    if (!proactiveDeliveryChannels.isEmpty())
        message.insert(QStringLiteral("proactiveDeliveryChannels"), proactiveDeliveryChannels);
    if (!detail.trimmed().isEmpty()) message[QStringLiteral("detail")] = clipped(detail, 4096);
    message[QStringLiteral("completedAt")] =
        static_cast<double>(QDateTime::currentMSecsSinceEpoch());
    const bool deferredAlert = !proactiveAlert.isEmpty()
        && previous.value(QStringLiteral("source")).toString()
            == QLatin1String("proactive-analysis")
        && (proactiveDeliveryChannels.value(QStringLiteral("inApp")).toBool()
            || proactiveDeliveryChannels.value(QStringLiteral("push")).toBool()
            || proactiveDeliveryChannels.value(QStringLiteral("voice")).toBool());
    if (!proactiveAlert.isEmpty())
        message.insert(QStringLiteral("proactiveAlert"), proactiveAlert);
    if (deferredAlert)
        message.insert(QStringLiteral("proactiveDeliveryState"), QStringLiteral("pending"));
    m_messages.insert(id, message);
    for (int i = m_pending.size() - 1; i >= 0; --i)
        if (m_pending.at(i).toMap().value(QStringLiteral("id")).toString() == id)
            m_pending.removeAt(i);
    if (!persistMessages()) {
        m_messages.insert(id, previous);
        rebuildPendingMessages();
        m_messageStoreReady = false;
        emit messagesChanged();
        return false;
    }
    if (deferredAlert) {
        // La entrega (orden, tope y silencios) la decide releaseProactiveDeliveries.
        emit messagesChanged();
        emit responseReady(message);
        return true;
    }
    const QString source = message.value(QStringLiteral("source")).toString();
    const bool proactiveSource = source == QLatin1String("proactive-analysis")
        || source == QLatin1String("background-briefing");
    QString suppressionReason;
    const QVariantMap channels = message.value(QStringLiteral("proactiveDeliveryChannels")).toMap();
    const bool hasChannelPolicy = proactiveSource
        && message.contains(QStringLiteral("proactiveDeliveryChannels"));
    const bool inAppEnabled = !hasChannelPolicy
        || channels.value(QStringLiteral("inApp"), true).toBool();
    const bool anyChannelEnabled = !hasChannelPolicy || inAppEnabled
        || channels.value(QStringLiteral("push")).toBool()
        || channels.value(QStringLiteral("voice")).toBool();
    const bool publishNotification = !proactiveSource
        || (anyChannelEnabled
            && reserveProactiveNotificationSlot(QDateTime::currentMSecsSinceEpoch(),
                                                source, &suppressionReason));
    if (proactiveSource && !anyChannelEnabled)
        suppressionReason = QStringLiteral("delivery_channels_unavailable");
    if (proactiveSource && !publishNotification) {
        message.insert(QStringLiteral("notificationSuppressed"), true);
        message.insert(QStringLiteral("notificationSuppressedReason"),
                       suppressionReason.isEmpty() ? QStringLiteral("proactive_frequency_limit")
                                                   : suppressionReason);
        m_messages.insert(id, message);
        if (!persistMessages()) m_messageStoreReady = false;
    }
    emit messagesChanged();
    emit responseReady(message);
    if (publishNotification && inAppEnabled) {
        addNotification({{QStringLiteral("type"), QStringLiteral("assistant.reply")},
                         {QStringLiteral("messageId"), id},
                         {QStringLiteral("source"), source},
                         {QStringLiteral("severity"), ok ? QStringLiteral("info")
                                                           : QStringLiteral("error")},
                         {QStringLiteral("text"), clipped(response, 4096)}});
    }
    return true;
}

bool AssistantRuntime::notificationSuppressed(const QString &messageId) const
{
    return m_messages.value(messageId)
        .value(QStringLiteral("notificationSuppressed")).toBool();
}

QString AssistantRuntime::proactiveGateReason(qint64 nowMs, const QString &source)
{
    QSettings settings;
    const QString categoryPreferenceKey = source == QLatin1String("proactive-analysis")
        ? QStringLiteral("agent/proactiveAnalysisNotificationsEnabled")
        : source == QLatin1String("background-briefing")
            ? QStringLiteral("agent/backgroundBriefingNotificationsEnabled")
            : QString();
    if (!categoryPreferenceKey.isEmpty()
        && !settings.value(categoryPreferenceKey, true).toBool())
        return QStringLiteral("proactive_category_muted");

    const QDateTime localNow = QDateTime::fromMSecsSinceEpoch(nowMs).toLocalTime();
    const QTime localTime = localNow.time();
    const int currentMinute = localTime.hour() * 60 + localTime.minute();
    const auto isInQuietHours = [currentMinute](int startMinute, int endMinute) {
        return startMinute != endMinute
            && (startMinute < endMinute
                ? currentMinute >= startMinute && currentMinute < endMinute
                : currentMinute >= startMinute || currentMinute < endMinute);
    };
    const QString quietHoursPrefix = source == QLatin1String("proactive-analysis")
        ? QStringLiteral("agent/proactiveAnalysisQuietHours")
        : source == QLatin1String("background-briefing")
            ? QStringLiteral("agent/backgroundBriefingQuietHours")
            : QString();
    if (!quietHoursPrefix.isEmpty()
        && settings.value(quietHoursPrefix + QStringLiteral("Enabled"), false).toBool()) {
        const int startMinute = qBound(0,
            settings.value(quietHoursPrefix + QStringLiteral("StartMinute"), 22 * 60).toInt(),
            24 * 60 - 1);
        const int endMinute = qBound(0,
            settings.value(quietHoursPrefix + QStringLiteral("EndMinute"), 8 * 60).toInt(),
            24 * 60 - 1);
        if (isInQuietHours(startMinute, endMinute))
            return QStringLiteral("proactive_category_quiet_hours");
    }
    if (settings.value(QStringLiteral("agent/proactiveQuietHoursEnabled"), false).toBool()) {
        const int startMinute = qBound(0,
            settings.value(QStringLiteral("agent/proactiveQuietHoursStartMinute"), 22 * 60).toInt(),
            24 * 60 - 1);
        const int endMinute = qBound(0,
            settings.value(QStringLiteral("agent/proactiveQuietHoursEndMinute"), 8 * 60).toInt(),
            24 * 60 - 1);
        if (isInQuietHours(startMinute, endMinute))
            return QStringLiteral("proactive_quiet_hours");
    }
    return {};
}

QString AssistantRuntime::takeProactiveFrequencySlot(qint64 nowMs)
{
    constexpr qint64 dayMs = 24LL * 60 * 60 * 1000;
    const QString historyKey = QStringLiteral("agent/proactiveNotificationTimes");
    QSettings settings;
    // Al releerla del disco la lista vuelve como texto (uno solo) o lista de textos.
    // Exigir QVariantList dejaba sin avisos, salvo los graves, después de reiniciar.
    const QVariant stored = settings.value(historyKey, QVariantList{});
    const int storedType = stored.metaType().id();
    if (storedType != QMetaType::QVariantList && storedType != QMetaType::QStringList
        && storedType != QMetaType::QString) {
        return QStringLiteral("proactive_frequency_state_invalid");
    }
    const QVariantList history = storedType == QMetaType::QString
        ? (stored.toString().isEmpty() ? QVariantList{} : QVariantList{stored}) : stored.toList();
    QVariantList recentValues;
    qint64 latest = 0;
    for (const QVariant &value : history) {
        bool valid = false;
        const qint64 timestamp = value.toLongLong(&valid);
        if (!valid) return QStringLiteral("proactive_frequency_state_invalid");
        if (timestamp < nowMs - dayMs) continue;
        recentValues.append(timestamp);
        latest = qMax(latest, timestamp);
    }

    const int dailyLimit = qBound(0,
        settings.value(QStringLiteral("agent/proactiveNotificationMaxPer24h"), 6).toInt(), 100);
    const int cooldownMinutes = qBound(0,
        settings.value(QStringLiteral("agent/proactiveNotificationCooldownMinutes"), 15).toInt(),
        24 * 60);
    const bool cooldownActive = latest > 0
        && nowMs - latest < static_cast<qint64>(cooldownMinutes) * 60 * 1000;
    if (dailyLimit == 0 || recentValues.size() >= dailyLimit || cooldownActive) {
        return QStringLiteral("proactive_frequency_limit");
    }

    recentValues.append(nowMs);
    while (recentValues.size() > 128) recentValues.removeFirst();
    settings.setValue(historyKey, recentValues);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        return QStringLiteral("proactive_frequency_state_unavailable");
    }
    return {};
}

bool AssistantRuntime::reserveProactiveNotificationSlot(qint64 nowMs,
                                                        const QString &source,
                                                        QString *suppressionReason)
{
    QString reason = proactiveGateReason(nowMs, source);
    if (reason.isEmpty()) reason = takeProactiveFrequencySlot(nowMs);
    if (reason.isEmpty()) return true;
    if (suppressionReason) *suppressionReason = reason;
    QSettings settings;
    const QString suppressedKey = QStringLiteral("agent/proactiveNotificationSuppressedCount");
    settings.setValue(suppressedKey, qMax(0, settings.value(suppressedKey, 0).toInt()) + 1);
    settings.sync();
    return false;
}

int AssistantRuntime::pendingProactiveDeliveries() const
{
    int count = 0;
    for (const QVariantMap &message : m_messages)
        if (message.value(QStringLiteral("proactiveDeliveryState")).toString()
            == QLatin1String("pending"))
            ++count;
    return count;
}

QVariantList AssistantRuntime::releaseProactiveDeliveries(
    qint64 nowMs, bool analysesPending, const ProactiveChannelResolver &channelsFor)
{
    using ProactiveAlertPolicy::Level;
    if (!m_messageStoreReady) return {};
    struct Alert {
        QString id; QString title; QString text; QString topic;
        Level level = Level::Important; int score = 50; qint64 completedAt = 0;
        QVariantMap channels;
    };
    QList<Alert> alerts;
    bool changed = false;
    const auto settle = [this, &changed](const QString &id, const QString &state,
                                         const QString &reason) {
        QVariantMap message = m_messages.value(id);
        message.insert(QStringLiteral("proactiveDeliveryState"), state);
        if (!reason.isEmpty()) {
            message.insert(QStringLiteral("notificationSuppressed"), true);
            message.insert(QStringLiteral("notificationSuppressedReason"), reason);
        }
        m_messages.insert(id, message);
        changed = true;
    };

    const QString gate = proactiveGateReason(nowMs, QStringLiteral("proactive-analysis"));
    const bool nonSeriousOff = QSettings()
        .value(QStringLiteral("agent/proactiveNotificationMaxPer24h"), 6).toInt() <= 0;
    const bool categoryOff = gate == QLatin1String("proactive_category_muted");
    const QStringList topics = ProactiveAlertPolicy::mutedTopicNames();
    const QVariantList snapshot = messages();
    for (const QVariant &value : snapshot) {
        const QVariantMap message = value.toMap();
        if (message.value(QStringLiteral("proactiveDeliveryState")).toString()
            != QLatin1String("pending"))
            continue;
        const QVariantMap stored = message.value(QStringLiteral("proactiveAlert")).toMap();
        Alert alert;
        alert.id = message.value(QStringLiteral("id")).toString();
        alert.title = stored.value(QStringLiteral("title")).toString();
        alert.text = stored.value(QStringLiteral("text")).toString();
        if (alert.text.isEmpty()) alert.text = message.value(QStringLiteral("response")).toString();
        alert.level = ProactiveAlertPolicy::levelFromName(
            stored.value(QStringLiteral("level")).toString());
        alert.score = qBound(0, stored.value(QStringLiteral("score"), 50).toInt(), 100);
        alert.completedAt = message.value(QStringLiteral("completedAt")).toLongLong();
        alert.channels = channelsFor
            ? channelsFor(message)
            : message.value(QStringLiteral("proactiveDeliveryChannels")).toMap();
        // Los permisos vigentes sólo pueden recortar lo autorizado al completar.
        const QVariantMap granted = message.value(QStringLiteral("proactiveDeliveryChannels")).toMap();
        for (const QString &key : {QStringLiteral("inApp"), QStringLiteral("push"),
                                   QStringLiteral("voice")})
            alert.channels.insert(key, alert.channels.value(key).toBool()
                                           && granted.value(key).toBool());
        if (categoryOff) {
            settle(alert.id, QStringLiteral("suppressed"), gate);
            continue;
        }
        if (!alert.channels.value(QStringLiteral("inApp")).toBool()
            && !alert.channels.value(QStringLiteral("push")).toBool()
            && !alert.channels.value(QStringLiteral("voice")).toBool()) {
            settle(alert.id, QStringLiteral("suppressed"),
                   QStringLiteral("delivery_channels_unavailable"));
            continue;
        }
        // El tema se vuelve a mirar al entregar: se pudo silenciar o reactivar
        // mientras el aviso esperaba.
        // El modelo sólo puede silenciar algo leve: medido con el modelo de Charla,
        // metía cancelaciones y cambios de hora en temas ajenos. Lo importante se
        // silencia únicamente si el título nombra el tema.
        const QString classifiedTopic = stored.value(QStringLiteral("mutedTopic")).toString();
        alert.topic = alert.level == Level::Minor && topics.contains(classifiedTopic)
            ? classifiedTopic : ProactiveAlertPolicy::matchingTopic(alert.title, topics);
        if (!alert.topic.isEmpty() && alert.level != Level::Serious) {
            settle(alert.id, QStringLiteral("suppressed"), QStringLiteral("proactive_topic_muted"));
            continue;
        }
        // Tope 0 = sólo lo grave: el resto se cierra, si no se acumularía sin fin.
        if (nonSeriousOff && alert.level != Level::Serious) {
            settle(alert.id, QStringLiteral("suppressed"), QStringLiteral("proactive_frequency_limit"));
            continue;
        }
        if (!alert.topic.isEmpty())
            alert.text = ProactiveAlertPolicy::mutedSeriousPrefix(alert.topic)
                + QLatin1Char('\n') + alert.text;
        alerts.append(alert);
    }

    std::stable_sort(alerts.begin(), alerts.end(), [](const Alert &a, const Alert &b) {
        if (a.level != b.level) return a.level > b.level;
        if (a.score != b.score) return a.score > b.score;
        return a.completedAt < b.completedAt;
    });

    QVariantList deliveries;
    const auto deliver = [&](const QList<Alert> &group) {
        const Level level = group.constFirst().level;
        QVariantList items;
        QStringList inAppIds;
        QStringList lines;
        for (const Alert &alert : group) {
            items.append(QVariantMap{{QStringLiteral("messageId"), alert.id},
                                     {QStringLiteral("title"), alert.title},
                                     {QStringLiteral("text"), alert.text},
                                     {QStringLiteral("channels"), alert.channels}});
            if (!alert.channels.value(QStringLiteral("inApp")).toBool()) continue;
            inAppIds.append(alert.id);
            lines.append(alert.title.isEmpty() ? clipped(alert.text, 160) : alert.title);
        }
        const QString heading = group.size() > 1
            ? QStringLiteral("INGI: %1 avisos (%2)").arg(group.size())
                  .arg(ProactiveAlertPolicy::levelName(level))
            : (level == Level::Serious ? QStringLiteral("GRAVE: ") : QString())
                  + (group.constFirst().title.isEmpty() ? QStringLiteral("Aviso de INGI")
                                                        : group.constFirst().title);
        if (!inAppIds.isEmpty()) {
            const QString text = inAppIds.size() == 1 && group.size() == 1
                ? group.constFirst().text
                : QStringLiteral("• ") + lines.join(QStringLiteral("\n• "));
            // eventId estable: si el proceso cae antes de guardar la entrega, al
            // volver no se duplica.
            if (!addNotification({
                    {QStringLiteral("eventId"), QStringLiteral("proactive-alert-%1-%2")
                         .arg(inAppIds.constFirst()).arg(inAppIds.size())},
                    {QStringLiteral("type"), QStringLiteral("assistant.reply")},
                    {QStringLiteral("messageId"), inAppIds.constFirst()},
                    {QStringLiteral("messageIds"), inAppIds},
                    {QStringLiteral("source"), QStringLiteral("proactive-analysis")},
                    {QStringLiteral("severity"), level == Level::Serious
                         ? QStringLiteral("warning") : QStringLiteral("info")},
                    {QStringLiteral("level"), ProactiveAlertPolicy::levelName(level)},
                    {QStringLiteral("title"), heading},
                    {QStringLiteral("text"), clipped(text, 4096)}}))
                return false;
        }
        for (const Alert &alert : group) settle(alert.id, QStringLiteral("delivered"), QString());
        deliveries.append(QVariantMap{{QStringLiteral("level"), ProactiveAlertPolicy::levelName(level)},
                                      {QStringLiteral("title"), heading},
                                      {QStringLiteral("items"), items}});
        return true;
    };

    // Las pausas horarias demoran, no descartan.
    if (gate.isEmpty()) {
        bool stored = true;
        QList<Alert> rest;
        for (const Alert &alert : std::as_const(alerts)) {
            if (alert.level != Level::Serious) rest.append(alert);
            else stored = stored && deliver({alert});
        }
        qint64 oldest = nowMs;
        for (const Alert &alert : std::as_const(rest)) oldest = qMin(oldest, alert.completedAt);
        const bool hold = analysesPending && nowMs - oldest < kMaxAlertHoldMs;
        if (stored && !rest.isEmpty() && !hold && takeProactiveFrequencySlot(nowMs).isEmpty()) {
            // Un lugar por nivel: primero todo lo importante, lo leve después.
            QList<Alert> group;
            for (const Alert &alert : std::as_const(rest))
                if (alert.level == rest.constFirst().level) group.append(alert);
            deliver(group);
        }
    }
    if (changed) {
        if (!persistMessages()) m_messageStoreReady = false;
        emit messagesChanged();
    }
    return deliveries;
}

bool AssistantRuntime::cancelMessage(const QString &id, const QString &detail)
{
    return completeMessage(id, QString(), false,
                           detail.isEmpty() ? QStringLiteral("cancelled") : detail);
}

bool AssistantRuntime::cancelQueuedMessage(const QString &id)
{
    if (!m_messageStoreReady) return false;
    const QVariantMap previous = m_messages.value(id);
    if (previous.value(QStringLiteral("status")).toString() != QLatin1String("queued"))
        return false;
    QVariantMap message = previous;
    message[QStringLiteral("status")] = QStringLiteral("cancelled");
    message[QStringLiteral("detail")] = QStringLiteral("Cancelado por el usuario.");
    message[QStringLiteral("cancelledAt")] =
        static_cast<double>(QDateTime::currentMSecsSinceEpoch());
    m_messages.insert(id, message);
    rebuildPendingMessages();
    if (!persistMessages()) {
        m_messages.insert(id, previous);
        rebuildPendingMessages();
        m_messageStoreReady = false;
        emit messagesChanged();
        return false;
    }
    emit messagesChanged();
    return true;
}

int AssistantRuntime::redactExpiredMessages(qint64 nowMs)
{
    if (!m_messageStoreReady) return -1;
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    const QHash<QString, QVariantMap> previousMessages = m_messages;
    const QVariantList previousNotifications = m_notifications;
    QSet<QString> redactedIds;
    int changedMessages = 0;
    for (auto it = m_messages.begin(); it != m_messages.end(); ++it) {
        const QVariantMap previous = it.value();
        const QString source = previous.value(QStringLiteral("source")).toString();
        if (source != QLatin1String("proactive-analysis")
            && source != QLatin1String("background-briefing"))
            continue;
        const QString status = previous.value(QStringLiteral("status")).toString();
        if (status == QLatin1String("running")) continue;
        const int retentionDays = qBound(1,
            previous.value(QStringLiteral("proactiveRetentionDays"),
                           kDefaultProactiveRetentionDays).toInt(), 3650);
        const qint64 receivedAt = previous.value(QStringLiteral("receivedAt")).toLongLong();
        if (receivedAt <= 0 || now - receivedAt < retentionDays * kDayMs) continue;

        QVariantMap redacted = previous;
        redacted.insert(QStringLiteral("text"), kRedactedMessageText);
        redacted.insert(QStringLiteral("response"), QString());
        redacted.insert(QStringLiteral("detail"), QStringLiteral("expired_by_retention"));
        redacted.remove(QStringLiteral("proactiveAlert"));
        redacted.remove(QStringLiteral("proactiveEventTitle"));
        redacted.remove(QStringLiteral("proactiveEventSummary"));
        redacted.remove(QStringLiteral("proactiveEventTimes"));
        if (redacted.value(QStringLiteral("proactiveDeliveryState")).toString()
            == QLatin1String("pending"))
            redacted.insert(QStringLiteral("proactiveDeliveryState"), QStringLiteral("expired"));
        if (status == QLatin1String("queued")) {
            redacted.insert(QStringLiteral("status"), QStringLiteral("cancelled"));
            redacted.insert(QStringLiteral("cancelledAt"), static_cast<double>(now));
        }
        if (redacted == previous) continue;
        it.value() = redacted;
        redactedIds.insert(it.key());
        ++changedMessages;
    }

    QVariantList redactedNotifications = m_notifications;
    int changedNotifications = 0;
    for (QVariant &value : redactedNotifications) {
        QVariantMap notification = value.toMap();
        const QString messageId = notification.value(QStringLiteral("messageId")).toString();
        bool expired = redactedIds.contains(messageId);
        // Un aviso agrupado lista varios títulos: alcanza con que venza uno.
        for (const QString &member :
             notification.value(QStringLiteral("messageIds")).toStringList())
            expired = expired || redactedIds.contains(member);
        if (!expired) continue;
        const QString oldText = notification.value(QStringLiteral("text")).toString();
        if (oldText.isEmpty()
            || oldText == QLatin1String("Contenido eliminado por retención.")) continue;
        notification.insert(QStringLiteral("text"), QStringLiteral("Contenido eliminado por retención."));
        notification.remove(QStringLiteral("detail"));
        if (notification.contains(QStringLiteral("messageIds")))
            notification.insert(QStringLiteral("title"), QStringLiteral("Aviso de INGI"));
        value = notification;
        ++changedNotifications;
    }
    const int changedRows = changedMessages + changedNotifications;
    if (changedRows == 0) return 0;

    rebuildPendingMessages();
    m_notifications = redactedNotifications;
    if ((changedNotifications > 0 && !persistNotifications()) || !persistMessages()) {
        m_messages = previousMessages;
        m_notifications = previousNotifications;
        rebuildPendingMessages();
        m_messageStoreReady = false;
        emit messagesChanged();
        if (changedNotifications > 0) emit notificationsChanged();
        return -1;
    }
    emit messagesChanged();
    if (changedNotifications > 0) emit notificationsChanged();
    return changedRows;
}

bool AssistantRuntime::requeueMessage(const QString &id, bool userConfirmed)
{
    if (!m_messageStoreReady || !userConfirmed || m_pending.size() >= kMaxPending)
        return false;
    const QVariantMap previous = m_messages.value(id);
    const QString status = previous.value(QStringLiteral("status")).toString();
    if (previous.isEmpty() || (status != QLatin1String("failed")
                               && status != QLatin1String("uncertain")))
        return false;
    QVariantMap message = previous;
    message[QStringLiteral("status")] = QStringLiteral("queued");
    message[QStringLiteral("retryCount")] = previous.value(QStringLiteral("retryCount")).toInt() + 1;
    message[QStringLiteral("retryQueuedAt")] =
        static_cast<double>(QDateTime::currentMSecsSinceEpoch());
    for (const QString &key : {QStringLiteral("response"), QStringLiteral("detail"),
                               QStringLiteral("startedAt"), QStringLiteral("completedAt"),
                               QStringLiteral("uncertainAt"), QStringLiteral("recoveredAt"),
                               QStringLiteral("cancelledAt")})
        message.remove(key);
    m_messages.insert(id, message);
    rebuildPendingMessages();
    if (!persistMessages()) {
        m_messages.insert(id, previous);
        rebuildPendingMessages();
        m_messageStoreReady = false;
        emit messagesChanged();
        return false;
    }
    emit messagesChanged();
    emit messageReceived(message);
    return true;
}

bool AssistantRuntime::requeueProactiveMessageForSafeReplay(
    const QString &id, const QString &jobId, const QString &responsibilityId,
    const QString &text, const QVariantMap &metadata, QString *error)
{
    if (!m_messageStoreReady || id.trimmed().isEmpty() || jobId.trimmed().isEmpty()
        || responsibilityId.trimmed().isEmpty() || text.trimmed().isEmpty()
        || id.trimmed() != QStringLiteral("proactive-%1").arg(jobId.trimmed())
        || metadata.value(QStringLiteral("proactiveJobId")).toString() != jobId.trimmed()
        || metadata.value(QStringLiteral("proactiveResponsibilityId")).toString()
            != responsibilityId.trimmed()) {
        if (error) *error = QStringLiteral("safe_replay_invalid");
        return false;
    }
    const QVariantMap previous = m_messages.value(id);
    const QString status = previous.value(QStringLiteral("status")).toString();
    const QVariant savedResponse = previous.value(QStringLiteral("response"));
    const bool noSavedResult = !previous.contains(QStringLiteral("response"))
        || (savedResponse.metaType().id() == QMetaType::QString
            && savedResponse.toString().isEmpty());
    if (previous.isEmpty()
        || previous.value(QStringLiteral("source")).toString()
            != QLatin1String("proactive-analysis")
        || previous.value(QStringLiteral("proactiveJobId")).toString() != jobId
        || previous.value(QStringLiteral("proactiveResponsibilityId")).toString()
            != responsibilityId
        || (status != QLatin1String("queued") && status != QLatin1String("uncertain"))
        || !noSavedResult) {
        if (error) *error = QStringLiteral("safe_replay_message_state_rejected");
        return false;
    }

    m_messages.remove(id);
    rebuildPendingMessages();
    if (enqueueLocalMessage(id, text, QStringLiteral("proactive-analysis"), metadata, error))
        return true;

    m_messages.insert(id, previous);
    rebuildPendingMessages();
    if (m_messageStoreReady) persistMessages();
    emit messagesChanged();
    return false;
}

bool AssistantRuntime::addNotification(const QVariantMap &event, bool *alreadyPresent)
{
    if (alreadyPresent) *alreadyPresent = false;
    QVariantMap copy = event;
    if (copy.value(QStringLiteral("eventId")).toString().isEmpty())
        copy[QStringLiteral("eventId")] = newEventId();
    const QString eventId = copy.value(QStringLiteral("eventId")).toString();
    for (const QVariant &existing : std::as_const(m_notifications)) {
        if (existing.toMap().value(QStringLiteral("eventId")).toString() != eventId) continue;
        if (alreadyPresent) *alreadyPresent = true;
        return true;
    }
    if (copy.value(QStringLiteral("createdAt")).isNull())
        copy[QStringLiteral("createdAt")] =
            static_cast<double>(QDateTime::currentMSecsSinceEpoch());
    const QVariantList previous = m_notifications;
    m_notifications.append(copy);
    while (m_notifications.size() > kMaxNotifications)
        m_notifications.removeFirst();
    if (!persistNotifications()) {
        m_notifications = previous;
        return false;
    }
    emit notificationsChanged();
    emit notificationAdded(copy);
    return true;
}

void AssistantRuntime::clearNotifications()
{
    if (m_notifications.isEmpty()) return;
    m_notifications.clear();
    persistNotifications();
    emit notificationsChanged();
}

QString AssistantRuntime::notificationStorePath()
{
    QString root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (root.isEmpty()) root = QDir::homePath() + QStringLiteral("/.llamacode");
    QDir().mkpath(root);
    return QDir(root).filePath(QStringLiteral("assistant-events.json"));
}

QString AssistantRuntime::messageStorePath()
{
    QString root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (root.isEmpty()) root = QDir::homePath() + QStringLiteral("/.llamacode");
    QDir().mkpath(root);
    return QDir(root).filePath(QStringLiteral("assistant-messages.json"));
}

QVariantList AssistantRuntime::messages() const
{
    QVariantList result;
    result.reserve(m_messages.size());
    for (const QVariantMap &message : m_messages)
        result.append(message);
    std::sort(result.begin(), result.end(), [](const QVariant &left, const QVariant &right) {
        const QVariantMap a = left.toMap();
        const QVariantMap b = right.toMap();
        const qint64 aSequence = a.value(QStringLiteral("sequence")).toLongLong();
        const qint64 bSequence = b.value(QStringLiteral("sequence")).toLongLong();
        if (aSequence != bSequence) return aSequence < bSequence;
        if (a.value(QStringLiteral("receivedAt")).toDouble()
            != b.value(QStringLiteral("receivedAt")).toDouble())
            return a.value(QStringLiteral("receivedAt")).toDouble()
                < b.value(QStringLiteral("receivedAt")).toDouble();
        return a.value(QStringLiteral("id")).toString() < b.value(QStringLiteral("id")).toString();
    });
    return result;
}

void AssistantRuntime::rebuildPendingMessages()
{
    m_pending.clear();
    for (const QVariant &value : messages()) {
        const QVariantMap message = value.toMap();
        if (message.value(QStringLiteral("status")).toString() == QLatin1String("queued"))
            m_pending.append(message);
    }
}

void AssistantRuntime::loadMessages()
{
    const QString path = messageStorePath();
    if (!QFile::exists(path)) return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024 * 1024) {
        m_messageStoreReady = false;
        return;
    }
    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    // Abajo se vuelve a guardar si había algo en marcha: en Windows no se puede
    // reemplazar un archivo abierto y el almacén quedaba inutilizado.
    file.close();
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        m_messageStoreReady = false;
        return;
    }
    const QJsonObject root = document.object();
    if (root.value(QStringLiteral("version")).toInt() != 1
        || !root.value(QStringLiteral("messages")).isArray()
        || root.value(QStringLiteral("messages")).toArray().size() > kMaxStoredMessages) {
        m_messageStoreReady = false;
        return;
    }

    bool recovered = false;
    qint64 nextSequence = 1;
    QHash<QString, QVariantMap> loaded;
    int pendingCount = 0;
    const QSet<QString> validStatuses{
        QStringLiteral("queued"), QStringLiteral("running"), QStringLiteral("completed"),
        QStringLiteral("failed"), QStringLiteral("cancelled"), QStringLiteral("uncertain")};
    for (const QJsonValue &value : root.value(QStringLiteral("messages")).toArray()) {
        if (!value.isObject()) {
            m_messageStoreReady = false;
            return;
        }
        QVariantMap message = value.toObject().toVariantMap();
        const QString id = message.value(QStringLiteral("id")).toString().trimmed();
        const QString status = message.value(QStringLiteral("status")).toString();
        if (id.isEmpty() || message.value(QStringLiteral("text")).toString().isEmpty()
            || !validStatuses.contains(status) || loaded.contains(id)) {
            m_messageStoreReady = false;
            return;
        }
        if (status == QLatin1String("queued") && ++pendingCount > kMaxPending) {
            m_messageStoreReady = false;
            return;
        }
        qint64 sequence = message.value(QStringLiteral("sequence")).toLongLong();
        if (sequence <= 0) {
            sequence = nextSequence;
            message[QStringLiteral("sequence")] = sequence;
            recovered = true;
        }
        nextSequence = qMax(nextSequence, sequence + 1);
        if (status == QLatin1String("running")) {
            message[QStringLiteral("status")] = QStringLiteral("uncertain");
            message[QStringLiteral("detail")] =
                QStringLiteral("LlamaCode se cerró durante la ejecución. Revisá el resultado antes de repetirla.");
            message[QStringLiteral("recoveredAt")] =
                static_cast<double>(QDateTime::currentMSecsSinceEpoch());
            recovered = true;
        }
        loaded.insert(id, message);
    }
    m_messages = loaded;
    rebuildPendingMessages();
    if (recovered && !persistMessages()) m_messageStoreReady = false;
}

bool AssistantRuntime::persistMessages() const
{
    QJsonArray array;
    for (const QVariant &value : messages())
        array.append(QJsonObject::fromVariantMap(value.toMap()));
    QSaveFile file(messageStorePath());
    if (!file.open(QIODevice::WriteOnly)) return false;
    const QJsonObject root{{QStringLiteral("version"), 1},
                           {QStringLiteral("messages"), array}};
    const QByteArray encoded = QJsonDocument(root).toJson(QJsonDocument::Compact);
    return file.write(encoded) == encoded.size() && file.commit();
}

void AssistantRuntime::loadNotifications()
{
    QFile file(notificationStorePath());
    if (!file.open(QIODevice::ReadOnly)) return;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isArray()) return;
    for (const QJsonValue &value : document.array()) {
        if (value.isObject()) m_notifications.append(value.toObject().toVariantMap());
    }
    while (m_notifications.size() > kMaxNotifications)
        m_notifications.removeFirst();
}

bool AssistantRuntime::persistNotifications() const
{
    QJsonArray array;
    for (const QVariant &value : m_notifications)
        array.append(QJsonObject::fromVariantMap(value.toMap()));
    QSaveFile file(notificationStorePath());
    if (!file.open(QIODevice::WriteOnly)) return false;
    const QByteArray encoded = QJsonDocument(array).toJson(QJsonDocument::Compact);
    return file.write(encoded) == encoded.size() && file.commit();
}

QString AssistantRuntime::bearerToken(const QString &header)
{
    const QString value = header.trimmed();
    if (value.startsWith(QLatin1String("Bearer "), Qt::CaseInsensitive))
        return value.mid(7).trimmed();
    return value;
}

void AssistantRuntime::onNewConnection()
{
    while (m_server && m_server->hasPendingConnections()) {
        QTcpSocket *socket = m_server->nextPendingConnection();
        connect(socket, &QTcpSocket::readyRead, this, [this, socket]() {
            socket->setProperty("assistantBuffer",
                                socket->property("assistantBuffer").toByteArray()
                                    + socket->readAll());
            const QByteArray data = socket->property("assistantBuffer").toByteArray();
            const int headerEnd = data.indexOf("\r\n\r\n");
            if (headerEnd < 0) {
                if (data.size() > kMaxBodyBytes + 8192)
                    writeError(socket, 413, QStringLiteral("headers too large"));
                return;
            }
            const QList<QByteArray> lines = data.left(headerEnd).split('\n');
            int contentLength = 0;
            QString auth;
            for (const QByteArray &line : lines) {
                const QByteArray lower = line.toLower();
                if (lower.startsWith("content-length:"))
                    contentLength = line.mid(line.indexOf(':') + 1).trimmed().toInt();
                else if (lower.startsWith("authorization:") || lower.startsWith("x-api-key:"))
                    auth = QString::fromUtf8(line.mid(line.indexOf(':') + 1).trimmed());
            }
            if (contentLength < 0 || contentLength > kMaxBodyBytes) {
                writeError(socket, 413, QStringLiteral("body too large"));
                return;
            }
            const QByteArray body = data.mid(headerEnd + 4);
            if (body.size() < contentLength) return;
            const QByteArray requestLine = lines.isEmpty() ? QByteArray() : lines.first().trimmed();
            const QList<QByteArray> parts = requestLine.split(' ');
            if (parts.size() < 2) {
                writeError(socket, 400, QStringLiteral("invalid request"));
                return;
            }
            handle(socket, parts.at(0), QString::fromUtf8(parts.at(1)),
                   body.left(contentLength), bearerToken(auth));
        });
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    }
}

void AssistantRuntime::writeError(QTcpSocket *socket, int code, const QString &message)
{
    writeJson(socket, code, {{QStringLiteral("ok"), false},
                             {QStringLiteral("error"), message}});
}

void AssistantRuntime::writeJson(QTcpSocket *socket, int code, const QVariantMap &value)
{
    const QByteArray json = QJsonDocument::fromVariant(value).toJson(QJsonDocument::Compact);
    const QByteArray reason = code == 200 ? "OK" : code == 202 ? "Accepted"
        : code == 400 ? "Bad Request" : code == 401 ? "Unauthorized"
        : code == 403 ? "Forbidden"
        : code == 404 ? "Not Found" : code == 413 ? "Payload Too Large"
        : code == 503 ? "Service Unavailable" : "Error";
    QByteArray response = "HTTP/1.1 " + QByteArray::number(code) + " " + reason + "\r\n";
    response += "Content-Type: application/json\r\n";
    response += "Cache-Control: no-store\r\n";
    response += "Content-Length: " + QByteArray::number(json.size()) + "\r\n\r\n" + json;
    socket->write(response);
    socket->flush();
    socket->disconnectFromHost();
}

void AssistantRuntime::handle(QTcpSocket *socket, const QByteArray &method,
                              const QString &path, const QByteArray &body,
                              const QString &authHeader)
{
    if (!authenticate(authHeader)) {
        writeError(socket, 401, QStringLiteral("unauthorized"));
        return;
    }
    const QString p = path.section('?', 0, 0);
    if (method == "GET" && p == QLatin1String("/health")) {
        writeJson(socket, 200, {{QStringLiteral("ok"), true},
                                {QStringLiteral("assistant"), true},
                                {QStringLiteral("listening"), listening()},
                                {QStringLiteral("message_store_ready"), m_messageStoreReady}});
        return;
    }
    if (method == "GET" && p == QLatin1String("/v1/assistant/messages")) {
        const QUrlQuery query{QUrl(path)};
        const bool includeHistory = query.queryItemValue(QStringLiteral("include_history"))
            == QLatin1String("1");
        writeJson(socket, 200, {{QStringLiteral("ok"), true},
                                {QStringLiteral("storage_available"), m_messageStoreReady},
                                {QStringLiteral("messages"),
                                 includeHistory ? messages() : pendingMessages()}});
        return;
    }
    if (method == "GET" && p == QLatin1String("/v1/assistant/events")) {
        QVariantList events = notifications();
        const QString after = QUrlQuery(QUrl(path)).queryItemValue(QStringLiteral("after"));
        if (!after.isEmpty()) {
            int cursor = -1;
            for (int i = 0; i < events.size(); ++i) {
                if (events.at(i).toMap().value(QStringLiteral("eventId")).toString() == after) {
                    cursor = i;
                    break;
                }
            }
            if (cursor >= 0) events = events.mid(cursor + 1);
        }
        writeJson(socket, 200, {{QStringLiteral("ok"), true},
                                {QStringLiteral("events"), events},
                                {QStringLiteral("cursor"), notifications().isEmpty()
                                     ? QString() : notifications().last().toMap().value(
                                         QStringLiteral("eventId")).toString()}});
        return;
    }
    if (method == "POST" && p == QLatin1String("/v1/proactive/events")) {
        if (body.size() > kMaxProactiveWebhookBytes) {
            writeError(socket, 413, QStringLiteral("webhook body too large"));
            return;
        }
        if (!m_proactiveEventHandler) {
            writeError(socket, 503, QStringLiteral("proactive webhook unavailable"));
            return;
        }
        QJsonParseError parseError{};
        const QJsonDocument document = QJsonDocument::fromJson(body, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            writeError(socket, 400, QStringLiteral("invalid json"));
            return;
        }
        const QJsonObject object = document.object();
        static const QSet<QString> allowedFields{
            QStringLiteral("responsibilityId"), QStringLiteral("sourceId"),
            QStringLiteral("accountId"), QStringLiteral("resourceId"),
            QStringLiteral("dedupeKey"), QStringLiteral("sourceVersion"),
            QStringLiteral("occurredAtUtc"), QStringLiteral("kind"),
            QStringLiteral("actionClass"), QStringLiteral("evidence")};
        for (auto it = object.begin(); it != object.end(); ++it) {
            if (!allowedFields.contains(it.key())) {
                writeError(socket, 400, QStringLiteral("unsupported webhook field"));
                return;
            }
        }
        static const QStringList requiredStrings{
            QStringLiteral("responsibilityId"), QStringLiteral("sourceId"),
            QStringLiteral("accountId"), QStringLiteral("resourceId"),
            QStringLiteral("dedupeKey"), QStringLiteral("kind"),
            QStringLiteral("actionClass")};
        for (const QString &field : requiredStrings) {
            if (!object.value(field).isString()) {
                writeError(socket, 400, QStringLiteral("invalid webhook field"));
                return;
            }
        }
        if (!object.value(QStringLiteral("evidence")).isObject()
            || (object.contains(QStringLiteral("sourceVersion"))
                && !object.value(QStringLiteral("sourceVersion")).isString())
            || (object.contains(QStringLiteral("occurredAtUtc"))
                && !object.value(QStringLiteral("occurredAtUtc")).isString())) {
            writeError(socket, 400, QStringLiteral("invalid webhook evidence"));
            return;
        }
        const QString actionClass = object.value(QStringLiteral("actionClass")).toString();
        if (actionClass != QLatin1String("read_only")
            && actionClass != QLatin1String("local_analysis")) {
            writeError(socket, 400, QStringLiteral("webhook action must be read-only"));
            return;
        }

        const QVariantMap result = m_proactiveEventHandler(object.toVariantMap());
        if (!result.value(QStringLiteral("ok")).toBool()) {
            const QString error = result.value(QStringLiteral("error")).toString();
            static const QSet<QString> safeErrors{
                QStringLiteral("event_invalid"), QStringLiteral("evidence_too_large"),
                QStringLiteral("invalid_event_time"), QStringLiteral("source_not_authorized"),
                QStringLiteral("responsibility_off"), QStringLiteral("responsibility_paused"),
                QStringLiteral("responsibility_expired"), QStringLiteral("global_agent_disabled"),
                QStringLiteral("privacy_mode"),
                QStringLiteral("responsibility_storage_budget_exceeded")};
            if (!safeErrors.contains(error)) {
                writeError(socket, 503, QStringLiteral("proactive storage unavailable"));
                return;
            }
            const int status = error == QLatin1String("global_agent_disabled")
                    || error == QLatin1String("privacy_mode")
                ? 403 : 400;
            writeJson(socket, status, {{QStringLiteral("ok"), false},
                                       {QStringLiteral("error"), error}});
            return;
        }
        QVariantMap response{{QStringLiteral("ok"), true}};
        for (const QString &field : {QStringLiteral("eventId"), QStringLiteral("decision"),
                                     QStringLiteral("reason"), QStringLiteral("jobState")}) {
            if (result.contains(field)) response.insert(field, result.value(field));
        }
        const bool duplicate = result.value(QStringLiteral("duplicate")).toBool();
        if (duplicate) response.insert(QStringLiteral("duplicate"), true);
        writeJson(socket, duplicate ? 200 : 202, response);
        return;
    }
    if (method == "POST" && p == QLatin1String("/v1/assistant/messages")) {
        QJsonParseError error{};
        const QJsonDocument document = QJsonDocument::fromJson(body, &error);
        if (error.error != QJsonParseError::NoError || !document.isObject()) {
            writeError(socket, 400, QStringLiteral("invalid json"));
            return;
        }
        const QVariantMap result = receiveMessage(document.object().toVariantMap(),
                                                   authHeader);
        if (!result.value(QStringLiteral("ok")).toBool()) {
            const QString error = result.value(QStringLiteral("error")).toString();
            writeJson(socket, error == QLatin1String("queue_full") ? 413
                         : error == QLatin1String("storage_unavailable") ? 503 : 400, result);
            return;
        }
        writeJson(socket, result.value(QStringLiteral("duplicate")).toBool() ? 200 : 202, result);
        return;
    }
    writeError(socket, 404, QStringLiteral("not found"));
}
