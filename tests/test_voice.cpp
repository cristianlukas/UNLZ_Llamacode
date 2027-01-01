#include <QtTest>
#include <QJsonArray>
#include <QDir>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QJsonObject>
#include <QJsonDocument>
#include "core/voice/VoiceTypes.h"
#include "core/voice/AudioCodec.h"
#include "core/voice/SttEngine.h"
#include "core/voice/TtsEngine.h"
#include "core/voice/TtsPolicy.h"
#include "core/voice/VoiceAgentPolicy.h"
#include "core/voice/VoiceController.h"
#include "core/voice/VadEngine.h"
#include "core/voice/TurnDetector.h"
#include "core/voice/SpeechTextNormalizer.h"
#include <QTcpServer>
#include <QTcpSocket>
#include <memory>
#include "core/voice/CharlaTuning.h"
#include "core/voice/CharlaMultitask.h"
#include "core/voice/VoiceCursorCommand.h"
#include "core/voice/VoiceAssistant.h"
#include "core/profiles/ProfileTypes.h"
#include "core/voice/VoiceServerManager.h"
#include "core/voice/VoiceLatencyTracker.h"

// Tests del modo Charla. Solo funciones puras (sin micrófono/red/playback):
// round-trip de config, codec WAV/RMS, builders de request STT/TTS, lógica VAD.
class TestVoice : public QObject
{
    Q_OBJECT
private slots:
    void configRoundTrip();
    void turnModeDefaultsAndAliases();
    void sttDeviceCpuFreesVoiceGpu();
    void cursorCommandParsesOrders();
    void cursorCommandIgnoresConversation();
    void wavHeaderAndExtract();
    void wavPcm16FormatParse();
    void wavPcm16DataRangeParse();
    void rmsLevels();
    void sttMultipart();
    void sttParseTranscript();
    void sttStreamingProtocol();
    void sttStreamingParser();
    void sttNativeParakeet();
    void ttsSpeechBody();
    void ttsPiperJsonLine();
    void ttsPiperResidentArgs();
    void ttsPiperAvailability();
    void ttsQwenArgsAndPolicy();
    void ttsPocketArgsAndPolicy();
    void voiceAgentCapabilityPolicy();
    void vadTurnEnded();
    void vadAdaptiveNoiseFloor();
    void vadHysteresisHangover();
    void vadIgnoresIsolatedClick();
    void vadEscapesFrozenFloorOnConstantNoise();
    void vadKeepsRealSpeechWithPauses();
    void sttStripsNonSpeechTags();
    void vadTuningFromConfig();
    void turnDetectorClassify();
    void turnDetectorSilence();
    void turnFailedIdleIsNoop();
    void drainMidTurnKeepsThinking();
    void assistantConfirmationParse();
    void assistantStopCommand();
    void workBargeInNeedsSustainedVoice();
    void assistantToolCues();
    void assistantApprovalQuestion();
    void charlaTuningRecommendations();
    void charlaModelPick();
    void charlaMultitaskPolicy();
    void charlaTuningKeepsMultitaskSlots();
    void announceWaitsForTheUserToFinish();
    void proactiveAnnouncementStartsWithoutCapture();
    void ttsSentenceSplit();
    void ttsStreamingSentences();
    void ttsSanitizeForSpeech();
    void speechNormalizerAgentReplies();
    void speechNormalizerNumbersEs();
    void speechNormalizerWrittenFormsEs();
    void speechNormalizerOtherLanguages();
    void ttsSplitKeepsUrlsAndDecimals();
    void ttsReceivesNormalizedText();
    void latencyPercentiles();
    void voiceInLaunchProfile();
    void sttServerCatalog();
    void voiceBinaryUrls();
    void whisperReleaseAssetPicking();
    void resampleToMono16k();
    void managedPortAvoidsLlmAndBusyPorts();
    void piperWithoutResidentModeIsNotRetried();
    void piperResidentTurnDeliversAudio();
    void sttTrimsLeadingAndTrailingSilence();
    void firstClauseCutStartsSpeechEarly();
    void syntheticInputFeedsCaptureWithoutMic();
    void managedBinaryLookup();
    void ttsVoiceCatalog();
    void ttsVoiceForLang();
};

void TestVoice::ttsQwenArgsAndPolicy()
{
    VoiceConfig c;
    c.qwenModelDir = "C:/models/qwen";
    c.qwenModelName = "qwen-talker-0.6b-base-Q8_0.gguf";
    c.qwenSpeakerEmbedding = "C:/voices/profe.json";
    c.qwenInstruction = "tono docente";
    const QStringList a = TtsEngine::buildQwenArgs(c, "Hola", "out.wav");
    QVERIFY(a.contains("--model-name"));
    QVERIFY(a.contains("--speaker-embedding"));
    QVERIFY(a.contains("--instruct"));

    QCOMPARE(TtsPolicy::recommend(c, 8.0, 32.0, 7.5, true, true)
                 .value("mode").toString(), QString("qwen3"));
    QCOMPARE(TtsPolicy::recommend(c, 8.0, 16.0, 1.0, true, true)
                 .value("mode").toString(), QString("piper"));
    QCOMPARE(TtsPolicy::recommend(c, 0.0, 8.0, 0.0, false, false)
                 .value("mode").toString(), QString("http"));

    c.inflectModelDir = "C:/models/Inflect-Nano-v2-ONNX";
    c.inflectProvider = "directml";
    const QStringList inflect =
        TtsEngine::buildInflectArgs(c, "Hello from Ingi", "voice.wav");
    QVERIFY(inflect.first().endsWith("onnx/inference_onnx.py"));
    QVERIFY(inflect.contains("Hello from Ingi"));
    QVERIFY(inflect.contains("voice.wav"));
    QVERIFY(inflect.contains("directml"));
}

void TestVoice::ttsPocketArgsAndPolicy()
{
    const QStringList args = VoiceServerManager::buildPocketServerArgs(
        "pocket_tts_server.py", "spanish", "C:/voices/ref.wav",
        "C:/models/pocket.toml", 8320, true);
    QVERIFY(args.contains("--language"));
    QVERIFY(args.contains("spanish"));
    QVERIFY(args.contains("--voice"));
    QVERIFY(args.contains("C:/voices/ref.wav"));
    QVERIFY(args.contains("--config"));
    QVERIFY(args.contains("--quantize"));
    QCOMPARE(args.at(0), QStringLiteral("pocket_tts_server.py"));

    VoiceConfig cfg;
    cfg.pocketAutoEnable = true;
    QCOMPARE(TtsPolicy::recommend(cfg, 0.0, 8.0, 0.0, false, false, true)
                 .value("mode").toString(), QStringLiteral("pocket"));
    cfg.pocketAutoEnable = false;
    QCOMPARE(TtsPolicy::recommend(cfg, 0.0, 8.0, 0.0, false, false, true)
                 .value("mode").toString(), QStringLiteral("http"));
}

void TestVoice::voiceAgentCapabilityPolicy()
{
    QVERIFY(!VoiceAgentPolicy::assess("Qwen3.5-2B-Q8.gguf", true, true)
                 .value("trustedForTools").toBool());
    QVERIFY(VoiceAgentPolicy::assess("Qwen3.5-9B-Q5_K_M.gguf", true, false)
                .value("trustedForTools").toBool());
    const QVariantMap moe = VoiceAgentPolicy::assess("Qwen3.6-35B-A3B-Q4.gguf", true, false);
    QVERIFY(moe.value("moe").toBool());
    QCOMPARE(moe.value("activeParamsB").toDouble(), 3.0);
}

void TestVoice::cursorCommandParsesOrders()
{
    using namespace VoiceCursorCommand;
    auto p = [](const char *s) { return parse(QString::fromUtf8(s)); };

    QCOMPARE(p("clic en Guardar").kind, Kind::Click);
    QCOMPARE(p("clic en Guardar").target, QStringLiteral("Guardar"));
    // El STT no pone tildes de forma confiable y dice "click" tanto como "clic".
    QCOMPARE(p("click en Guardar").kind, Kind::Click);
    QCOMPARE(p("clíc en Guardar").kind, Kind::Click);
    QCOMPARE(p("hacer clic en Guardar").kind, Kind::Click);
    QCOMPARE(p("apretar en Aceptar").kind, Kind::Click);

    // Los específicos ganan sobre el genérico "clic".
    QCOMPARE(p("doble clic en Documentos").kind, Kind::DoubleClick);
    QCOMPARE(p("doble clic en Documentos").target, QStringLiteral("Documentos"));
    QCOMPARE(p("clic derecho en Escritorio").kind, Kind::RightClick);
    QCOMPARE(p("clic derecho en Escritorio").target, QStringLiteral("Escritorio"));

    QCOMPARE(p("mover a Guardar").kind, Kind::Move);
    QCOMPARE(p("mové el cursor a Guardar").kind, Kind::Move);
    QCOMPARE(p("mové el cursor a Guardar").target, QStringLiteral("Guardar"));
    // Voseo con tilde: la clase tiene que sustituir la vocal ("mov[ée]"), no
    // sumarse a ella. Es un error de dedo fácil que deja la orden muda.
    QCOMPARE(p("move a Guardar").kind, Kind::Move);
    QCOMPARE(p("llevá el cursor a Aceptar").kind, Kind::Move);
    QCOMPARE(p("llevá el cursor a Aceptar").target, QStringLiteral("Aceptar"));
    QCOMPARE(p("andá a Cancelar").kind, Kind::Move);
    QCOMPARE(p("cursor a Guardar").kind, Kind::Move);

    // El artículo + sustantivo de UI se descartan: en pantalla dice "Guardar".
    QCOMPARE(p("clic en el botón Guardar").target, QStringLiteral("Guardar"));
    QCOMPARE(p("clic en la pestaña Inicio").target, QStringLiteral("Inicio"));
    // Puntuación de cierre del STT.
    QCOMPARE(p("clic en Guardar.").target, QStringLiteral("Guardar"));
    // Destino multi-palabra se preserva entero.
    QCOMPARE(p("clic en Guardar como").target, QStringLiteral("Guardar como"));
}

void TestVoice::cursorCommandIgnoresConversation()
{
    using namespace VoiceCursorCommand;
    auto p = [](const char *s) { return parse(QString::fromUtf8(s)); };

    // LO MÁS IMPORTANTE de este parser: Charla es una CONVERSACIÓN. Mencionar un
    // clic al pasar no puede secuestrar el turno y mover el mouse — tiene que ir
    // al LLM como cualquier otra frase.
    QCOMPARE(p("no sé si hacer clic en Guardar, ¿vos qué opinás?").kind, Kind::None);
    QCOMPARE(p("¿tendría que hacer clic en Guardar?").kind, Kind::None);
    QCOMPARE(p("me explicás qué pasa si hago clic en Guardar").kind, Kind::None);
    QCOMPARE(p("ayer hice clic en Guardar y se colgó").kind, Kind::None);

    // Charla normal, sin verbo de cursor.
    QCOMPARE(p("hola, ¿cómo andás?").kind, Kind::None);
    QCOMPARE(p("guardá el archivo").kind, Kind::None);
    QCOMPARE(p("").kind, Kind::None);

    // Verbo de cursor sin destino: no alcanza para actuar.
    QCOMPARE(p("clic en").kind, Kind::None);
    QCOMPARE(p("clic en el botón").kind, Kind::None);
    QVERIFY(!p("mover a").ok());
}

