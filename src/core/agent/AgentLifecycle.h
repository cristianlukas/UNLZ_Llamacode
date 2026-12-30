#pragma once

#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QVariantMap>

// Contrato interno de eventos del agente. Los backends externos pueden usar
// payloads distintos (por ejemplo file_path vs command para una edicion), pero
// la app expone una forma estable para observabilidad, sincronizacion de indices
// y futuras extensiones del harness.
namespace AgentLifecycle {

inline QVariantMap base(const QString &event, const QString &sessionId,
                        const QString &cwd, const QString &correlationId)
{
    return {{QStringLiteral("event"), event},
            {QStringLiteral("sessionId"), sessionId},
            {QStringLiteral("cwd"), cwd},
            {QStringLiteral("correlationId"), correlationId},
            {QStringLiteral("timestampMs"), QDateTime::currentMSecsSinceEpoch()}};
}

inline QVariantMap sessionStart(const QString &sessionId, const QString &cwd,
                                const QString &correlationId, const QString &profileId,
                                const QString &engine, int version)
{
    QVariantMap out = base(QStringLiteral("session.start"), sessionId, cwd, correlationId);
    out.insert(QStringLiteral("profileId"), profileId);
    out.insert(QStringLiteral("engine"), engine);
    out.insert(QStringLiteral("engineVersion"), version);
    return out;
}

inline QVariantMap promptSubmit(const QString &sessionId, const QString &cwd,
                                const QString &correlationId, const QString &prompt,
                                int attachmentCount)
{
    QVariantMap out = base(QStringLiteral("prompt.submit"), sessionId, cwd, correlationId);
    out.insert(QStringLiteral("prompt"), prompt.left(4096));
    out.insert(QStringLiteral("attachmentCount"), attachmentCount);
    return out;
}

inline QVariantMap contextPreflight(const QString &sessionId, const QString &cwd,
                                    const QString &correlationId, int chars,
                                    const QString &mode)
{
    QVariantMap out = base(QStringLiteral("context.preflight"), sessionId, cwd, correlationId);
    out.insert(QStringLiteral("mode"), mode);
    out.insert(QStringLiteral("chars"), chars);
    return out;
}

inline QVariantMap toolEvent(const QString &event, const QString &sessionId,
                             const QString &cwd, const QString &correlationId,
                             const QString &callId, const QString &tool,
                             const QString &arguments, const QStringList &paths = {})
{
    QVariantMap out = base(event, sessionId, cwd, correlationId);
    out.insert(QStringLiteral("callId"), callId);
    out.insert(QStringLiteral("tool"), tool);
    out.insert(QStringLiteral("arguments"), arguments.left(8192));
    if (!paths.isEmpty()) out.insert(QStringLiteral("paths"), paths);
    return out;
}

inline QVariantMap toolResult(const QString &sessionId, const QString &cwd,
                              const QString &correlationId, const QString &callId,
                              const QString &tool, bool ok, bool isWrite,
                              bool externalWrite, const QString &result,
                              const QStringList &paths = {})
{
    QVariantMap out = toolEvent(QStringLiteral("tool.finish"), sessionId, cwd,
                                 correlationId, callId, tool, QString(), paths);
    out.insert(QStringLiteral("ok"), ok);
    out.insert(QStringLiteral("isWrite"), isWrite);
    out.insert(QStringLiteral("externalWrite"), externalWrite);
    out.insert(QStringLiteral("result"), result.left(8192));
    return out;
}

inline QVariantMap contextResync(const QString &sessionId, const QString &cwd,
                                 const QString &correlationId, const QString &reason,
                                 const QStringList &paths, const QString &graphReport)
{
    QVariantMap out = base(QStringLiteral("context.resync"), sessionId, cwd, correlationId);
    out.insert(QStringLiteral("reason"), reason);
    out.insert(QStringLiteral("paths"), paths);
    out.insert(QStringLiteral("graphReport"), graphReport.left(4096));
    return out;
}

inline void collectPathValue(const QJsonValue &value, QStringList &out)
{
    if (value.isString()) {
        QString path = value.toString().trimmed();
        path.replace(QLatin1Char('\\'), QLatin1Char('/'));
        path = QDir::cleanPath(path);
        if (!path.isEmpty() && path != QLatin1String(".")) out.append(path);
    } else if (value.isArray()) {
        for (const QJsonValue &item : value.toArray()) collectPathValue(item, out);
    }
}

// Detecta comandos shell con una mutación de filesystem aunque el proveedor no
// haya marcado la tool como write. No intenta interpretar un shell completo:
// sólo reconoce verbos/redirecciones inequívocos y deja pasar builds, tests y
// comandos de consulta. La política de coordinación usa esta señal para exigir
// que el agente declare `changed_paths` antes de ejecutar una mutación opaca.
inline bool shellCommandMayMutate(const QString &command)
{
    const QString value = command.trimmed();
    if (value.isEmpty()) return false;

    static const QRegularExpression verb(
        QStringLiteral(
            "(^|[;&|]\\s*)"
            "(?:tee|touch|mkdir|md|cp|mv|rm|del|erase|rmdir|rd|"
            "copy-item|move-item|remove-item|rename-item|new-item|"
            "set-content|add-content|out-file|"
            "git\\s+(?:apply|checkout|restore|reset|clean|mv|rm)|"
            "sed\\s+[^\\r\\n]*\\s-i(?:\\s|$)|"
            "perl\\s+[^\\r\\n]*\\s-i(?:\\s|$))"),
        QRegularExpression::CaseInsensitiveOption);
    if (verb.match(value).hasMatch()) return true;

    // Redirecciones y pipe a tee mutan aunque el verbo anterior sea una
    // consulta. Se exige un destino no vacío; `2>&1` solo no es una mutación.
    static const QRegularExpression redirect(
        QStringLiteral("(?:^|\\s)(?:>>?|\\|\\s*tee)\\s*[^\\s&|]+"),
        QRegularExpression::CaseInsensitiveOption);
    if (redirect.match(value).hasMatch()) return true;

    // Python/Node y similares pueden escribir mediante APIs embebidas. Sólo
    // marcamos la forma evidente; no bloqueamos comandos arbitrarios de build.
    static const QRegularExpression embeddedWriter(
        QStringLiteral("(?:python(?:3)?|python\\.exe|node(?:\\.exe)?)"
                       "[^\\r\\n]*(?:open\\s*\\([^)]*(?:['\\\"](?:w|a|x|wb|ab)"
                       "['\\\"])[^)]*\\)|write_text\\s*\\(|writeFile(?:Sync)?\\s*\\()"),
        QRegularExpression::CaseInsensitiveOption);
    return embeddedWriter.match(value).hasMatch();
}

// Deduce qué archivos toca un comando POSIX simple. Devuelve false ante cualquier duda
// (variables, comodines, sustituciones, código embebido que escribe, verbos desconocidos,
// rutas fuera del proyecto): ahí se sigue exigiendo `changed_paths`. `paths` trae sólo
// rutas del proyecto; crear temporales en /tmp se acepta y no figura.
inline bool inferShellMutationPaths(const QString &command, const QString &cwd, QStringList *paths)
{
    struct Token { QString text; bool op = false; bool dynamic = false; };
    static const QRegularExpression embeddedWrite(QStringLiteral(
        "open\\s*\\([^\\n]*['\"][rbt]*[wax+][rwabt+]*['\"]|write_text|write_bytes|writeFile|appendFile|"
        "unlink|rmtree|shutil\\.|subprocess|os\\.(?:remove|rename|replace|rmdir|mkdir|makedirs|system)"));
    static const QRegularExpression interpreter(QStringLiteral(
        "^(?:.*/)?(?:python[\\d.]*|node)$"));
    static const QRegularExpression shell(QStringLiteral("^(?:.*/)?(?:sh|bash|zsh|dash|ksh|perl|ruby|php)$"));

    // Tokens, con los heredocs aparte: su cuerpo es texto, salvo que lo lea un intérprete.
    QList<Token> tokens;
    QList<QPair<int, QString>> bodies;               // token del delimitador → cuerpo
    QList<int> pendingDocs;
    Token word; bool inWord = false;
    const auto flush = [&] { if (inWord) tokens.append(word); word = Token(); inWord = false; };
    const int n = int(command.size());
    for (int i = 0; i < n; ++i) {
        const QChar ch = command.at(i), next = i + 1 < n ? command.at(i + 1) : QChar();
        if (ch == QLatin1Char('\'')) {
            const int end = int(command.indexOf(QLatin1Char('\''), i + 1));
            if (end < 0) return false;
            word.text += command.mid(i + 1, end - i - 1); inWord = true; i = end;
        } else if (ch == QLatin1Char('"')) {
            inWord = true;
            for (++i; i < n && command.at(i) != QLatin1Char('"'); ++i) {
                if (command.at(i) == QLatin1Char('`')) return false;
                if (command.at(i) == QLatin1Char('$')) {
                    if (i + 1 < n && command.at(i + 1) == QLatin1Char('(')) return false;
                    word.dynamic = true;
                }
                if (command.at(i) == QLatin1Char('\\') && i + 1 < n) ++i;
                word.text += command.at(i);
            }
            if (i >= n) return false;
        } else if (ch == QLatin1Char('\\')) {
            if (next == QLatin1Char('\n')) { ++i; continue; }
            return false;                            // también rutas de Windows
        } else if (ch == QLatin1Char('`') || ch == QLatin1Char('(') || ch == QLatin1Char(')')) {
            return false;
        } else if (ch == QLatin1Char('#') && !inWord) {
            while (i + 1 < n && command.at(i + 1) != QLatin1Char('\n')) ++i;
        } else if (ch == QLatin1Char('\n')) {
            flush(); tokens.append({QStringLiteral(";"), true});
            for (const int doc : std::as_const(pendingDocs)) {
                QString body; bool closed = false;
                while (i + 1 < n && !closed) {
                    int end = int(command.indexOf(QLatin1Char('\n'), i + 1));
                    if (end < 0) end = n;
                    const QString line = command.mid(i + 1, end - i - 1);
                    i = end;
                    closed = line.trimmed() == tokens.at(doc).text;
                    if (!closed) body += line + QLatin1Char('\n');
                }
                if (!closed) return false;
                bodies.append({doc, body});
                tokens.append({QStringLiteral(";"), true});
            }
            pendingDocs.clear();
        } else if (ch.isSpace()) {
            const bool closesDoc = inWord && !tokens.isEmpty() && tokens.last().text == QLatin1String("<<");
            flush();
            if (closesDoc) pendingDocs << int(tokens.size()) - 1;
        } else if (QStringLiteral(";|&<>").contains(ch)) {
            const bool fd = inWord && (ch == QLatin1Char('>') || ch == QLatin1Char('<'))
                && (word.text == QLatin1String("1") || word.text == QLatin1String("2"));
            if (fd) { word = Token(); inWord = false; }
            const bool closesDoc = inWord && !tokens.isEmpty() && tokens.last().text == QLatin1String("<<");
            flush();
            if (closesDoc) pendingDocs << int(tokens.size()) - 1;
            QString op(ch);
            while (i + 1 < n && QStringLiteral(";|&<>").contains(command.at(i + 1)) && op.size() < 3)
                op += command.at(++i);
            if (op == QLatin1String("<<") && i + 1 < n && command.at(i + 1) == QLatin1Char('-')) ++i;
            tokens.append({op, true});
        } else {
            if (QStringLiteral("$*?~{[").contains(ch)) {
                if (ch == QLatin1Char('$') && next == QLatin1Char('(')) return false;
                word.dynamic = true;
            }
            word.text += ch; inWord = true;
        }
        // El delimitador del heredoc termina también con el salto de línea.
        if (i + 1 < n && command.at(i + 1) == QLatin1Char('\n') && inWord
            && !tokens.isEmpty() && tokens.last().text == QLatin1String("<<")) {
            flush(); pendingDocs << int(tokens.size()) - 1;
        }
    }
    flush();
    if (!pendingDocs.isEmpty()) return false;

    QString base;                                    // directorio actual, relativo a cwd
    const QString root = QDir::cleanPath(QDir::fromNativeSeparators(cwd));
    QStringList found, temporary;
    // Fuera del proyecto sólo se admite crear en /tmp, y borrar lo creado acá mismo.
    const auto add = [&](const Token &t, bool creates) {
        if (t.dynamic || t.text.isEmpty() || root.isEmpty()) return false;
        if (t.text == QLatin1String("/dev/null")) return true;
        const QString full = QDir::cleanPath(QDir::isAbsolutePath(t.text) ? t.text
            : (QDir::isAbsolutePath(base) ? base : root + QLatin1Char('/') + base)
                  + QLatin1Char('/') + t.text);
        if (full.startsWith(root + QLatin1Char('/'))) { found << full.mid(root.size() + 1); return true; }
        if (creates && full.startsWith(QLatin1String("/tmp/"))) { temporary << full; return true; }
        return temporary.contains(full);
    };
    QList<Token> cmd; QString allDocs; bool ok = true;
    const auto finish = [&] {
        int k = 0;
        static const QRegularExpression assignment(QStringLiteral("^[A-Za-z_]\\w*="));
        while (k < cmd.size() && assignment.match(cmd.at(k).text).hasMatch()) ++k;
        const QString verb = k < cmd.size() ? cmd.at(k).text : QString();
        QList<Token> args; QString raw;
        for (int i = k; i < cmd.size(); ++i) {
            raw += cmd.at(i).text + QLatin1Char(' ');
            if (i == k) continue;
            if (cmd.at(i).text.startsWith(QLatin1Char('-')) && cmd.at(i).text.size() > 1) {
                // Opciones con valor (-t destino, --reference=…) cambian qué es una ruta.
                if (cmd.at(i).text.startsWith(QLatin1String("--")) || cmd.at(i).text.contains(QLatin1Char('t')))
                    if (verb == QLatin1String("cp") || verb == QLatin1String("mv") || verb == QLatin1String("touch")) ok = false;
            } else {
                args << cmd.at(i);
            }
        }
        if (verb.isEmpty()) {
        } else if (k < cmd.size() && cmd.at(k).dynamic) {
            ok = false;
        } else if (verb == QLatin1String("cd")) {
            if (args.size() != 1 || args.first().dynamic || args.first().text == QLatin1String("-")) ok = false;
            else {
                const QString to = QDir::cleanPath(QDir::isAbsolutePath(args.first().text) ? args.first().text
                    : (QDir::isAbsolutePath(base) ? base : root + QLatin1Char('/') + base)
                          + QLatin1Char('/') + args.first().text);
                base = to == root ? QString() : to.startsWith(root + QLatin1Char('/')) ? to.mid(root.size() + 1) : to;
            }
        } else if (verb == QLatin1String("touch") || verb == QLatin1String("mkdir") || verb == QLatin1String("tee")) {
            for (const Token &t : std::as_const(args)) ok = ok && add(t, true);
        } else if (verb == QLatin1String("rm")) {
            for (const Token &t : std::as_const(args)) ok = ok && add(t, false);
        } else if (verb == QLatin1String("cp")) {
            ok = ok && args.size() >= 2 && add(args.last(), true);
        } else if (verb == QLatin1String("mv")) {
            ok = ok && args.size() >= 2;
            for (int i = 0; i < args.size(); ++i) ok = ok && add(args.at(i), i == args.size() - 1);
        } else if (shell.match(verb).hasMatch()) {
            ok = false;
        } else if (interpreter.match(verb).hasMatch()) {
            if (embeddedWrite.match(raw + allDocs).hasMatch() || shellCommandMayMutate(raw)) ok = false;
        } else {
            // Verbos que ejecutan otro comando o que mutan de una forma que no se modela.
            static const QSet<QString> opaque{QStringLiteral("eval"), QStringLiteral("xargs"),
                QStringLiteral("find"), QStringLiteral("env"), QStringLiteral("sudo"), QStringLiteral("sed"),
                QStringLiteral("dd"), QStringLiteral("install"), QStringLiteral("ln"), QStringLiteral("rsync"),
                QStringLiteral("tar"), QStringLiteral("unzip"), QStringLiteral("patch"), QStringLiteral("truncate"),
                QStringLiteral("time"), QStringLiteral("timeout"), QStringLiteral("nohup"), QStringLiteral("exec"),
                QStringLiteral("for"), QStringLiteral("while"), QStringLiteral("if"), QStringLiteral("do"),
                QStringLiteral("then"), QStringLiteral("else"), QStringLiteral("source"), QStringLiteral("."),
                QStringLiteral("elif"), QStringLiteral("!")};
            // `nice rm x`, `command mv a b`: el verbo que muta viene como argumento.
            static const QSet<QString> mutators{QStringLiteral("rm"), QStringLiteral("mv"), QStringLiteral("cp"),
                QStringLiteral("tee"), QStringLiteral("touch"), QStringLiteral("mkdir"), QStringLiteral("rmdir"),
                QStringLiteral("sed"), QStringLiteral("perl"), QStringLiteral("dd"), QStringLiteral("sh"),
                QStringLiteral("bash")};
            for (const Token &t : std::as_const(args)) ok = ok && !mutators.contains(t.text);
            if (opaque.contains(verb) || shellCommandMayMutate(raw)) ok = false;
        }
        cmd.clear();
    };
    for (int i = 0; i < tokens.size() && ok; ++i) {
        const Token &t = tokens.at(i);
        if (!t.op) { cmd << t; continue; }
        if (t.text == QLatin1String("<<")) {
            ++i;
            for (const auto &b : std::as_const(bodies))
                if (b.first == i) {
                    allDocs += b.second;
                    // Sin comillas en el delimitador, el shell expande el cuerpo.
                    if (b.second.contains(QLatin1String("$(")) || b.second.contains(QLatin1Char('`'))) ok = false;
                }
        } else if (t.text == QLatin1String("<")) {
            ++i;
        } else if (t.text == QLatin1String(">&")) {
            if (i + 1 < tokens.size() && !tokens.at(i + 1).op
                && (tokens.at(i + 1).text == QLatin1String("1") || tokens.at(i + 1).text == QLatin1String("2"))) ++i;
            else ok = false;
        } else if (t.text == QLatin1String(">") || t.text == QLatin1String(">>") || t.text == QLatin1String("&>")) {
            if (i + 1 >= tokens.size() || tokens.at(i + 1).op || !add(tokens.at(i + 1), true)) ok = false;
            ++i;
        } else if (t.text == QLatin1String(";") || t.text == QLatin1String("|")
                   || t.text == QLatin1String("&&") || t.text == QLatin1String("||")) {
            finish();
        } else {
            ok = false;
        }
    }
    if (ok) finish();
    if (!ok) return false;
    found.removeDuplicates();
    found.sort(Qt::CaseInsensitive);
    *paths = found;
    return true;
}

// Extrae rutas de inputs de tools conocidas sin asumir un proveedor concreto.
// Para apply_patch soporta tanto el campo file_path como los encabezados del
// patch que suelen viajar dentro de tool_input.command.
inline QStringList changedPathsFromToolInput(const QString &toolName,
                                             const QJsonObject &input)
{
    QStringList paths;
    const QStringList keys{QStringLiteral("path"), QStringLiteral("file_path"),
                           QStringLiteral("filePath"), QStringLiteral("filename"),
                           QStringLiteral("target"), QStringLiteral("destination"),
                           QStringLiteral("paths"), QStringLiteral("files"),
                           QStringLiteral("changed_paths"), QStringLiteral("changedPaths")};
    for (const QString &key : keys)
        if (input.contains(key)) collectPathValue(input.value(key), paths);

    const QStringList nestedKeys{QStringLiteral("arguments"), QStringLiteral("payload")};
    for (const QString &key : nestedKeys) {
        const QJsonObject nested = input.value(key).toObject();
        if (!nested.isEmpty()) paths << changedPathsFromToolInput(toolName, nested);
    }

    const QString command = input.value(QStringLiteral("command")).toString();
    const QString lowerTool = toolName.trimmed().toLower();
    if (lowerTool == QLatin1String("apply_patch")
        || command.contains(QStringLiteral("*** Begin Patch"))) {
        static const QRegularExpression patchHeader(
            QStringLiteral("^\\s*\\*\\*\\*\\s+(?:Update|Add|Delete) File:\\s*(.+?)\\s*$"),
            QRegularExpression::MultilineOption);
        for (auto it = patchHeader.globalMatch(command); it.hasNext();)
            paths.append(it.next().captured(1).trimmed());
    }

    QSet<QString> unique;
    QStringList normalized;
    for (const QString &raw : paths) {
        QString path = raw.trimmed();
        path.replace(QLatin1Char('\\'), QLatin1Char('/'));
        path = QDir::cleanPath(path);
        if (path.isEmpty() || path == QLatin1String(".") || unique.contains(path)) continue;
        unique.insert(path);
        normalized.append(path);
    }
    normalized.sort(Qt::CaseInsensitive);
    return normalized;
}

} // namespace AgentLifecycle
