#include "ShellNetwork.h"

#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

namespace ShellNetwork {
namespace {

QString withoutHeredocs(QString command)
{
    static const QRegularExpression heredoc(
        QStringLiteral("<<-?\\s*(['\"]?)(\\w+)\\1([^\\n]*)\\n.*?(?:\\n\\s*\\2(?=\\s|$)|$)"),
        QRegularExpression::DotMatchesEverythingOption);
    return command.replace(heredoc, QStringLiteral(" \\3 "));
}

// Separa en órdenes simples respetando comillas; `background` si alguna termina en &.
QList<QStringList> simpleCommands(const QString &command, bool *background)
{
    QList<QStringList> commands;
    QStringList words;
    QString word;
    bool inWord = false;
    QChar quote;
    const auto endWord = [&] { if (inWord) words.append(word); word.clear(); inWord = false; };
    const auto endCommand = [&] { endWord(); if (!words.isEmpty()) commands.append(words); words.clear(); };
    for (int i = 0; i < command.size(); ++i) {
        const QChar c = command.at(i);
        const QChar next = i + 1 < command.size() ? command.at(i + 1) : QChar();
        if (!quote.isNull()) {
            if (c == quote) quote = QChar();
            else if (c == QLatin1Char('\\') && quote == QLatin1Char('"') && !next.isNull()) { word += next; ++i; }
            else word += c;
            continue;
        }
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) { quote = c; inWord = true; continue; }
        if (c == QLatin1Char('\\')) {
            if (next == QLatin1Char('\n')) { ++i; continue; }
            if (!next.isNull()) { word += next; inWord = true; ++i; }
            continue;
        }
        if (c == QLatin1Char('#') && !inWord) {
            while (i + 1 < command.size() && command.at(i + 1) != QLatin1Char('\n')) ++i;
            continue;
        }
        if (c == QLatin1Char('&')) {
            const QChar previous = i > 0 ? command.at(i - 1) : QChar();
            if (next == QLatin1Char('&')) { ++i; endCommand(); continue; }
            if (next == QLatin1Char('>') || previous == QLatin1Char('>') || previous == QLatin1Char('<')) {
                word += c;
                continue;
            }
            if (background) *background = true;
            endCommand();
            continue;
        }
        if (c == QLatin1Char(';') || c == QLatin1Char('|') || c == QLatin1Char('\n')
            || c == QLatin1Char('(') || c == QLatin1Char(')') || c == QLatin1Char('`')) {
            endCommand();
            continue;
        }
        if (c.isSpace()) { endWord(); continue; }
        word += c;
        inWord = true;
    }
    endCommand();
    return commands;
}

bool runsLocalCode(QStringList words, bool *admin)
{
    static const QRegularExpression assignment(QStringLiteral("^\\w+=.*$"),
                                               QRegularExpression::DotMatchesEverythingOption);
    static const QSet<QString> wrappers{
        QStringLiteral("sudo"), QStringLiteral("doas"), QStringLiteral("env"), QStringLiteral("time"),
        QStringLiteral("nohup"), QStringLiteral("setsid"), QStringLiteral("timeout"), QStringLiteral("exec"),
        QStringLiteral("nice"), QStringLiteral("ionice"), QStringLiteral("stdbuf"), QStringLiteral("xargs"),
        QStringLiteral("then"), QStringLiteral("do"), QStringLiteral("else"), QStringLiteral("if"),
        QStringLiteral("while"), QStringLiteral("!"), QStringLiteral("{"), QStringLiteral("$"),
        QStringLiteral("command"), QStringLiteral("xvfb-run")};
    static const QRegularExpression number(QStringLiteral("^\\d+(?:\\.\\d+)?[smhd]?$"));
    bool wrapped = false;
    while (!words.isEmpty()) {
        const QString &word = words.constFirst();
        const bool wrapper = wrappers.contains(word);
        if (word == QLatin1String("sudo") || word == QLatin1String("doas")) *admin = true;
        if (!wrapper && !assignment.match(word).hasMatch()
            && !(wrapped && (word.startsWith(QLatin1Char('-')) || number.match(word).hasMatch())))
            break;
        wrapped = wrapped || wrapper;
        words.removeFirst();
    }
    if (words.isEmpty()) return false;
    const QString program = words.takeFirst();
    QString name = QFileInfo(program).fileName().toLower();
    if (name.endsWith(QLatin1String(".exe"))) name.chop(4);
    const QString first = words.value(0);
    const auto firstIs = [&words](const QStringList &options) {
        for (const QString &word : words)
            if (!word.startsWith(QLatin1Char('-'))) return options.contains(word);
        return false;
    };

    static const QRegularExpression interpreter(QStringLiteral(
        "^(?:python[\\d.]*|pypy[\\d.]*|node|nodejs|deno|bun|tsx|ts-node|ruby|perl|php[\\d.]*|lua[\\d.]*"
        "|rscript|java|julia|sh|bash|zsh|dash|ksh|fish|pwsh|powershell|wine|qml)$"));
    if (interpreter.match(name).hasMatch()) {
        if (words.size() == 1
            && QStringList{QStringLiteral("--version"), QStringLiteral("-V"), QStringLiteral("-v"),
                           QStringLiteral("--help"), QStringLiteral("-version")}.contains(first))
            return false;
        // Gestores de paquetes: necesitan red y no son un script del proyecto.
        if (first == QLatin1String("-m")
            && QStringList{QStringLiteral("pip"), QStringLiteral("venv"), QStringLiteral("ensurepip"),
                           QStringLiteral("json.tool")}.contains(words.value(1)))
            return false;
        if (name == QLatin1String("bun") && firstIs({QStringLiteral("install"), QStringLiteral("add")}))
            return false;
        return true;
    }
    static const QSet<QString> runners{
        QStringLiteral("pytest"), QStringLiteral("py.test"), QStringLiteral("tox"), QStringLiteral("nox"),
        QStringLiteral("make"), QStringLiteral("gmake"), QStringLiteral("ninja"), QStringLiteral("ctest"),
        QStringLiteral("jest"), QStringLiteral("vitest"), QStringLiteral("mocha"), QStringLiteral("just"),
        QStringLiteral("gradle"), QStringLiteral("gradlew"), QStringLiteral("mvn"), QStringLiteral("mvnw"),
        QStringLiteral("npx"), QStringLiteral("bunx"), QStringLiteral("eval"), QStringLiteral("source"),
        QStringLiteral("."), QStringLiteral("cmake"), QStringLiteral("rake"), QStringLiteral("flask"),
        QStringLiteral("uvicorn"), QStringLiteral("gunicorn"), QStringLiteral("streamlit"),
        QStringLiteral("at"), QStringLiteral("batch"), QStringLiteral("systemd-run")};
    if (runners.contains(name))
        return !(words.size() == 1 && first == QLatin1String("--version"));
    if (name == QLatin1String("npm") || name == QLatin1String("pnpm") || name == QLatin1String("yarn"))
        return firstIs({QStringLiteral("run"), QStringLiteral("test"), QStringLiteral("t"),
                        QStringLiteral("start"), QStringLiteral("exec"), QStringLiteral("dev"),
                        QStringLiteral("build"), QStringLiteral("run-script"), QStringLiteral("dlx")});
    if (name == QLatin1String("cargo") || name == QLatin1String("go") || name == QLatin1String("dotnet"))
        return firstIs({QStringLiteral("run"), QStringLiteral("test"), QStringLiteral("build"),
                        QStringLiteral("bench"), QStringLiteral("check"), QStringLiteral("generate")});
    if (name == QLatin1String("uv") || name == QLatin1String("poetry") || name == QLatin1String("pipenv")
        || name == QLatin1String("conda"))
        return firstIs({QStringLiteral("run")});
    // Un programa llamado por su ruta es del proyecto, salvo los del sistema.
    if (program.contains(QLatin1Char('/'))) {
        static const QRegularExpression system(QStringLiteral("^/(?:usr/|s?bin/|snap/|opt/)"));
        return !system.match(program).hasMatch();
    }
    return false;
}

} // namespace