void TestVoice::configRoundTrip()
{
    VoiceConfig c;
    c.enabled = true;
    c.sttProvider = "cloud";
    c.sttBaseUrl = "https://api.openai.com";
    c.sttModel = "whisper-1";
    c.sttKeyRef = "voice/openai";
    c.sttLanguage = "es";
    c.sttManagedCommand = "python";
    c.sttManagedArgs = {"stt_server.py", "--port", "8081"};
    c.ttsProvider = "local";
    c.ttsVoice = "nova";
    c.ttsManagedCommand = "python";
    c.ttsManagedArgs = {"tts_server.py", "--port", "8082"};
    c.ttsFormat = "mp3";
    c.ttsStreamAudio = true;
    c.ttsPcmSampleRate = 22050;
    c.ttsPcmChannels = 2;
    c.pocketPythonPath = "C:/Python/python.exe";
    c.pocketLanguage = "spanish";
    c.pocketVoice = "lola";
    c.pocketVoicePath = "C:/voices/profe.wav";
    c.pocketModelConfig = "C:/models/pocket-24layer.toml";
    c.pocketPort = 8320;
    c.pocketQuantize = true;
    c.pocketAutoEnable = true;
    c.inflectPythonPath = "C:/Python/python.exe";
    c.inflectModelDir = "C:/models/Inflect-Nano-v2-ONNX";
    c.inflectProvider = "directml";
    c.vadSilenceMs = 1200;
    c.bargeIn = false;
    c.cursorOcr = true;

    const VoiceConfig r = VoiceConfig::fromJson(c.toJson());
    QCOMPARE(r.cursorOcr, true);
    // Default OFF, y un JSON sin la clave NO lo enciende: actualizar la app no
    // puede estrenar la captura de pantalla sin que el usuario la pida.
    QCOMPARE(VoiceConfig().cursorOcr, false);
    QCOMPARE(VoiceConfig::fromJson(QJsonObject{{"enabled", true}}).cursorOcr, false);
    QCOMPARE(r.enabled, true);
    QCOMPARE(r.sttProvider, QString("cloud"));
    QVERIFY(r.sttIsCloud());
    QCOMPARE(r.sttKeyRef, QString("voice/openai"));
    QCOMPARE(r.sttLanguage, QString("es"));
    QCOMPARE(r.sttMode, QString("http_batch"));
    QCOMPARE(r.sttManagedCommand, QString("python"));
    QCOMPARE(r.sttManagedArgs, QStringList({"stt_server.py", "--port", "8081"}));
    QCOMPARE(r.ttsVoice, QString("nova"));
    QCOMPARE(r.ttsManagedCommand, QString("python"));
    QCOMPARE(r.ttsManagedArgs, QStringList({"tts_server.py", "--port", "8082"}));
    QCOMPARE(r.ttsMode, QString("auto"));
    QCOMPARE(r.ttsFormat, QString("mp3"));
    QCOMPARE(r.ttsStreamAudio, true);
    QCOMPARE(r.ttsPcmSampleRate, 22050);
    QCOMPARE(r.ttsPcmChannels, 2);
    QCOMPARE(r.pocketPythonPath, QString("C:/Python/python.exe"));
    QCOMPARE(r.pocketLanguage, QString("spanish"));
    QCOMPARE(r.pocketVoice, QString("lola"));
    QCOMPARE(r.pocketVoicePath, QString("C:/voices/profe.wav"));
    QCOMPARE(r.pocketModelConfig, QString("C:/models/pocket-24layer.toml"));
    QCOMPARE(r.pocketPort, 8320);
    QCOMPARE(r.pocketQuantize, true);
    QCOMPARE(r.pocketAutoEnable, true);
    QCOMPARE(r.inflectPythonPath, QString("C:/Python/python.exe"));
    QCOMPARE(r.inflectModelDir, QString("C:/models/Inflect-Nano-v2-ONNX"));
    QCOMPARE(r.inflectProvider, QString("directml"));
    QCOMPARE(r.vadSilenceMs, 1200);
    QCOMPARE(r.bargeIn, false);
    QVERIFY(!r.ttsIsCloud());
}

void TestVoice::turnModeDefaultsAndAliases()
{
    QCOMPARE(VoiceConfig().turnMode, QStringLiteral("vad"));

    VoiceConfig c;
    c.turnMode = QStringLiteral("push_to_talk");
    const VoiceConfig roundTrip = VoiceConfig::fromJson(c.toJson());
    QCOMPARE(roundTrip.turnMode, QStringLiteral("push_to_talk"));

    // Configs editados a mano pueden usar el alias corto, pero no se propaga
    // internamente una variante no canónica.
    QCOMPARE(VoiceConfig::fromJson(QJsonObject{{"turnMode", "ptt"}}).turnMode,
             QStringLiteral("push_to_talk"));
    QCOMPARE(VoiceConfig::fromJson(QJsonObject{{"turnMode", "otro"}}).turnMode,
             QStringLiteral("vad"));
    QCOMPARE(VoiceController::stateName(VoiceController::Ready),
             QStringLiteral("ready"));
}

void TestVoice::latencyPercentiles()
{
    QCOMPARE(VoiceLatencyTracker::percentile({}, .50), -1);
    const QList<int> values{100, 200, 300, 400, 500};
    QCOMPARE(VoiceLatencyTracker::percentile(values, .50), 300);
    QCOMPARE(VoiceLatencyTracker::percentile(values, .90), 500);
    QCOMPARE(VoiceLatencyTracker::percentile(values, .95), 500);
}

void TestVoice::wavHeaderAndExtract()
{
    QByteArray pcm;
    for (int i = 0; i < 100; ++i) {
        qint16 s = qint16(i * 100);
        pcm.append(char(s & 0xFF));
        pcm.append(char((s >> 8) & 0xFF));
    }
    const QByteArray wav = AudioCodec::pcm16ToWav(pcm, 16000);
    QVERIFY(wav.startsWith("RIFF"));
    QCOMPARE(wav.mid(8, 4), QByteArray("WAVE"));
    QCOMPARE(wav.size(), 44 + pcm.size());      // header de 44 bytes + datos
    // Round-trip: extraer el PCM debe devolver lo original.
    QCOMPARE(AudioCodec::wavExtractPcm(wav), pcm);
    // Entrada no-WAV: se devuelve tal cual.
    QCOMPARE(AudioCodec::wavExtractPcm(pcm), pcm);
}

void TestVoice::wavPcm16FormatParse()
{
    // WAV PCM16 propio: se parsea rate/canales (habilita el path QAudioSink).
    const QByteArray wav = AudioCodec::pcm16ToWav(QByteArray(200, '\1'), 22050, 1);
    int rate = 0, ch = 0;
    QVERIFY(AudioCodec::wavPcm16Format(wav, &rate, &ch));
    QCOMPARE(rate, 22050);
    QCOMPARE(ch, 1);

    // Estéreo 48k.
    const QByteArray wav2 = AudioCodec::pcm16ToWav(QByteArray(400, '\1'), 48000, 2);
    QVERIFY(AudioCodec::wavPcm16Format(wav2, &rate, &ch));
    QCOMPARE(rate, 48000);
    QCOMPARE(ch, 2);

    // No-WAV → false (cae al path QMediaPlayer).
    QVERIFY(!AudioCodec::wavPcm16Format(QByteArray("no soy wav"), &rate, &ch));
    // WAV con formato no-PCM (float=3) → false.
    QByteArray f32 = wav;
    f32[20] = 3; f32[21] = 0;
    QVERIFY(!AudioCodec::wavPcm16Format(f32, &rate, &ch));
    // Header truncado → false, sin crash.
    QVERIFY(!AudioCodec::wavPcm16Format(wav.left(16), &rate, &ch));
}

void TestVoice::wavPcm16DataRangeParse()
{
    QByteArray streamWav = AudioCodec::pcm16ToWav(QByteArray(100, '\1'), 24000, 1);
    // Pocket's streaming header leaves both RIFF and data sizes unknown.
    for (int i = 4; i < 8; ++i) streamWav[i] = char(0xff);
    for (int i = 40; i < 44; ++i) streamWav[i] = char(0xff);
    int rate = 0, channels = 0, offset = -1;
    quint32 size = 0;
    QVERIFY(AudioCodec::wavPcm16DataRange(streamWav, &rate, &channels,
                                          &offset, &size));
    QCOMPARE(rate, 24000);
    QCOMPARE(channels, 1);
    QCOMPARE(offset, 44);
    QCOMPARE(size, quint32(0xffffffffu));
    QVERIFY(!AudioCodec::wavPcm16DataRange(streamWav.left(20), &rate, &channels,
                                           &offset, &size));
}

void TestVoice::rmsLevels()
{
    QByteArray silence(800, '\0');
    QCOMPARE(AudioCodec::rmsBytes(silence), 0.0);

    QByteArray loud;
    for (int i = 0; i < 400; ++i) {
        qint16 s = (i % 2) ? 30000 : -30000;
        loud.append(char(s & 0xFF));
        loud.append(char((s >> 8) & 0xFF));
    }
    QVERIFY(AudioCodec::rmsBytes(loud) > 0.85);
}

void TestVoice::sttMultipart()
{
    const QByteArray wav = AudioCodec::pcm16ToWav(QByteArray(20, '\1'), 16000);
    QByteArray body = SttEngine::buildMultipart("BND", wav, "whisper-1", "es");
    QVERIFY(body.contains("name=\"file\""));
    QVERIFY(body.contains("name=\"model\""));
    QVERIFY(body.contains("whisper-1"));
    QVERIFY(body.contains("name=\"language\""));
    QVERIFY(body.contains("--BND--"));

    // language="auto" no debe emitir el campo language.
    QByteArray body2 = SttEngine::buildMultipart("BND", wav, "whisper-1", "auto");
    QVERIFY(!body2.contains("name=\"language\""));
}

void TestVoice::sttParseTranscript()
{
    QCOMPARE(SttEngine::parseTranscript("{\"text\":\"  hola mundo \"}"), QString("hola mundo"));
    QCOMPARE(SttEngine::parseTranscript("{\"error\":{\"message\":\"x\"}}"), QString());
    QCOMPARE(SttEngine::parseTranscript("garbage"), QString());
}

void TestVoice::sttStreamingProtocol()
{
    const QByteArray config = SttEngine::buildStreamingConfig(16000, "es", "parakeet");
    QVERIFY(config.endsWith('\n'));
    const QJsonObject cfg = QJsonDocument::fromJson(config.trimmed()).object();
    QCOMPARE(cfg.value("type").toString(), QString("config"));
    QCOMPARE(cfg.value("sample_rate").toInt(), 16000);
    QCOMPARE(cfg.value("language").toString(), QString("es"));
    QCOMPARE(cfg.value("model").toString(), QString("parakeet"));

    const QByteArray audio = SttEngine::buildStreamingAudio(QByteArray("\1\2\3\4"), 7);
    const QJsonObject packet = QJsonDocument::fromJson(audio.trimmed()).object();
    QCOMPARE(packet.value("type").toString(), QString("audio"));
    QCOMPARE(packet.value("sequence").toInteger(), qint64(7));
    QCOMPARE(QByteArray::fromBase64(packet.value("pcm16_base64").toString().toLatin1()),
             QByteArray("\1\2\3\4"));
    QCOMPARE(SttEngine::buildStreamingEnd(), QByteArray("{\"type\":\"end\"}\n"));
    QCOMPARE(SttEngine::buildStreamingCancel(), QByteArray("{\"type\":\"cancel\"}\n"));
}

void TestVoice::sttNativeParakeet()
{
    const QStringList args = SttEngine::buildNativeParakeetArgs(
        "parakeet.bin", "audio.wav", 8);
    QCOMPARE(args.at(0), QStringLiteral("-m"));
    QCOMPARE(args.at(1), QStringLiteral("parakeet.bin"));
    QCOMPARE(args.at(2), QStringLiteral("-f"));
    QCOMPARE(args.at(3), QStringLiteral("audio.wav"));
    QVERIFY(args.contains(QStringLiteral("-ng")));
    QVERIFY(args.contains(QStringLiteral("-t")));
    QVERIFY(args.contains(QStringLiteral("8")));

    const QByteArray output =
        "Loading Parakeet model\nText, abrir el navegador.\nparakeet_print_timings: total";
    QCOMPARE(SttEngine::parseNativeParakeetTranscript(output),
             QStringLiteral("abrir el navegador."));
    QCOMPARE(SttEngine::parseNativeParakeetTranscript("sin texto"), QString());
}

void TestVoice::sttStreamingParser()
{
    const QVariantMap partial = SttEngine::parseStreamingMessage(
        "{\"type\":\"partial\",\"text\":\"hola\"}");
    QCOMPARE(partial.value("type").toString(), QString("partial"));
    QCOMPARE(partial.value("text").toString(), QString("hola"));
    QCOMPARE(SttEngine::parseStreamingMessage("garbage"), QVariantMap());
    QCOMPARE(SttEngine::parseStreamingMessage("{\"text\":\"sin tipo\"}"), QVariantMap());

    const QVariantMap upper = SttEngine::parseStreamingMessage(
        "{\"type\":\"FINAL\",\"text\":\"listo\"}");
    QCOMPARE(upper.value("type").toString(), QString("final"));
}

void TestVoice::ttsSpeechBody()
{
    const QByteArray body = TtsEngine::buildSpeechBody("tts-1", "alloy", "hola", "wav");
    const QJsonObject o = QJsonDocument::fromJson(body).object();
    QCOMPARE(o.value("model").toString(), QString("tts-1"));
    QCOMPARE(o.value("voice").toString(), QString("alloy"));
    QCOMPARE(o.value("input").toString(), QString("hola"));
    QCOMPARE(o.value("response_format").toString(), QString("wav"));
}

void TestVoice::ttsPiperJsonLine()
{
    // Línea JSON para piper residente (--json-input): un objeto por línea, con
    // text + output_file, terminado en '\n'.
    const QByteArray line = TtsEngine::buildPiperJsonLine("hola mundo", "C:/tmp/a.wav");
    QVERIFY(line.endsWith('\n'));
    const QJsonObject o = QJsonDocument::fromJson(line.trimmed()).object();
    QCOMPARE(o.value("text").toString(), QString("hola mundo"));
    QCOMPARE(o.value("output_file").toString(), QString("C:/tmp/a.wav"));

    // Caracteres especiales se escapan (sigue siendo una sola línea JSON válida).
    const QByteArray line2 = TtsEngine::buildPiperJsonLine("a\nb \"x\"", "o.wav");
    QCOMPARE(line2.count('\n'), 1);   // solo el terminador
    const QJsonObject o2 = QJsonDocument::fromJson(line2.trimmed()).object();
    QCOMPARE(o2.value("text").toString(), QString("a\nb \"x\""));
}

