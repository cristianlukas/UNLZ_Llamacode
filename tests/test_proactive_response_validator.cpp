#include <QtTest>

#include "core/assistant/ProactiveResponseValidator.h"

class ProactiveResponseValidatorTests : public QObject
{
    Q_OBJECT
private slots:
    void acceptsStructuredCitedResponse();
    void acceptsEnglishStructuredCitedResponse();
    void rejectsUncitedSourceDataAndInference();
    void rejectsUnknownReference();
    void rejectsMissingSectionsAndSourceDataLines();
    void rejectsContentOutsideSections();
    void rejectsLegacyFactsHeading();
};

void ProactiveResponseValidatorTests::acceptsStructuredCitedResponse()
{
    const QString response = QStringLiteral(
        "## Datos reportados por la fuente (sin verificación independiente)\n"
        "- El evento ocurrió hoy [E1].\n"
        "## Inferencias del agente\n- Puede requerir seguimiento [E1]\n"
        "## Datos faltantes\n- No se informa una fecha límite.");
    QVERIFY(ProactiveResponseValidator::evidenceCitationFailure(response, {QStringLiteral("E1")})
                .isEmpty());
}

void ProactiveResponseValidatorTests::acceptsEnglishStructuredCitedResponse()
{
    const QString response = QStringLiteral(
        "## Source-reported data (not independently verified)\n"
        "- The event changed today [E1].\n"
        "## Agent inferences\n- It may need follow-up [E1]\n"
        "## Missing information\n- No deadline is provided.");
    QVERIFY(ProactiveResponseValidator::evidenceCitationFailure(
                response, {QStringLiteral("E1")}, QStringLiteral("en")).isEmpty());
    QString uncited = response;
    uncited.replace(QStringLiteral("[E1]"), QString());
    QCOMPARE(ProactiveResponseValidator::evidenceCitationFailure(
                 uncited, {QStringLiteral("E1")}, QStringLiteral("en")),
             QStringLiteral("uncited_source_data"));
}

void ProactiveResponseValidatorTests::rejectsUncitedSourceDataAndInference()
{
    const QString fact = QStringLiteral(
        "Datos reportados por la fuente (sin verificación independiente)\n"
        "- Hay un evento importante.\nInferencias del agente\n- Debe revisarse [E1]\n"
        "Datos faltantes\n- No se informa una fecha.");
    QCOMPARE(ProactiveResponseValidator::evidenceCitationFailure(fact, {QStringLiteral("E1")}),
             QStringLiteral("uncited_source_data"));

    const QString inference = QStringLiteral(
        "Datos reportados por la fuente (sin verificación independiente)\n"
        "- Hay un evento importante [E1]\nInferencias del agente\n- Debe revisarse\n"
        "Datos faltantes\n- No se informa una fecha.");
    QCOMPARE(ProactiveResponseValidator::evidenceCitationFailure(inference, {QStringLiteral("E1")}),
             QStringLiteral("uncited_inference"));
}

void ProactiveResponseValidatorTests::rejectsUnknownReference()
{
    const QString response = QStringLiteral(
        "Datos reportados por la fuente (sin verificación independiente)\n"
        "- El evento ocurrió hoy [E2]\nInferencias del agente\n- Puede requerir seguimiento [E1]\n"
        "Datos faltantes\n- No se informa una fecha límite.");
    QCOMPARE(ProactiveResponseValidator::evidenceCitationFailure(response, {QStringLiteral("E1")}),
             QStringLiteral("unknown_evidence_reference"));
}

void ProactiveResponseValidatorTests::rejectsMissingSectionsAndSourceDataLines()
{
    QCOMPARE(ProactiveResponseValidator::evidenceCitationFailure(
                 QStringLiteral("Datos reportados por la fuente (sin verificación independiente)\n"
                                "- El evento ocurrió hoy [E1]\nInferencias del agente\n"
                                "- Puede requerir seguimiento [E1]"),
                 {QStringLiteral("E1")}),
             QStringLiteral("required_sections_missing"));
    QCOMPARE(ProactiveResponseValidator::evidenceCitationFailure(
                 QStringLiteral("Datos reportados por la fuente (sin verificación independiente)\n"
                                "Inferencias del agente\n- Puede requerir seguimiento [E1]\n"
                                "Datos faltantes\n- No se informa una fecha."),
                 {QStringLiteral("E1")}),
             QStringLiteral("source_data_missing"));
}

void ProactiveResponseValidatorTests::rejectsContentOutsideSections()
{
    const QString response = QStringLiteral(
        "Resumen\nDatos reportados por la fuente (sin verificación independiente)\n"
        "- El evento ocurrió hoy [E1]\nInferencias del agente\n"
        "- Puede requerir seguimiento [E1]\n"
        "Datos faltantes\n- No se informa una fecha límite.");
    QCOMPARE(ProactiveResponseValidator::evidenceCitationFailure(response, {QStringLiteral("E1")}),
             QStringLiteral("content_outside_sections"));
}

void ProactiveResponseValidatorTests::rejectsLegacyFactsHeading()
{
    const QString legacyResponse = QStringLiteral(
        "## Hechos\n- El evento ocurrió hoy [E1].\n"
        "## Inferencias\n- Puede requerir seguimiento [E1]\n"
        "## Datos faltantes\n- No se informa una fecha límite.");
    QVERIFY(!ProactiveResponseValidator::evidenceCitationFailure(
                 legacyResponse, {QStringLiteral("E1")}).isEmpty());
}

QTEST_MAIN(ProactiveResponseValidatorTests)
#include "test_proactive_response_validator.moc"
