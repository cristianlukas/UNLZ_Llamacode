#include "OcrEngine.h"

#ifdef Q_OS_WIN

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QMutex>
#include <QThread>

// C++/WinRT viene con el Windows SDK; no agrega dependencias al proyecto.
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Security.Cryptography.h>
#include <winrt/Windows.Storage.Streams.h>

#include <exception>
#include <functional>

namespace {

using winrt::Windows::Graphics::Imaging::BitmapPixelFormat;
using winrt::Windows::Graphics::Imaging::SoftwareBitmap;
// Alias: la clase WinRT se llama igual que NUESTRO namespace OcrEngine, así que
// sin renombrar el nombre no resuelve adentro del namespace.
using WinrtOcrEngine = winrt::Windows::Media::Ocr::OcrEngine;

// Corre `fn` en un hilo MTA propio y espera el resultado.
//
// No es ceremonia: el hilo de la GUI de Qt es STA, y bloquear ahí un
// IAsyncOperation.get() de WinRT deadlockea (la continuación necesita bombear el
// mensaje del mismo hilo que está esperando). Un hilo MTA efímero por llamada es
// barato al lado del OCR en sí, y deja `recognize()` con una firma sincrónica
// simple para todos los llamadores.
void runOnMta(const std::function<void()> &fn)
{
    struct Worker : QThread
    {
        const std::function<void()> *fn;
        void run() override
        {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            try {
                (*fn)();
            } catch (...) {
                // La excepción ya quedó registrada por `fn` en su propio `error`.
            }
            winrt::uninit_apartment();
        }
    } w;
    w.fn = &fn;
    w.start();
    w.wait();
}

SoftwareBitmap toSoftwareBitmap(const QImage &src)
{
    // Windows.Media.Ocr quiere BGRA8. QImage::Format_ARGB32 tiene ese mismo orden
    // de bytes en little-endian, así que la conversión es un memcpy del buffer.
    // Opaca primero: con alfa 0 el motor veía la imagen negra.
    const QImage img = OcrEngine::opaqueForOcr(src).convertToFormat(QImage::Format_ARGB32);
    const uint8_t *bytes = img.constBits();
    const int len = int(img.sizeInBytes());
    auto buf = winrt::Windows::Security::Cryptography::CryptographicBuffer::CreateFromByteArray(
        winrt::array_view<uint8_t const>(bytes, bytes + len));
    return SoftwareBitmap::CreateCopyFromBuffer(buf, BitmapPixelFormat::Bgra8,
                                                img.width(), img.height());
}

// Motor elegido una sola vez: primero los idiomas del usuario (así "Guardar" se
// lee con el paquete español si lo tiene), con fallback a cualquiera disponible.
WinrtOcrEngine makeEngine()
{
    if (auto e = WinrtOcrEngine::TryCreateFromUserProfileLanguages()) return e;
    for (const auto &lang : WinrtOcrEngine::AvailableRecognizerLanguages())
        if (auto e = WinrtOcrEngine::TryCreateFromLanguage(lang)) return e;
    return nullptr;
}

struct EngineProbe
{
    bool ok = false;
    QString tag;    // BCP-47, ej "es-MX"
    QString name;   // legible para la UI, ej "Español (México)"
};

EngineProbe probe()
{
    EngineProbe p;
    runOnMta([&p] {
        try {
            if (auto e = makeEngine()) {
                p.ok = true;
                const auto lang = e.RecognizerLanguage();
                p.tag = QString::fromStdWString(std::wstring(lang.LanguageTag()));
                p.name = QString::fromStdWString(std::wstring(lang.DisplayName()));
            }
        } catch (...) {
            p.ok = false;
        }
    });
    return p;
}

EngineProbe currentProbe()
{
    static QMutex mutex;
    static EngineProbe cached;
    static bool haveResult = false;
    static QElapsedTimer lastTry;
    QMutexLocker lock(&mutex);

    // Positivo → cachear para siempre: un paquete de idioma no se desinstala solo,
    // y levantar el motor en cada chequeo de la UI sería un desperdicio.
    if (haveResult && cached.ok) return cached;
    // Negativo → re-probar. El usuario PUEDE instalar el paquete con la app
    // abierta (es justo lo que le pide el mensaje de error), y cachear el "no" para
    // siempre lo dejaría en un callejón sin salida: instala el paquete, sigue sin
    // andar, y nada le dice que hay que reiniciar. Throttled porque el path
    // negativo se consulta seguido y cada intento arma un hilo MTA.
    if (haveResult && lastTry.isValid() && lastTry.elapsed() < 5000) return cached;

    cached = probe();
    haveResult = true;
    lastTry.restart();
    return cached;
}

}   // namespace

