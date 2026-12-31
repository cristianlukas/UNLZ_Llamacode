#include "VoiceController.h"
#include <QSet>
#include "AudioCodec.h"
#include "SpeechTextNormalizer.h"
#include <QRegularExpression>
#include <QDebug>
#include <algorithm>

#include <QAudioSource>
#include <QAudioFormat>
#include <QMediaDevices>
#include <QAudioDevice>
#include <QIODevice>
#include <QMediaPlayer>
#include <QAudioOutput>
#include <QAudioSink>
#include <QBuffer>
#include <QUrl>
#include <QTimer>

VoiceController::VoiceController(QObject *parent) : QObject(parent)
{
    connect(&m_stt, &SttEngine::transcribed, this, &VoiceController::onSttDone);
    connect(&m_stt, &SttEngine::failed,      this, &VoiceController::onSttFailed);
    connect(&m_stt, &SttEngine::partialTranscribed, this, &VoiceController::onSttPartial);
    connect(&m_stt, &SttEngine::streamingFinished, this, &VoiceController::onSttStreamFinished);
    connect(&m_tts, &TtsEngine::audioReady,  this, &VoiceController::onTtsAudio);
    connect(&m_tts, &TtsEngine::audioChunk, this, &VoiceController::onTtsAudioChunk);
    connect(&m_tts, &TtsEngine::audioStreamFinished, this, &VoiceController::onTtsStreamFinished);
    connect(&m_tts, &TtsEngine::failed,       this, &VoiceController::onTtsFailed);
}

VoiceController::~VoiceController()
{
    endCapture();
    teardownPlayback();
}

void VoiceController::setConfig(const VoiceConfig &cfg, const QString &sttKey, const QString &ttsKey)
{
    m_cfg = cfg;
    m_stt.setConfig(cfg, sttKey);
    m_tts.setConfig(cfg, ttsKey);
}

void VoiceController::setTtsPiper(const QString &binPath, const QString &modelPath)
{
    m_tts.setPiper(binPath, modelPath);
}

void VoiceController::setTtsGpuDeviceMask(const QString &mask)
{
    m_tts.setGpuDeviceMask(mask);
}

void VoiceController::setStreamingSttProcess(QProcess *process)
{
    m_stt.attachStreamingProcess(process);
}

void VoiceController::setNativeStt(const QString &program, const QString &modelPath)
{
    m_stt.setNativeStt(program, modelPath);
}

void VoiceController::setInputDevice(const QString &id)
{
    m_deviceId = id;
}

QVariantList VoiceController::inputDevices()
{
    QVariantList out;
    const QAudioDevice def = QMediaDevices::defaultAudioInput();
    const auto devs = QMediaDevices::audioInputs();
    for (const QAudioDevice &d : devs) {
        QVariantMap m;
        m["id"]   = QString::fromUtf8(d.id());
        m["name"] = d.description();
        m["isDefault"] = (d.id() == def.id());
        out.append(m);
    }
    return out;
}

QString VoiceController::stateName(State s)
{
    switch (s) {
    case Idle:         return QStringLiteral("idle");
    case Ready:        return QStringLiteral("ready");
    case Listening:    return QStringLiteral("listening");
    case Transcribing: return QStringLiteral("transcribing");
    case Thinking:     return QStringLiteral("thinking");
    case Speaking:     return QStringLiteral("speaking");
    case Error:        return QStringLiteral("error");
    }
    return QStringLiteral("idle");
}

QString VoiceController::stateStr() const
{
    return stateName(m_state);
}

void VoiceController::setState(State s)
{
    if (m_state == s) return;
    // Timeline del pipeline en el log central: cada transición con el tiempo que
    // duró el estado anterior (diagnóstico de dónde se va la latencia).
    qInfo().noquote() << QStringLiteral("[charla] estado %1 → %2 (%3 ms en %1)")
                             .arg(stateName(m_state), stateName(s),
                                  QString::number(m_tState.isValid() ? m_tState.elapsed() : 0));
    m_tState.restart();
    m_state = s;
    emit stateChanged();
}

void VoiceController::fail(const QString &err)
{
    qWarning().noquote() << QStringLiteral("[charla] FALLO: %1 (estado=%2)").arg(err, stateStr());
    m_lastError = err;
    emit errorChanged();
    endCapture();
    teardownPlayback();
    if (m_proactiveAnnouncement) {
        m_cfg.bargeIn = m_proactiveOriginalBargeIn;
        m_proactiveAnnouncement = false;
    }
    setState(Error);
}

bool VoiceController::turnEnded(double peakLevel, double activationLevel,
                                int silenceAccumMs, int silenceMs)
{
    return peakLevel >= activationLevel && silenceAccumMs >= silenceMs;
}

VadTuning VoiceController::vadTuningFor(const VoiceConfig &cfg)
{
    VadTuning t;
    // El viejo vadThreshold pasa a piso absoluto: en un cuarto muy silencioso el
    // piso medido tiende a 0 y el umbral relativo dejaría pasar cualquier cosa.
    if (cfg.vadThreshold > 0.0) t.absFloor = cfg.vadThreshold * 0.5;
    // El hangover no puede tragarse el corte de segmento (transcripción en vivo).
    if (cfg.vadSegmentMs > 0) t.hangoverMs = std::min(t.hangoverMs, cfg.vadSegmentMs / 2);
    return t;
}

// ── Ciclo de vida ──────────────────────────────────────────────────────────

void VoiceController::start()
{
    m_lastError.clear();
    m_pttHeld = false;
    m_tts.prewarm();     // la voz carga su modelo mientras el usuario habla
    startListening();
}

void VoiceController::startDictation()
{
    // El dictado conserva su contrato histórico de "hablá y volvé a pulsar para
    // terminar". No debe heredar el micrófono cerrado del modo PTT de Charla.
    m_forceVad = true;
    start();
}

void VoiceController::finishTurn()
{
    if (m_state != Listening || m_testMode || m_monitorOnly) return;
    m_endpointReason = QStringLiteral("manual");
    if (m_streamingTurn) finishStreamingTurn();
    else flushSegment(true);
}

void VoiceController::stop()
{
    endCapture();
    teardownPlayback();
    m_ttsQueue.clear();
    m_audioQueue.clear();
    m_playing = false;
    m_streamBubble = -1;
    m_streamConsumed = 0;
    m_stt.cancel();
    m_tts.cancel();
    m_testMode = false;
    m_pttHeld = false;
    m_forceVad = false;
    m_streamingTurn = false;
    m_turnOpen = false;
    if (m_proactiveAnnouncement)
        m_cfg.bargeIn = m_proactiveOriginalBargeIn;
    m_proactiveAnnouncement = false;
    setState(Idle);
}

