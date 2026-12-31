#include "ProactiveAlertPolicy.h"

#include <QRegularExpression>
#include <QSet>
#include <QSettings>

namespace {
const QString kTopicsKey = QStringLiteral("agent/proactiveMutedTopics");
constexpr int kMaxTopics = 64;
constexpr int kMaxTopicLength = 80;

QString folded(const QString &text)
{
    const QString decomposed = text.toCaseFolded().normalized(QString::NormalizationForm_D);
    QString out;
    out.reserve(decomposed.size());
    for (const QChar c : decomposed)
        if (c.category() != QChar::Mark_NonSpacing) out.append(c);
    return out;
}

// Raíz simple: alcanza para plantas/planta, vencimientos/vencimiento, luces/luz.
QString stem(QString word)
{
    if (word.size() > 5 && word.endsWith(QLatin1String("ces")))
        return word.left(word.size() - 3) + QLatin1Char('z');
    if (word.size() > 5 && word.endsWith(QLatin1String("es"))
        && !QStringLiteral("aeiou").contains(word.at(word.size() - 3)))
        word.chop(2);
    else if (word.size() > 3 && word.endsWith(QLatin1Char('s')))
        word.chop(1);
    return word;
}

QStringList contentWords(const QString &text)
{
    static const QSet<QString> stop{
        QStringLiteral("a"), QStringLiteral("al"), QStringLiteral("con"), QStringLiteral("cosa"),
        QStringLiteral("cosas"), QStringLiteral("de"), QStringLiteral("del"), QStringLiteral("el"),
        QStringLiteral("en"), QStringLiteral("es"), QStringLiteral("la"), QStringLiteral("las"),
        QStringLiteral("lo"), QStringLiteral("los"), QStringLiteral("mi"), QStringLiteral("mis"),
        QStringLiteral("ni"), QStringLiteral("o"), QStringLiteral("para"), QStringLiteral("por"),
        QStringLiteral("que"), QStringLiteral("se"), QStringLiteral("sobre"), QStringLiteral("su"),
        QStringLiteral("sus"), QStringLiteral("tema"), QStringLiteral("un"), QStringLiteral("una"),
        QStringLiteral("y"), QStringLiteral("the"), QStringLiteral("my"), QStringLiteral("of"),
        QStringLiteral("about"), QStringLiteral("and"), QStringLiteral("or")};
    static const QRegularExpression separator(QStringLiteral("[^\\p{L}\\p{N}]+"));
    QStringList words;
    for (const QString &word : folded(text).split(separator, Qt::SkipEmptyParts))
        if (!stop.contains(word)) words.append(stem(word));
    return words;
}

QString cleanTopic(QString topic)
{
    static const QRegularExpression edges(
        QStringLiteral("^[\\s\"'«»“”.,;:!?¡¿]+|[\\s\"'«»“”.,;:!?¡¿]+$"));
    static const QRegularExpression courtesy(
        QStringLiteral("[\\s,]+(?:por favor|gracias|please|thanks)$"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression article(
        QStringLiteral("^(?:l[oa]s?|el|mis?|the|my)\\s+(?!que\\b)"),
        QRegularExpression::CaseInsensitiveOption);
    topic.remove(edges);
    topic.remove(courtesy);
    topic.remove(edges);
    topic.remove(article);
    return topic.simplified().left(kMaxTopicLength).trimmed();
}

QString topicKey(const QString &topic)
{
    QStringList words = contentWords(topic);
    words.removeDuplicates();
    words.sort();
    return words.join(QLatin1Char(' '));
}

void store(const QVariantList &topics)
{
    QSettings settings;
    settings.setValue(kTopicsKey, topics);
    settings.sync();
}
} // namespace

namespace ProactiveAlertPolicy {

QString levelName(Level level)
{
    return level == Level::Serious ? QStringLiteral("grave")
        : level == Level::Minor ? QStringLiteral("leve") : QStringLiteral("importante");
}

Level levelFromName(const QString &name, Level fallback)
{
    const QString value = folded(name.trimmed());
    if (value == QLatin1String("grave") || value == QLatin1String("serious")) return Level::Serious;
    if (value == QLatin1String("importante") || value == QLatin1String("important"))
        return Level::Important;
    if (value == QLatin1String("leve") || value == QLatin1String("minor")) return Level::Minor;
    return fallback;
}

QString classificationInstruction(const QStringList &topics, bool english)
{
    QStringList numbered;
    for (int i = 0; i < topics.size(); ++i)
        numbered.append(QStringLiteral("%1 = %2").arg(i + 1).arg(topics.at(i)));
    if (english) {
        return QStringLiteral(
            "Before the three headings, write exactly one first line in this format: "
            "\"Clasificación: LEVEL | SCORE | TOPIC\". LEVEL is grave, importante or leve, judged by "
            "what happens if the user does not find out: grave = harm to health, safety, money or "
            "legal standing, or a fixed hour or payment deadline that would be missed; importante = "
            "changes something already committed for today or tomorrow; leve = everything else. SCORE "
            "is 0 to 100. TOPIC is the number of the muted topic this event belongs to, or 0 if none "
            "or in doubt. Muted topics: %1.")
            .arg(numbered.isEmpty() ? QStringLiteral("none") : numbered.join(QStringLiteral("; ")));
    }
    return QStringLiteral(
        "Antes de los tres encabezados escribí exactamente una primera línea con este formato: "
        "«Clasificación: NIVEL | PUNTAJE | TEMA». NIVEL es grave, importante o leve, según lo que "
        "pasaría si el usuario no se entera: grave = daño a la salud, la seguridad, el dinero o lo "
        "legal, o algo con hora fija o pago con vencimiento que se perdería; importante = cambia algo "
        "ya comprometido para hoy o mañana; leve = el resto. PUNTAJE va de 0 a 100. TEMA es el número "
        "del tema silenciado al que pertenece el evento, o 0 si no es de ninguno o hay dudas. Temas "
        "silenciados: %1.")
        .arg(numbered.isEmpty() ? QStringLiteral("ninguno") : numbered.join(QStringLiteral("; ")));
}

Assessment parseClassification(const QString &response, const QStringList &topics)
{
    Assessment result;
    result.cleanResponse = response;
    static const QRegularExpression line(QStringLiteral(
        "^\\s*[*#>\\s«\"]*clasificaci[oó]n\\s*:?\\**\\s*:?\\s*([\\p{L}]+)\\s*\\|\\s*(\\d{1,3})"
        "\\s*\\|\\s*(\\d{1,3})[^\\n]*(?:\\n|$)"),
        QRegularExpression::CaseInsensitiveOption
            | QRegularExpression::UseUnicodePropertiesOption);
    const QRegularExpressionMatch match = line.match(response);
    if (!match.hasMatch()) return result;
    result.cleanResponse = response.mid(match.capturedEnd()).trimmed();
    const QString name = folded(match.captured(1));
    static const QSet<QString> known{
        QStringLiteral("grave"), QStringLiteral("importante"), QStringLiteral("leve"),
        QStringLiteral("serious"), QStringLiteral("important"), QStringLiteral("minor")};
    if (!known.contains(name)) return result;
    result.classified = true;
    result.level = levelFromName(name);
    result.score = qBound(0, match.captured(2).toInt(), 100);
    const int topic = match.captured(3).toInt();
    if (topic >= 1 && topic <= topics.size()) result.mutedTopic = topics.at(topic - 1);
    return result;
}

bool alwaysSerious(const QString &text)
{
    static const QRegularExpression serious(QStringLiteral(
        "\\b(?:medicacion|insulina|oxigeno|cirugias?|emergencias?|incendio|robo|fraude"
        "|medication|insulin|oxygen|surgery|surgeries|emergency)\\b"));
    return serious.match(folded(text)).hasMatch();
}

bool looksSerious(const QString &text)
{
    static const QRegularExpression serious(QStringLiteral(
        "\\b(?:medicacion(?:es)?|medicamentos?|remedios?|pastillas?|insulina|oxigeno|vacunas?"
        "|medic[oa]s?|hospital|cirugias?|operacion|urgencias?|emergencias?|alergias?"
        "|vencimientos?|vence[n]?|vencid[oa]s?|multas?|intimacion|juicio|audiencia|afip|arca"
        "|impuestos?|sueldos?|alquiler|deudas?|embargo|incendio|gas|fraude|robo|hackeo"
        "|vuelo|pasaporte|medication|medicine|doctor|surgery|emergency|overdue|flight)\\b"));
    return serious.match(folded(text)).hasMatch();
}

QString matchingTopic(const QString &text, const QStringList &topics)
{
    const QStringList words = contentWords(text);
    const QSet<QString> present(words.cbegin(), words.cend());
    static const QRegularExpression alternatives(
        QStringLiteral("\\s*(?:,|/|\\b(?:ni|y|e|o|u|and|or)\\b)\\s*"),
        QRegularExpression::CaseInsensitiveOption);
    for (const QString &topic : topics) {
        // "cumpleaños ni aniversarios" son dos temas: alcanza con uno. Dentro
        // de cada uno tienen que estar todas las palabras.
        for (const QString &part : topic.split(alternatives, Qt::SkipEmptyParts)) {
            const QStringList needed = contentWords(part);
            if (needed.isEmpty()) continue;
            bool all = true;
            for (const QString &word : needed) all = all && present.contains(word);
            if (all) return topic;
        }
    }
    return {};
}

MuteCommand parseMuteCommand(const QString &rawText)
{
    MuteCommand command;
    const QString text = rawText.simplified();
    if (text.isEmpty() || text.size() > 160) return command;
    // Más de una oración: es un pedido mixto y lo tiene que ver el agente.
    static const QRegularExpression inner(QStringLiteral("[.!?;]\\s+\\S"));
    if (inner.match(text).hasMatch()) return command;
    const auto options = QRegularExpression::CaseInsensitiveOption
        | QRegularExpression::UseUnicodePropertiesOption;
    static const QString lead = QStringLiteral("^[¿¡\\s]*(?:(?:hola|che|ey|hey|ok|dale)[,\\s]+)?"
                                               "(?:ingi(?:[- ]?charla)?[,:\\s]+)?");
    static const QString about = QStringLiteral(
        "(?:de|del|sobre|acerca de|por|cuando|si|about|of)\\s+(.+)$");
    static const QRegularExpression list(lead + QStringLiteral(
        "(?:qu[eé]|cu[aá]les|mostrame|decime|which|what)\\b.*\\b(?:temas?|avisos?|topics?|alerts?)\\b"
        ".*\\b(?:silenciad[oa]s?|silenci[eé]|muted)\\b.*$"), options);
    static const QRegularExpression unmute(lead + QStringLiteral(
        "(?:volv[eé]\\s+a\\s+(?:avisar(?:me)?|notificar(?:me)?)|(?:avisame|notificame)\\s+de\\s+nuevo"
        "|(?:quiero que\\s+)?me\\s+vuelvas\\s+a\\s+avisar|unmute|start alerting me again)\\s+")
        + about, options);
    static const QRegularExpression unmuteDirect(lead + QStringLiteral(
        "(?:de(?:s-?)?silenci[aá]|dej[aá]\\s+de\\s+silenciar|sac[aá]\\s+el\\s+silencio\\s+(?:de|a)|unmute)\\s+"
        "(?:los\\s+avisos\\s+(?:de|sobre)\\s+|a\\s+)?(.+)$"), options);
    static const QRegularExpression mute(lead + QStringLiteral(
        "(?:(?:ya\\s+)?no\\s+(?:me\\s+)?(?:avis[eé]s|notifiqu[eé]s|alert[eé]s|molest[eé]s)(?:\\s+m[aá]s)?"
        "|(?:ya\\s+)?no\\s+quiero\\s+(?:que\\s+me\\s+avis[eé]s|(?:m[aá]s\\s+)?avisos)(?:\\s+m[aá]s)?"
        "|dej[aá]\\s+de\\s+(?:avisarme|notificarme|avisar|molestarme)"
        "|(?:don'?t|do not|stop)\\s+(?:alert(?:ing)?|notify(?:ing)?)\\s+me(?:\\s+any\\s?more)?)\\s+")
        + about, options);
    static const QRegularExpression muteDirect(lead + QStringLiteral(
        "silenci[aá]\\s+(?:los\\s+)?avisos\\s+(?:de|del|sobre)\\s+(.+)$"), options);

    if (list.match(text).hasMatch()) {
        command.kind = MuteCommand::Kind::List;
        return command;
    }
    const auto take = [&command, &text](const QRegularExpression &expression,
                                        MuteCommand::Kind kind) {
        const QRegularExpressionMatch match = expression.match(text);
        if (!match.hasMatch()) return false;
        QString topic = cleanTopic(match.captured(1));
        static const QRegularExpression trailingMore(
            QStringLiteral("\\s+(?:nunca\\s+)?m[aá]s$"),
            QRegularExpression::CaseInsensitiveOption);
        topic.remove(trailingMore);
        // "no me avises de eso", "de nada": sin tema concreto no se adivina.
        static const QSet<QString> vague{
            QString(), QStringLiteral("eso"), QStringLiteral("esto"), QStringLiteral("nada"),
            QStringLiteral("todo"), QStringLiteral("that"), QStringLiteral("this"),
            QStringLiteral("anything")};
        if (vague.contains(folded(topic)) || topicKey(topic).isEmpty()) return false;
        command.kind = kind;
        command.topic = topic;
        return true;
    };
    if (take(unmute, MuteCommand::Kind::Unmute)) return command;
    if (take(unmuteDirect, MuteCommand::Kind::Unmute)) return command;
    if (take(mute, MuteCommand::Kind::Mute)) return command;
    take(muteDirect, MuteCommand::Kind::Mute);
    return command;
}

QVariantList mutedTopics()
{
    QVariantList valid;
    const QVariant stored = QSettings().value(kTopicsKey);
    for (const QVariant &value : stored.toList()) {
        const QString topic = cleanTopic(value.toMap().value(QStringLiteral("topic")).toString());
        if (topic.isEmpty() || valid.size() >= kMaxTopics) continue;
        valid.append(QVariantMap{{QStringLiteral("topic"), topic},
                                 {QStringLiteral("createdAt"),
                                  value.toMap().value(QStringLiteral("createdAt")).toString()}});
    }
    return valid;
}

QStringList mutedTopicNames()
{
    QStringList names;
    for (const QVariant &value : mutedTopics())
        names.append(value.toMap().value(QStringLiteral("topic")).toString());
    return names;
}

bool muteTopic(const QString &rawTopic, const QDateTime &now)
{
    const QString topic = cleanTopic(rawTopic);
    const QString key = topicKey(topic);
    QVariantList topics = mutedTopics();
    if (key.isEmpty() || topics.size() >= kMaxTopics) return false;
    for (const QVariant &value : std::as_const(topics))
        if (topicKey(value.toMap().value(QStringLiteral("topic")).toString()) == key) return false;
    topics.append(QVariantMap{{QStringLiteral("topic"), topic},
                              {QStringLiteral("createdAt"), now.toUTC().toString(Qt::ISODate)}});
    store(topics);
    return true;
}

bool unmuteTopic(const QString &rawTopic, QString *removed)
{
    const QString key = topicKey(cleanTopic(rawTopic));
    if (key.isEmpty()) return false;
    QVariantList topics = mutedTopics();
    int index = -1;
    for (int i = 0; i < topics.size() && index < 0; ++i)
        if (topicKey(topics.at(i).toMap().value(QStringLiteral("topic")).toString()) == key) index = i;
    // "volvé a avisarme de cumpleaños" con "cumpleaños ni aniversarios" silenciado.
    for (int i = 0; i < topics.size() && index < 0; ++i) {
        const QString name = topics.at(i).toMap().value(QStringLiteral("topic")).toString();
        if (!matchingTopic(rawTopic, {name}).isEmpty()) index = i;
    }
    if (index < 0) return false;
    if (removed) *removed = topics.at(index).toMap().value(QStringLiteral("topic")).toString();
    topics.removeAt(index);
    store(topics);
    return true;
}

QString muteReply(const MuteCommand &command, bool changed, const QStringList &topics, bool english)
{
    const QString topic = command.topic;
    switch (command.kind) {
    case MuteCommand::Kind::Mute:
        if (!changed)
            return english ? QStringLiteral("“%1” was already muted. Serious alerts still go through.").arg(topic)
                           : QStringLiteral("«%1» ya estaba silenciado. Si es algo grave, te aviso igual.").arg(topic);
        return english
            ? QStringLiteral("Done, no more alerts about “%1”. If it is serious, I will still tell you.").arg(topic)
            : QStringLiteral("Listo, no te aviso más sobre «%1». Si es algo grave, te aviso igual.").arg(topic);
    case MuteCommand::Kind::Unmute:
        if (!changed)
            return english ? QStringLiteral("“%1” was not muted.").arg(topic)
                           : QStringLiteral("«%1» no estaba silenciado.").arg(topic);
        return english ? QStringLiteral("Done, I will alert you about “%1” again.").arg(topic)
                       : QStringLiteral("Listo, vuelvo a avisarte sobre «%1».").arg(topic);
    case MuteCommand::Kind::List:
        if (topics.isEmpty())
            return english ? QStringLiteral("There are no muted topics.")
                           : QStringLiteral("No hay temas silenciados.");
        return (english ? QStringLiteral("Muted topics: %1.")
                        : QStringLiteral("Temas silenciados: %1.")).arg(topics.join(QStringLiteral(", ")));
    case MuteCommand::Kind::None:
        break;
    }
    return {};
}

QString mutedSeriousPrefix(const QString &topic)
{
    return QStringLiteral("Tenías silenciado «%1», pero esto es grave.").arg(topic);
}

} // namespace ProactiveAlertPolicy