namespace OcrEngine {

// Con QT_QPA_PLATFORM=offscreen (ctest, o la app lanzada sin pantalla) el
// reconocimiento WinRT crashea el proceso (access violation en el hilo MTA, aun
// con una imagen en blanco; con la plataforma normal no pasa). Sin escritorio
// tampoco hay nada que OCRear: se reporta como no disponible.
static bool headlessPlatform()
{
    return QGuiApplication::platformName() == QLatin1String("offscreen");
}

bool available() { return !headlessPlatform() && currentProbe().ok; }
QString languageTag() { return currentProbe().tag; }
QString languageName() { return currentProbe().name; }

QList<OcrLine> recognize(const QImage &image, QString *error)
{
    if (error) error->clear();
    QList<OcrLine> out;
    if (image.isNull()) {
        if (error) *error = QStringLiteral("Captura vacía.");
        return out;
    }
    if (headlessPlatform()) {
        if (error) *error = QStringLiteral("OCR no disponible sin escritorio (plataforma offscreen).");
        return out;
    }
    if (!available()) {
        if (error) *error = QStringLiteral(
            "Windows no tiene ningún paquete de idioma OCR instalado "
            "(Configuración → Hora e idioma → Idioma → Opciones → OCR).");
        return out;
    }
    // Windows.Media.Ocr rechaza bitmaps enormes; el tope real del motor es
    // MaxImageDimension. Escalar antes rompería el mapeo de coords, así que
    // preferimos fallar claro a devolver rects mentirosos.
    QString err;
    runOnMta([&] {
        try {
            auto engine = makeEngine();
            if (!engine) {
                err = QStringLiteral("No se pudo crear el motor OCR.");
                return;
            }
            const int maxDim = int(WinrtOcrEngine::MaxImageDimension());
            if (image.width() > maxDim || image.height() > maxDim) {
                err = QStringLiteral("La captura (%1x%2) supera el máximo del motor OCR (%3).")
                          .arg(image.width()).arg(image.height()).arg(maxDim);
                return;
            }
            const int factor = upscaleFactor(image.width(), image.height(), maxDim);
            const QImage input = factor > 1
                ? image.scaled(image.size() * factor, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                : image;
            const auto result = engine.RecognizeAsync(toSoftwareBitmap(input)).get();
            for (const auto &line : result.Lines()) {
                OcrLine ol;
                ol.text = QString::fromStdWString(std::wstring(line.Text()));
                for (const auto &word : line.Words()) {
                    const auto r = word.BoundingRect();
                    OcrWord ow;
                    ow.text = QString::fromStdWString(std::wstring(word.Text()));
                    ow.rect = QRect(qRound(r.X / factor), qRound(r.Y / factor),
                                    qRound(r.Width / factor), qRound(r.Height / factor));
                    ol.words.append(ow);
                }
                if (!ol.words.isEmpty()) out.append(ol);
            }
        } catch (const winrt::hresult_error &e) {
            err = QStringLiteral("OCR falló: %1")
                      .arg(QString::fromStdWString(std::wstring(e.message())));
        } catch (const std::exception &e) {
            err = QStringLiteral("OCR falló: %1").arg(QString::fromUtf8(e.what()));
        }
    });
    if (!err.isEmpty()) {
        if (error) *error = err;
        return {};
    }
    return out;
}

}   // namespace OcrEngine

#else   // !Q_OS_WIN

#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QMutex>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QThread>

#include <atomic>
#include <signal.h>
#include <unistd.h>

namespace OcrEngine {

namespace {

struct Probe {
    bool ok = false;
    QString tag;
    QString name;
};

Probe probe()
{
    Probe p;
    const QString tesseract = QStandardPaths::findExecutable(QStringLiteral("tesseract"));
    if (tesseract.isEmpty()) return p;
    QProcess process;
    process.start(tesseract, {QStringLiteral("--list-langs")});
    if (!process.waitForFinished(2500) || process.exitCode() != 0) return p;
    const QString langs = QString::fromLocal8Bit(process.readAllStandardOutput());
    const QStringList available = langs.split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts);
    if (available.contains(QStringLiteral("spa"))) { p.tag = QStringLiteral("spa"); p.name = QStringLiteral("Español (Tesseract)"); }
    else if (available.contains(QStringLiteral("eng"))) { p.tag = QStringLiteral("eng"); p.name = QStringLiteral("English (Tesseract)"); }
    else if (available.size() > 1) { p.tag = available.at(1).trimmed(); p.name = p.tag; }
    p.ok = !p.tag.isEmpty();
    return p;
}

const Probe &currentProbe()
{
    static const Probe p = probe();
    return p;
}

} // namespace

namespace {

// --- Indra OCR residente --------------------------------------------------
// Tras una falla (no arrancó, no contestó, respuesta rota) no se vuelve a probar
// por kIndraBackoffMs: cada desktop_read_text pagaría la espera del arranque.
constexpr qint64 kIndraBackoffMs = 5 * 60 * 1000;
constexpr int kIndraStartWaitMs = 20000;   // import + carga del modelo en frío
constexpr int kIndraReplyWaitMs = 10000;
std::atomic<qint64> g_indraFailedAt{0};
QMutex g_indraStartMutex;

// Uno por usuario y por venv: cambiar de Python nunca habla con un servidor viejo.
QString indraSocketPath(const QString &python)
{
    const QByteArray tag = QCryptographicHash::hash(python.toUtf8(), QCryptographicHash::Sha1)
                               .toHex().left(10);
    return QDir::tempPath() + QStringLiteral("/llamacode-indra-%1-%2.sock")
                                  .arg(::getuid()).arg(QString::fromLatin1(tag));
}

// El script va en el qrc (instalaciones binarias): se escribe a AppLocalData y se
// reescribe si cambió, así una actualización de la app actualiza el servidor.
QString indraServerScript(QString *error)
{
    QFile resource(QStringLiteral(":/tools/ocr/indra_ocr_server.py"));
    if (!resource.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("falta indra_ocr_server.py en el binario");
        return {};
    }
    const QByteArray data = resource.readAll();
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                        + QStringLiteral("/ocr");
    const QString path = dir + QStringLiteral("/indra_ocr_server.py");
    QFile current(path);
    if (current.open(QIODevice::ReadOnly) && current.readAll() == data) return path;
    current.close();
    QDir().mkpath(dir);
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) || out.write(data) != data.size()) {
        if (error) *error = QStringLiteral("no se pudo escribir %1").arg(path);
        return {};
    }
    return path;
}

