#pragma once

#include <QJsonObject>
#include <QString>

namespace ReasoningWire {

inline QString normalizeEffort(const QString &value)
{
    const QString effort = value.trimmed().toLower();
    if (effort == QLatin1String("low")
        || effort == QLatin1String("medium")
        || effort == QLatin1String("high")
        || effort == QLatin1String("xhigh")
        || effort == QLatin1String("max"))
        return effort;
    return {};
}

inline QJsonObject templateKwargs(bool thinkingEnabled,
                                  bool thinkingLeakGuard = false,
                                  const QString &reasoningEffort = {})
{
    QJsonObject kwargs{{QStringLiteral("enable_thinking"), thinkingEnabled}};
    const QString effort = normalizeEffort(reasoningEffort);
    if (thinkingEnabled && !effort.isEmpty())
        kwargs.insert(QStringLiteral("reasoning_effort"), effort);
    if (thinkingLeakGuard)
        kwargs.insert(QStringLiteral("preserve_thinking"), false);
    return kwargs;
}

// Presupuesto de razonamiento por pedido. llama.cpp (mainline, llamAmpere,
// beellama) y Strata lo leen como `reasoning_budget_tokens` (o
// `thinking_budget_tokens`); `reasoning_budget` a secas no lo lee ninguno —
// medido 2026-11-30 contra llama-server: con reasoning_budget=64 el modelo pensó
// 3000 tokens, con reasoning_budget_tokens=64 cortó a tiempo. Se mandan los dos
// nombres: el viejo por compatibilidad con forks que pudieran leerlo.
// Convención compartida: -1 = sin tope propio (default del server), 0 = no
// pensar, N>0 = tope en tokens. Con -1 NO se manda reasoning_budget_tokens: en
// Strata un -1 explícito anula el tope de su config y el default de 32768 de
// DeepSeek V4.1 (reasoning_budget() toma el valor del pedido antes que el de la
// config), y en llama.cpp ausente y -1 ya significan lo mismo.
inline void insertBudget(QJsonObject &payload, int budget)
{
    payload.insert(QStringLiteral("reasoning_budget"), budget);
    if (budget >= 0)
        payload.insert(QStringLiteral("reasoning_budget_tokens"), budget);
    else
        payload.remove(QStringLiteral("reasoning_budget_tokens"));
}

// Razonamiento de un delta (o mensaje) de /v1/chat/completions. llama.cpp y
// Strata usan `reasoning_content`; vLLM lo renombró a `reasoning` (también
// OpenRouter). Si vienen los dos son el mismo texto: no sumarlos.
inline QString textOf(const QJsonObject &delta)
{
    const QString text = delta.value(QStringLiteral("reasoning_content")).toString();
    return text.isEmpty() ? delta.value(QStringLiteral("reasoning")).toString() : text;
}

} // namespace ReasoningWire