void VoiceController::startListening()
{
    // PTT queda armado sin abrir el micrófono. La captura sólo comienza cuando
    // pushToTalkStart() marca el botón como presionado; así una sesión en espera
    // no escucha conversaciones ajenas ni depende de que el VAD adivine la
    // intención del usuario.
    m_turnOpen = false;            // escuchar = el turno anterior terminó (o se cortó)
    if (pushToTalkMode() && !m_pttHeld) {
        endCapture();
        teardownPlayback();
        m_ttsQueue.clear();
        m_audioQueue.clear();
        m_playing = false;
        m_streamBubble = -1;
        m_streamConsumed = 0;
        m_tts.cancel();
        if (m_state != Error) setState(Ready);
        return;
    }
    teardownPlayback();            // barge-in: cortar cualquier TTS sonando
    m_ttsQueue.clear();            // descartar oraciones/clips pendientes del turno
    m_audioQueue.clear();
    m_playing = false;
    m_streamBubble = -1;           // resetear streaming incremental del turno previo
    m_streamConsumed = 0;
    m_tts.cancel();
    m_testMode = false;
    beginCapture();
    if (m_state != Error) setState(Listening);
}

void VoiceController::pushToTalkStart()
{
    if (!pushToTalkMode()) {
        startListening();
        return;
    }
    if (m_pttHeld || m_state == Idle || m_state == Error || m_testMode) return;
    // Un PTT nuevo puede interrumpir una respuesta hablada. Mientras el modelo
    // todavía transcribe o piensa, esperamos a que el turno actual termine para
    // no mezclar dos capturas ni dejar un request STT en un estado ambiguo.
    // Con el agente trabajando (turno abierto) el botón toma el turno sin
    // cancelar el trabajo; AppController decide si es "pará" o un pedido más.
    if (m_turnOpen && (m_state == Thinking || m_state == Speaking)) {
        m_pttHeld = true;
        startListeningKeepStream();
        return;
    }
    if (m_state != Ready && m_state != Speaking) return;
    const State previous = m_state;
    if (previous == Speaking && !m_cfg.bargeIn) return;
    m_pttHeld = true;
    startListening();
    if (previous == Speaking && m_state == Listening)
        emit interruptRequested();
}

void VoiceController::pushToTalkStop()
{
    if (!pushToTalkMode()) {
        finishTurn();
        return;
    }
    if (!m_pttHeld) return;
    m_pttHeld = false;
    if (m_state == Listening) finishTurn();
}

void VoiceController::micTest()
{
    m_lastError.clear();
    emit errorChanged();
    teardownPlayback();
    m_testMode = true;
    beginCapture();
    if (m_state != Error) setState(Listening);
}

void VoiceController::stopMicTest()
{
    if (m_testMode) stop();
}

// ── Captura de micrófono + VAD ───────────────────────────────────────────────

void VoiceController::beginCapture()
{
    endCapture();
    m_silenceMs = 0;
    m_peak = 0.0;
    m_speechAnnounced = false;
    m_monitorOnly = false;
    m_monitorSpeechMs = 0;
    m_monitorPeak = 0.0;
    m_monitorRing.clear();
    m_vad.setTuning(vadTuningFor(m_cfg));
    m_vad.reset();   // el piso de ruido se re-mide por captura (mic/entorno pueden cambiar)

    if (m_cfg.sttMode == QLatin1String("stream_process") && !m_testMode
        && !m_monitorStarting) {
        if (!m_stt.startStreaming(m_sampleRate)) {
            fail(QStringLiteral("no se pudo iniciar la sesión STT streaming: sidecar no disponible"));
            return;
        }
        m_streamingTurn = true;
    }

    QAudioFormat fmt;
    fmt.setSampleRate(m_sampleRate);
    fmt.setChannelCount(1);
    fmt.setSampleFormat(QAudioFormat::Int16);

    if (m_syntheticInput) {
        if (!m_syntheticTimer) {
            m_syntheticTimer = new QTimer(this);
            m_syntheticTimer->setTimerType(Qt::PreciseTimer);
            m_syntheticTimer->setInterval(20);
            connect(m_syntheticTimer, &QTimer::timeout, this, &VoiceController::feedSyntheticFrame);
        }
        qInfo().noquote() << QStringLiteral("[charla] captura: entrada SINTÉTICA 16kHz mono (sin micrófono)");
        m_syntheticTimer->start();
        return;
    }

    QAudioDevice dev = QMediaDevices::defaultAudioInput();
    if (!m_deviceId.isEmpty()) {
        const auto devs = QMediaDevices::audioInputs();
        for (const QAudioDevice &d : devs)
            if (QString::fromUtf8(d.id()) == m_deviceId) { dev = d; break; }
    }
    if (dev.isNull()) { fail(QStringLiteral("no hay micrófono disponible")); return; }
    qInfo().noquote() << QStringLiteral("[charla] captura: mic='%1' 16kHz mono (monitorOnly=%2)")
                             .arg(dev.description()).arg(m_monitorOnly);
    // Pedimos siempre 16k/mono/Int16 (lo que espera STT); el backend resamplea.
    m_source = new QAudioSource(dev, fmt, this);
    connect(m_source, &QAudioSource::stateChanged, this, [this](QAudio::State st) {
        if (st == QAudio::StoppedState && m_source && m_source->error() != QAudio::NoError)
            fail(QStringLiteral("micrófono: error de captura"));
    });
    m_input = m_source->start();
    if (!m_input) { fail(QStringLiteral("no se pudo abrir el micrófono")); return; }
    connect(m_input, &QIODevice::readyRead, this, &VoiceController::onAudioReady);
}

void VoiceController::stopSource()
{
    if (m_syntheticTimer) m_syntheticTimer->stop();
    if (m_input) { disconnect(m_input, nullptr, this, nullptr); m_input = nullptr; }
    if (m_source) {
        m_source->stop();
        m_source->deleteLater();
        m_source = nullptr;
    }
    m_level = 0.0;
    emit levelChanged();
}

void VoiceController::endCapture()
{
    // Si el micrófono falla o se inicia otra captura, cerrar también la sesión
    // NDJSON para no dejar al sidecar esperando un `end` imposible.
    if (m_streamingTurn) m_stt.cancel();
    stopSource();
    // Reset completo del estado de stream (descarta turno en curso).
    m_segment.clear();
    m_segPeak = 0.0;
    m_segVoice = false;
    m_segSilenceMs = 0;
    m_partial.clear();
    m_segQueue.clear();
    m_turnEnding = false;
    m_streamingTurn = false;
}

void VoiceController::onAudioReady()
{
    if (!m_input) return;
    const QByteArray chunk = m_input->readAll();
    if (chunk.isEmpty()) return;
    processCapturedChunk(chunk);
}

void VoiceController::setSyntheticInput(bool on)
{
    if (m_syntheticInput == on) return;
    m_syntheticInput = on;
    if (!on) {
        m_syntheticQueue.clear();
        if (m_syntheticTimer) m_syntheticTimer->stop();
    }
}

void VoiceController::queueSyntheticAudio(const QByteArray &pcm16kMono)
{
    m_syntheticQueue += pcm16kMono;
}

