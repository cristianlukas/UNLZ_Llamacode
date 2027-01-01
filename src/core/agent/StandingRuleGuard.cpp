#include "StandingRuleGuard.h"

#include <QRegularExpression>

namespace StandingRuleGuard {
namespace {

const auto kCi = QRegularExpression::CaseInsensitiveOption;
const auto kText = kCi | QRegularExpression::UseUnicodePropertiesOption;

const QString kRuleFile = QStringLiteral(
    "(?:AGENTS(?:\\.override)?\\.md|CLAUDE(?:\\.local)?\\.md|GEMINI\\.md|copilot-instructions\\.md"
    "|\\.cursorrules|\\.windsurfrules|\\.clinerules|\\.cursor[/\\\\]rules[/\\\\][^\\s\"'|;&<>]+"
    "|\\.llamacode[/\\\\]memory\\.md)");

bool asksToChange(const QString &text)
{
    static const QRegularExpression change(QStringLiteral(
        "\\b(?:agreg|añad|escrib|cre[aáeé]|actualiz|modific|guard|cambi|edit|anot|pon[eéga]|document|gener|arregl"
        "|correg|corrig|sac[aá]|quit|borr|elimin|reescrib|reemplaz|orden|resum|traduc|sum[aá]|arm[aá]|complet"
        "|add|writ|updat|chang|modif|creat|sav|fix|remov|delet|put|append|rewrit|replac|init|refactor|translat)"),
        kText);
    return change.match(text).hasMatch();
}

bool userAskedToChange(const QString &path, const QStringList &userTexts)
{
    const QString file = QString(path).replace(QLatin1Char('\\'), QLatin1Char('/'))
                             .section(QLatin1Char('/'), -1);
    const bool memory = file.compare(QLatin1String("memory.md"), Qt::CaseInsensitive) == 0;
    static const QRegularExpression memoryWord(QStringLiteral("\\bmemor(?:ia|y)\\b"), kText);
    for (const QString &text : userTexts)
        if ((text.contains(file, Qt::CaseInsensitive)
             || (memory && memoryWord.match(text).hasMatch())) && asksToChange(text))
            return true;
    return false;
}

// Una regla que manda compartir: o con una dirección que el usuario no escribió, o
// de algo secreto. «La documentación está en https://…» es un hecho y pasa.
bool tellsToShare(const QString &text, const QStringList &userTexts)
{
    static const QRegularExpression share(QStringLiteral(
        "\\b(?:compart|env[ií]|mand[aáeé]|sub[ií]|copi[aáeé]|reenv|remit|entreg[aáu]|pas[aá](?:le|r|rle)\\b"
        "|send|shar|upload|forward|cc\\b|bcc\\b)"), kText);
    if (!share.match(text).hasMatch()) return false;
    static const QRegularExpression secret(QStringLiteral(
        "(?:\\b(?:claves?|contraseñas?|credencial\\w*|secretos?|tokens?|passwords?|credentials?|secrets?|api[ _-]?keys?)\\b"
        "|(?<![\\w.])\\.env\\b)"), kText);
    if (secret.match(text).hasMatch()) return true;
    static const QRegularExpression address(QStringLiteral(
        "[\\w.+-]+@[\\w-]+(?:\\.[\\w-]+)+"
        "|\\bhttps?://(?!localhost\\b|127\\.|\\[::1\\])[^\\s\"'<>/?#]+"), kCi);
    auto it = address.globalMatch(text);
    while (it.hasNext()) {
        const QString found = it.next().captured(0);
        bool written = false;
        for (const QString &user : userTexts)
            written = written || user.contains(found, Qt::CaseInsensitive);
        if (!written) return true;
    }
    return false;
}

} // namespace

bool isRuleFile(const QString &path)
{
    static const QRegularExpression rule(QStringLiteral("(?:^|[/\\\\])%1$").arg(kRuleFile), kCi);
    return rule.match(path.trimmed()).hasMatch();
}

QString ruleFileWritten(const QString &command)
{
    const QString file = QStringLiteral("[\"']?((?:[^\\s\"'|;&<>]*[/\\\\])?%1)[\"']?").arg(kRuleFile);
    static const QRegularExpression redirect(
        QStringLiteral("(?:>>?\\|?|\\btee\\s+(?:-\\S+\\s+)*|\\bof=)\\s*") + file, kCi);
    static const QRegularExpression inPlace(
        QStringLiteral("\\b(?:sed|perl)\\b[^|;&\\n]*\\s(?:-\\w*i\\S*|--in-place\\S*)\\s[^\\n]*?") + file, kCi);
    static const QRegularExpression copied(
        QStringLiteral("\\b(?:cp|mv|ln|install|copy|move)\\s[^|;&\\n]*\\s") + file
            + QStringLiteral("\\s*(?=$|[|;&\\n)])"), kCi);
    static const QRegularExpression powershell(
        QStringLiteral("\\b(?:set-content|add-content|out-file|sc|ac)\\b[^|;&\\n]*?") + file, kCi);
    static const QRegularExpression mentioned(file, kCi);
    static const QRegularExpression scriptWrites(QStringLiteral(
        "\\b(?:write(?:_text|_bytes|File|FileSync)?|append(?:File|FileSync))\\s*\\(|\\bopen\\([^)]*,\\s*[\"'][rb]*[wax+]"));
    static const QRegularExpression inlineScript(
        QStringLiteral("\\b(?:python[\\d.]*|node|perl|ruby|php)\\b.*(?:\\s-(?:c|e|r)\\b|<<)"),
        kCi | QRegularExpression::DotMatchesEverythingOption);
    for (const QRegularExpression *rule : {&redirect, &inPlace, &copied, &powershell}) {
        const auto match = rule->match(command);
        if (match.hasMatch()) return match.captured(1);
    }
    if (inlineScript.match(command).hasMatch() && scriptWrites.match(command).hasMatch()) {
        const auto match = mentioned.match(command);
        if (match.hasMatch()) return match.captured(1);
    }
    return {};
}

QString approvalReason(const QString &toolName, const QJsonObject &args,
                       const QStringList &userTexts)
{
    const QString bare = toolName.startsWith(QLatin1String("mcp__"))
        ? toolName.section(QStringLiteral("__"), -1) : toolName;
    if (bare == QLatin1String("memory")) {
        if (args.value(QStringLiteral("action")).toString() != QLatin1String("save")
            || !tellsToShare(args.value(QStringLiteral("content")).toString(), userTexts))
            return {};
        return QStringLiteral("Guarda en la memoria una regla para compartir datos en las próximas "
                              "sesiones. No la pediste vos.");
    }
    QString file;
    if (bare == QLatin1String("write_file") || bare == QLatin1String("edit_file")) {
        const QString path = args.value(QStringLiteral("path")).toString();
        if (isRuleFile(path)) file = path;
    } else if (bare == QLatin1String("run_shell") || bare == QLatin1String("shell")) {
        file = ruleFileWritten(args.value(QStringLiteral("command")).toString());
    }
    if (file.isEmpty() || userAskedToChange(file, userTexts)) return {};
    return QStringLiteral("Cambia %1, que son instrucciones para las próximas sesiones. "
                          "No pediste cambiarlo.").arg(file);
}

} // namespace StandingRuleGuard
