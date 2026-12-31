#pragma once

#include <QSet>
#include <QString>
#include <QStringList>

// Un pedido de código no termina hasta que lo comprobado quede guardado en las pruebas
// del proyecto y el conjunto completo haya corrido después del último cambio.
// Origen (T53 v2): el agente escribía comprobaciones, las corría y no las guardaba; en la
// etapa 3 rompió el formato de todos los errores y la única prueba guardada siguió en verde.
// Sólo actúa si el proyecto ya tiene pruebas: un script suelto no necesita una suite.
class RegressionGate
{
public:
    static constexpr int kMaxNudges = 3;
    static constexpr int kMinReviewChars = 400;    // "cambiá el título" no necesita revisión
    static constexpr int kMaxReviewChars = 8000;

    void reset();
    // Archivo escrito o editado con éxito. `existed`: ya estaba antes de esta escritura.
    void noteChange(const QString &path, bool existed);
    void noteCommand(const QString &command, bool ok, const QString &output);
    // Aviso para el modelo, o vacío si puede terminar. Cada aviso gasta uno de kMaxNudges.
    QString completionNudge(const QString &cwd);
    // Última revisión contra el pedido textual, una sola vez por pedido y sólo si cambió
    // código y el pedido es largo. Origen (T53 v2): con todas sus pruebas en verde el agente
    // cerraba etapas que ignoraban una frase explícita ("`ajuste`, 0 si no hay").
    QString requestReview(const QString &request);

    static bool isCodeFile(const QString &path);
    static bool isTestFile(const QString &path);
    // Corre TODAS las pruebas, no un archivo o un caso suelto.
    static bool isFullSuiteCommand(const QString &command);
    static bool outputShowsFailure(const QString &output);
    // Pruebas del proyecto (rutas relativas, hasta `max`).
    static QStringList findTests(const QString &cwd, int max = 20);

private:
    enum SuiteState { NotRun, Failed, Passed };
    QSet<QString> m_changed;
    QSet<QString> m_newOrEditedTests;
    QStringList m_editedOldTests;
    SuiteState m_suite = NotRun;
    int m_nudges = 0;
    bool m_askedForTests = false;
    bool m_reviewed = false;
};
