#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantMap>

class SubAgentRunner;

// "Preparar un borrador" para un aviso de INGI. El análisis ya planificó; acá un
// subagente redacta en una carpeta propia y otro, de sólo lectura, lo revisa
// contra el evento. Sin shell, red, escritorio, correo ni memoria: sólo archivos
// de esa carpeta. Tiempo y tokens salen del presupuesto de la responsabilidad y
// valen para los dos. Uno a la vez; el resultado es un archivo, no una acción.
class ProactiveDraftRunner : public QObject
{
    Q_OBJECT
public:
    explicit ProactiveDraftRunner(QObject *parent = nullptr);
    ~ProactiveDraftRunner() override;

    struct Request {
        QString jobId;
        QString title;
        QString summary;
        QString objective;
        QString serverBaseUrl;
        QString modelId;
        int wallMs = 300000;
        int totalTokens = 65536;
    };
    bool start(const Request &request, QString *error = nullptr);
    void cancel(const QString &detail = QStringLiteral("Cancelado."));
    QString activeJobId() const { return m_request.jobId; }
    bool running() const { return !m_request.jobId.isEmpty(); }

    // {state, detail, verdict, path}. state: running | ready | failed | cancelled |
    // interrupted (se cerró la app a la mitad). Vacío si nunca se pidió.
    QVariantMap status(const QString &jobId) const;
    static QString workspaceFor(const QString &jobId);
    static QStringList allowedTools(bool reviewer);
    static void setRootForTests(const QString &path);

signals:
    void changed();

private:
    void runWriter();
    void runReviewer();
    void onWriterFinished(const QString &result, bool ok);
    void onReviewerFinished(const QString &result, bool ok);
    SubAgentRunner *makeRunner(const QString &role, const QString &system, const QString &task);
    void finish(const QString &state, const QString &detail, const QString &verdict = QString());
    static bool writeStatus(const QString &jobId, const QVariantMap &status);

    Request m_request;
    QPointer<SubAgentRunner> m_runner;
    QByteArray m_eventFile;
    qint64 m_deadlineMs = 0;
    int m_tokensLeft = 0;
};
