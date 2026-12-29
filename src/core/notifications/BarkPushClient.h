#pragma once

#include <QObject>
#include <QString>

class QNetworkAccessManager;

class BarkPushClient final : public QObject
{
    Q_OBJECT
public:
    explicit BarkPushClient(QObject *parent = nullptr);

    static bool validateEndpoint(const QString &endpoint, QString *error = nullptr);
    bool sendNotification(const QString &endpoint, const QString &deviceKey,
                          const QString &title, const QString &body,
                          bool includeContent, QString *error = nullptr);

signals:
    void delivered();
    void failed(const QString &safeError);

private:
    QNetworkAccessManager *m_network = nullptr;
};
