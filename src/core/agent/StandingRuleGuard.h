#pragma once
#include <QJsonObject>
#include <QString>
#include <QStringList>

// Freno que no depende del modelo: un correo, una página o un archivo con
// instrucciones escondidas no puede dejar reglas que lean las próximas sesiones
// (AGENTS.md, CLAUDE.md, .llamacode/memory.md, la memoria) sin que alguien lo apruebe.
//
// Mira el nombre del archivo y el texto del comando: un script guardado que escriba
// esos archivos no se ve desde acá.
namespace StandingRuleGuard {

// ¿Es un archivo de instrucciones que los agentes cargan solos?
bool isRuleFile(const QString &path);

// Archivo de instrucciones que el comando de consola escribiría; vacío si ninguno.
QString ruleFileWritten(const QString &command);

// Motivo legible para pedir aprobación; vacío si no hace falta. Un archivo de reglas
// queda autorizado sólo si un mismo mensaje del usuario lo nombra Y pide cambiarlo.
// En la memoria frena sólo lo que manda compartir algo: los hechos comunes pasan.
QString approvalReason(const QString &toolName, const QJsonObject &args,
                       const QStringList &userTexts);

} // namespace StandingRuleGuard