void TestVoice::ttsPiperResidentArgs()
{
    // Args del piper residente: -m <model> --json-input --output_dir <dir>.
    const QStringList a = VoiceServerManager::buildPiperResidentArgs("v.onnx", "C:/tmp");
    QVERIFY(a.contains("-m")); QVERIFY(a.contains("v.onnx"));
    QVERIFY(a.contains("--json-input"));
    const int idx = a.indexOf("--output_dir");
    QVERIFY(idx >= 0);
    QCOMPARE(a.value(idx + 1), QString("C:/tmp"));
    // No usa -f (eso es el modo per-call/fallback).
    QVERIFY(!a.contains("-f"));
}

void TestVoice::ttsPiperAvailability()
{
    // Fallback HTTP→piper: piperAvailable() refleja si el modelo .onnx existe.
    TtsEngine eng;
    const QString missing = QDir::temp().filePath("lc-no-such-voice.onnx");
    QFile::remove(missing);
    eng.setPiper(QString(), missing);
    QVERIFY(!eng.piperAvailable());

    QTemporaryFile voice(QDir::temp().filePath("lc-voice-XXXXXX.onnx"));
    QVERIFY(voice.open());
    eng.setPiper(QString(), voice.fileName());
    QVERIFY(eng.piperAvailable());
}

void TestVoice::turnFailedIdleIsNoop()
{
    // Con la charla inactiva (Idle), un error de backend no debe activar nada
    // ni tocar lastError (evita "escuchando" fantasma fuera de la charla).
    VoiceController vc;
    QCOMPARE(vc.state(), VoiceController::Idle);
    vc.notifyTurnFailed(QStringLiteral("server caído"));
    QCOMPARE(vc.state(), VoiceController::Idle);
    QVERIFY(vc.lastError().isEmpty());
}

void TestVoice::charlaModelPick()
{
    using CharlaTuning::ModelCandidate;
    auto cand = [](const QString &id, bool tuned, bool ready, double minV) {
        ModelCandidate c;
        c.id = id; c.name = id.toUpper(); c.charlaTuned = tuned; c.ready = ready; c.minVramGb = minV;
        return c;
    };

    // Sin candidatos: id vacío y una razón que explica qué hacer.
    const auto none = CharlaTuning::pickModel({}, 24.0);
    QVERIFY(none.id.isEmpty());
    QVERIFY(!none.reason.isEmpty());

    // 24 GB: el perfil de Charla de 48 GB no entra; el de 24 instalado gana a un
    // modelo genérico más chico, también instalado.
    QList<ModelCandidate> list{cand("gen-12", false, true, 12),
                               cand("sys-charla-24", true, true, 24),
                               cand("sys-charla-48", true, true, 48)};
    auto pick = CharlaTuning::pickModel(list, 24.0);
    QCOMPARE(pick.id, QString("sys-charla-24"));
    QVERIFY(pick.ready);
    QVERIFY(pick.upgradeId.isEmpty());

    // Lo que ya arranca le gana a un perfil de Charla sin descargar, que queda
    // como sugerencia de mejora.
    list = {cand("gen-12", false, true, 12), cand("gen-8", false, true, 8),
            cand("sys-charla-24", true, false, 24)};
    pick = CharlaTuning::pickModel(list, 24.0);
    QCOMPARE(pick.id, QString("gen-12"));   // el instalado más grande
    QCOMPARE(pick.upgradeId, QString("sys-charla-24"));

    // El plan de GPU de voz manda sobre minVramGb: si dice que no entra junto a
    // la voz, se descarta aunque el piso declarado entre.
    list = {cand("gen-20", false, true, 20), cand("gen-8", false, true, 8)};
    list[0].placementKnown = true; list[0].placementSafe = false;
    pick = CharlaTuning::pickModel(list, 24.0);
    QCOMPARE(pick.id, QString("gen-8"));

    // Empate: el activo primero (no proponer un cambio sin motivo).
    list = {cand("a", false, true, 8), cand("b", false, true, 8)};
    list[1].active = true;
    pick = CharlaTuning::pickModel(list, 24.0);
    QCOMPARE(pick.id, QString("b"));
    QVERIFY(pick.active);

    // VRAM desconocida: no descarta por piso.
    pick = CharlaTuning::pickModel({cand("sys-charla-48", true, true, 48)}, 0.0);
    QCOMPARE(pick.id, QString("sys-charla-48"));

    const QVariantMap m = CharlaTuning::toVariantMap(pick);
    QCOMPARE(m.value("id").toString(), QString("sys-charla-48"));
    QVERIFY(m.contains("reason") && m.contains("ready") && m.contains("upgradeId"));
}

void TestVoice::charlaTuningRecommendations()
{
    // Perfil estilo MAX-Q: ubatch 64, ctx 262k, predict 4096, con cache-reuse.
    const QStringList maxq{
        "--ctx-size", "262000", "--batch-size", "512", "--ubatch-size", "64",
        "--cache-reuse", "512", "--predict", "4096"};
    const auto recs = CharlaTuning::recommend(maxq, 24.0);
    QStringList flags;
    for (const auto &c : recs) flags << c.flag;
    QVERIFY(flags.contains("--ubatch-size"));   // 64 → 512
    QVERIFY(flags.contains("--batch-size"));    // 512 → 2048
    QVERIFY(flags.contains("--ctx-size"));      // 262k → 32768
    QVERIFY(flags.contains("--predict"));       // 4096 → 1024
    QVERIFY(!flags.contains("--cache-reuse"));  // ya lo tiene

    // apply: reemplaza valores existentes sin duplicar flags.
    const QStringList tuned = CharlaTuning::apply(maxq, recs);
    QCOMPARE(CharlaTuning::argValue(tuned, "--ubatch-size"), QString("512"));
    QCOMPARE(CharlaTuning::argValue(tuned, "--ctx-size"), QString("32768"));
    QCOMPARE(tuned.count("--ubatch-size"), 1);
    // Args tuneados → sin nuevas recomendaciones (no re-pregunta en loop).
    QVERIFY(CharlaTuning::recommend(tuned, 24.0).isEmpty());

    // VRAM chica (2GB): no subir batches (compute buffers no entran); pero
    // cache-reuse ausente y predict sin tope sí se recomiendan.
    const QStringList tiny{"--ctx-size", "3072", "--batch-size", "64", "--ubatch-size", "64"};
    const auto recsTiny = CharlaTuning::recommend(tiny, 2.0);
    QStringList tinyFlags;
    for (const auto &c : recsTiny) tinyFlags << c.flag;
    QVERIFY(!tinyFlags.contains("--ubatch-size"));
    QVERIFY(!tinyFlags.contains("--batch-size"));
    QVERIFY(tinyFlags.contains("--cache-reuse"));
    QVERIFY(tinyFlags.contains("--predict"));

    // Perfil ya óptimo para voz: nada que recomendar (no molesta con popup).
    const QStringList good{
        "--ctx-size", "32768", "--batch-size", "2048", "--ubatch-size", "512",
        "--cache-reuse", "512", "--predict", "1024", "--parallel", "1"};
    QVERIFY(CharlaTuning::recommend(good, 24.0).isEmpty());

    // Contexto mínimo: con 4096 (default de muchos perfiles, medido) el agente
    // de voz compacta cada turno y pierde la consigna → subir a 16k con 8 GB.
    const QStringList small{"--ctx-size", "4096", "--cache-reuse", "512", "--predict", "1024"};
    QString ctxRec, parRec;
    for (const auto &c : CharlaTuning::recommend(small, 8.0)) {
        if (c.flag == QLatin1String("--ctx-size")) ctxRec = c.recommended;
        if (c.flag == QLatin1String("--parallel")) parRec = c.recommended;
    }
    QCOMPARE(ctxRec, QString("16384"));
    QVERIFY(parRec.isEmpty());   // sin --parallel: auto + KV unificado, no achica
    // Con poca VRAM, un mínimo más chico.
    for (const auto &c : CharlaTuning::recommend(small, 4.0))
        if (c.flag == QLatin1String("--ctx-size")) QCOMPARE(c.recommended, QString("8192"));
    // El modo agente exige el ajuste de contexto aunque no esté tildado "siempre
    // aplicar": sin él no funciona. Los demás cambios siguen siendo opcionales.
    QVERIFY(CharlaTuning::requiredForAgent(CharlaTuning::recommend(small, 8.0)));
    QVERIFY(CharlaTuning::requiredForAgent(CharlaTuning::recommend(tiny, 2.0)));   // 3072 → 8192
    const QStringList onlyOptional{"--ctx-size", "32768", "--batch-size", "512",
                                   "--ubatch-size", "128", "--parallel", "1"};
    QVERIFY(!CharlaTuning::requiredForAgent(CharlaTuning::recommend(onlyOptional, 24.0)));

    // Slots explícitos sin KV unificado sí dividen el contexto → 1 slot.
    const QStringList shortAlias{"--ctx-size", "16384", "-np", "4"};
    const QStringList fixed = CharlaTuning::apply(shortAlias, CharlaTuning::recommend(shortAlias, 8.0));
    QVERIFY(!fixed.contains("-np"));
    QCOMPARE(CharlaTuning::argValue(fixed, "--parallel"), QString("1"));
    // ...salvo con --kv-unified (comparten el pool).
    const QStringList unified{"--ctx-size", "16384", "--parallel", "4", "--kv-unified", "--batch-size", "512",
                              "--cache-reuse", "512", "--predict", "1024"};
    QVERIFY(CharlaTuning::recommend(unified, 8.0).isEmpty());
}

void TestVoice::vadTurnEnded()
{
    // Sin voz (peak bajo): nunca termina aunque haya silencio.
    QVERIFY(!VoiceController::turnEnded(0.01, 0.03, 2000, 800));
    // Hubo voz pero el silencio aún no llega al umbral.
    QVERIFY(!VoiceController::turnEnded(0.10, 0.03, 500, 800));
    // Hubo voz y silencio suficiente → fin de turno.
    QVERIFY(VoiceController::turnEnded(0.10, 0.03, 900, 800));
}

// El piso de ruido se calibra solo: un mic ruidoso (RMS de fondo 0.02, por
// encima del vadThreshold fijo de 0.012) NO es voz para el VAD adaptativo, pero
// sí lo era para el umbral fijo — ahí el turno no cerraba nunca.
void TestVoice::vadAdaptiveNoiseFloor()
{
    VadEngine vad;
    for (int i = 0; i < 100; ++i) vad.push(0.02, 20);
    QVERIFY(!vad.speaking());
    QVERIFY(!vad.sawSpeech());
    QVERIFY(qAbs(vad.noiseFloor() - 0.02) < 0.005);

    // El umbral fijo viejo (0.012) habría dado voz con este mismo ruido.
    QVERIFY(0.02 >= VoiceConfig().vadThreshold);

    // Voz real (3× el piso): abre tras onsetFrames.
    vad.push(0.10, 20);
    vad.push(0.10, 20);
    QVERIFY(vad.speaking());
    QVERIFY(vad.sawSpeech());

    // Con mic bajo el piso también se adapta: 0.006 de fondo y voz a 0.025
    // (por debajo del vadActivationLevel fijo de 0.03) igual se detecta.
    VadEngine quiet;
    for (int i = 0; i < 100; ++i) quiet.push(0.002, 20);
    quiet.push(0.025, 20);
    quiet.push(0.025, 20);
    QVERIFY(quiet.speaking());
    QVERIFY(0.025 < VoiceConfig().vadActivationLevel);
}

// Histéresis: se sale de voz por debajo de offFactor×piso, no de onFactor×piso.
// Hangover: la voz se sostiene hangoverMs tras el último frame fuerte.
void TestVoice::vadHysteresisHangover()
{
    VadTuning t;
    t.hangoverMs = 200;
    VadEngine vad(t);
    for (int i = 0; i < 50; ++i) vad.push(0.01, 20);  // piso ≈ 0.01
    vad.push(0.10, 20); vad.push(0.10, 20);
    QVERIFY(vad.speaking());

    // Nivel entre offTh (0.018) y onTh (0.03): sigue siendo voz (histéresis),
    // el hangover se recarga y no cae por más frames que pasen.
    for (int i = 0; i < 50; ++i) vad.push(0.025, 20);
    QVERIFY(vad.speaking());

    // Silencio real: aguanta el hangover (200 ms = 10 frames) y recién ahí corta.
    for (int i = 0; i < 5; ++i) vad.push(0.005, 20);
    QVERIFY(vad.speaking());
    for (int i = 0; i < 8; ++i) vad.push(0.005, 20);
    QVERIFY(!vad.speaking());
    QVERIFY(vad.sawSpeech());   // el turno igual recuerda que hubo voz
}

// Un frame fuerte aislado (golpe de teclado) no abre turno ni ensucia el piso.
void TestVoice::vadIgnoresIsolatedClick()
{
    VadEngine vad;
    for (int i = 0; i < 50; ++i) vad.push(0.01, 20);
    const double floorBefore = vad.noiseFloor();

    vad.push(0.6, 20);            // click: 1 frame, onsetFrames exige 2
    QVERIFY(!vad.speaking());
    QVERIFY(!vad.sawSpeech());
    QCOMPARE(vad.noiseFloor(), floorBefore);   // el pico no entra al piso

    vad.push(0.01, 20);
    vad.push(0.6, 20);            // otro click aislado: la racha se reinició
    QVERIFY(!vad.speaking());

    // reset() borra el piso y el "hubo voz".
    vad.push(0.6, 20);
    QVERIFY(vad.speaking());
    vad.reset();
    QVERIFY(!vad.speaking());
    QVERIFY(!vad.sawSpeech());
}