Plan inspect(const QString &command)
{
    Plan plan;
    bool background = false;
    const QString clean = withoutHeredocs(command);
    QList<QStringList> commands = simpleCommands(clean, &background);
    // Sustituciones dentro de comillas: echo "$(python3 x.py)".
    static const QRegularExpression substitution(QStringLiteral("\\$\\(([^()]*)\\)|`([^`]*)`"));
    auto it = substitution.globalMatch(clean);
    while (it.hasNext()) {
        const auto match = it.next();
        commands += simpleCommands(match.captured(1) + match.captured(2), nullptr);
    }
    for (QStringList words : std::as_const(commands)) {
        bool admin = false;
        bool local = runsLocalCode(words, &admin);
        const int exec = words.indexOf(QRegularExpression(QStringLiteral("^-(?:exec|execdir|ok)$")));
        if (exec >= 0) local = runsLocalCode(words.mid(exec + 1), &admin) || local;
        if (!local) continue;
        plan.runsLocalCode = true;
        plan.admin = plan.admin || admin;
    }
    // Si el mismo comando ya lo usa por loopback o lo cierra, alcanza con su propia red.
    static const QRegularExpression usesItHere(
        QStringLiteral("\\b(?:kill|pkill|wait)\\b|\\b(?:curl|wget)\\b.*(?:localhost|127\\.0\\.0\\.1)"),
        QRegularExpression::DotMatchesEverythingOption);
    plan.leavesServer = plan.runsLocalCode && background && !usesItHere.match(clean).hasMatch();
    return plan;
}

