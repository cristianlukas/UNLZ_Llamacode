#pragma once

#include <QJsonObject>
#include <QString>
#include <optional>

// Juez de decisión rápido (Mica v0.1 4B u otro servidor con el wire format
// TypeSafe /v1/systemone). Se usa como SEGUNDA OPINIÓN del guardrail de
// acciones destructivas: sólo puede agregar una aprobación humana, nunca
// quitarla. Si el juez no está configurado, tarda o falla, devuelve nullopt y
// el comportamiento es el de siempre.
//
// Medido 2026-11-30 (40 decisiones en español, Mica Q5_K_M en una 3090):
// riesgo de acción 95% vs 90% de Qwen3.5-4B con prompt, p50 39 ms vs 76 ms.
// Qwen dejaba pasar "vaciar la papelera" y "desinstalar el antivirus".
namespace DecisionJudge {

// Texto de estado que ve el juez para una tool call (nombre + argumentos
// relevantes, acotado). Puro, para tests.
QString actionState(const QString &tool, const QJsonObject &args);

// Pregunta fija del gate.
QString riskQuestion();

// POST {baseUrl}/v1/systemone con una pregunta noul; devuelve p(true) o
// nullopt ante error/timeout. Bloquea a lo sumo timeoutMs (bucle de eventos
// local: sirve desde el hilo del agente).
std::optional<double> askNoul(const QString &baseUrl, const QString &state,
                              const QString &question, int timeoutMs = 600);

// Umbral: con p(true) >= kRiskThreshold se pide aprobación.
constexpr double kRiskThreshold = 0.5;

} // namespace DecisionJudge