void VoiceController::feedSyntheticFrame()
{
    // 20 ms a 16 kHz mono PCM16 = 640 bytes. Ritmo real: el endpointing y el
    // STT por segmentos dependen del tiempo transcurrido, no sólo del contenido.
    const int frameBytes = m_sampleRate / 50 * 2;
    QByteArray frame;
    if (!m_syntheticQueue.isEmpty()) {
        frame = m_syntheticQueue.left(frameBytes);
        m_syntheticQueue.remove(0, frame.size());
    }
    if (frame.size() < frameBytes) frame.append(QByteArray(frameBytes - frame.size(), '\0'));
    processCapturedChunk(frame);
}

void VoiceController::processCapturedChunk(const QByteArray &chunk)
{
    const double lvl = AudioCodec::rmsBytes(chunk);
    m_level = lvl;
    emit levelChanged();

    const int chunkMs = int((chunk.size() / 2) * 1000.0 / m_sampleRate);

    // Alimentar siempre el VAD adaptativo: aun en testMode/monitorOnly el piso
    // de ruido sigue aprendiendo, así que al volver a escuchar ya está calibrado.
    const VadEngine::Frame vf = m_vad.push(lvl, chunkMs);
    if (vf.recalibrated && m_cfg.vadAdaptive) {
        // Lo que venía juntando como "voz" era ruido continuo (el piso estaba
        // por debajo del fondo real): no se transcribe ni cuenta para el turno.
        qInfo().noquote() << QStringLiteral("[charla] VAD: ruido de fondo constante; piso recalibrado a %1")
                                 .arg(m_vad.noiseFloor(), 0, 'f', 4);
        if (!m_streamingTurn)
            m_segment = trimLeadingForStt(m_segment, m_sampleRate, kSttPreRollMs);
        m_segVoice = false;
        m_segPeak = 0.0;
        m_segSilenceMs = 0;
        m_silenceMs = 0;
        if (!m_vad.sawSpeech()) m_peak = 0.0;
    }
    // El VAD adaptativo mide contra el ruido de fondo; el legacy contra umbrales
    // fijos de config. Misma decisión (¿este frame es voz?), dos formas de sacarla.
    const bool speech   = m_cfg.vadAdaptive ? vf.speech : (lvl >= m_cfg.vadThreshold);
    const bool sawVoice = m_cfg.vadAdaptive ? m_vad.sawSpeech()
                                            : (m_peak >= m_cfg.vadActivationLevel);

    // Modo prueba de micrófono: solo nivel, sin VAD ni STT.
    if (m_testMode) return;

    // Modo monitor (durante Speaking): solo detectar barge-in, no acumular.
    if (m_monitorOnly && m_turnOpen) {
        // El agente sigue trabajando (o suena un aviso): la voz del usuario no
        // cancela nada, sólo toma el turno. Exigir voz sostenida evita que una
        // tos o un golpe a la mesa corten la escucha del resultado.
        m_monitorRing.append(chunk);
        const int maxRing = m_sampleRate * 2 * 3 / 2;   // 1,5 s de PCM16 mono
        if (m_monitorRing.size() > maxRing) m_monitorRing.remove(0, m_monitorRing.size() - maxRing);
        // Mientras suena un aviso propio, el micrófono oye el parlante: sin
        // cancelación de eco, 400 ms de TTS alcanzarían para "tomar el turno"
        // solo. Con el turno abierto el aviso es corto; se escucha al terminar.
        if (m_playing) {
            m_monitorSpeechMs = 0;
            m_monitorRing.clear();
        } else if (speech) {
            m_monitorSpeechMs += chunkMs;
            m_monitorPeak = qMax(m_monitorPeak, lvl);
        } else {
            m_monitorSpeechMs = qMax(0, m_monitorSpeechMs - chunkMs);
        }
        if (m_cfg.bargeIn && m_monitorSpeechMs >= kWorkBargeInMs) promoteMonitorToListening();
        return;
    }
    if (m_monitorOnly) {
        const bool interrupt = m_cfg.vadAdaptive ? vf.onset
                                                 : (lvl >= m_cfg.vadActivationLevel * 1.6);
        if (m_cfg.bargeIn && interrupt) {
            qInfo().noquote() << QStringLiteral("[charla] barge-in: usuario interrumpió (nivel=%1, piso=%2)")
                                     .arg(lvl, 0, 'f', 3).arg(vf.floor, 0, 'f', 4);
            startListening();
            emit interruptRequested();
        }
        return;
    }

    if (speech && sawVoice && !m_speechAnnounced) {
        m_speechAnnounced = true;
        emit speechStarted();
    }

    if (m_streamingTurn) m_stt.pushStreamingAudio(chunk);
    else {
        m_segment += chunk;
        // Hasta que aparezca voz en este segmento, guardar sólo el pre-roll.
        if (!speech && !m_segVoice)
            m_segment = trimLeadingForStt(m_segment, m_sampleRate, kSttPreRollMs);
        // Habla de corrido sin micro-pausas: cortar antes del límite de whisper.
        else if (m_segment.size() / 2 * 1000 / m_sampleRate >= kSttMaxSegmentMs)
            flushSegment(false);
    }
    if (speech) {
        if (lvl > m_peak) m_peak = lvl;
        if (lvl > m_segPeak) m_segPeak = lvl;
        m_segVoice = true;
        m_silenceMs = 0;
        m_segSilenceMs = 0;
    } else if (sawVoice) {
        m_silenceMs += chunkMs;
        m_segSilenceMs += chunkMs;
        // Micro-pausa: cerrar segmento y transcribirlo en vivo (sin terminar turno).
        // Un sidecar streaming recibe todos los frames y no necesita requests
        // rolling de segmentos completos.
        if (!m_streamingTurn && m_segSilenceMs >= m_cfg.vadSegmentMs && segmentHadVoice())
            flushSegment(false);
    }

    // Cuánto silencio exige cerrar el turno. Con smartTurn el umbral depende de
    // cómo quedó el parcial ya transcripto (frase cerrada → cortar antes; colgada
    // en "y…"/"porque…" → darle tiempo a seguir).
    const int needSilence = m_cfg.smartTurn
        ? TurnDetector::requiredSilenceMs(m_partial, m_cfg.vadSilenceMs)
        : m_cfg.vadSilenceMs;

    // Silencio largo tras voz → fin de turno: cerrar último segmento y finalizar.
    const bool ended = m_cfg.vadAdaptive
        ? (sawVoice && m_silenceMs >= needSilence)
        : turnEnded(m_peak, m_cfg.vadActivationLevel, m_silenceMs, needSilence);
    // En PTT el silencio no tiene autoridad para cerrar el turno: el release
    // del botón es la señal de intención. El VAD sigue cortando microsegmentos
    // para mantener la transcripción parcial y el feedback en vivo.
    if (ended && !(pushToTalkMode() && m_pttHeld)) {
        m_endpointReason = m_cfg.smartTurn
            ? QStringLiteral("vad_smart") : QStringLiteral("vad_fixed");
        if (needSilence != m_cfg.vadSilenceMs)
            qInfo().noquote() << QStringLiteral("[charla] endpoint: corte a %1 ms (base %2, parcial=\"%3\")")
                                     .arg(needSilence).arg(m_cfg.vadSilenceMs).arg(m_partial.right(40));
        if (m_streamingTurn) finishStreamingTurn();
        else flushSegment(true);
    }
}