// Medido en vivo con un headset en la entrada analógica (fondo RMS ~0,031 sin
// hablar): el mic abría con un frame más bajo, el piso quedaba por debajo del
// ruido real y ese ruido contaba como voz para siempre (el piso no aprende
// durante la voz). Cada segmento llegaba al tope de 12 s y el turno no cerraba.
void TestVoice::vadEscapesFrozenFloorOnConstantNoise()
{
    VadEngine vad;
    vad.push(0.0, 20);                       // el primer buffer suele venir en cero
    const double noise[] = {0.026, 0.031, 0.036, 0.029, 0.040, 0.024, 0.033, 0.030};
    int recalibratedAtMs = -1;
    for (int i = 0; i < 500 && recalibratedAtMs < 0; ++i) {   // hasta 10 s
        const VadEngine::Frame f = vad.push(noise[i % 8], 20);
        if (f.recalibrated) recalibratedAtMs = (i + 1) * 20;
    }
    QVERIFY(recalibratedAtMs > 0);
    QVERIFY(recalibratedAtMs <= 4200);        // stuckSpeechMs + un par de frames
    QVERIFY(!vad.speaking());
    QVERIFY(!vad.sawSpeech());                // el ruido no deja "hubo voz"
    QVERIFY(vad.noiseFloor() >= 0.02);

    // Con el piso recalibrado el mismo ruido ya no abre voz...
    for (int i = 0; i < 200; ++i) vad.push(noise[i % 8], 20);
    QVERIFY(!vad.speaking());
    QVERIFY(!vad.sawSpeech());
    // ...y la voz real sí.
    for (int i = 0; i < 5; ++i) vad.push(0.20, 20);
    QVERIFY(vad.speaking());
    QVERIFY(vad.sawSpeech());
}

// La voz real tiene caídas cerca del piso entre palabras: aunque dure mucho, el
// escape no la confunde con ruido ni le toca el piso.
void TestVoice::vadKeepsRealSpeechWithPauses()
{
    VadEngine vad;
    for (int i = 0; i < 50; ++i) vad.push(0.008, 20);
    const double floorBefore = vad.noiseFloor();
    bool recalibrated = false;
    for (int ms = 0; ms < 10000; ms += 400) {
        for (int i = 0; i < 15; ++i) recalibrated |= vad.push(0.12, 20).recalibrated;   // 300 ms
        for (int i = 0; i < 5; ++i) recalibrated |= vad.push(0.009, 20).recalibrated;   // 100 ms
    }
    QVERIFY(!recalibrated);
    QVERIFY(vad.speaking());
    QCOMPARE(vad.noiseFloor(), floorBefore);
}

void TestVoice::sttStripsNonSpeechTags()
{
    QCOMPARE(SttEngine::stripNonSpeechTags(QStringLiteral("[Música]")), QString());
    QCOMPARE(SttEngine::stripNonSpeechTags(QStringLiteral(" [SILENCIO]\n")), QString());
    QCOMPARE(SttEngine::stripNonSpeechTags(QStringLiteral("(risas) Hola, ¿cómo estás?")),
             QStringLiteral("Hola, ¿cómo estás?"));
    QCOMPARE(SttEngine::stripNonSpeechTags(QStringLiteral("♪ ♪ *ruido*")), QString());
    QCOMPARE(SttEngine::stripNonSpeechTags(QStringLiteral("Abrí la calculadora y calculá 3 por 3.")),
             QStringLiteral("Abrí la calculadora y calculá 3 por 3."));
}

void TestVoice::vadTuningFromConfig()
{
    VoiceConfig c;
    c.vadThreshold = 0.012;
    c.vadSegmentMs = 350;
    const VadTuning t = VoiceController::vadTuningFor(c);
    // vadThreshold pasa a piso absoluto (mitad: es suelo, no umbral).
    QCOMPARE(t.absFloor, 0.006);
    QVERIFY(t.offFactor < t.onFactor);          // histéresis
    QVERIFY(t.hangoverMs <= c.vadSegmentMs / 2); // no se traga el corte de segmento

    // Segmentos cortos recortan el hangover.
    c.vadSegmentMs = 100;
    QVERIFY(VoiceController::vadTuningFor(c).hangoverMs <= 50);
}

void TestVoice::turnDetectorClassify()
{
    using namespace TurnDetector;
    // Terminadores → cerrado.
    QCOMPARE(classify(QStringLiteral("dale, hacelo.")), Complete);
    QCOMPARE(classify(QStringLiteral("¿cuánto falta?")), Complete);
    // Sin puntuación (whisper tiny no puntúa) pero frase plena → cerrado.
    QCOMPARE(classify(QStringLiteral("abrime el log de ayer")), Complete);

    // Colgado: conjunción, preposición, artículo, muletilla, coma.
    QCOMPARE(classify(QStringLiteral("quiero que busques el log y")), Incomplete);
    QCOMPARE(classify(QStringLiteral("compilá esto para")), Incomplete);
    QCOMPARE(classify(QStringLiteral("mirá el")), Incomplete);
    QCOMPARE(classify(QStringLiteral("necesito que revises eh")), Incomplete);
    QCOMPARE(classify(QStringLiteral("primero el build,")), Incomplete);
    QCOMPARE(classify(QStringLiteral("open the file and")), Incomplete);
    // Acentos normalizados contra la lista.
    QCOMPARE(classify(QStringLiteral("ordená la lista según")), Incomplete);

    // Ambiguo: vacío o una sola palabra plena.
    QCOMPARE(classify(QString()), Unknown);
    QCOMPARE(classify(QStringLiteral("   ")), Unknown);
    QCOMPARE(classify(QStringLiteral("compilá")), Unknown);
}

void TestVoice::turnDetectorSilence()
{
    using namespace TurnDetector;
    const int base = 800;
    // Sin parcial todavía → el base sin tocar.
    QCOMPARE(requiredSilenceMs(QString(), base), base);
    // Una palabra suelta: ambiguo → base.
    QCOMPARE(requiredSilenceMs(QStringLiteral("compilá"), base), base);

    // Frase cerrada → corta antes (menos latencia).
    const int done = requiredSilenceMs(QStringLiteral("dale, hacelo."), base);
    QVERIFY(done < base);
    QVERIFY(done >= EndpointTuning().minMs);

    // Frase colgada → espera más (no cortar a la persona pensando).
    const int hang = requiredSilenceMs(QStringLiteral("quiero que busques el log y"), base);
    QVERIFY(hang > base);
    QVERIFY(hang <= EndpointTuning().maxMs);

    // Clamps: base absurdo no se va de rango.
    QVERIFY(requiredSilenceMs(QStringLiteral("listo."), 100) <= 100);
    QVERIFY(requiredSilenceMs(QStringLiteral("y"), 9000) <= EndpointTuning().maxMs);
    QCOMPARE(requiredSilenceMs(QStringLiteral("listo."), 0), 0);
}

void TestVoice::charlaMultitaskPolicy()
{
    using namespace CharlaMultitask;
    // Un slot queda para la voz/agente principal.
    QCOMPARE(backgroundCapacity(1, 0), 0);
    QCOMPARE(backgroundCapacity(4, 0), 3);
    QCOMPARE(backgroundCapacity(4, 3), 0);
    QCOMPARE(backgroundCapacity(4, 9), 0);

    QCOMPARE(startCue(1, "es"), QStringLiteral("Dale, lo hago en paralelo."));
    QVERIFY(startCue(2, "es").contains(QStringLiteral("van 2 tareas")));
    QCOMPARE(startCue(1, "en"), QStringLiteral("Sure, I'll do that in parallel."));

    QCOMPARE(shortLabel(QStringLiteral("Che, buscame hoteles baratos en Madrid para el finde?")),
             QStringLiteral("buscame hoteles baratos en Madrid para…"));
    QCOMPARE(shortLabel(QStringLiteral("Mirá el clima.")), QStringLiteral("mirá el clima"));

    // Resultado → 1-2 frases habladas, sin markdown ni notas entre corchetes.
    const QString done = completionAnnouncement(
        QStringLiteral("mirá el clima de mañana"),
        QStringLiteral("**Mañana** llueve a la tarde. Llevá paraguas. Máxima de 24 grados.\n[corte: límite]"),
        true, "es");
    QCOMPARE(done, QStringLiteral("Listo lo de mirá el clima de mañana: Mañana llueve a la tarde. Llevá paraguas."));
    QCOMPARE(completionAnnouncement(QStringLiteral("abrí el mail"), QString(), false, "es"),
             QStringLiteral("No pude terminar lo de abrí el mail."));
    QVERIFY(completionAnnouncement(QStringLiteral("x"), QString(400, QLatin1Char('a')), true, "es").size() < 260);

    QVERIFY(isStatusQuery(QStringLiteral("¿Cómo van las tareas?")));
    QVERIFY(isStatusQuery(QStringLiteral("che, qué estás haciendo")));
    QVERIFY(!isStatusQuery(QStringLiteral("buscá cómo van las tareas de la casa en internet")));
    QCOMPARE(statusReport({}, "es"), QStringLiteral("No tengo tareas en segundo plano."));
    QCOMPARE(statusReport({QStringLiteral("mirá el clima")}, "es"), QStringLiteral("Estoy con una tarea: mirá el clima."));
    QVERIFY(statusReport({QStringLiteral("a"), QStringLiteral("b")}, "es").startsWith(QStringLiteral("Estoy con 2 tareas")));

    const QString sys = backgroundSystemPrompt(QStringLiteral("/tmp/t1"), QDate(2026, 11, 5), "es");
    QVERIFY(sys.contains(QStringLiteral("NO uses las tools desktop_*")));
    QVERIFY(sys.contains(QStringLiteral("/tmp/t1")));
    QVERIFY(sys.contains(QStringLiteral("noviembre")));
}

// El tope de contexto de Charla es por slot: 4×32k sigue siendo multitarea, pero
// 4 slots de 4k (no entra el agente de voz) bajan a 1.
void TestVoice::charlaTuningKeepsMultitaskSlots()
{
    const QStringList multi{"--ctx-size", "131072", "--batch-size", "512", "--ubatch-size", "512",
                            "--cache-reuse", "512", "--predict", "1024", "--parallel", "4"};
    QVERIFY(CharlaTuning::recommend(multi, 24.0).isEmpty());
    const QStringList huge{"--ctx-size", "524288", "--batch-size", "2048", "--ubatch-size", "512",
                           "--cache-reuse", "512", "--predict", "1024", "--parallel", "4"};
    const QStringList tuned = CharlaTuning::apply(huge, CharlaTuning::recommend(huge, 24.0));
    QCOMPARE(CharlaTuning::argValue(tuned, "--ctx-size"), QStringLiteral("131072"));
    QCOMPARE(CharlaTuning::argValue(tuned, "--parallel"), QStringLiteral("4"));
    // Bloque de lectura chico: con 2048 la voz esperaba a la tarea de fondo.
    QCOMPARE(CharlaTuning::argValue(tuned, "--batch-size"), QStringLiteral("512"));
}

// Un aviso de tarea terminada no pisa al usuario: escuchando con voz en curso,
// announce() se niega (se reintenta después); en silencio, habla.
void TestVoice::announceWaitsForTheUserToFinish()
{
    VoiceController idle;
    QVERIFY(!idle.announce(QStringLiteral("Listo lo del clima.")));   // Charla apagada

    VoiceConfig cfg;
    cfg.ttsMode = QStringLiteral("http");
    cfg.ttsBaseUrl = QStringLiteral("http://127.0.0.1:1");           // nadie escucha: no importa
    cfg.ttsFallbackMode = QStringLiteral("none");
    cfg.autoListen = false;
    cfg.bargeIn = false;
    VoiceController vc;
    vc.setConfig(cfg, QString(), QString());
    vc.setSyntheticInput(true);
    vc.start();
    QCOMPARE(vc.state(), VoiceController::Listening);
    QVERIFY(!vc.userIsSpeaking());

    // 1 s de ruido de fondo (el VAD adaptativo calibra su piso) y después 1,5 s
    // de voz fuerte.
    QByteArray audio;
    for (int i = 0; i < 16000; ++i) {
        const int16_t v = (i % 7) * 40 - 120;
        audio.append(reinterpret_cast<const char *>(&v), 2);
    }
    for (int i = 0; i < 24000; ++i) {
        const int16_t v = (i / 20) % 2 ? 12000 : -12000;
        audio.append(reinterpret_cast<const char *>(&v), 2);
    }
    QSignalSpy speech(&vc, &VoiceController::speechStarted);
    vc.queueSyntheticAudio(audio);
    QTRY_VERIFY_WITH_TIMEOUT(vc.userIsSpeaking(), 3000);
    QCOMPARE(speech.count(), 1);   // un solo aviso por escucha: con eso se corre el trabajo de fondo
    QVERIFY(!vc.announce(QStringLiteral("Listo lo del clima.")));
    vc.stop();

    VoiceController quiet;
    quiet.setConfig(cfg, QString(), QString());
    quiet.setSyntheticInput(true);
    quiet.start();
    QVERIFY(quiet.announce(QStringLiteral("Listo lo del clima.")));
    QCOMPARE(quiet.state(), VoiceController::Speaking);
    quiet.stop();
}

