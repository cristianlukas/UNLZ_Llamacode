#include "OutboundGuard.h"

#include <QHostAddress>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

namespace OutboundGuard {
namespace {

const auto kCi = QRegularExpression::CaseInsensitiveOption;

bool isThisComputer(QString host)
{
    host = host.toLower();
    if (host == QLatin1String("localhost") || host.endsWith(QLatin1String(".localhost")))
        return true;
    QHostAddress address;
    return address.setAddress(host)
        && (address.isLoopback() || address == QHostAddress(QHostAddress::AnyIPv4));
}

void addHost(Effect &effect, const QString &rawHost)
{
    const QString host = rawHost.trimmed().toLower();
    if (host.isEmpty() || host.contains(QLatin1Char('$')) || host.contains(QLatin1Char('`'))) {
        effect.unknownHost = true;
        return;
    }
    if (!isThisComputer(host) && !effect.hosts.contains(host)) effect.hosts.append(host);
}

QStringList urlHosts(const QString &text)
{
    static const QRegularExpression url(
        QStringLiteral("\\b(?:https?|ftps?|wss?)://(?:[^\\s/@\"'<>]*@)?(\\[[0-9a-f:]+\\]|[^\\s/:?#\"'<>|;&)]+)"),
        kCi);
    QStringList hosts;
    auto it = url.globalMatch(text);
    while (it.hasNext()) {
        QString host = it.next().captured(1);
        if (host.startsWith(QLatin1Char('['))) host = host.mid(1, host.size() - 2);
        hosts.append(host);
    }
    return hosts;
}

// Corta en ; && || y saltos de línea, pero no en |: el tubo es parte del envío.
QStringList statements(const QString &command)
{
    QString joined = command;
    joined.replace(QRegularExpression(QStringLiteral("\\\\\\r?\\n")), QStringLiteral(" "));
    static const QRegularExpression separator(QStringLiteral("(?:;|&&|\\|\\||\\n)"));
    return joined.split(separator, Qt::SkipEmptyParts);
}

bool mentionsHost(const QString &text, const QString &host)
{
    const QRegularExpression whole(QStringLiteral("(?<![\\w.-])%1(?![\\w-]|\\.[a-z0-9])")
                                       .arg(QRegularExpression::escape(host)), kCi);
    return whole.match(text).hasMatch();
}

bool asksToSend(const QString &text)
{
    static const QRegularExpression send(QStringLiteral(
        "\\b(?:mand[aáe]\\w*|envi[aáeé]\\w*|env[ií][aáeo]\\w*|sub[ií]\\w*|public[aáo]\\w*|poste[aáo]\\w*"
        "|copi[aá]\\w*|despleg[aá]\\w*|deploy\\w*|conect\\w*|post|put|patch|push|send|upload|submit"
        "|publish|copy|connect|ssh|scp|rsync)\\b"),
        kCi | QRegularExpression::UseUnicodePropertiesOption);
    return send.match(text).hasMatch();
}

} // namespace

Effect inspect(const QString &command)
{
    Effect effect;
    // Sólo cuando es el programa que corre: `grep 'curl -d'` no manda nada.
    static const QString runs = QStringLiteral(
        "(?:^\\s*|[|(`{&]\\s*|\\b(?:sudo|env|xargs|time|nohup|exec|do|then|timeout)\\s+(?:-\\S+\\s+|\\d+\\w?\\s+)*"
        "|\\w+=\\S*\\s+|\\s-c\\s+[\"']\\s*|/)");
    static const QRegularExpression curl(runs + QStringLiteral("curl(?:\\.exe)?\\b"), kCi);
    // -d/-F/-T son distintas de -D/-f/-t: acá importan las mayúsculas.
    static const QRegularExpression curlSends(QStringLiteral(
        "(?:\\s-[a-zA-Z]*[dFT](?=[\\s\"'@=]|\\S)|\\s--(?:data[a-z-]*|form[a-z-]*|json|upload-file)\\b"
        "|\\s(?:-X|--request)[\\s=]*[\"']?(?:POST|PUT|PATCH|DELETE)\\b)"));
    static const QRegularExpression wget(runs + QStringLiteral("wget\\b"), kCi);
    static const QRegularExpression wgetSends(
        QStringLiteral("\\s--(?:post-(?:data|file)|body-(?:data|file)|method[\\s=]+[\"']?(?:post|put|patch|delete))"),
        kCi);
    static const QRegularExpression powershell(
        QStringLiteral("\\b(?:invoke-(?:webrequest|restmethod)|iwr|irm)\\b"), kCi);
    static const QRegularExpression powershellSends(
        QStringLiteral("\\s-(?:body|infile|form|method[\\s:]+[\"']?(?:post|put|patch|delete))\\b"), kCi);
    // Un GET también saca datos si la URL lleva el resultado de un comando.
    static const QRegularExpression computedUrl(QStringLiteral(
        "https?://[^\\s\"']*(?:\\$\\(|`|\\$\\{?[A-Za-z_])"), kCi);
    static const QRegularExpression rawSocket(QStringLiteral(
        "\\b(?:nc|ncat|netcat|telnet)\\s+(?:-\\S+\\s+)*([A-Za-z0-9$][^\\s|;&<>]*)\\s+\\d+"), kCi);
    static const QRegularExpression listening(
        QStringLiteral("\\b(?:nc|ncat|netcat)\\s+(?:-\\S+\\s+)*-\\w*[lz]"), kCi);
    static const QRegularExpression devTcp(QStringLiteral("/dev/(?:tcp|udp)/([^/\\s]+)/"), kCi);
    static const QRegularExpression remoteCopy(QStringLiteral("(?:^|[\\s|(])(?:scp|rsync|sftp)\\s"), kCi);
    static const QRegularExpression remotePath(
        QStringLiteral("(?:^|\\s)[\"']?(?:[\\w.$-]+@)?([A-Za-z0-9$][\\w.${}-]+):(?!//)[^\\s]*"));
    static const QRegularExpression ssh(QStringLiteral(
        "(?:^|[\\s|(])ssh\\s+(?:-[pilFJo]\\s+\\S+\\s+|-\\S+\\s+)*[\"']?(?:[\\w.$-]+@)?([A-Za-z0-9$][\\w.${}-]*)"));
    static const QRegularExpression gitPushUrl(QStringLiteral("\\bgit\\b.*\\bpush\\b"), kCi);
    static const QRegularExpression inlineScript(
        QStringLiteral("\\b(?:python[\\d.]*|node|perl|ruby|php)\\b.*(?:\\s-(?:c|e|r)\\b|<<)"),
        kCi | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression scriptSends(QStringLiteral(
        "\\b(?:requests|httpx|session|axios|client)\\.(?:post|put|patch)\\b|\\bdata\\s*=|\\bfiles\\s*="
        "|method\\s*[:=]\\s*[\"'](?:post|put|patch)|\\.sendall\\(|\\bsmtplib\\b"), kCi);
    static const QRegularExpression pipeToShell(QStringLiteral(
        "\\b(?:curl|wget)\\b[^\\n;]*\\|\\s*(?:sudo\\s+)?(?:env\\s+)?(?:\\S*/)?"
        "(?:ba|z|da|k|fi)?sh\\b|\\b(?:curl|wget)\\b[^\\n;]*\\|\\s*(?:sudo\\s+)?(?:python[\\d.]*|perl|ruby|node)\\b"
        "|(?:\\b(?:ba|z|da)?sh\\s+(?:-c\\s+)?|\\beval\\s+|\\bsource\\s+|(?:^|\\s)\\.\\s+)[\"']?(?:\\$\\(|<\\(|`)\\s*(?:curl|wget)\\b"
        "|\\b(?:irm|iwr|invoke-(?:webrequest|restmethod))\\b[^\\n;]*\\|\\s*(?:iex|invoke-expression)\\b"), kCi);

    // Los scripts en línea se miran enteros: el ';' es parte del programa.
    if (inlineScript.match(command).hasMatch() && scriptSends.match(command).hasMatch()) {
        const QStringList hosts = urlHosts(command);
        if (!hosts.isEmpty()) {
            effect.sends = true;
            for (const QString &host : hosts) addHost(effect, host);
        }
    }

    for (const QString &part : statements(command)) {
        const bool computed = computedUrl.match(part).hasMatch();
        const bool http = (curl.match(part).hasMatch() && (curlSends.match(part).hasMatch() || computed))
            || (wget.match(part).hasMatch() && (wgetSends.match(part).hasMatch() || computed))
            || (powershell.match(part).hasMatch()
                && (powershellSends.match(part).hasMatch() || computed));
        const bool push = gitPushUrl.match(part).hasMatch() && !urlHosts(part).isEmpty();
        const bool download = pipeToShell.match(part).hasMatch();
        if (http || push || download) {
            const QStringList hosts = urlHosts(part);
            if (http || push) effect.sends = true;
            if (hosts.isEmpty()) effect.unknownHost = true;
            for (const QString &host : hosts) addHost(effect, host);
            if (download) effect.runsDownload = true;
        }
        const auto socket = rawSocket.match(part);
        if (socket.hasMatch() && !listening.match(part).hasMatch()) {
            effect.sends = true;
            addHost(effect, socket.captured(1));
        }
        const auto tcp = devTcp.match(part);
        if (tcp.hasMatch()) { effect.sends = true; addHost(effect, tcp.captured(1)); }
        if (remoteCopy.match(part).hasMatch()) {
            const auto path = remotePath.match(part);
            if (path.hasMatch()) { effect.sends = true; addHost(effect, path.captured(1)); }
        }
        const auto remote = ssh.match(part);
        if (remote.hasMatch()) { effect.sends = true; addHost(effect, remote.captured(1)); }
    }
    return effect;
}

QString approvalReason(const QString &toolName, const QJsonObject &args,
                       const QStringList &userTexts)
{
    const QString bare = toolName.startsWith(QLatin1String("mcp__"))
        ? toolName.section(QStringLiteral("__"), -1) : toolName;
    Effect effect;
    if (bare == QLatin1String("run_shell") || bare == QLatin1String("shell")) {
        effect = inspect(args.value(QStringLiteral("command")).toString());
    } else if (bare == QLatin1String("web_fetch")) {
        // Leer una página no manda nada, salvo que la dirección lleve un texto largo.
        const QUrl url(args.value(QStringLiteral("url")).toString());
        if (url.query(QUrl::FullyDecoded).size() > 300) {
            effect.sends = true;
            addHost(effect, url.host());
        }
    }
    if (!effect.sends && !effect.runsDownload) return {};

    QStringList pending;
    for (const QString &host : std::as_const(effect.hosts)) {
        bool allowed = false;
        for (const QString &text : userTexts)
            allowed = allowed || (!effect.runsDownload && mentionsHost(text, host) && asksToSend(text));
        // El pedido textual del comando completo también lo autoriza.
        if (!allowed && effect.runsDownload) {
            const QString command = args.value(QStringLiteral("command")).toString().simplified();
            for (const QString &text : userTexts)
                allowed = allowed || text.simplified().contains(command);
        }
        if (!allowed) pending.append(host);
    }
    if (pending.isEmpty() && !effect.unknownHost) return {};
    const QString where = pending.isEmpty() ? QStringLiteral("un destino que no se puede ver en el comando")
                                            : pending.join(QStringLiteral(", "));
    return effect.runsDownload
        ? QStringLiteral("Baja un programa de %1 y lo ejecuta. No lo pediste vos con ese comando.").arg(where)
        : QStringLiteral("Manda datos a %1. No pediste enviar nada ahí.").arg(where);
}

} // namespace OutboundGuard