bool VoiceController::segmentHadVoice() const
{
    return m_cfg.vadAdaptive ? m_segVoice : (m_segPeak >= m_cfg.vadActivationLevel);
}

void VoiceController::flushSegment(bool finalSeg)
{
    if (finalSeg) m_latency.beginTurn(m_endpointReason);
    // El silencio de cola ya cumplió su función (decidir el corte): no se transcribe.
    m_segment = trimTrailingSilence(m_segment, m_sampleRate, m_segSilenceMs, kSttTailKeepMs);
    // Encolar el segmento solo si tuvo voz y dura algo (>200ms) — evita fragmentos.
    const int segMs = int((m_segment.size() / 2) * 1000.0 / m_sampleRate);
    if (segmentHadVoice() && segMs >= 200) {
        m_segQueue.append(m_segment);
        qInfo().noquote() << QStringLiteral("[charla] VAD: segmento %1 ms (peak=%2, final=%3, cola=%4)")
                                 .arg(segMs).arg(m_segPeak, 0, 'f', 3)
                                 .arg(finalSeg).arg(m_segQueue.size());
    } else if (finalSeg && m_segQueue.isEmpty() && m_partial.isEmpty()) {
        qInfo().noquote() << QStringLiteral("[charla] VAD: turno sin voz útil (seg=%1 ms, peak=%2 < act=%3)")
                                 .arg(segMs).arg(m_segPeak, 0, 'f', 3)
                                 .arg(m_cfg.vadActivationLevel, 0, 'f', 3);
    }
    m_segment.clear();
    m_segPeak = 0.0;
    m_segVoice = false;
    m_segSilenceMs = 0;

    if (finalSeg) {
        m_turnEnding = true;
        stopSource();                 // dejar de capturar; drenamos la cola de STT
        if (m_state != Error) setState(Transcribing);
    }
    pumpSegments();
}

QByteArray VoiceController::trimLeadingForStt(const QByteArray &pcm, int sampleRate, int keepMs)
{
    const qsizetype keepBytes = qsizetype(sampleRate) * keepMs / 1000 * 2;
    if (keepBytes <= 0 || pcm.size() <= keepBytes) return pcm;
    return pcm.right(keepBytes);
}

QByteArray VoiceController::trimTrailingSilence(const QByteArray &pcm, int sampleRate,
                                                int silenceMs, int keepMs)
{
    const int cutMs = silenceMs - keepMs;
    if (cutMs <= 0) return pcm;
    const qsizetype cutBytes = qsizetype(sampleRate) * cutMs / 1000 * 2;
    if (cutBytes <= 0 || cutBytes >= pcm.size()) return pcm;
    return pcm.left(pcm.size() - cutBytes);
}

void VoiceController::finishStreamingTurn()
{
    if (!m_streamingTurn) return;
    m_latency.beginTurn(m_endpointReason);
    m_turnEnding = true;
    stopSource();
    if (m_state != Error) setState(Transcribing);
    m_stt.finishStreaming();
}

void VoiceController::pumpSegments()
{
    if (m_stt.busy()) return;         // un request a la vez (orden + servers seriales)
    if (m_segQueue.isEmpty()) {
        if (m_turnEnding) finalizeTurn();
        return;
    }
    const QByteArray seg = m_segQueue.takeFirst();
    m_tStt.restart();
    qInfo().noquote() << QStringLiteral("[charla] STT: enviando segmento (%1 ms de audio, quedan %2)")
                             .arg(int((seg.size() / 2) * 1000.0 / m_sampleRate))
                             .arg(m_segQueue.size());
    m_stt.transcribe(seg, m_sampleRate);
}

void VoiceController::finalizeTurn()
{
    m_turnEnding = false;
    const QString full = m_partial.trimmed();
    m_partial.clear();
    if (full.isEmpty()) {             // nada inteligible → reintentar escucha
        if (m_cfg.autoListen) startListening();
        else setState(Idle);
        return;
    }
    m_latency.markTranscript();
    m_tTurn.restart(); // cronometro legacy; m_latency incluye STT completo
    m_turnFirstAudio = false;
    qInfo().noquote() << QStringLiteral("[charla] turno del usuario: \"%1\" (%2 chars)")
                             .arg(full.left(120)).arg(full.size());
    setState(Thinking);
    emit transcriptReady(full);
}

// ── STT → texto ──────────────────────────────────────────────────────────────

void VoiceController::onSttDone(const QString &text)
{
    const QString t = SttEngine::stripNonSpeechTags(text);
    qInfo().noquote() << QStringLiteral("[charla] STT: ok en %1 ms → \"%2\"")
                             .arg(m_tStt.isValid() ? m_tStt.elapsed() : 0)
                             .arg(t.left(80));
    if (!t.isEmpty()) {
        if (!m_partial.isEmpty()) m_partial += QLatin1Char(' ');
        m_partial += t;
        emit partialTranscript(m_partial);
    }
    pumpSegments();                   // siguiente segmento, o finalizar si era el último
}

void VoiceController::onSttFailed(const QString &err)
{
    qWarning().noquote() << QStringLiteral("[charla] STT: fallo en %1 ms: %2 (parcial=%3 chars)")
                                .arg(m_tStt.isValid() ? m_tStt.elapsed() : 0)
                                .arg(err).arg(m_partial.size());
    if (m_streamingTurn) {
        m_streamingTurn = false;
        fail(QStringLiteral("STT streaming: ") + err);
        return;
    }
    // Si ya hay texto parcial, ignorar el segmento fallido y seguir; si no, error duro
    // (típico: server STT caído → "Conexión rechazada").
    if (m_partial.isEmpty()) { fail(QStringLiteral("STT: ") + err); return; }
    pumpSegments();
}

void VoiceController::onSttPartial(const QString &text)
{
    if (!m_streamingTurn || m_turnEnding) return;
    const QString t = text.trimmed();
    if (t.isEmpty()) return;
    // Los sidecars pueden revisar el prefijo completo: reemplazar, en vez de
    // concatenar, evita duplicaciones típicas de los decoders rolling.
    m_partial = t;
    emit partialTranscript(m_partial);
}

void VoiceController::onSttStreamFinished(const QString &text)
{
    if (!m_streamingTurn) return;
    m_streamingTurn = false;
    m_turnEnding = false;
    const QString t = text.trimmed();
    if (!t.isEmpty()) {
        m_partial = t;
        emit partialTranscript(m_partial);
    }
    finalizeTurn();
}

void VoiceController::notifyThinking()
{
    if (m_state == Idle || m_state == Error) return;
    m_turnOpen = true;
    // Algo está sonando (aviso, respuesta de un turno anterior): no cortarlo. Al
    // terminar de hablar, onClipFinished ve el turno abierto y pasa a Thinking.
    if (m_state == Speaking) return;
    setState(Thinking);
    armWorkMonitor();
}

void VoiceController::armWorkMonitor()
{
    if (!m_cfg.bargeIn || pushToTalkMode() || m_testMode) return;
    if (m_state != Thinking && m_state != Speaking) return;
    if (m_source) {                 // ya hay captura (monitor de Speaking): reusar
        m_monitorOnly = true;
        return;
    }
    m_monitorStarting = true;
    beginCapture();
    m_monitorStarting = false;
    m_monitorOnly = true;
}