bool connectIndra(QLocalSocket &socket, const QString &python, int timeoutMs)
{
    socket.connectToServer(indraSocketPath(python));
    return socket.waitForConnected(timeoutMs);
}

// Conecta al servidor; si no está, lo arranca (desacoplado: sobrevive al hilo que
// lo pidió y se apaga solo tras 15 min sin pedidos) y espera a que escuche.
bool ensureIndraServer(QLocalSocket &socket, const QString &python, QString *error)
{
    if (connectIndra(socket, python, 300)) return true;
    QMutexLocker lock(&g_indraStartMutex);
    if (connectIndra(socket, python, 300)) return true;   // otro hilo ya lo levantó
    const QString script = indraServerScript(error);
    if (script.isEmpty()) return false;
    QProcess process;
    process.setProgram(python);
    process.setArguments({QStringLiteral("-I"), script, QStringLiteral("--socket"),
                          indraSocketPath(python)});
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("HF_HUB_OFFLINE"), QStringLiteral("1"));
    // Pesos en la carpeta del instalador (scripts/install-indra-ocr.sh).
    const QString root = QFileInfo(python).absoluteDir().absoluteFilePath(QStringLiteral("../.."));
    if (QFileInfo::exists(root + QStringLiteral("/hf")))
        env.insert(QStringLiteral("HF_HOME"), QDir::cleanPath(root + QStringLiteral("/hf")));
    process.setProcessEnvironment(env);
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QDir::tempPath() + QStringLiteral("/llamacode-indra.log"));
    qint64 pid = 0;
    if (!process.startDetached(&pid)) {
        if (error) *error = QStringLiteral("no se pudo iniciar Indra OCR");
        return false;
    }
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < kIndraStartWaitMs) {
        if (connectIndra(socket, python, 200)) return true;
        if (::kill(pid_t(pid), 0) != 0) break;    // murió (p. ej. indra_ocr no instalado)
        QThread::msleep(100);
    }
    if (error) *error = QStringLiteral("Indra OCR no arrancó (ver %1/llamacode-indra.log)")
                            .arg(QDir::tempPath());
    return false;
}

