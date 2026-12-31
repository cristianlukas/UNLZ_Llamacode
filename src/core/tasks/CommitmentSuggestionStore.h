#pragma once

#include <QDateTime>
#include <QString>
#include <QVariantList>

// Compromisos que el agente detecta en una conversación ("mañana le mando el
// informe a Pérez"). Acá sólo hay sugerencias con la cita textual del usuario:
// nada pasa a ser un compromiso hasta que se confirma, y ahí se guarda como
// recordatorio local. Lo descartado no se vuelve a sugerir.
class CommitmentSuggestionStore
{
public:
    // `userText` son los mensajes del usuario en la conversación; `quote` tiene
    // que aparecer ahí tal cual (salvo espacios y mayúsculas) o se rechaza.
    static QString suggest(const QString &quote, const QString &title, const QString &dueAt,
                           const QString &userText, QString *error = nullptr,
                           const QDateTime &now = QDateTime::currentDateTimeUtc());
    static QVariantList pending(QString *error = nullptr);
    // Crea el recordatorio con lo que confirmó el usuario. Repetir no crea otro.
    static QString confirm(const QString &id, const QString &dueAt, const QString &title,
                           QString *error = nullptr);
    static bool dismiss(const QString &id, QString *error = nullptr);

    static bool containsQuote(const QString &userText, const QString &quote);
    static void setFilePathForTests(const QString &path);
};