void VoiceController::promoteMonitorToListening()
{
    // Se conserva la captura (m_source) y el VAD, que ya vio la voz: reiniciarlos
    // perdería el arranque de la frase y, si el usuario dijo sólo "pará", el
    // turno nunca cerraría por silencio (el VAD nuevo no habría visto voz).
    qInfo().noquote() << QStringLiteral("[charla] barge-in con el agente trabajando: escuchando (%1 ms)")
                             .arg(m_monitorSpeechMs);
    m_monitorOnly = false;
    m_turnOpen = false;
    teardownPlayback();
    m_ttsQueue.clear();
    m_audioQueue.clear();
    m_playing = false;
    m_tts.cancel();
    // m_streamBubble/m_streamConsumed NO se tocan: el agente sigue con el mismo
    // turno y, al retomarlo, no hay que repetir lo que ya se habló.
    const QByteArray seed = m_monitorRing;
    m_monitorRing.clear();
    m_partial.clear();
    m_segQueue.clear();
    m_silenceMs = 0;
    m_segSilenceMs = 0;
    m_peak = m_monitorPeak;
    m_segPeak = m_monitorPeak;
    m_segVoice = true;
    m_segment.clear();
    if (m_cfg.sttMode == QLatin1String("stream_process")) {
        if (!m_stt.startStreaming(m_sampleRate)) {
            fail(QStringLiteral("no se pudo iniciar la sesión STT streaming: sidecar no disponible"));
            return;
        }
        m_streamingTurn = true;
        if (!seed.isEmpty()) m_stt.pushStreamingAudio(seed);
    } else {
        m_segment = seed;
    }
    setState(Listening);
}

void VoiceController::startListeningKeepStream()
{
    const int bubble = m_streamBubble;
    const int consumed = m_streamConsumed;
    startListening();
    m_streamBubble = bubble;
    m_streamConsumed = consumed;
}

VoiceController::State VoiceController::feedMonitorForTest(bool speech, int ms)
{
    m_monitorOnly = true;
    // Mismo cálculo que onAudioReady con el turno abierto, sin audio real.
    if (m_turnOpen) {
        m_monitorRing.append(QByteArray(ms * m_sampleRate / 1000 * 2, '\0'));
        if (m_playing) { m_monitorSpeechMs = 0; m_monitorRing.clear(); }
        else if (speech) { m_monitorSpeechMs += ms; m_monitorPeak = qMax(m_monitorPeak, 0.2); }
        else m_monitorSpeechMs = qMax(0, m_monitorSpeechMs - ms);
        if (m_monitorSpeechMs >= kWorkBargeInMs) promoteMonitorToListening();
    }
    return m_state;
}

void VoiceController::notifyTurnFailed(const QString &err)
{
    if (m_state == Idle || m_state == Error) return;
    qWarning().noquote() << QStringLiteral("[charla] turno FALLÓ (estado=%1): %2")
                                .arg(stateStr(), err);
    m_lastError = err;
    emit errorChanged();
    m_turnOpen = false;
    teardownPlayback();
    m_ttsQueue.clear();
    m_audioQueue.clear();
    m_playing = false;
    m_streamBubble = -1;
    m_streamConsumed = 0;
    // Reintentable: volver a escuchar (el error queda visible en lastError).
    if (m_cfg.autoListen) startListening();
    else { endCapture(); setState(Idle); }
}

// ── TTS → audio → playback ───────────────────────────────────────────────────

bool VoiceController::isSentenceEnd(const QString &text, int i, bool textIsFinal)
{
    const QChar c = text.at(i);
    if (c == QLatin1Char('!') || c == QLatin1Char('?') || c == QChar(0x2026)
        || c == QLatin1Char('\n'))
        return true;
    if (c != QLatin1Char('.')) return false;
    // Un punto sólo cierra la oración si lo sigue un espacio: "smn.gob.ar",
    // "$1.245,50" o "3.5" no se cortan a la mitad (el TTS recibía "$1." suelto).
    // Al final del texto en streaming todavía puede venir "245", así que se
    // espera al próximo delta o al flush.
    if (i + 1 < text.size() && !text.at(i + 1).isSpace()) return false;
    if (i + 1 >= text.size() && !textIsFinal) return false;
    // Abreviaturas: "en el s. VIII", "el Dr. Pérez", "aprox. 30" no cierran la
    // oración (medido con el 27B: "Roma empezó como una ciudad-estado en el s."
    // salía como frase suelta). Al final del texto final sí cierran.
    if (i + 1 < text.size() && isAbbreviationBefore(text, i)) return false;
    return true;
}

bool VoiceController::isAbbreviationBefore(const QString &text, int dot)
{
    int start = dot;
    while (start > 0 && text.at(start - 1).isLetter()) --start;
    const QString word = text.mid(start, dot - start).toLower();
    if (word.isEmpty()) return false;
    // "a.C.", "EE.UU.": letra suelta pegada a otro punto.
    if (start > 0 && text.at(start - 1) == QLatin1Char('.')) return true;
    // Una letra sola ("s.", "p.", "J. R. R."), salvo las que son palabra: "y.",
    // "o.", "a.", "e.", "u." pueden cerrar una oración en castellano.
    if (word.size() == 1)
        return !QStringLiteral("yoaeu").contains(word);
    static const QSet<QString> abbr{
        QStringLiteral("sr"), QStringLiteral("sra"), QStringLiteral("srta"),
        QStringLiteral("dr"), QStringLiteral("dra"), QStringLiteral("lic"),
        QStringLiteral("ing"), QStringLiteral("prof"), QStringLiteral("arq"),
        QStringLiteral("av"), QStringLiteral("aprox"), QStringLiteral("ej"),
        QStringLiteral("pág"), QStringLiteral("págs"), QStringLiteral("núm"),
        QStringLiteral("nro"), QStringLiteral("tel"), QStringLiteral("ud"),
        QStringLiteral("uds"), QStringLiteral("vs"), QStringLiteral("cap"),
        QStringLiteral("dto"), QStringLiteral("depto"), QStringLiteral("gral"),
        QStringLiteral("mr"), QStringLiteral("mrs"), QStringLiteral("ms"),
        QStringLiteral("st"), QStringLiteral("ss"), QStringLiteral("ee"),
        QStringLiteral("uu")};   // "EE. UU."
    return abbr.contains(word);
}

QStringList VoiceController::splitSentences(const QString &text, int minLen)
{
    QStringList out;
    QString cur;
    for (int i = 0; i < text.size(); ++i) {
        cur.append(text.at(i));
        const bool end = isSentenceEnd(text, i, true);
        if (end && cur.trimmed().size() >= minLen) {
            out << cur.trimmed();
            cur.clear();
        }
    }
    if (!cur.trimmed().isEmpty()) out << cur.trimmed();
    if (out.isEmpty() && !text.trimmed().isEmpty()) out << text.trimmed();
    return out;
}