// {} con `error` vacío = leyó y no hay texto; `error` lleno = caer a Tesseract.
QList<OcrLine> recognizeIndra(const QImage &image, const QString &python, QString *error)
{
    QTemporaryFile input(QDir::tempPath() + QStringLiteral("/llamacode-ocr-XXXXXX.png"));
    input.setAutoRemove(true);
    if (!input.open() || !opaqueForOcr(image).save(input.fileName(), "PNG")) {
        *error = QStringLiteral("No se pudo preparar la captura para OCR.");
        return {};
    }
    input.close();
    QLocalSocket socket;
    if (!ensureIndraServer(socket, python, error)) return {};
    const QByteArray request = QJsonDocument(QJsonObject{{QStringLiteral("png"), input.fileName()}})
                                   .toJson(QJsonDocument::Compact) + '\n';
    socket.write(request);
    if (!socket.waitForBytesWritten(2000)) {
        *error = QStringLiteral("Indra OCR no aceptó el pedido");
        return {};
    }
    QByteArray reply;
    QElapsedTimer timer;
    timer.start();
    while (!reply.endsWith('\n') && timer.elapsed() < kIndraReplyWaitMs) {
        if (!socket.waitForReadyRead(int(kIndraReplyWaitMs - timer.elapsed()))) break;
        reply += socket.readAll();
    }
    if (!reply.endsWith('\n')) {
        *error = QStringLiteral("Indra OCR no respondió a tiempo");
        return {};
    }
    return parseIndraReply(reply.trimmed(), error);
}

} // namespace

bool available() { return currentProbe().ok || !indraPythonPath().isEmpty(); }
QString languageTag() { return currentProbe().tag; }
QString languageName()
{
    if (!indraPythonPath().isEmpty())
        return currentProbe().ok ? QStringLiteral("Indra OCR (+ %1)").arg(currentProbe().name)
                                 : QStringLiteral("Indra OCR");
    return currentProbe().name;
}

QString indraPythonPath()
{
    const QByteArray forced = qgetenv("LLAMACODE_INDRA_PYTHON");
    const QString candidate = qEnvironmentVariableIsSet("LLAMACODE_INDRA_PYTHON")
        ? QString::fromLocal8Bit(forced).trimmed()
        : QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
              + QStringLiteral("/llamacode/indra-ocr/venv/bin/python");
    if (candidate.isEmpty()) return {};
    const QFileInfo info(candidate);
    return info.exists() && info.isExecutable() ? info.absoluteFilePath() : QString();
}

QList<OcrLine> recognize(const QImage &image, QString *error)
{
    if (error) error->clear();
    if (image.isNull()) { if (error) *error = QStringLiteral("Captura vacía."); return {}; }
    const QString indra = indraPythonPath();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!indra.isEmpty() && now - g_indraFailedAt.load() > kIndraBackoffMs) {
        QString indraError;
        const QList<OcrLine> lines = recognizeIndra(image, indra, &indraError);
        if (indraError.isEmpty()) return lines;
        g_indraFailedAt.store(now);
        qWarning().noquote() << QStringLiteral("[ocr] Indra falló, uso Tesseract: %1").arg(indraError);
    }
    if (!currentProbe().ok) {
        if (error) *error = QStringLiteral("OCR Linux requiere tesseract-ocr y un idioma instalado (spa o eng).");
        return {};
    }
    QTemporaryFile input(QDir::tempPath() + QStringLiteral("/llamacode-ocr-XXXXXX.png"));
    input.setAutoRemove(true);
    int factor = 1;
    if (!input.open() || !prepareForTesseract(image, &factor).save(input.fileName(), "PNG")) {
        if (error) *error = QStringLiteral("No se pudo preparar la captura para OCR.");
        return {};
    }
    input.close();
    QProcess process;
    process.start(QStandardPaths::findExecutable(QStringLiteral("tesseract")),
                  {input.fileName(), QStringLiteral("stdout"), QStringLiteral("--psm"),
                   QStringLiteral("6"), QStringLiteral("-l"), currentProbe().tag,
                   QStringLiteral("tsv")});
    if (!process.waitForFinished(15000) || process.exitCode() != 0) {
        if (error) *error = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
        if (error && error->isEmpty()) *error = QStringLiteral("Tesseract no pudo reconocer la captura.");
        return {};
    }

    QList<OcrLine> out;
    QHash<QString, int> lineIndexes;
    const QString tsv = QString::fromLocal8Bit(process.readAllStandardOutput());
    for (const QString &raw : tsv.split(QLatin1Char('\n'))) {
        if (raw.startsWith(QStringLiteral("level\t"))) continue;
        const QStringList fields = raw.split(QLatin1Char('\t'));
        if (fields.size() < 12 || fields.at(0) != QLatin1String("5")) continue;
        bool ok = false;
        const int left = fields.at(6).toInt(&ok); if (!ok) continue;
        const int top = fields.at(7).toInt(&ok); if (!ok) continue;
        const int width = fields.at(8).toInt(&ok); if (!ok) continue;
        const int height = fields.at(9).toInt(&ok); if (!ok) continue;
        const QString word = fields.mid(11).join(QLatin1Char('\t')).trimmed();
        if (word.isEmpty() || width <= 0 || height <= 0) continue;
        const QString key = fields.mid(1, 4).join(QLatin1Char('/'));
        int index = lineIndexes.value(key, -1);
        if (index < 0) {
            index = out.size();
            lineIndexes.insert(key, index);
            out.append(OcrLine{});
        }
        // Rects en la escala de la captura original, no de la agrandada.
        out[index].words.append({word, QRect(left / factor, top / factor,
                                             qMax(1, width / factor), qMax(1, height / factor))});
        if (!out[index].text.isEmpty()) out[index].text += QLatin1Char(' ');
        out[index].text += word;
    }
    return out;
}
}   // namespace OcrEngine

