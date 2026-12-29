#include "AgentDaemonRegistration.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

QString AgentDaemonRegistration::startupCommand(const QString &executable)
{
    return QStringLiteral("\"%1\" --agent-daemon")
        .arg(QDir::toNativeSeparators(executable));
}

QString AgentDaemonRegistration::heartbeatPath()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (dir.isEmpty()) dir = QDir::homePath() + QStringLiteral("/.llamacode");
    QDir().mkpath(dir);
    return QDir(dir).filePath(QStringLiteral("agent-daemon.heartbeat"));
}

bool AgentDaemonRegistration::setEnabled(bool enabled, const QString &executable,
                                         QString *error)
{
    if (error) error->clear();
#ifdef Q_OS_WIN
    QSettings run(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                  QSettings::NativeFormat);
    if (enabled)
        run.setValue(QStringLiteral("LlamaCodeAgent"), startupCommand(executable));
    else
        run.remove(QStringLiteral("LlamaCodeAgent"));
    run.sync();
    if (run.status() != QSettings::NoError) {
        if (error) *error = QStringLiteral("No se pudo actualizar el inicio del agente en Windows.");
        return false;
    }
#elif defined(Q_OS_MACOS)
    const QString path = QDir(QDir::homePath()).filePath(
        QStringLiteral("Library/LaunchAgents/dev.llamacode.agent.plist"));
    if (!enabled) return !QFile::exists(path) || QFile::remove(path);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error) *error = QStringLiteral("No se pudo registrar el agente para iniciar sesión.");
        return false;
    }
    const QByteArray xml = QStringLiteral(
        "<?xml version=\"1.0\"?><plist version=\"1.0\"><dict>"
        "<key>Label</key><string>dev.llamacode.agent</string>"
        "<key>ProgramArguments</key><array><string>%1</string>"
        "<string>--agent-daemon</string></array><key>RunAtLoad</key><true/>"
        "</dict></plist>")
        .arg(executable.toHtmlEscaped()).toUtf8();
    if (file.write(xml) != xml.size() || !file.commit()) {
        if (error) *error = QStringLiteral("No se pudo guardar el inicio automático del agente.");
        return false;
    }
#else
    const QString path = QDir(QDir::homePath()).filePath(
        QStringLiteral(".config/autostart/llamacode-agent.desktop"));
    if (!enabled) return !QFile::exists(path) || QFile::remove(path);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error) *error = QStringLiteral("No se pudo registrar el agente para iniciar sesión.");
        return false;
    }
    const QByteArray desktopEntry = QStringLiteral(
        "[Desktop Entry]\nType=Application\nName=LlamaCode Agent\nExec=%1\n"
        "X-GNOME-Autostart-enabled=true\n")
        .arg(startupCommand(executable)).toUtf8();
    if (file.write(desktopEntry) != desktopEntry.size() || !file.commit()) {
        if (error) *error = QStringLiteral("No se pudo guardar el inicio automático del agente.");
        return false;
    }
#endif
    return true;
}

bool AgentDaemonRegistration::isRegistered()
{
#ifdef Q_OS_WIN
    QSettings run(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                  QSettings::NativeFormat);
    return !run.value(QStringLiteral("LlamaCodeAgent")).toString().isEmpty();
#elif defined(Q_OS_MACOS)
    return QFile::exists(QDir(QDir::homePath()).filePath(
        QStringLiteral("Library/LaunchAgents/dev.llamacode.agent.plist")));
#else
    return QFile::exists(QDir(QDir::homePath()).filePath(
        QStringLiteral(".config/autostart/llamacode-agent.desktop")));
#endif
}

QVariantMap AgentDaemonRegistration::status()
{
    const QFileInfo heartbeat(heartbeatPath());
    const qint64 age = heartbeat.exists()
        ? heartbeat.lastModified().msecsTo(QDateTime::currentDateTime()) : -1;
    return {{QStringLiteral("registered"), isRegistered()},
            {QStringLiteral("running"), age >= 0 && age < 45000},
            {QStringLiteral("heartbeatAgeMs"), age}};
}