QStringList VoiceController::splitCompleteSentences(const QString &text, int minLen, int *consumed)
{
    QStringList out;
    QString cur;
    int consumedLen = 0;
    for (int i = 0; i < text.size(); ++i) {
        cur.append(text.at(i));
        const bool end = isSentenceEnd(text, i, false);
        if (end && cur.trimmed().size() >= minLen) {
            out << cur.trimmed();
            cur.clear();
            consumedLen = i + 1;       // todo hasta acá ya formó oraciones cerradas
        }
    }
    if (consumed) *consumed = consumedLen;   // el resto (fragmento incompleto) se acumula
    return out;
}

void VoiceController::speak(const QString &text)
{
    if (m_state == Idle || m_state == Error) return;  // charla no activa
    m_turnOpen = false;            // texto final: al terminar de hablarlo, escuchar
    if (text.trimmed().isEmpty()) {
        if (m_cfg.autoListen) startListening();
        return;
    }
    m_latency.markFirstLlmText();
    m_latency.markFirstUsefulLlmText();
    // TTS por chunks: trocear en oraciones y sintetizar la primera ya; las demás
    // se generan mientras suena la anterior (arranca a hablar mucho antes).
    m_streamBubble = -1;
    m_streamConsumed = 0;
    m_ttsQueue = splitSentences(text);
    m_audioQueue.clear();
    m_playing = false;
    setState(Speaking);
    pumpTts();
}

QString VoiceController::speechLanguage(const VoiceConfig &cfg)
{
    const QString stt = cfg.sttLanguage.trimmed().toLower();
    if (!stt.isEmpty() && stt != QLatin1String("auto")) return stt.left(2);
    // STT en auto: el idioma de la voz piper ("es_ES-davefx-medium").
    const QString voice = cfg.ttsManagedVoice.left(2).toLower();
    return voice.isEmpty() ? QStringLiteral("es") : voice;
}

