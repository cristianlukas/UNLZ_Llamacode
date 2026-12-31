#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

// Decide el orden y el silencio de los avisos de INGI. Regla del usuario
// (30/12/2026): se avisa todo, siempre primero lo grave; "no me avises más de X"
// silencia ese tema, pero lo grave pasa igual y lo aclara.
// Funciones puras, salvo la lista de temas, que vive en QSettings.
namespace ProactiveAlertPolicy {

enum class Level { Minor = 0, Important = 1, Serious = 2 };

QString levelName(Level level);          // "leve" | "importante" | "grave"
Level levelFromName(const QString &name, Level fallback = Level::Important);

struct Assessment {
    bool classified = false;   // false: el modelo no dio la línea pedida
    Level level = Level::Important;
    int score = 50;            // 0-100, ordena dentro del mismo nivel
    QString mutedTopic;        // tema silenciado al que pertenece, o vacío
    QString cleanResponse;     // respuesta sin la línea de clasificación
};

// Instrucción que pide una primera línea "Clasificación: nivel | 0-100 | tema".
QString classificationInstruction(const QStringList &mutedTopics, bool english);
// Lee y quita esa línea. Sin línea válida nunca silencia ni baja a leve.
Assessment parseClassification(const QString &response, const QStringList &mutedTopics);

// Sin modelo (recordatorios locales): palabras de salud, dinero con
// vencimiento, seguridad o trámites legales. Ante la duda no es grave.
bool looksSerious(const QString &text);
// Salud y seguridad sin discusión: es grave aunque el modelo diga otra cosa.
// Más corta que looksSerious a propósito: "vence" también lo dice un cupón.
bool alwaysSerious(const QString &text);
// Coincidencia por palabras con tolerancia a plural y tildes. Vacío si ninguna.
QString matchingTopic(const QString &text, const QStringList &mutedTopics);

struct MuteCommand {
    enum class Kind { None, Mute, Unmute, List };
    Kind kind = Kind::None;
    QString topic;
};
// Sólo reconoce el pedido completo y corto; una frase que lo menciona en medio
// de otra tarea sigue de largo hacia el agente.
MuteCommand parseMuteCommand(const QString &text);

QVariantList mutedTopics();              // [{topic, createdAt}]
QStringList mutedTopicNames();
bool muteTopic(const QString &topic, const QDateTime &now = QDateTime::currentDateTimeUtc());
bool unmuteTopic(const QString &topic, QString *removed = nullptr);

QString muteReply(const MuteCommand &command, bool changed, const QStringList &topics,
                  bool english);
// "Tenías silenciado «X», pero esto es grave."
QString mutedSeriousPrefix(const QString &topic);

} // namespace ProactiveAlertPolicy
