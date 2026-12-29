#include "ProactiveResponseValidator.h"

#include <QRegularExpression>
#include <QSet>

namespace {
QString normalizedHeading(QString line)
{
    line = line.trimmed();
    while (line.startsWith(QLatin1Char('#'))) line.remove(0, 1);
    line = line.trimmed();
    if (line.startsWith(QStringLiteral("**")) && line.endsWith(QStringLiteral("**")))
        line = line.mid(2, line.size() - 4).trimmed();
    if (line.endsWith(QLatin1Char(':'))) line.chop(1);
    return line.trimmed().toCaseFolded();
}

QString withoutListMarker(QString line)
{
    line = line.trimmed();
    static const QRegularExpression marker(
        QStringLiteral("^(?:[-*•]\\s+|\\d+[.)]\\s+)"));
    line.remove(marker);
    return line.trimmed();
}
} // namespace

namespace ProactiveResponseValidator {

QString evidenceCitationFailure(const QString &response,
                               const QStringList &allowedReferences,
                               const QString &language)
{
    if (response.trimmed().isEmpty())
        return QStringLiteral("empty_response");
    if (response.size() > 256 * 1024)
        return QStringLiteral("response_too_long");

    QSet<QString> allowed;
    for (const QString &value : allowedReferences) {
        const QString reference = value.trimmed().toUpper();
        if (QRegularExpression(QStringLiteral("^E[1-9][0-9]*$")).match(reference).hasMatch())
            allowed.insert(reference);
    }
    if (allowed.isEmpty()) return QStringLiteral("no_allowed_evidence");

    static const QRegularExpression referencePattern(QStringLiteral("\\[E[1-9][0-9]*\\]"));
    for (auto it = referencePattern.globalMatch(response); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        const QString reference = match.captured().mid(1, match.captured().size() - 2);
        if (!allowed.contains(reference.toUpper()))
            return QStringLiteral("unknown_evidence_reference");
    }

    static const QRegularExpression citationAtEnd(
        QStringLiteral("\\[E[1-9][0-9]*\\][.!?]*\\s*$"));
    const bool english = language.trimmed().toCaseFolded().startsWith(QLatin1String("en"));
    const QSet<QString> requiredSections = english
        ? QSet<QString>{QStringLiteral("source-reported data (not independently verified)"),
                        QStringLiteral("agent inferences"),
                        QStringLiteral("missing information")}
        : QSet<QString>{QStringLiteral("datos reportados por la fuente (sin verificación independiente)"),
                        QStringLiteral("inferencias del agente"),
                        QStringLiteral("datos faltantes")};
    QSet<QString> seenSections;
    QString currentSection;
    bool hasSourceDataLine = false;
    const QStringList lines = response.split(QLatin1Char('\n'));
    for (QString line : lines) {
        const QString heading = normalizedHeading(line);
        if (requiredSections.contains(heading)) {
            if (seenSections.contains(heading))
                return QStringLiteral("duplicate_section");
            seenSections.insert(heading);
            currentSection = heading;
            continue;
        }
        line = withoutListMarker(line);
        if (line.isEmpty()) continue;
        if (currentSection.isEmpty())
            return QStringLiteral("content_outside_sections");
        if (currentSection == (english
                ? QStringLiteral("source-reported data (not independently verified)")
                : QStringLiteral("datos reportados por la fuente (sin verificación independiente)"))) {
            hasSourceDataLine = true;
            if (!citationAtEnd.match(line).hasMatch())
                return QStringLiteral("uncited_source_data");
        } else if (currentSection == (english ? QLatin1String("agent inferences")
                                              : QLatin1String("inferencias del agente"))
                   && !citationAtEnd.match(line).hasMatch()) {
            return QStringLiteral("uncited_inference");
        }
    }

    if (seenSections != requiredSections)
        return QStringLiteral("required_sections_missing");
    if (!hasSourceDataLine) return QStringLiteral("source_data_missing");
    if (!referencePattern.match(response).hasMatch())
        return QStringLiteral("evidence_citation_missing");
    return {};
}

} // namespace ProactiveResponseValidator