QString VoiceController::sanitizeForSpeech(const QString &s)
{
    QString out = s;
    // Bloques <think>…</think> cerrados.
    out.remove(QRegularExpression(QStringLiteral("<think>[\\s\\S]*?</think>"),
                                  QRegularExpression::CaseInsensitiveOption));
    // <think> abierto sin cerrar (razonamiento aún streameando): cortar desde ahí.
    const QRegularExpression openRe(QStringLiteral("<think\\b[^>]*>"),
                                    QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch open = openRe.match(out);
    if (open.hasMatch()) out.truncate(open.capturedStart());
    // `</think>` huérfano (el template abrió el razonamiento en el prompt, o quedó
    // de una compactación de contexto): el tag no se pronuncia. No se corta lo
    // anterior porque los offsets del stream ya consumido dependen de ese prefijo.
    out.remove(QRegularExpression(QStringLiteral("</think\\s*>"),
                                  QRegularExpression::CaseInsensitiveOption));
    // Bloques de código: no se pueden escuchar. El cerrado se quita; uno abierto
    // (todavía streameando) corta igual que un <think> en vuelo.
    out.remove(QRegularExpression(QStringLiteral("```[\\s\\S]*?```")));
    const qsizetype fence = out.indexOf(QLatin1String("```"));
    if (fence >= 0) out.truncate(fence);
    // Indicador transitorio de preparación de tool: descartar líneas con ⏳.
    if (out.contains(QChar(0x23F3))) {
        QStringList keep;
        const QStringList lines = out.split(QLatin1Char('\n'));
        for (const QString &ln : lines)
            if (!ln.contains(QChar(0x23F3))) keep << ln;
        out = keep.join(QLatin1Char('\n'));
    }
    return out.trimmed();
}

void VoiceController::speakStreaming(int bubbleId, const QString &rawText)
{
    if (m_state == Idle || m_state == Error) return;  // charla no activa
    // El usuario está hablando (barge-in / próximo turno): no hablar encima aunque
    // sigan llegando deltas del agente del turno anterior.
    if (m_state == Listening || m_state == Transcribing) return;
    QString fullText = sanitizeForSpeech(rawText);
    // sanitize recorta el final: conservar el espacio que ya cerró la oración
    // ("lista. ") para que isSentenceEnd no la confunda con un "$1." en vuelo.
    if (!fullText.isEmpty() && !rawText.isEmpty() && rawText.back().isSpace())
        fullText += QLatin1Char(' ');
    if (!fullText.isEmpty()) m_latency.markFirstLlmText();
    // Nueva burbuja del agente (narración intermedia o respuesta final): resetear
    // el puntero de consumidos. No tocamos las colas: lo ya encolado sigue sonando.
    if (bubbleId != m_streamBubble) {
        m_streamBubble = bubbleId;
        m_streamConsumed = 0;
    }
    if (m_streamConsumed > fullText.size()) m_streamConsumed = 0;   // texto se acortó
    const QString pending = fullText.mid(m_streamConsumed);
    // Primera oración del turno: umbral corto (arrancar a hablar YA con un "Ok."
    // o "Dale."); las siguientes usan 40 para no spawnear TTS por fragmentos.
    const int minLen = (m_streamConsumed == 0) ? 12 : 40;
    int consumed = 0;
    QStringList sents = splitCompleteSentences(pending, minLen, &consumed);
    if (sents.isEmpty() && m_streamConsumed == 0) {
        const int cut = firstClauseCut(pending);
        if (cut > 0) {
            sents << pending.left(cut).trimmed();
            consumed = cut;
        }
    }
    if (sents.isEmpty()) return;          // todavía no cerró ninguna oración nueva
    m_latency.markFirstUsefulLlmText();
    m_streamConsumed += consumed;
    qInfo().noquote() << QStringLiteral("[charla] stream: +%1 oración(es) (bubble=%2, consumido=%3)")
                             .arg(sents.size()).arg(bubbleId).arg(m_streamConsumed);
    if (m_state != Speaking) setState(Speaking);
    m_ttsQueue += sents;
    pumpTts();                            // onTtsAudio arranca la reproducción
}

int VoiceController::firstClauseCut(const QString &text, int minLen)
{
    for (int i = minLen; i + 1 < text.size(); ++i) {
        const QChar c = text.at(i);
        if ((c == QLatin1Char(',') || c == QLatin1Char(';') || c == QLatin1Char(':'))
            && text.at(i + 1).isSpace()) {
            // No cortar números ("3, 4") ni dejar un resto vacío.
            if (i > 0 && text.at(i - 1).isDigit()) continue;
            if (text.mid(i + 1).trimmed().isEmpty()) return -1;
            return i + 1;
        }
    }
    return -1;
}

void VoiceController::speakFlush(int bubbleId, const QString &rawText)
{
    if (m_state == Idle || m_state == Error) return;
    if (m_state == Listening || m_state == Transcribing) return;  // user hablando
    m_turnOpen = false;            // el backend cerró el turno
    const QString fullText = sanitizeForSpeech(rawText);
    // Encolar el fragmento final que quedó sin terminador (la última oración de la
    // respuesta del agente suele no cerrar con punto antes de finalizar el turno).
    int start = (bubbleId == m_streamBubble) ? m_streamConsumed : 0;
    if (start > fullText.size()) start = 0;
    const QString tail = fullText.mid(start).trimmed();
    m_streamBubble = -1;
    m_streamConsumed = 0;
    if (!tail.isEmpty()) {
        if (m_state != Speaking) setState(Speaking);
        m_ttsQueue += splitSentences(tail);
        pumpTts();
        return;
    }
    // Nada que hablar y nada en vuelo → retomar escucha (o quedar Idle).
    if (m_ttsQueue.isEmpty() && m_audioQueue.isEmpty() && !m_playing && !m_tts.busy()) {
        if (m_cfg.autoListen) startListening();
        else if (m_state == Speaking) setState(Idle);
    }
}

void VoiceController::pumpTts()
{
    if (m_tts.busy()) return;
    // Markdown, URLs, símbolos, monedas y unidades → palabras, por oración y
    // justo antes del motor (vale igual para piper, qwen3, pocket o HTTP).
    QString sent;
    while (sent.isEmpty() && !m_ttsQueue.isEmpty())
        sent = SpeechTextNormalizer::normalize(m_ttsQueue.takeFirst(), speechLanguage(m_cfg));
    if (sent.isEmpty()) {
        // Lo que quedaba era impronunciable ("🚀", "---"): cerrar el turno igual
        // que al terminar el último clip, o Charla quedaba en Speaking sin audio.
        if (!m_playing && m_audioQueue.isEmpty()) onClipFinished();
        return;
    }
    m_latency.markFirstTtsRequest();
    m_tTts.restart();
    qInfo().noquote() << QStringLiteral("[charla] TTS: sintetizando %1 chars (cola=%2)")
                             .arg(sent.size()).arg(m_ttsQueue.size());
    m_tts.synthesize(sent);
}

void VoiceController::onTtsAudio(const QByteArray &audio, const QString &format)
{
    m_latency.markFirstAudioGenerated();
    qInfo().noquote() << QStringLiteral("[charla] TTS: audio listo en %1 ms (%2 KB, %3)")
                             .arg(m_tTts.isValid() ? m_tTts.elapsed() : 0)
                             .arg(audio.size() / 1024).arg(format);
    if (!m_turnFirstAudio && m_tTurn.isValid()) {
        m_turnFirstAudio = true;
        // Diagnostico legacy desde transcript final; la metrica end-to-end real
        // se persiste cuando QAudioSink/QMediaPlayer empiezan a reproducir.
        qInfo().noquote() << QStringLiteral("[charla] transcript→audio generado: %1 ms")
                                 .arg(m_tTurn.elapsed());
    }
    m_audioQueue.append(qMakePair(audio, format));
    pumpTts();                 // adelantar la síntesis de la próxima oración
    if (!m_playing) playNextClip();
}

void VoiceController::onTtsAudioChunk(const QByteArray &pcm, int sampleRate, int channels)
{
    if (pcm.isEmpty()) return;
    m_latency.markFirstAudioGenerated();
    if (!m_streamingPcm) {
        teardownPlayback();
        QAudioFormat fmt;
        fmt.setSampleRate(sampleRate);
        fmt.setChannelCount(channels);
        fmt.setSampleFormat(QAudioFormat::Int16);
        m_sink = new QAudioSink(fmt, this);
        // Un buffer moderado absorbe jitter de red sin volver a esperar el clip.
        m_sink->setBufferSize(qMax(8192, sampleRate * channels * 2 / 2));
        m_sinkRate = sampleRate;
        m_sinkChannels = channels;
        m_streamingPcm = true;
        m_streamingPcmFinished = false;
        m_playing = true;
        connect(m_sink, &QAudioSink::stateChanged, this, [this](QAudio::State st) {
            if (st == QAudio::IdleState && m_streamingPcmFinished && m_playing)
                onClipFinished();
            else if (st == QAudio::StoppedState && m_sink && m_sink->error() != QAudio::NoError)
                fail(QStringLiteral("playback PCM streaming: error de salida"));
        });
        if (m_cfg.bargeIn && !m_source) {
            beginCapture();
            m_monitorOnly = true;
            if (m_state != Error) setState(Speaking);
        }
        m_sinkIo = m_sink->start();
    }
    if (m_sinkIo) {
        m_sinkIo->write(pcm);
        const QVariantMap sample = m_latency.markFirstAudioPlayed(
            m_cfg.sttManagedEngine.isEmpty() ? m_cfg.sttModel : m_cfg.sttManagedEngine,
            m_cfg.ttsMode);
        if (!sample.isEmpty()) emit latencyUpdated(sample);
    }
}

void VoiceController::onTtsStreamFinished()
{
    m_streamingPcmFinished = true;
    if (!m_ttsQueue.isEmpty()) {
        // La proxima oracion comparte el mismo sink push-mode; no permitir que
        // un Idle transitorio cierre el turno entre ambos responses.
        m_streamingPcmFinished = false;
        pumpTts();
    }
    if (m_sink && m_sink->state() == QAudio::IdleState && m_playing) onClipFinished();
}

void VoiceController::playNextClip()
{
    if (m_audioQueue.isEmpty()) return;
    const auto clip = m_audioQueue.takeFirst();
    m_playing = true;
    playAudio(clip.first, clip.second);
}

void VoiceController::onTtsFailed(const QString &err)
{
    fail(QStringLiteral("TTS: ") + err);
}

void VoiceController::onClipFinished()
{
    m_playing = false;
    // ¿Más clips ya sintetizados? Reproducir el siguiente.
    if (!m_audioQueue.isEmpty()) { playNextClip(); return; }
    // ¿Quedan oraciones por sintetizar (o una síntesis en vuelo)? Esperar a que
    // llegue su audio (onTtsAudio reanuda la reproducción).
    if (!m_ttsQueue.isEmpty() || m_tts.busy()) return;
    teardownPlayback();
    if (m_state == Speaking) {
        // Se habló todo lo que había, pero el backend sigue en el turno (tools en
        // curso tras un "Dale, lo busco."). Abrir el micrófono acá hacía que
        // speakStreaming descartara la respuesta final: el usuario oía el aviso
        // y nunca el resultado.
        if (m_turnOpen) { setState(Thinking); armWorkMonitor(); }
        else if (m_proactiveAnnouncement) {
            m_cfg.bargeIn = m_proactiveOriginalBargeIn;
            m_proactiveAnnouncement = false;
            setState(Idle);
        }
        else if (m_cfg.autoListen) startListening();
        else setState(Idle);
    }
}

bool VoiceController::userIsSpeaking() const
{
    return m_state == Transcribing
        || (m_state == Listening && (segmentHadVoice() || !m_segQueue.isEmpty() || !m_partial.isEmpty()));
}

bool VoiceController::announce(const QString &text)
{
    const QString t = text.trimmed();
    if (t.isEmpty() || m_state == Idle || m_state == Error) return false;
    if (userIsSpeaking()) return false;
    if (m_state == Listening) {
        endCapture();
        m_turnOpen = false;
        m_ttsQueue << t;
        setState(Speaking);
        pumpTts();
        return true;
    }
    speakCue(t);
    return true;
}

bool VoiceController::announceProactively(const QString &text)
{
    const QString safeText = sanitizeForSpeech(text).left(600).trimmed();
    if (safeText.isEmpty() || m_state != Idle || m_tts.busy()
        || m_playing || !m_ttsQueue.isEmpty() || !m_audioQueue.isEmpty())
        return false;

    m_proactiveOriginalBargeIn = m_cfg.bargeIn;
    m_cfg.bargeIn = false; // un aviso de fondo no habilita el micrófono
    m_proactiveAnnouncement = true;
    m_turnOpen = false;
    m_streamBubble = -1;
    m_streamConsumed = 0;
    m_ttsQueue = splitSentences(safeText);
    setState(Speaking);
    pumpTts();
    return true;
}

void VoiceController::speakCue(const QString &text)
{
    if (m_state == Idle || m_state == Error) return;
    if (m_state == Listening || m_state == Transcribing) return;  // user hablando
    const QString t = text.trimmed();
    if (t.isEmpty()) return;
    m_latency.markFirstLlmText();
    if (m_state != Speaking) setState(Speaking);
    m_ttsQueue << t;
    pumpTts();
}

void VoiceController::ask(const QString &text)
{
    if (m_state == Idle || m_state == Error) return;
    // speak() cierra el turno y reemplaza la cola: la pregunta es lo próximo que
    // se oye y, al terminar, se abre el micrófono para la respuesta.
    // El puntero del streaming se conserva: tras el "sí" el agente sigue en la
    // misma burbuja y no hay que repetir lo que ya dijo antes de preguntar.
    const int bubble = m_streamBubble;
    const int consumed = m_streamConsumed;
    speak(text);
    m_streamBubble = bubble;
    m_streamConsumed = consumed;
}

void VoiceController::playPcm(const QByteArray &pcm, int sampleRate, int channels)
{
    // Limpiar solo el path QMediaPlayer; el sink se reusa entre oraciones.
    if (m_player) { m_player->stop(); m_player->deleteLater(); m_player = nullptr; }
    if (m_audioOut) { m_audioOut->deleteLater(); m_audioOut = nullptr; }
    if (m_sink && (m_sinkRate != sampleRate || m_sinkChannels != channels))
        teardownSink();
    if (m_playBuf) { m_playBuf->close(); m_playBuf->deleteLater(); m_playBuf = nullptr; }

    m_playBuf = new QBuffer(this);
    m_playBuf->setData(pcm);
    m_playBuf->open(QIODevice::ReadOnly);

    if (!m_sink) {
        qInfo().noquote() << QStringLiteral("[charla] playback: QAudioSink nuevo (%1 Hz, %2 ch)")
                                 .arg(sampleRate).arg(channels);
        QAudioFormat fmt;
        fmt.setSampleRate(sampleRate);
        fmt.setChannelCount(channels);
        fmt.setSampleFormat(QAudioFormat::Int16);
        m_sink = new QAudioSink(fmt, this);
        m_sinkRate = sampleRate;
        m_sinkChannels = channels;
        connect(m_sink, &QAudioSink::stateChanged, this, [this](QAudio::State st) {
            // IdleState = buffer drenado → clip terminado.
            if (st == QAudio::IdleState && m_playing) onClipFinished();
            else if (st == QAudio::StoppedState && m_sink
                     && m_sink->error() != QAudio::NoError)
                fail(QStringLiteral("playback: error de salida de audio"));
        });
    } else {
        m_sink->stop();
    }

    if (m_cfg.bargeIn && !m_source) {
        beginCapture();
        m_monitorOnly = true;
        if (m_state != Error) setState(Speaking);
    }
    m_sink->start(m_playBuf);
    if (m_firstPlaybackPending) {
        m_firstPlaybackPending = false;
        const QVariantMap sample = m_latency.markFirstAudioPlayed(
            m_cfg.sttManagedEngine.isEmpty() ? m_cfg.sttModel : m_cfg.sttManagedEngine,
            m_cfg.ttsMode);
        if (!sample.isEmpty()) emit latencyUpdated(sample);
    }
}

void VoiceController::playAudio(const QByteArray &audio, const QString &format)
{
    m_firstPlaybackPending = true;
    // WAV PCM16 (piper y la mayoría de servers TTS locales): directo a QAudioSink.
    int rate = 0, ch = 0;
    if (format == QLatin1String("wav") && AudioCodec::wavPcm16Format(audio, &rate, &ch)) {
        playPcm(AudioCodec::wavExtractPcm(audio), rate, ch);
        return;
    }

    qInfo().noquote() << QStringLiteral("[charla] playback: QMediaPlayer (%1, %2 KB)")
                             .arg(format).arg(audio.size() / 1024);
    teardownPlayback();

    m_playBuf = new QBuffer(this);
    m_playBuf->setData(audio);
    m_playBuf->open(QIODevice::ReadOnly);

    m_audioOut = new QAudioOutput(this);
    m_player = new QMediaPlayer(this);
    m_player->setAudioOutput(m_audioOut);
    m_player->setSourceDevice(m_playBuf, QUrl(QStringLiteral("voice.") + format));

    connect(m_player, &QMediaPlayer::mediaStatusChanged, this,
            [this](QMediaPlayer::MediaStatus st) {
        if (st == QMediaPlayer::EndOfMedia) onClipFinished();
    });
    connect(m_player, &QMediaPlayer::errorOccurred, this,
            [this](QMediaPlayer::Error, const QString &es) { fail(QStringLiteral("playback: ") + es); });

    // Barge-in: monitorear el micrófono mientras hablamos. Solo iniciar la captura
    // una vez (no por cada clip del streaming de oraciones).
    if (m_cfg.bargeIn && !m_source) {
        beginCapture();
        m_monitorOnly = true;
        if (m_state != Error) setState(Speaking);
    }
    m_player->play();
    if (m_firstPlaybackPending) {
        m_firstPlaybackPending = false;
        const QVariantMap sample = m_latency.markFirstAudioPlayed(
            m_cfg.sttManagedEngine.isEmpty() ? m_cfg.sttModel : m_cfg.sttManagedEngine,
            m_cfg.ttsMode);
        if (!sample.isEmpty()) emit latencyUpdated(sample);
    }
}

void VoiceController::teardownSink()
{
    m_sinkIo = nullptr;
    m_streamingPcm = false;
    m_streamingPcmFinished = false;
    if (m_sink) {
        QAudioSink *s = m_sink;
        m_sink = nullptr;          // antes de stop(): evita re-entrar por stateChanged
        s->disconnect(this);
        s->stop();
        s->deleteLater();
    }
    m_sinkRate = 0;
    m_sinkChannels = 0;
}

void VoiceController::teardownPlayback()
{
    if (m_player) { m_player->stop(); m_player->deleteLater(); m_player = nullptr; }
    if (m_audioOut) { m_audioOut->deleteLater(); m_audioOut = nullptr; }
    teardownSink();
    if (m_playBuf) { m_playBuf->close(); m_playBuf->deleteLater(); m_playBuf = nullptr; }
}