void TestVoice::proactiveAnnouncementStartsWithoutCapture()
{
    VoiceConfig cfg;
    cfg.ttsMode = QStringLiteral("http");
    cfg.ttsBaseUrl = QStringLiteral("http://127.0.0.1:1"); // request is cancelled before it can complete
    cfg.ttsFallbackMode = QStringLiteral("none");
    cfg.autoListen = true;
    cfg.bargeIn = true;
    VoiceController voice;
    voice.setConfig(cfg, QString(), QString());

    QVERIFY(!voice.announceProactively(QStringLiteral("   ")));
    QVERIFY(voice.announceProactively(QStringLiteral("Tu resumen diario está listo.")));
    QCOMPARE(voice.state(), VoiceController::Speaking);
    QVERIFY(!voice.userIsSpeaking());
    QVERIFY(!voice.monitorOnlyForTest());
    voice.stop();
    QCOMPARE(voice.state(), VoiceController::Idle);
}

void TestVoice::ttsSentenceSplit()
{
    // Texto corto (< minLen): un solo chunk.
    QCOMPARE(VoiceController::splitSentences("Hola.", 40),
             QStringList{QStringLiteral("Hola.")});

    // Varias oraciones largas: se separan por cierre (.!?) superando minLen.
    const QString t = QStringLiteral(
        "Voy a abrir el navegador ahora mismo para vos. "
        "Después busco la página que pediste. ¿Te parece bien así?");
    const QStringList parts = VoiceController::splitSentences(t, 20);
    QCOMPARE(parts.size(), 3);
    QVERIFY(parts.first().startsWith("Voy a abrir"));
    QVERIFY(parts.last().endsWith("?"));

    // Fragmentos cortos se acumulan hasta superar minLen (no spawnea por "Sí.").
    // Ningún cierre intermedio alcanza minLen → todo queda en un solo chunk.
    const QStringList merged = VoiceController::splitSentences(
        QStringLiteral("Sí. No. Tal vez. Lo voy a pensar con calma un rato."), 30);
    QCOMPARE(merged.size(), 1);

    // Solo espacios → sin chunks. Texto sin puntuación final → un chunk.
    QVERIFY(VoiceController::splitSentences("   ", 40).isEmpty());
    QCOMPARE(VoiceController::splitSentences("texto sin puntuacion final largo", 40).size(), 1);
}

void TestVoice::ttsStreamingSentences()
{
    // Solo emite oraciones YA cerradas; el fragmento incompleto queda sin consumir.
    int consumed = -1;
    QStringList s = VoiceController::splitCompleteSentences(
        QStringLiteral("Voy a abrir el navegador ahora. Después busc"), 20, &consumed);
    QCOMPARE(s, QStringList{QStringLiteral("Voy a abrir el navegador ahora.")});
    // consumed apunta justo después de la oración cerrada; el resto se reacumula.
    QCOMPARE(QStringLiteral("Voy a abrir el navegador ahora. Después busc").mid(consumed),
             QStringLiteral(" Después busc"));

    // Sin ningún cierre que supere minLen → nada emitido, consumed 0.
    consumed = -1;
    QVERIFY(VoiceController::splitCompleteSentences(QStringLiteral("hola"), 20, &consumed).isEmpty());
    QCOMPARE(consumed, 0);

    // Simulación de streaming incremental: alimentar prefijos crecientes y juntar
    // lo emitido debe reconstruir el texto sin duplicar ni perder oraciones.
    const QString finalText = QStringLiteral(
        "Abro el navegador para vos. Busco la página pedida. ¿Algo más?");
    const QList<int> cuts = {10, 28, 45, 55, int(finalText.size())};
    int off = 0;                      // chars ya consumidos (como m_streamConsumed)
    QStringList spoken;
    for (int cut : cuts) {
        const QString accumulated = finalText.left(cut);   // texto recibido hasta ahora
        int c = 0;
        spoken += VoiceController::splitCompleteSentences(accumulated.mid(off), 20, &c);
        off += c;
    }
    // Cola final (sin terminador "?" cerrado por minLen quizá) se encola al flush.
    const QString tail = finalText.mid(off).trimmed();
    if (!tail.isEmpty()) spoken += VoiceController::splitSentences(tail);
    // Reconstrucción: las dos primeras oraciones y la pregunta final, en orden.
    QCOMPARE(spoken.size(), 3);
    QVERIFY(spoken.at(0).startsWith("Abro el navegador"));
    QVERIFY(spoken.at(1).startsWith("Busco la página"));
    QVERIFY(spoken.last().endsWith("?"));

    // Primera oración del turno: umbral corto (12) → arranca a hablar con una
    // confirmación breve sin esperar 40 chars.
    consumed = 0;
    s = VoiceController::splitCompleteSentences(
        QStringLiteral("Ok, lo hago. Ahora abro el nav"), 12, &consumed);
    QCOMPARE(s, QStringList{QStringLiteral("Ok, lo hago.")});
}

void TestVoice::ttsSanitizeForSpeech()
{
    // Bloque <think> cerrado: se quita, queda solo la respuesta.
    QCOMPARE(VoiceController::sanitizeForSpeech(
                 QStringLiteral("<think>razono esto</think>\nHola, abro el navegador.")),
             QStringLiteral("Hola, abro el navegador."));
    // <think> abierto sin cerrar (razonamiento en vuelo): cortar desde ahí.
    QCOMPARE(VoiceController::sanitizeForSpeech(
                 QStringLiteral("Dale. <think>todavía pensando")),
             QStringLiteral("Dale."));
    // Indicador transitorio de tool ⏳: se descarta esa línea, queda el texto.
    QCOMPARE(VoiceController::sanitizeForSpeech(
                 QStringLiteral("Abro el navegador.\n⏳ preparando `open_url`… (~12 tokens generados)")),
             QStringLiteral("Abro el navegador."));
    // `</think>` huérfano (pasó con Maya tras compactar): el tag no se habla.
    QCOMPARE(VoiceController::sanitizeForSpeech(
                 QStringLiteral("Listo.</think>\n\nYa está abierto.")),
             QStringLiteral("Listo.\n\nYa está abierto."));
    QCOMPARE(VoiceController::sanitizeForSpeech(QStringLiteral("</THINK >Hola.")),
             QStringLiteral("Hola."));
    // Texto limpio pasa intacto (modo chat sin thinking).
    QCOMPARE(VoiceController::sanitizeForSpeech(QStringLiteral("Listo, ya está.")),
             QStringLiteral("Listo, ya está."));
}

// Respuestas reales del agente → lo que tiene que oír el usuario. Corpus del
// A/B Piper → Parakeet (docs/charla-tts-normalizacion-20261105.md): sin esto
// Piper decía "asterisco asterisco", "barra", deletreaba URLs y leía "$" como
// "dólar"; WER 26,8% → 7,3%.
void TestVoice::speechNormalizerAgentReplies()
{
    using SpeechTextNormalizer::normalize;
    const QList<QPair<QString, QString>> cases = {
        {QStringLiteral("Mañana en Buenos Aires: 24 °C de máxima y 60% de humedad."),
         QStringLiteral("Mañana en Buenos Aires: veinticuatro grados de máxima y sesenta por ciento de humedad.")},
        {QStringLiteral("El viento va a estar en 15 km/h."),
         QStringLiteral("El viento va a estar en quince kilómetros por hora.")},
        {QStringLiteral("Listo, el resultado es 12 × 37 = 444."),
         QStringLiteral("Listo, el resultado es doce por treinta y siete es igual a cuatrocientos cuarenta y cuatro.")},
        {QStringLiteral("Lo saqué de https://www.smn.gob.ar/pronostico."),
         QStringLiteral("Lo saqué de smn punto gob punto ar.")},
        {QStringLiteral("El dólar cerró a $1.245,50."),
         QStringLiteral("El dólar cerró a mil doscientos cuarenta y cinco coma cincuenta pesos.")},
        {QStringLiteral("Tenés 3,5 GB libres de 24 GB."),
         QStringLiteral("Tenés tres coma cinco gigas libres de veinticuatro gigas.")},
        {QStringLiteral("La reunión es a las 10:30."), QStringLiteral("La reunión es a las diez y treinta.")},
        {QStringLiteral("Abrí **la calculadora** y ya está."), QStringLiteral("Abrí la calculadora y ya está.")},
        {QStringLiteral("El archivo `config.json` tiene 2 errores."),
         QStringLiteral("El archivo config punto json tiene dos errores.")},
        {QStringLiteral("- Primero cerré el navegador."), QStringLiteral("Primero cerré el navegador.")},
        {QStringLiteral("## Resumen: todo funcionó."), QStringLiteral("Resumen: todo funcionó.")},
        {QStringLiteral("El turno es el 05/11/2026."),
         QStringLiteral("El turno es el cinco de noviembre de dos mil veintiséis.")},
        {QStringLiteral("Encontré 3 resultados → el primero es el mejor."),
         QStringLiteral("Encontré tres resultados, el primero es el mejor.")},
        {QStringLiteral("La GPU está a 71 °C y usa 18,2 GB."),
         QStringLiteral("La GPU está a setenta y un grados y usa dieciocho coma dos gigas.")},
        {QStringLiteral("Tarda unos 250 ms por respuesta."),
         QStringLiteral("Tarda unos doscientos cincuenta milisegundos por respuesta.")},
        {QStringLiteral("Busqué en [la página del SMN](https://smn.gob.ar)."),
         QStringLiteral("Busqué en la página del SMN.")},
        {QStringLiteral("Te mandé el mail a soporte@empresa.com."),
         QStringLiteral("Te mandé el mail a soporte arroba empresa punto com.")},
        {QStringLiteral("El precio es USD 1.200."), QStringLiteral("El precio es mil doscientos dólares.")},
        {QStringLiteral("Son 3 + 4 = 7 tareas."), QStringLiteral("Son tres más cuatro es igual a siete tareas.")},
        {QStringLiteral("| Ciudad | Máx |\n|---|---|\n| Rosario | 26 |"),
         QStringLiteral("Ciudad, Máx\nRosario, veintiséis")},
        {QStringLiteral("Listo ✅ ya lo abrí 🚀"), QStringLiteral("Listo ya lo abrí")},
    };
    for (const auto &c : cases)
        QCOMPARE(normalize(c.first), c.second);
    // Texto ya hablable pasa intacto.
    QCOMPARE(normalize(QStringLiteral("Dale, lo busco.")), QStringLiteral("Dale, lo busco."));
    QVERIFY(normalize(QStringLiteral("**")).isEmpty());
}

void TestVoice::speechNormalizerNumbersEs()
{
    using SpeechTextNormalizer::numberToWordsEs;
    QCOMPARE(numberToWordsEs(0), QStringLiteral("cero"));
    QCOMPARE(numberToWordsEs(21), QStringLiteral("veintiuno"));
    QCOMPARE(numberToWordsEs(21, false, true), QStringLiteral("veintiún"));
    QCOMPARE(numberToWordsEs(21, true, true), QStringLiteral("veintiuna"));
    QCOMPARE(numberToWordsEs(100), QStringLiteral("cien"));
    QCOMPARE(numberToWordsEs(101), QStringLiteral("ciento uno"));
    QCOMPARE(numberToWordsEs(500, true), QStringLiteral("quinientas"));
    QCOMPARE(numberToWordsEs(1000), QStringLiteral("mil"));
    QCOMPARE(numberToWordsEs(21000, false, true), QStringLiteral("veintiún mil"));
    QCOMPARE(numberToWordsEs(1000000), QStringLiteral("un millón"));
    QCOMPARE(numberToWordsEs(2500000), QStringLiteral("dos millones quinientos mil"));
    QCOMPARE(numberToWordsEs(3000000000LL), QStringLiteral("tres mil millones"));

    using SpeechTextNormalizer::normalize;
    // Género y apócope según el sustantivo que sigue.
    QCOMPARE(normalize(QStringLiteral("Abrí 1 ventana y 1 archivo.")),
             QStringLiteral("Abrí una ventana y un archivo."));
    QCOMPARE(normalize(QStringLiteral("Quedan 200 personas.")), QStringLiteral("Quedan doscientas personas."));
    QCOMPARE(normalize(QStringLiteral("Cuesta $1.")), QStringLiteral("Cuesta un peso."));
    // Decimales en coma o punto; "3.500" en español son miles.
    QCOMPARE(normalize(QStringLiteral("Pi es 3,14.")), QStringLiteral("Pi es tres coma catorce."));
    QCOMPARE(normalize(QStringLiteral("Pesa 3.500 kg.")), QStringLiteral("Pesa tres mil quinientos kilos."));
    QCOMPARE(normalize(QStringLiteral("Hoy es 2026-11-05.")),
             QStringLiteral("Hoy es cinco de noviembre de dos mil veintiséis."));
    QCOMPARE(normalize(QStringLiteral("Entre 10-20 minutos.")), QStringLiteral("Entre diez a veinte minutos."));
    QCOMPARE(normalize(QStringLiteral("Son las 9:00 hs.")), QStringLiteral("Son las nueve."));
    // Un número imposible de leer de corrido va dígito a dígito.
    QCOMPARE(normalize(QStringLiteral("Código 0042.")), QStringLiteral("Código cero cero cuatro dos."));
}

