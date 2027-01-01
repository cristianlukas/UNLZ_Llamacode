#pragma once

#include <QJsonObject>
#include <QHash>
#include <QSet>
#include <QString>

// Presupuesto elástico del loop ReAct. No limita el tiempo legítimo de una tool:
// decide sólo al terminar acciones, premiando evidencia nueva y detectando
// familias semánticas repetidas aunque cambien argumentos superficiales.
class AgentProgressGovernor
{
public:
    struct Policy {
        int initialCredits = 8;
        int maxCredits = 16;
        int replanAfter = 3;
        int stopAfterReplan = 5;
        // Techo duro de archivos NUEVOS distintos creados en un turno. Editar los que ya
        // existían no cuenta: en T53 un arreglo legítimo tocó 25 archivos del proyecto y
        // el turno se cortó ahí mismo. El chequeo de
        // contenido duplicado no alcanza cuando el modelo cambia una línea en cada
        // vuelta (prime_checker.py, prime_checker_v2.py, …_v10.py): ahí cada
        // escritura es "nueva" y el presupuesto elástico nunca cierra. Ningún
        // objetivo legítimo necesita tantos archivos nuevos en un solo turno.
        int maxDistinctWrites = 24;
    };
    enum Action { Continue, Replan, Stop };
    struct Decision {
        Action action = Continue;
        bool progress = false;
        bool objectiveSatisfied = false;
        bool repeatedFailure = false;
        bool contextThrash = false;   // el aviso se debe a releer lo que se fue del contexto
        int credits = 0;
        int stagnant = 0;
        QString semanticKey;
        QString reason;
    };

    AgentProgressGovernor();
    explicit AgentProgressGovernor(const Policy &policy);
    void setPolicy(const Policy &policy);
    void reset(const QString &objective = QString());
    // Empieza una respuesta nueva del modelo. Las lecturas repetidas que trae en una
    // misma tanda cuentan como UN paso sin avance: releer cuatro archivos juntos
    // antes de editar no son cuatro vueltas del bucle. Lo mismo las escrituras que
    // dejaron el archivo como estaba.
    void beginBatch() { m_inBatch = true; m_batchReadCounted = false; }
    // contextLost: la lectura repite algo ya leído que se fue de la conversación
    // (poda o compactación). Releerlo es necesario, así que no suma ni resta; con
    // tope por archivo entre escrituras, para que compactar y releer no sea infinito.
    Decision record(const QString &tool, const QString &arguments,
                    bool ok, const QString &result, bool isWrite, bool contextLost = false,
                    bool createsFile = true, bool unchangedWrite = false);
    // El turno sigue después de sacar el bucle de la conversación: margen para otro
    // intento, sin borrar lo que ya se vio ni regalar otro replanteo.
    void grantRescue();

    static QString semanticKey(const QString &tool, const QString &arguments);

private:
    Policy m_policy;
    int m_credits = 0;
    int m_stagnant = 0;
    int m_replans = 0;
    // Un cambio real después del aviso habilita otro aviso antes de cortar: el modelo
    // sí cambió de estrategia. Con tope, para que el bucle siempre termine.
    static constexpr int kMaxReplans = 3;
    bool m_wroteSinceReplan = false;
    // Releer lo perdido da UN aviso más, con otra indicación, aunque no haya escrito.
    bool m_thrashWarned = false;
    bool m_inBatch = false;
    bool m_batchReadCounted = false;
    static constexpr int kMaxLostRereads = 2;
    QHash<QString, int> m_lostRereads;
    QSet<QString> m_evidence;
    QSet<QString> m_semanticSuccess;
    QSet<QString> m_exactWriteSuccess;
    QSet<QString> m_createdFiles;
    // contenido ya escrito -> primer path donde se escribio. Re-escribir lo mismo
    // con otro nombre no es progreso: es el bucle de "prime_checker_v10.py".
    QHash<QString, QString> m_contentFirstPath;
    // Último hash escrito por ruta. Reescribir el mismo archivo con el mismo
    // contenido no es progreso; cambiarlo sí lo es.
    QHash<QString, QString> m_lastWriteContentHash;
    // Firmas (clave semántica + resultado) de acciones que ya fallaron: repetirlas
    // es el bucle clasico (list_dir ".." una y otra vez) y cuesta doble.
    QSet<QString> m_failedSignatures;
    // Comandos de consola que sólo cambian un número o alargan un separador: cada
    // salida es distinta, así que la evidencia nueva sola no los frena.
    static constexpr int kMaxCommandVariants = 8;
    QSet<QString> m_shellSignatures;
    // El mismo comando exacto, intercalado con otros y sin cambios en el medio, cuya
    // salida sólo difiere en los números: volver a medir lo mismo. Las primeras veces
    // valen (una medición se repite para confirmarla).
    static constexpr int kMaxSameMeasurements = 4;
    QHash<QString, int> m_measurements;
    QString m_shellFamily;
    QString m_lastShellCommand;
    int m_commandVariants = 0;
    bool m_multiLanguageRequested = false;
    QSet<QString> m_expectedArtifacts;
    QSet<QString> m_completedArtifacts;
};