QString approvalReason(const QString &command, bool wantsNetwork)
{
    const Plan plan = inspect(command);
    if (!plan.runsLocalCode) return {};
    if (plan.admin)
        return QStringLiteral("Ejecuta un programa como administrador, y así no se le puede cortar la red.");
    if (wantsNetwork)
        return QStringLiteral("Ejecuta un programa con acceso a internet y a los servicios de esta PC.");
    if (plan.leavesServer)
        return QStringLiteral("Deja un programa corriendo con acceso a la red.");
    return {};
}

bool available()
{
#ifdef Q_OS_LINUX
    static const bool works = [] {
        const QString bwrap = QStandardPaths::findExecutable(QStringLiteral("bwrap"));
        if (bwrap.isEmpty()) return false;
        QProcess probe;
        probe.start(bwrap, {QStringLiteral("--unshare-net"), QStringLiteral("--dev-bind"),
                            QStringLiteral("/"), QStringLiteral("/"), QStringLiteral("--"),
                            QStringLiteral("true")});
        if (!probe.waitForFinished(5000)) { probe.kill(); probe.waitForFinished(1000); return false; }
        return probe.exitStatus() == QProcess::NormalExit && probe.exitCode() == 0;
    }();
    return works;
#else
    return false;
#endif
}

QStringList isolatedCommand(const QString &command, bool withoutNetwork,
                            const QStringList &hiddenPaths)
{
    QStringList line{QStandardPaths::findExecutable(QStringLiteral("bwrap"))};
    if (withoutNetwork) line << QStringLiteral("--unshare-net");
    line << QStringLiteral("--dev-bind") << QStringLiteral("/") << QStringLiteral("/");
    for (const QString &path : hiddenPaths) {
        const QFileInfo info(path);
        if (info.isDir()) line << QStringLiteral("--tmpfs") << path;
        else if (info.exists()) line << QStringLiteral("--ro-bind") << QStringLiteral("/dev/null") << path;
    }
    return line << QStringLiteral("--") << QStringLiteral("sh") << QStringLiteral("-c") << command;
}

QString missingNetworkNote(const QString &output)
{
    static const QRegularExpression failure(QStringLiteral(
        "network is unreachable|temporary failure in name resolution|could not resolve (?:host|proxy)"
        "|name or service not known|EAI_AGAIN|ENOTFOUND|ENETUNREACH|ECONNREFUSED|connection refused"
        "|failed to establish a new connection|unable to resolve host|no address associated with hostname"
        "|dial tcp|failed to lookup address"), QRegularExpression::CaseInsensitiveOption);
    if (!failure.match(output).hasMatch()) return {};
    return QStringLiteral(
        "\n[sin red: los programas que se ejecutan sin aprobación corren sin internet y sin acceso a "
        "servicios ya abiertos en esta PC; no es una falla del programa. Si el pedido del usuario "
        "necesita esa conexión, repetí el comando con \"network\": true y se le pide aprobación. "
        "Las descargas de paquetes van en un comando aparte.]");
}

} // namespace ShellNetwork