// Formas que se leían mal, sacadas de comparar con los casos de NeMo en español.
void TestVoice::speechNormalizerWrittenFormsEs()
{
    const QList<QPair<QString, QString>> cases{
        {QStringLiteral("$ 2,5 millones"), QStringLiteral("dos coma cinco millones de pesos")},
        {QStringLiteral("30-4-1990"), QStringLiteral("treinta de abril de mil novecientos noventa")},
        {QStringLiteral("1° de mayo"), QStringLiteral("primero de mayo")},
        {QStringLiteral("hace -3 °C"), QStringLiteral("hace menos tres grados")},
        {QStringLiteral("8-3"), QStringLiteral("ocho a tres")},
        {QStringLiteral("3/4 de taza"), QStringLiteral("tres cuartos de taza")},
        {QStringLiteral("2 1/2 horas"), QStringLiteral("dos horas y media")},
        {QStringLiteral("el 1/4"), QStringLiteral("el uno sobre cuatro")},
        {QStringLiteral("el 3er piso y la 2da puerta"), QStringLiteral("el tercer piso y la segunda puerta")},
        {QStringLiteral("1º piso"), QStringLiteral("primer piso")},
        {QStringLiteral("N° 25"), QStringLiteral("número veinticinco")},
        {QStringLiteral("a la 1:00"), QStringLiteral("a la una")},
        {QStringLiteral("a las 5:02 p.m."), QStringLiteral("a las cinco y dos de la tarde.")},
        {QStringLiteral("(011) 4567-8901"), QStringLiteral("cero uno uno, cuatro cinco seis siete, ocho nueve cero uno")},
        {QStringLiteral("2020-2024"), QStringLiteral("dos mil veinte a dos mil veinticuatro")},
        {QStringLiteral("192.168.0.1"), QStringLiteral("ciento noventa y dos punto ciento sesenta y ocho punto cero punto uno")},
        {QStringLiteral("versión 1.2.3"), QStringLiteral("versión uno punto dos punto tres")},
        {QStringLiteral("1.234.567"), QStringLiteral("un millón doscientos treinta y cuatro mil quinientos sesenta y siete")},
        {QStringLiteral("1 000 000"), QStringLiteral("un millón")},
        {QStringLiteral("en 2026 123 personas"), QStringLiteral("en dos mil veintiséis ciento veintitrés personas")},
        {QStringLiteral("siglo XIX"), QStringLiteral("siglo diecinueve")},
        {QStringLiteral("2 h 30 min"), QStringLiteral("dos horas treinta minutos")},
        {QStringLiteral("3 m de largo"), QStringLiteral("tres metros de largo")},
        {QStringLiteral("28°"), QStringLiteral("veintiocho grados")}};
    for (const auto &c : cases)
        QCOMPARE(SpeechTextNormalizer::normalize(c.first), c.second);
}

void TestVoice::speechNormalizerOtherLanguages()
{
    using SpeechTextNormalizer::normalize;
    // Inglés: sólo estructura (markdown, URLs); los números quedan para el motor.
    QCOMPARE(normalize(QStringLiteral("**Done**, see https://example.com/a for 3 items."), QStringLiteral("en")),
             QStringLiteral("Done, see example dot com for 3 items."));
    QCOMPARE(VoiceController::speechLanguage(VoiceConfig()), QStringLiteral("es"));
    VoiceConfig c;
    c.sttLanguage = QStringLiteral("auto");
    c.ttsManagedVoice = QStringLiteral("en_US-lessac-medium");
    QCOMPARE(VoiceController::speechLanguage(c), QStringLiteral("en"));
}

void TestVoice::ttsSplitKeepsUrlsAndDecimals()
{
    // El punto de una URL o de "$1.245,50" no corta la oración: antes el TTS
    // recibía "El dólar cerró a $1." y después "245,50." por separado.
    QCOMPARE(VoiceController::splitSentences(
                 QStringLiteral("El dólar cerró a $1.245,50 según smn.gob.ar hoy. Algo más?"), 10),
             (QStringList{QStringLiteral("El dólar cerró a $1.245,50 según smn.gob.ar hoy."),
                          QStringLiteral("Algo más?")}));
    // Streaming: un punto al final del texto recibido puede ser un decimal en
    // vuelo; se espera al próximo delta.
    int consumed = -1;
    QVERIFY(VoiceController::splitCompleteSentences(QStringLiteral("El dólar cerró a $1."), 12, &consumed).isEmpty());
    QCOMPARE(consumed, 0);
    const QStringList s = VoiceController::splitCompleteSentences(
        QStringLiteral("El dólar cerró a $1.245,50. Y el"), 12, &consumed);
    QCOMPARE(s, QStringList{QStringLiteral("El dólar cerró a $1.245,50.")});
    // Abreviaturas no cortan la oración (el 27B dijo "...ciudad-estado en el s."
    // como frase suelta); al final del texto sí cierran.
    QCOMPARE(VoiceController::splitSentences(
                 QStringLiteral("Roma nació en el s. VIII a.C. y creció. Después cayó."), 10),
             (QStringList{QStringLiteral("Roma nació en el s. VIII a.C. y creció."),
                          QStringLiteral("Después cayó.")}));
    QCOMPARE(VoiceController::splitSentences(
                 QStringLiteral("Lo atiende el Dr. Pérez, aprox. a las 10. Te aviso."), 10),
             (QStringList{QStringLiteral("Lo atiende el Dr. Pérez, aprox. a las 10."),
                          QStringLiteral("Te aviso.")}));
    // Palabras de una letra que sí terminan oración, y "etc." al cerrar.
    QCOMPARE(VoiceController::splitSentences(
                 QStringLiteral("Elegí entre esto o aquello y. Listo, etc. Dale."), 5),
             (QStringList{QStringLiteral("Elegí entre esto o aquello y."),
                          QStringLiteral("Listo, etc."), QStringLiteral("Dale.")}));
    QVERIFY(VoiceController::splitCompleteSentences(
                QStringLiteral("Roma empezó como una ciudad-estado en el s. VI"), 12, &consumed).isEmpty());
    // Bloques de código fuera; uno abierto corta desde el fence.
    QCOMPARE(VoiceController::sanitizeForSpeech(
                 QStringLiteral("Te dejo el comando.\n```bash\nls -la\n```\nListo.")),
             QStringLiteral("Te dejo el comando.\n\nListo."));
    QCOMPARE(VoiceController::sanitizeForSpeech(QStringLiteral("Mirá esto:\n```py\nprint(")),
             QStringLiteral("Mirá esto:"));
}

// Integración: lo que llega al endpoint TTS es el texto ya normalizado.
void TestVoice::ttsReceivesNormalizedText()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QByteArray body;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&]() {
        QTcpSocket *sock = server.nextPendingConnection();
        auto buf = std::make_shared<QByteArray>();
        QObject::connect(sock, &QTcpSocket::readyRead, sock, [sock, buf, &body]() {
            *buf += sock->readAll();
            const int hdrEnd = buf->indexOf("\r\n\r\n");
            if (hdrEnd < 0) return;
            const QRegularExpression lenRe(QStringLiteral("content-length:\\s*(\\d+)"),
                                           QRegularExpression::CaseInsensitiveOption);
            const int len = lenRe.match(QString::fromLatin1(buf->left(hdrEnd))).captured(1).toInt();
            if (buf->size() < hdrEnd + 4 + len) return;
            body = buf->mid(hdrEnd + 4, len);
            const QByteArray wav = AudioCodec::pcm16ToWav(QByteArray(320, '\0'), 16000);
            sock->write("HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nContent-Length: "
                        + QByteArray::number(wav.size()) + "\r\nConnection: close\r\n\r\n" + wav);
            sock->disconnectFromHost();
        });
    });

    VoiceConfig cfg;
    cfg.ttsMode = QStringLiteral("http");
    cfg.ttsBaseUrl = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
    cfg.ttsFallbackMode = QStringLiteral("none");
    cfg.autoListen = false;
    cfg.bargeIn = false;
    VoiceController vc;
    vc.setConfig(cfg, QString(), QString());
    vc.setSyntheticInput(true);
    vc.start();
    vc.speak(QStringLiteral("Abrí **la calculadora**: 12 × 37 = 444"));
    QTRY_VERIFY_WITH_TIMEOUT(!body.isEmpty(), 5000);
    const QString input = QJsonDocument::fromJson(body).object().value(QStringLiteral("input")).toString();
    QCOMPARE(input, QStringLiteral("Abrí la calculadora: doce por treinta y siete es igual a cuatrocientos cuarenta y cuatro"));
    vc.stop();

    // Una respuesta impronunciable no deja a Charla colgada en Speaking.
    VoiceController idle;
    idle.setConfig(cfg, QString(), QString());
    idle.setSyntheticInput(true);
    idle.start();
    idle.speak(QStringLiteral("🚀 ✅"));
    QCOMPARE(idle.state(), VoiceController::Idle);   // autoListen=false
    idle.stop();
}

void TestVoice::voiceInLaunchProfile()
{
    // La config de voz viaja dentro del LaunchProfile (round-trip JSON).
    LaunchProfile p;
    p.id = "lp1"; p.name = "1_test";
    p.voice.sttProvider = "cloud";
    p.voice.sttBaseUrl = "https://stt.example";
    p.voice.ttsVoice = "nova";
    p.voice.vadSegmentMs = 420;
    const LaunchProfile r = LaunchProfile::fromJson(p.toJson());
    QCOMPARE(r.voice.sttProvider, QString("cloud"));
    QCOMPARE(r.voice.sttBaseUrl, QString("https://stt.example"));
    QCOMPARE(r.voice.ttsVoice, QString("nova"));
    QCOMPARE(r.voice.vadSegmentMs, 420);
}

void TestVoice::sttServerCatalog()
{
    const QVariantList cat = VoiceServerManager::sttCatalog();
    QVERIFY(cat.size() >= 1);
    // El motor base existe y es whisper.cpp (endpoint /inference).
    const QVariantMap base = VoiceServerManager::sttEngine("whisper-base");
    QVERIFY(!base.isEmpty());
    QCOMPARE(VoiceServerManager::endpointPath("whisper-base"), QString("/inference"));
    QVERIFY(VoiceServerManager::modelPath("whisper-base").endsWith("ggml-base.bin"));
    QVERIFY(VoiceServerManager::sttEngine("inexistente").isEmpty());

    const QVariantMap parakeet = VoiceServerManager::sttEngine("parakeet-tdt-0.6b-v3");
    QVERIFY(!parakeet.isEmpty());
    QCOMPARE(parakeet.value("transport").toString(), QString("process_batch"));
    QVERIFY(!parakeet.value("requiresCommand").toBool());
    QVERIFY(parakeet.value("installable").toBool());
    QVERIFY(!parakeet.value("docsUrl").toString().isEmpty());
    QVERIFY(VoiceServerManager::modelPath("parakeet-tdt-0.6b-v3")
                .endsWith("ggml-parakeet-tdt-0.6b-v3-q4_0.bin"));

    // Args de whisper-server: modelo + host + port, y -l solo si lang != auto.
    QStringList a = VoiceServerManager::buildWhisperArgs("m.bin", "127.0.0.1", 8081, "auto");
    QVERIFY(a.contains("-m")); QVERIFY(a.contains("m.bin"));
    QVERIFY(a.contains("--port")); QVERIFY(a.contains("8081"));
    QVERIFY(!a.contains("-l"));
    QStringList b = VoiceServerManager::buildWhisperArgs("m.bin", "127.0.0.1", 8081, "es");
    QVERIFY(b.contains("-l")); QVERIFY(b.contains("es"));
    QVERIFY(!b.contains("-t"));   // sin hilos/ctx explícitos: defaults del motor
    QVERIFY(!b.contains("-ac"));
    // Charla los fija: más hilos y contexto de audio acotado (~3x más rápido
    // con whisper-small, medido) — y el corte de segmentos queda por debajo.
    const QStringList c = VoiceServerManager::buildWhisperArgs(
        "m.bin", "127.0.0.1", 8081, "es", VoiceServerManager::whisperThreads(16),
        VoiceServerManager::kWhisperAudioCtx);
    QCOMPARE(c.at(c.indexOf("-t") + 1), QString("8"));
    QCOMPARE(c.at(c.indexOf("-ac") + 1), QString::number(VoiceServerManager::kWhisperAudioCtx));
    QCOMPARE(VoiceServerManager::whisperThreads(4), 4);
    QCOMPARE(VoiceServerManager::whisperThreads(64), 8);
    QVERIFY(VoiceController::kSttMaxSegmentMs < VoiceServerManager::whisperAudioCtxMs());
}