#endif

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

#include <cmath>

namespace OcrEngine {

int upscaleFactor(int width, int height, int maxDim)
{
    if (width <= 0 || height <= 0 || maxDim <= 0) return 1;
    return (width * 2 <= maxDim && height * 2 <= maxDim) ? 2 : 1;
}

QImage opaqueForOcr(const QImage &image)
{
    if (image.isNull()) return image;
    // RGB32 descarta el alfa (lo fija en 0xFF) sin tocar los canales de color.
    return image.convertToFormat(QImage::Format_RGB32);
}

QImage prepareForTesseract(const QImage &image, int *factor)
{
    if (factor) *factor = 1;
    if (image.isNull()) return image;
    QImage out = opaqueForOcr(image);
    qint64 luma = 0, samples = 0;
    const int stepX = qMax(1, out.width() / 64), stepY = qMax(1, out.height() / 64);
    for (int y = 0; y < out.height(); y += stepY)
        for (int x = 0; x < out.width(); x += stepX) { luma += qGray(out.pixel(x, y)); ++samples; }
    if (samples > 0 && luma / samples < 110)
        out.invertPixels(QImage::InvertRgb);
    // Vecino más cercano, no suavizado: bilineal/bicúbico emborronan los bordes
    // de los botones y Tesseract pierde la grilla (medido: "MO + >" en vez de
    // "7 8 9 + / 4 5 6 / 1 2 3").
    const int f = upscaleFactor(out.width(), out.height(), 4096);
    if (f > 1)
        out = out.scaled(out.size() * f, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    if (factor) *factor = f;
    return out;
}

#ifdef Q_OS_WIN
QString indraPythonPath() { return {}; }   // Windows usa Windows.Media.Ocr
#endif

QList<OcrLine> parseIndraReply(const QByteArray &json, QString *error)
{
    if (error) error->clear();
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error) *error = QStringLiteral("respuesta de Indra inválida: %1").arg(parseError.errorString());
        return {};
    }
    const QJsonObject root = doc.object();
    if (!root.value(QStringLiteral("ok")).toBool()) {
        if (error) {
            *error = root.value(QStringLiteral("error")).toString();
            if (error->isEmpty()) *error = QStringLiteral("Indra no pudo leer la captura");
        }
        return {};
    }
    QList<OcrLine> out;
    for (const QJsonValue &lineValue : root.value(QStringLiteral("lines")).toArray()) {
        const QJsonObject lineObj = lineValue.toObject();
        OcrLine line;
        for (const QJsonValue &wordValue : lineObj.value(QStringLiteral("words")).toArray()) {
            const QJsonObject wordObj = wordValue.toObject();
            const QString text = wordObj.value(QStringLiteral("text")).toString().trimmed();
            const QJsonArray box = wordObj.value(QStringLiteral("box")).toArray();
            if (text.isEmpty() || box.size() != 4) continue;
            // Hacia afuera: x0/y0 abajo, x1/y1 arriba. Achicar la caja hace que
            // el centro de un label corto caiga al borde del botón.
            const int x0 = int(std::floor(box.at(0).toDouble()));
            const int y0 = int(std::floor(box.at(1).toDouble()));
            const int x1 = int(std::ceil(box.at(2).toDouble()));
            const int y1 = int(std::ceil(box.at(3).toDouble()));
            if (x1 <= x0 || y1 <= y0) continue;
            line.words.append({text, QRect(QPoint(x0, y0), QSize(x1 - x0, y1 - y0))});
        }
        if (line.words.isEmpty()) continue;
        line.text = lineObj.value(QStringLiteral("text")).toString().trimmed();
        if (line.text.isEmpty()) {
            QStringList parts;
            for (const OcrWord &w : std::as_const(line.words)) parts << w.text;
            line.text = parts.join(QLatin1Char(' '));
        }
        out.append(line);
    }
    return out;
}

}   // namespace OcrEngine
