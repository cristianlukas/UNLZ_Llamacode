#include "AgentDesktopCli.h"
#include "DesktopComputerUse.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QProcess>
#include <QStandardPaths>

namespace AgentDesktopCli {
namespace {

void collectRefs(const QVariantMap &node, QVariantList *out)
{
    const QVariantList children = node.value(QStringLiteral("children")).toList();
    // Los textos fijos no tienen ref_id (no se accionan), pero sin ellos el agente
    // no veía "aprobada. Comprobante 123" y volvía a apretar el botón.
    const bool text = children.isEmpty()
        && (!node.value(QStringLiteral("name")).toString().trimmed().isEmpty()
            || !node.value(QStringLiteral("value")).toString().trimmed().isEmpty());
    if (text || node.contains(QStringLiteral("ref_id"))) out->append(node);
    for (const QVariant &c : children)
        collectRefs(c.toMap(), out);
}

// Últimas capturas, por si agent-desktop rechaza una ref ambigua.
QMutex capturesMutex;
QList<QPair<QString, QVariantList>> captures;

QString captureOf(const QString &controlId)
{
    return controlId.section(QLatin1Char(':'), 0, 1);      // "ad:@<captura>:e3"
}

void rememberCapture(const QVariantList &rows)
{
    for (const QVariant &row : rows) {
        const QString id = row.toMap().value(QStringLiteral("controlId")).toString();
        if (id.isEmpty()) continue;
        QMutexLocker lock(&capturesMutex);
        captures.append({captureOf(id), rows});
        while (captures.size() > 12) captures.removeFirst();
        return;
    }
}

} // namespace

QString binaryPath()
{
    const QString env = qEnvironmentVariable("LLAMACODE_AGENT_DESKTOP");
    if (!env.isEmpty()) return QFileInfo(env).isExecutable() ? env : QString();
    const QString bundled = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                            + QStringLiteral("/tools/agent-desktop/agent-desktop");
    if (QFileInfo(bundled).isExecutable()) return bundled;
    return QStandardPaths::findExecutable(QStringLiteral("agent-desktop"));
}

bool available() { return !binaryPath().isEmpty(); }

QVariant parseEnvelope(const QByteArray &json, QString *error)
{
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (!doc.isObject()) {
        if (error) *error = QStringLiteral("agent-desktop devolvió una respuesta no JSON.");
        return {};
    }
    const QVariantMap env = doc.object().toVariantMap();
    if (!env.value(QStringLiteral("ok")).toBool()) {
        const QVariantMap err = env.value(QStringLiteral("error")).toMap();
        if (error)
            *error = QStringLiteral("agent-desktop %1: %2")
                         .arg(err.value(QStringLiteral("code")).toString(),
                              err.value(QStringLiteral("message")).toString());
        return {};
    }
    if (error) error->clear();
    // Un `data` null (acciones sin payload) igual es éxito.
    return env.contains(QStringLiteral("data")) && !env.value(QStringLiteral("data")).isNull()
        ? env.value(QStringLiteral("data")) : QVariant(QVariantMap{});
}

QString windowIdForPid(const QVariant &listWindowsData, qint64 pid)
{
    QString fallback;
    for (const QVariant &v : listWindowsData.toList()) {
        const QVariantMap w = v.toMap();
        if (w.value(QStringLiteral("pid")).toLongLong() != pid) continue;
        if (!w.value(QStringLiteral("accessible"), true).toBool()) continue;
        // Una app con varias ventanas: la que tiene el foco primero.
        if (w.value(QStringLiteral("is_focused")).toBool()) return w.value(QStringLiteral("id")).toString();
        if (fallback.isEmpty()) fallback = w.value(QStringLiteral("id")).toString();
    }
    return fallback;
}

QVariantList rowsFromSnapshot(const QVariant &snapshotData, const QString &query, int max,
                              bool includeTexts)
{
    QVariantList nodes;
    collectRefs(snapshotData.toMap().value(QStringLiteral("tree")).toMap(), &nodes);
    const QString needle = query.trimmed().toLower();
    QVariantList out;
    int controls = 0, texts = 0;
    for (const QVariant &v : std::as_const(nodes)) {
        const QVariantMap n = v.toMap();
        // Cada grupo tiene su tope: muchos rótulos no pueden tapar los botones.
        const bool isText = !n.contains(QStringLiteral("ref_id"));
        if (isText ? !includeTexts || texts >= max : controls >= max) continue;
        const QString name = n.value(QStringLiteral("name")).toString();
        const QString value = n.value(QStringLiteral("value")).toString();
        // Chrome manda decenas de botones propios sin nombre ni tamaño: se comían el
        // tope y los de la página no aparecían.
        const QVariantMap size = n.value(QStringLiteral("bounds")).toMap();
        if (!isText && name.trimmed().isEmpty() && value.trimmed().isEmpty() && !size.isEmpty()
            && (size.value(QStringLiteral("width")).toDouble() <= 0
                || size.value(QStringLiteral("height")).toDouble() <= 0)) continue;
        if (!needle.isEmpty() && !name.toLower().contains(needle) && !value.toLower().contains(needle))
            continue;
        const QStringList actions = n.value(QStringLiteral("available_actions")).toStringList();
        const QStringList states = n.value(QStringLiteral("states")).toStringList();
        // Las opciones de un combo cerrado vienen con "Click" pero fuera de pantalla:
        // pulsarlas falla siempre (ACTION_FAILED) y ese fallo bloquea el turno.
        const bool offscreen = states.contains(QStringLiteral("offscreen"));
        const QVariantMap b = n.value(QStringLiteral("bounds")).toMap();
        if (isText) {
            if (offscreen) continue;
            ++texts;
            out << QVariantMap{{QStringLiteral("controlId"), QString()},
                               {QStringLiteral("name"), name.isEmpty() ? value : name},
                               {QStringLiteral("role"), QStringLiteral("text")},
                               {QStringLiteral("x"), qRound(b.value(QStringLiteral("x")).toDouble())},
                               {QStringLiteral("y"), qRound(b.value(QStringLiteral("y")).toDouble())},
                               {QStringLiteral("width"), qRound(b.value(QStringLiteral("width")).toDouble())},
                               {QStringLiteral("height"), qRound(b.value(QStringLiteral("height")).toDouble())},
                               {QStringLiteral("enabled"), true},
                               {QStringLiteral("invokable"), false},
                               {QStringLiteral("backend"), QStringLiteral("agent-desktop")}};
            continue;
        }
        ++controls;
        QVariantMap row{{QStringLiteral("controlId"), QStringLiteral("ad:") + n.value(QStringLiteral("ref_id")).toString()},
                        {QStringLiteral("name"), name},
                        {QStringLiteral("role"), n.value(QStringLiteral("role")).toString()},
                        {QStringLiteral("x"), qRound(b.value(QStringLiteral("x")).toDouble())},
                        {QStringLiteral("y"), qRound(b.value(QStringLiteral("y")).toDouble())},
                        {QStringLiteral("width"), qRound(b.value(QStringLiteral("width")).toDouble())},
                        {QStringLiteral("height"), qRound(b.value(QStringLiteral("height")).toDouble())},
                        {QStringLiteral("enabled"), !states.contains(QStringLiteral("disabled"))},
                        {QStringLiteral("invokable"), !offscreen
                                                       && (actions.contains(QStringLiteral("Click"))
                                                           || actions.contains(QStringLiteral("Toggle")))},
                        {QStringLiteral("actions"), actions},
                        {QStringLiteral("backend"), QStringLiteral("agent-desktop")}};
        if (offscreen) row.insert(QStringLiteral("offscreen"), true);
        if (!value.isEmpty()) row.insert(QStringLiteral("value"), value);
        out << row;
    }
    return out;
}

QStringList actionArgs(const QString &ref, const QString &action, const QString &value)
{
    const QString op = action.trimmed().toLower();
    if (op.isEmpty() || op == QLatin1String("click") || op == QLatin1String("invoke"))
        return {QStringLiteral("click"), ref};
    if (op == QLatin1String("set_value")) return {QStringLiteral("set-value"), ref, value};
    if (op == QLatin1String("type")) return {QStringLiteral("type"), ref, value};
    if (op == QLatin1String("focus")) return {QStringLiteral("focus"), ref};
    if (op == QLatin1String("toggle")) return {QStringLiteral("toggle"), ref};
    if (op == QLatin1String("select")) return {QStringLiteral("select"), ref, value};
    if (op == QLatin1String("expand")) return {QStringLiteral("expand"), ref};
    if (op == QLatin1String("collapse")) return {QStringLiteral("collapse"), ref};
    if (op == QLatin1String("scroll_into_view")) return {QStringLiteral("scroll-to"), ref};
    if (op == QLatin1String("read")) return {QStringLiteral("get"), ref, QStringLiteral("--property"), QStringLiteral("text")};
    return {};
}

QVariant run(const QStringList &args, QString *error, int timeoutMs)
{
    const QString bin = binaryPath();
    if (bin.isEmpty()) {
        if (error) *error = QStringLiteral("agent-desktop no está instalado.");
        return {};
    }
    QProcess p;
    p.start(bin, args);
    if (!p.waitForFinished(timeoutMs)) {
        p.kill();
        p.waitForFinished(1000);
        if (error) *error = QStringLiteral("agent-desktop %1: sin respuesta en %2 ms.").arg(args.value(0)).arg(timeoutMs);
        return {};
    }
    return parseEnvelope(p.readAllStandardOutput(), error);
}

QVariantList controlsForPid(qint64 pid, const QString &query, int max, QString *error,
                            bool includeTexts)
{
    if (pid <= 0) {
        if (error) *error = QStringLiteral("La ventana no publica _NET_WM_PID.");
        return {};
    }
    const QVariant windows = run({QStringLiteral("list-windows")}, error);
    const QString windowId = windowIdForPid(windows, pid);
    if (windowId.isEmpty()) {
        if (error && error->isEmpty())
            *error = QStringLiteral("agent-desktop no ve una ventana accesible del proceso %1.").arg(pid);
        return {};
    }
    const QVariant snap = run({QStringLiteral("snapshot"), QStringLiteral("--window-id"), windowId,
                               QStringLiteral("--compact"),
                               QStringLiteral("--include-bounds"), QStringLiteral("--max-depth"),
                               QStringLiteral("30")}, error);
    rememberCapture(rowsFromSnapshot(snap, QString(), 400));
    return rowsFromSnapshot(snap, query, max, includeTexts);
}

QVariantList rowsSeenWith(const QString &controlId)
{
    QMutexLocker lock(&capturesMutex);
    for (const auto &capture : std::as_const(captures))
        if (capture.first == captureOf(controlId)) return capture.second;
    return {};
}

QRect rectForAmbiguous(const QString &controlId, const QVariantList &seen,
                       const QVariantList &current, const QRect &window)
{
    if (!window.isValid()) return {};
    for (const QVariant &value : seen) {
        const QVariantMap row = value.toMap();
        if (row.value(QStringLiteral("controlId")).toString() != controlId) continue;
        const QRect rect(row.value(QStringLiteral("x")).toInt(), row.value(QStringLiteral("y")).toInt(),
                         row.value(QStringLiteral("width")).toInt(), row.value(QStringLiteral("height")).toInt());
        if (!rect.isValid() || !row.value(QStringLiteral("invokable")).toBool()) return {};
        const QPointF centre = QRectF(rect).center();
        return DesktopComputerUse::controlUnderPointUnchanged(
                   seen, window, current, window,
                   (centre.x() - window.x()) / window.width(),
                   (centre.y() - window.y()) / window.height()) ? rect : QRect();
    }
    return {};
}

bool controlAction(const QString &controlId, const QString &action, const QString &value,
                   QString *error, QVariantMap *trace)
{
    const QString ref = refFromControlId(controlId);
    const QStringList args = actionArgs(ref, action, value);
    if (args.isEmpty()) {
        if (error) *error = QStringLiteral("agent-desktop no soporta la acción '%1'.").arg(action);
        return false;
    }
    QString err;
    const QVariant data = run(args, &err);
    if (!err.isEmpty()) {
        if (error) *error = err;
        return false;
    }
    if (trace) {
        *trace = {{QStringLiteral("surface"), QStringLiteral("desktop")},
                  {QStringLiteral("action"), action.isEmpty() ? QStringLiteral("invoke") : action},
                  {QStringLiteral("strategy"), QStringLiteral("agent-desktop")},
                  {QStringLiteral("controlId"), controlId}};
        const QVariantMap d = data.toMap();
        if (d.contains(QStringLiteral("value"))) (*trace)[QStringLiteral("value")] = d.value(QStringLiteral("value"));
        if (d.contains(QStringLiteral("delivery"))) (*trace)[QStringLiteral("delivery")] = d.value(QStringLiteral("delivery"));
    }
    return true;
}

} // namespace AgentDesktopCli