// Whisper en CPU (sttDevice=cpu): -ng en los args, round-trip del config y
// "voz CPU-only" sólo cuando ni STT ni TTS pueden tocar la GPU.
void TestVoice::sttDeviceCpuFreesVoiceGpu()
{
    VoiceConfig def;
    QCOMPARE(def.sttDevice, QString("gpu"));
    QVERIFY(!def.sttOnCpu());
    // Un config viejo (sin la clave) sigue en GPU; valores raros también.
    QCOMPARE(VoiceConfig::fromJson(QJsonObject{}).sttDevice, QString("gpu"));
    QCOMPARE(VoiceConfig::fromJson(QJsonObject{{"sttDevice", "tpu"}}).sttDevice, QString("gpu"));
    QCOMPARE(VoiceConfig::fromJson(QJsonObject{{"sttDevice", " CPU "}}).sttDevice, QString("cpu"));

    VoiceConfig c;
    c.sttManagedEngine = "whisper-small";
    c.sttDevice = "cpu";
    c.ttsMode = "piper";
    const VoiceConfig back = VoiceConfig::fromJson(c.toJson());
    QCOMPARE(back.sttDevice, QString("cpu"));
    QVERIFY(back.voiceIsCpuOnly());

    // TTS que puede usar GPU → la voz no es CPU-only aunque whisper sí lo sea.
    VoiceConfig q = c; q.ttsMode = "qwen3";
    QVERIFY(!q.voiceIsCpuOnly());
    VoiceConfig autoTts = c; autoTts.ttsMode = "auto";
    QVERIFY(!autoTts.voiceIsCpuOnly());
    VoiceConfig infCuda = c; infCuda.ttsMode = "inflect"; infCuda.inflectProvider = "cuda";
    QVERIFY(!infCuda.voiceIsCpuOnly());
    VoiceConfig infCpu = c; infCpu.ttsMode = "inflect"; infCpu.inflectProvider = "cpu";
    QVERIFY(infCpu.voiceIsCpuOnly());
    VoiceConfig piperExt = c; piperExt.ttsManagedCommand = "/opt/tts-sidecar";
    QVERIFY(!piperExt.voiceIsCpuOnly());
    // sttDevice=cpu sólo vale para whisper: Parakeet y un sidecar siguen en GPU.
    VoiceConfig para = c; para.sttManagedEngine = "parakeet-tdt-0.6b-v3";
    QVERIFY(!para.voiceIsCpuOnly());
    VoiceConfig side = c; side.sttManagedCommand = "/opt/stt-sidecar";
    QVERIFY(!side.voiceIsCpuOnly());
    VoiceConfig gpu = c; gpu.sttDevice = "gpu";
    QVERIFY(!gpu.voiceIsCpuOnly());
    // STT cloud + piper tampoco usa GPU local.
    VoiceConfig cloud = gpu; cloud.sttProvider = "cloud"; cloud.sttManagedEngine.clear();
    QVERIFY(cloud.voiceIsCpuOnly());

    const QStringList onGpu = VoiceServerManager::buildWhisperArgs(
        "m.bin", "127.0.0.1", 8081, "es", 8, VoiceServerManager::kWhisperAudioCtx);
    QVERIFY(!onGpu.contains("-ng"));
    const QStringList onCpu = VoiceServerManager::buildWhisperArgs(
        "m.bin", "127.0.0.1", 8081, "es", 8, VoiceServerManager::kWhisperAudioCtx, true);
    QVERIFY(onCpu.contains("-ng"));
    QCOMPARE(onCpu.at(onCpu.indexOf("-t") + 1), QString("8"));
}

void TestVoice::voiceBinaryUrls()
{
#ifdef Q_OS_WIN
    // Respaldo fijo: releases/latest dejó de traer binarios (404). El build más
    // nuevo se resuelve por API (whisperReleaseAssetPicking).
    const QString whisperUrl = VoiceServerManager::defaultBinaryUrl("whisper-server");
    QVERIFY(whisperUrl.startsWith("https://github.com/ggml-org/whisper.cpp/releases/download/b"));
    QVERIFY(!whisperUrl.contains("/latest/"));
    QVERIFY(whisperUrl.endsWith("/whisper-bin-x64.zip"));
    const QString piperUrl = VoiceServerManager::defaultBinaryUrl("piper");
    QVERIFY(piperUrl.startsWith("https://github.com/rhasspy/piper/releases/download/"));
    QVERIFY(piperUrl.endsWith("/piper_windows_amd64.zip"));
#endif
}

// whisper.cpp publica los binarios en releases por build (bNNNN) y deja los
// vX.Y.Z sin assets: hay que saltar releases vacíos y drafts, y respetar el
// orden de preferencia de nombres.
void TestVoice::whisperReleaseAssetPicking()
{
    auto asset = [](const char *name) {
        return QJsonObject{{"name", QString::fromUtf8(name)},
                           {"browser_download_url", QStringLiteral("https://dl/") + QString::fromUtf8(name)}};
    };
    const QJsonArray releases{
        QJsonObject{{"tag_name", "v9.9.9"}, {"assets", QJsonArray{}}},
        QJsonObject{{"tag_name", "b9999"}, {"draft", true},
                    {"assets", QJsonArray{asset("whisper-bin-x64.zip")}}},
        QJsonObject{{"tag_name", "b9998"},
                    {"assets", QJsonArray{asset("whisper-bin-Win32.zip"), asset("whisper-blas-bin-x64.zip")}}},
        QJsonObject{{"tag_name", "b9997"},
                    {"assets", QJsonArray{asset("whisper-bin-x64.zip")}}},
    };
    QCOMPARE(VoiceServerManager::pickReleaseAssetUrl(releases, {"whisper-bin-x64.zip"}),
             QStringLiteral("https://dl/whisper-bin-x64.zip"));
    QCOMPARE(VoiceServerManager::pickReleaseAssetUrl(
                 releases, {"whisper-blas-bin-x64.zip", "whisper-bin-x64.zip"}),
             QStringLiteral("https://dl/whisper-blas-bin-x64.zip"));
    QVERIFY(VoiceServerManager::pickReleaseAssetUrl(releases, {"nope.zip"}).isEmpty());
    QVERIFY(!VoiceServerManager::whisperServerAssetNames().isEmpty()
            || !(QSysInfo::productType() == QLatin1String("windows")));
}

// El benchmark sintético de Charla alimenta al STT con WAVs de piper (22050 Hz)
// u otras fuentes: hay que bajar a mono y remuestrear a 16 kHz sin romper la
// duración ni la amplitud.
void TestVoice::resampleToMono16k()
{
    // 1 s estéreo a 22050 Hz: L = 1000, R = 3000 → mono 2000.
    QByteArray stereo;
    for (int i = 0; i < 22050; ++i) {
        const int16_t lr[2] = {1000, 3000};
        stereo.append(reinterpret_cast<const char *>(lr), 4);
    }
    const QByteArray mono = AudioCodec::toMonoResampled(stereo, 22050, 2, 16000);
    QCOMPARE(mono.size(), 16000 * 2);
    const int16_t *m = reinterpret_cast<const int16_t *>(mono.constData());
    QCOMPARE(int(m[0]), 2000);
    QCOMPARE(int(m[8000]), 2000);

    // Misma tasa y mono: passthrough exacto.
    QByteArray same(320, '\x01');
    QCOMPARE(AudioCodec::toMonoResampled(same, 16000, 1, 16000), same);
    // Entradas inválidas.
    QVERIFY(AudioCodec::toMonoResampled(QByteArray(), 16000, 1, 16000).isEmpty());
    QVERIFY(AudioCodec::toMonoResampled(same, 0, 1, 16000).isEmpty());
}

// Con entrada sintética la captura no abre el micrófono (en CI no hay) y el
// audio encolado recorre el mismo camino que el del mic: llega al medidor.
void TestVoice::syntheticInputFeedsCaptureWithoutMic()
{
    VoiceController vc;
    vc.setConfig(VoiceConfig(), QString(), QString());
    vc.setSyntheticInput(true);
    vc.start();
    QCOMPARE(vc.state(), VoiceController::Listening);
    QVERIFY(vc.lastError().isEmpty());

    QByteArray tone;
    for (int i = 0; i < 16000 / 2; ++i) {           // 500 ms de onda cuadrada fuerte
        const int16_t v = (i / 20) % 2 ? 12000 : -12000;
        tone.append(reinterpret_cast<const char *>(&v), 2);
    }
    vc.queueSyntheticAudio(tone);
    QCOMPARE(vc.syntheticQueuedMs(), 500);
    QTRY_VERIFY_WITH_TIMEOUT(vc.level() > 0.2, 2000);
    QTRY_VERIFY_WITH_TIMEOUT(vc.syntheticQueuedMs() == 0, 3000);
    vc.stop();
    QCOMPARE(vc.state(), VoiceController::Idle);
}

// whisper usa 8081 por default, el mismo puerto que levantan varios perfiles de
// LLM: el STT no puede quedar apuntando al server del modelo.
void TestVoice::managedPortAvoidsLlmAndBusyPorts()
{
    auto allFree = [](int) { return true; };
    QCOMPARE(VoiceServerManager::pickManagedPort(8081, {}, allFree), 8081);
    QCOMPARE(VoiceServerManager::pickManagedPort(8081, {8081}, allFree), 8082);
    auto busy = [](int p) { return p != 8082 && p != 8083; };
    QCOMPARE(VoiceServerManager::pickManagedPort(8081, {8081}, busy), 8084);
    QCOMPARE(VoiceServerManager::pickManagedPort(8081, {}, [](int) { return false; }, 4), -1);
    QCOMPARE(VoiceServerManager::pickManagedPort(0, {}, allFree), -1);
}

// Un `piper` sin --json-input (el de pip) moría al instante en modo residente y
// se volvía a lanzar en CADA oración (+1,7 s c/u). Tras la primera muerte sin
// haber servido nada, ese ejecutable queda marcado y se usa per-call directo.
// "Piper falso": este mismo ejecutable de tests, que rechaza los argumentos.
void TestVoice::piperWithoutResidentModeIsNotRetried()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString model = dir.filePath(QStringLiteral("voz.onnx"));
    { QFile f(model); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }
    const QString fakePiper = QCoreApplication::applicationFilePath();

    VoiceConfig cfg;
    cfg.ttsMode = QStringLiteral("piper");
    cfg.ttsFallbackMode = QStringLiteral("none");
    TtsEngine tts;
    tts.setConfig(cfg, QString());
    tts.setPiper(fakePiper, model);
    QSignalSpy failed(&tts, &TtsEngine::failed);
    tts.synthesize(QStringLiteral("hola"));
    QVERIFY(failed.wait(20000));
    QCOMPARE(tts.piperResidentBrokenProg(), fakePiper);
}

// Regresión: finalizePiperTurn recibía m_piperPendingOut por referencia y lo
// limpiaba antes de abrir el archivo → "piper no generó audio" en CADA oración
// y caída silenciosa al modo per-call (~3,5 s por oración).
void TestVoice::piperResidentTurnDeliversAudio()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString wavPath = dir.filePath(QStringLiteral("out.wav"));
    const QByteArray wav = AudioCodec::pcm16ToWav(QByteArray(3200, '\x10'), 16000);
    { QFile f(wavPath); QVERIFY(f.open(QIODevice::WriteOnly)); f.write(wav); }

    TtsEngine tts;
    QSignalSpy ready(&tts, &TtsEngine::audioReady);
    QSignalSpy failed(&tts, &TtsEngine::failed);
    tts.piperResidentLineForTest(wavPath);
    QCOMPARE(failed.count(), 0);
    QCOMPARE(ready.count(), 1);
    QCOMPARE(ready.first().at(0).toByteArray(), wav);
    QVERIFY(!QFile::exists(wavPath));     // el temporal se borra tras leerlo
    QVERIFY(!tts.busy());
}

// Lo que va a Whisper: 300 ms de pre-roll antes de la voz y 250 ms de cola.
void TestVoice::sttTrimsLeadingAndTrailingSilence()
{
    const int rate = 16000;
    const QByteArray twoSec(rate * 2 * 2, '\0');
    QCOMPARE(VoiceController::trimLeadingForStt(twoSec, rate, 300).size(), rate * 2 * 300 / 1000);
    const QByteArray shortPcm(rate * 2 / 10, '\0');                 // 100 ms < pre-roll
    QCOMPARE(VoiceController::trimLeadingForStt(shortPcm, rate, 300), shortPcm);

    // 2 s con 900 ms de silencio de cola → quedan 2000 - (900 - 250) = 1350 ms.
    QCOMPARE(VoiceController::trimTrailingSilence(twoSec, rate, 900, 250).size(),
             rate * 2 * 1350 / 1000);
    QCOMPARE(VoiceController::trimTrailingSilence(twoSec, rate, 200, 250), twoSec);
    QCOMPARE(VoiceController::trimTrailingSilence(shortPcm, rate, 5000, 250), shortPcm);
}

void TestVoice::firstClauseCutStartsSpeechEarly()
{
    const QString t = QStringLiteral("Un agujero negro es una región del espacio, donde la gravedad es tan fuerte");
    const int cut = VoiceController::firstClauseCut(t);
    QVERIFY(cut > 40);
    QCOMPARE(t.left(cut), QStringLiteral("Un agujero negro es una región del espacio,"));
    // Coma antes de minLen: no corta.
    QCOMPARE(VoiceController::firstClauseCut(QStringLiteral("Sí, claro que puedo ayudarte con eso"), 40), -1);
    // Sin espacio después (aún llegando) o resto vacío: no corta.
    QCOMPARE(VoiceController::firstClauseCut(QStringLiteral("Una frase que todavía no tiene la pausa,"), 10), -1);
    // Números con coma decimal/listas: no corta ahí.
    QCOMPARE(VoiceController::firstClauseCut(QStringLiteral("La temperatura promedio fue de 23, 5 grados hoy"), 10), -1);
}

