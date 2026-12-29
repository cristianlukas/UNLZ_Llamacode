#pragma once

#include <QString>
#include <QStringList>

// Checks the machine-verifiable epistemic/citation contract of a proactive
// analysis. It cannot prove that the cited source supports a claim; it requires
// source-reported data (explicitly unverified) and agent inferences to remain in
// separate sections, with citations on every line in both sections.
namespace ProactiveResponseValidator {

QString evidenceCitationFailure(const QString &response,
                               const QStringList &allowedReferences,
                               const QString &language = QStringLiteral("es"));

} // namespace ProactiveResponseValidator