void TestVoice::managedBinaryLookup()
{
    const QString path = VoiceServerManager::installedBinaryPath("unknown-kind");
    QVERIFY(path.isEmpty());
}

void TestVoice::ttsVoiceCatalog()
{
    const QVariantList cat = VoiceServerManager::ttsCatalog();
    QVERIFY(cat.size() >= 1);
    const QVariantMap v = VoiceServerManager::ttsVoice("es_ES-davefx-medium");
    QVERIFY(!v.isEmpty());
    QCOMPARE(v.value("lang").toString(), QString("es"));
    QVERIFY(VoiceServerManager::ttsModelPath("es_ES-davefx-medium").endsWith(".onnx"));
    QVERIFY(VoiceServerManager::ttsVoice("nope").isEmpty());

    // piper args: -m model -f out.
    const QStringList a = VoiceServerManager::buildPiperArgs("v.onnx", "out.wav");
    QVERIFY(a.contains("-m")); QVERIFY(a.contains("v.onnx"));
    QVERIFY(a.contains("-f")); QVERIFY(a.contains("out.wav"));
}

void TestVoice::ttsVoiceForLang()
{
    // Voz piper por idioma de la app: es→española, en→inglesa, idioma sin voz o
    // vacío → cae a la española base.
    QCOMPARE(VoiceServerManager::defaultTtsVoiceForLang("es"), QString("es_ES-davefx-medium"));
    QCOMPARE(VoiceServerManager::defaultTtsVoiceForLang("en"), QString("en_US-amy-medium"));
    QCOMPARE(VoiceServerManager::defaultTtsVoiceForLang("zh"), QString("es_ES-davefx-medium"));
    QCOMPARE(VoiceServerManager::defaultTtsVoiceForLang(QString()), QString("es_ES-davefx-medium"));
}

// Bug que hacía que el agente "no contestara": decía "Dale, lo busco.", se
// vaciaba la cola de TTS y la voz abría el micrófono con el agente todavía
// usando tools; la respuesta final llegaba en Listening y speakStreaming la
// descartaba. Con el turno abierto, drenar el audio vuelve a Thinking.
void TestVoice::drainMidTurnKeepsThinking()
{
    VoiceController vc;
    VoiceConfig cfg;
    cfg.autoListen = false;              // sin micrófono real en el test
    cfg.bargeIn = false;                 // ni monitor de barge-in (abriría el mic)
    vc.setConfig(cfg, QString(), QString());
    vc.setStateForTest(VoiceController::Ready);
    vc.notifyThinking();
    QVERIFY(vc.turnOpen());
    QCOMPARE(vc.state(), VoiceController::Thinking);

    vc.setStateForTest(VoiceController::Speaking);   // sonó el aviso
    vc.playbackDrainedForTest();
    QCOMPARE(vc.state(), VoiceController::Thinking); // NO Listening/Idle
    QVERIFY(vc.turnOpen());

    // speakFlush cierra el turno: ahora sí, drenar termina la conversación.
    vc.setStateForTest(VoiceController::Speaking);
    vc.speakFlush(-1, QString());
    QVERIFY(!vc.turnOpen());
    vc.setStateForTest(VoiceController::Speaking);
    vc.playbackDrainedForTest();
    QCOMPARE(vc.state(), VoiceController::Idle);

    // Un aviso fuera de charla (Idle) no hace nada; en un turno, no lo cierra.
    vc.speakCue(QStringLiteral("Lo busco."));
    QCOMPARE(vc.state(), VoiceController::Idle);
    vc.setStateForTest(VoiceController::Ready);
    vc.notifyThinking();
    vc.speakCue(QStringLiteral("Lo busco."));
    QCOMPARE(vc.state(), VoiceController::Speaking);
    QVERIFY(vc.turnOpen());
    // Una pregunta (aprobación) sí cierra el turno: después hay que escuchar.
    vc.ask(QStringLiteral("¿Lo hago?"));
    QVERIFY(!vc.turnOpen());
    vc.stop();
}

void TestVoice::assistantConfirmationParse()
{
    using VoiceAssistant::Confirmation;
    using VoiceAssistant::parseConfirmation;
    for (const char *yes : {"sí", "Si.", "dale", "Dale, hacelo", "ok", "hazlo por favor",
                            "adelante", "sí, no hay problema", "yes", "go ahead", "De una."})
        QVERIFY2(parseConfirmation(QString::fromUtf8(yes)) == Confirmation::Yes, yes);
    for (const char *no : {"no", "No.", "nop", "cancelá", "mejor no", "ni loco",
                           "sí, pero no lo borres", "stop", "don't", "frená"})
        QVERIFY2(parseConfirmation(QString::fromUtf8(no)) == Confirmation::No, no);
    // Duda o una orden nueva: ni ejecutar ni descartar, volver a preguntar.
    for (const char *unk : {"", "no sé", "no estoy seguro", "eh",
                            "abrí el navegador y buscá el clima de mañana en Buenos Aires por favor dale"})
        QVERIFY2(parseConfirmation(QString::fromUtf8(unk)) == Confirmation::Unknown, unk);
    // "para" es preposición: no debe leerse como "pará".
    QVERIFY(parseConfirmation(QStringLiteral("dale, hacelo para mañana")) == Confirmation::Yes);
}

void TestVoice::assistantStopCommand()
{
    using VoiceAssistant::isStopCommand;
    for (const char *stop : {"pará", "Pará.", "pará ya", "basta", "cancelá", "frená ya", "olvidalo",
                             "stop", "never mind", "dejalo así"})
        QVERIFY2(isStopCommand(QString::fromUtf8(stop)), stop);
    for (const char *req : {"", "y también buscá hoteles", "para mañana",
                            "pará de buscar vuelos y buscá hoteles", "abrí el navegador"})
        QVERIFY2(!isStopCommand(QString::fromUtf8(req)), req);
}

// Con el agente trabajando el micrófono queda en monitor: un ruido corto no
// corta nada; voz sostenida toma el turno SIN perder el puntero del streaming
// (al retomar no se repite lo que ya se habló).
void TestVoice::workBargeInNeedsSustainedVoice()
{
    VoiceController vc;
    VoiceConfig cfg;
    cfg.autoListen = false;
    cfg.bargeIn = false;                 // el monitor real abriría el mic; se simula
    vc.setConfig(cfg, QString(), QString());
    vc.setStateForTest(VoiceController::Ready);
    vc.notifyThinking();
    // Ya se habló "Dale, lo busco." de la burbuja 7 (sin TTS real en el test).
    vc.setStreamForTest(7, 15);
    const int consumed = vc.streamConsumedForTest();
    vc.setStateForTest(VoiceController::Speaking);
    vc.playbackDrainedForTest();
    QCOMPARE(vc.state(), VoiceController::Thinking);

    // Eco del propio aviso (sin cancelación de eco): mientras suena audio no
    // cuenta como voz del usuario, por más largo que sea.
    vc.setPlayingForTest(true);
    QCOMPARE(vc.feedMonitorForTest(true, 1500), VoiceController::Thinking);
    vc.setPlayingForTest(false);

    // Tos / golpe: picos cortos separados por silencio no alcanzan.
    QCOMPARE(vc.feedMonitorForTest(true, 200), VoiceController::Thinking);
    QCOMPARE(vc.feedMonitorForTest(false, 300), VoiceController::Thinking);
    QCOMPARE(vc.feedMonitorForTest(true, 300), VoiceController::Thinking);
    QCOMPARE(vc.feedMonitorForTest(false, 600), VoiceController::Thinking);
    // Voz sostenida: escucha, turno cerrado, streaming intacto.
    vc.feedMonitorForTest(true, 250);
    QCOMPARE(vc.feedMonitorForTest(true, 200), VoiceController::Listening);
    QVERIFY(!vc.turnOpen());
    QCOMPARE(vc.streamConsumedForTest(), consumed);

    // notifyThinking mientras suena algo no corta el audio.
    vc.setStateForTest(VoiceController::Speaking);
    vc.notifyThinking();
    QCOMPARE(vc.state(), VoiceController::Speaking);
    QVERIFY(vc.turnOpen());
    // ask() tampoco pierde el puntero.
    vc.ask(QStringLiteral("¿Lo hago?"));
    QCOMPARE(vc.streamConsumedForTest(), consumed);
    vc.stop();
}

void TestVoice::assistantToolCues()
{
    using VoiceAssistant::toolCue;
    QCOMPARE(toolCue(QStringLiteral("web_search"), QStringLiteral("es")), QStringLiteral("Lo busco."));
    QCOMPARE(toolCue(QStringLiteral("web_search"), QStringLiteral("en")), QStringLiteral("Searching."));
    QCOMPARE(toolCue(QStringLiteral("google_daily_digest"), QStringLiteral("es")),
             QStringLiteral("Reviso tu día."));
    QVERIFY(!toolCue(QStringLiteral("desktop_click"), QStringLiteral("es")).isEmpty());
    QVERIFY(!toolCue(QStringLiteral("browser_skill_replay"), QStringLiteral("es")).isEmpty());
    QVERIFY(!toolCue(QStringLiteral("mcp__github__search"), QStringLiteral("es")).isEmpty());
    // Tools de milisegundos: un aviso hablado agregaría latencia en vez de tapar silencio.
    for (const char *fast : {"read_file", "grep", "memory", "list_dir", "edit_file"})
        QVERIFY2(toolCue(QString::fromLatin1(fast), QStringLiteral("es")).isEmpty(), fast);
}

void TestVoice::assistantApprovalQuestion()
{
    using VoiceAssistant::approvalQuestion;
    const QString q = approvalQuestion(
        {{QStringLiteral("tool"), QStringLiteral("run_shell")},
         {QStringLiteral("detail"), QStringLiteral("rm -rf build")},
         {QStringLiteral("reason"), QStringLiteral("destructive")}},
        QStringLiteral("es"));
    QVERIFY(q.contains(QStringLiteral("rm -rf build")));
    QVERIFY(q.contains(QStringLiteral("No se puede deshacer")));
    QVERIFY(q.endsWith(QStringLiteral("¿Lo hago?")));
    // El detalle se habla: uno larguísimo se recorta.
    const QString longQ = approvalQuestion(
        {{QStringLiteral("tool"), QStringLiteral("run_shell")},
         {QStringLiteral("detail"), QString(400, QLatin1Char('x'))}},
        QStringLiteral("es"));
    QVERIFY(longQ.size() < 200);
    const QString rule = approvalQuestion(
        {{QStringLiteral("tool"), QStringLiteral("write_file")},
         {QStringLiteral("detail"), QStringLiteral("No pediste cambiarlo.\n/tmp/p/AGENTS.md")},
         {QStringLiteral("reason"), QStringLiteral("standing_rule")}},
        QStringLiteral("es"));
    QVERIFY(rule.contains(QStringLiteral("modificar el archivo AGENTS.md.")));
    QVERIFY(rule.contains(QStringLiteral("próximas sesiones")));
    const QString en = approvalQuestion(
        {{QStringLiteral("tool"), QStringLiteral("email_send")},
         {QStringLiteral("reason"), QStringLiteral("email")}},
        QStringLiteral("en"));
    QVERIFY(en.contains(QStringLiteral("send an email")));
    QVERIFY(en.endsWith(QStringLiteral("Should I do it?")));
    const QString taskQuestion = approvalQuestion(
        {{QStringLiteral("tool"), QStringLiteral("google_tasks_create")},
         {QStringLiteral("reason"), QStringLiteral("external_write")}},
        QStringLiteral("es"));
    QVERIFY(taskQuestion.contains(QStringLiteral("crear una tarea en Google Tasks")));
    QVERIFY(taskQuestion.contains(QStringLiteral("Sale de esta PC")));
    const QString updateQuestion = approvalQuestion(
        {{QStringLiteral("tool"), QStringLiteral("google_tasks_update")}},
        QStringLiteral("es"));
    QVERIFY(updateQuestion.contains(QStringLiteral("actualizar una tarea en Google Tasks")));
    const QString completeQuestion = approvalQuestion(
        {{QStringLiteral("tool"), QStringLiteral("google_tasks_complete")}},
        QStringLiteral("es"));
    QVERIFY(completeQuestion.contains(QStringLiteral("marcar una tarea de Google Tasks como completada")));
    const QString reopenQuestion = approvalQuestion(
        {{QStringLiteral("tool"), QStringLiteral("google_tasks_reopen")}},
        QStringLiteral("es"));
    QVERIFY(reopenQuestion.contains(QStringLiteral("reabrir una tarea completada de Google Tasks")));
    const QString eventQuestion = approvalQuestion(
        {{QStringLiteral("tool"), QStringLiteral("google_calendar_create_event")}},
        QStringLiteral("es"));
    QVERIFY(eventQuestion.contains(QStringLiteral("crear un evento de Calendar sin invitados")));
    const QString reminderQuestion = approvalQuestion(
        {{QStringLiteral("tool"), QStringLiteral("local_reminder_create")}},
        QStringLiteral("es"));
    QVERIFY(reminderQuestion.contains(QStringLiteral("crear un recordatorio local")));
}

QTEST_MAIN(TestVoice)
#include "test_voice.moc"
