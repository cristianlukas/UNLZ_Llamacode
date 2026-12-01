// Unit tests de OcrTextLocator: ubicar un texto pedido dentro de líneas OCR y
// devolver su caja. PURO — las líneas se fabrican a mano, no hay OCR ni pantalla
// (el motor WinRT real es QA manual: necesita una sesión de escritorio viva).
//
// Cubre lo que importa: frases multi-palabra, el cutoff alto (un click a ciegas
// es irreversible) y la detección de ambigüedad.

#include <QtTest>
#include "core/automation/OcrTextLocator.h"
#include "core/automation/OcrEngine.h"
#include <QImage>
#include <QPainter>
#include <QFont>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

namespace {

// Arma una línea con palabras de 60x20 px espaciadas, arrancando en (x,y).
OcrLine makeLine(const QStringList &words, int x, int y)
{
    OcrLine line;
    line.text = words.join(QLatin1Char(' '));
    int cx = x;
    for (const QString &w : words) {
        OcrWord ow;
        ow.text = w;
        ow.rect = QRect(cx, y, 60, 20);
        line.words.append(ow);
        cx += 70;
    }
    return line;
}

}   // namespace

class OcrLocatorTests : public QObject
{
    Q_OBJECT
private slots:
    // Los tests de motor real usan Tesseract salvo que pidan Indra explícitamente:
    // no dependen de que esta máquina tenga Indra instalado.
    void initTestCase() { qputenv("LLAMACODE_INDRA_PYTHON", QByteArray()); }
    void indraReply_parsesLinesAndWords();
    void indraReply_reportsErrors();
    void indraPythonPath_honorsEnvAndMissing();
    void indra_realServerReadsText();
    void indra_deadServerFallsBackFastAndBacksOff();
    void find_singleWordReturnsItsBox();
    void find_multiWordPhraseUnitesBoxes();
    void find_toleratesOcrNoiseAndVariants();
    void find_returnsNothingWhenTextAbsent();
    void find_prefersShortestPhraseOnTie();
    void find_doesNotSpanAcrossLines();
    void findAll_reportsAmbiguityWhenTextRepeats();
    void find_emptyInputs();
    void opaqueForOcr_fixesZeroAlphaCaptures();
    void upscaleFactor_doublesOnlyWhenItFits();
    void prepareForTesseract_invertsDarkThemesAndUpscales();
    void ocr_readsZeroAlphaWindowCapture();
    void ocr_blankImageDoesNotCrash();
};

void OcrLocatorTests::find_singleWordReturnsItsBox()
{
    const QList<OcrLine> lines{makeLine({QStringLiteral("Guardar")}, 100, 200)};
    const auto hit = OcrTextLocator::find(lines, QStringLiteral("Guardar"));
    QVERIFY(hit.ok());
    QCOMPARE(hit.score, 100);
    QCOMPARE(hit.rect, QRect(100, 200, 60, 20));
    // QRect tiene bordes inclusivos (x2 = x + w - 1), así que el centro cae en
    // (129,209), no en (130,210). Es el punto al que se manda el clic: dentro de
    // la palabra, que es lo único que importa.
    QCOMPARE(hit.center(), QRect(100, 200, 60, 20).center());
    QVERIFY(hit.rect.contains(hit.center()));
    QCOMPARE(hit.lineIndex, 0);
}

void OcrLocatorTests::find_multiWordPhraseUnitesBoxes()
{
    // "Guardar como" son dos OcrWord: la caja devuelta tiene que abarcar ambas,
    // porque el centro de una sola palabra puede caer fuera del botón real.
    const QList<OcrLine> lines{
        makeLine({QStringLiteral("Guardar"), QStringLiteral("como")}, 100, 200)};
    const auto hit = OcrTextLocator::find(lines, QStringLiteral("Guardar como"));
    QVERIFY(hit.ok());
    QCOMPARE(hit.score, 100);
    // Une (100,200,60,20) con (170,200,60,20).
    QCOMPARE(hit.rect, QRect(100, 200, 130, 20));
    QCOMPARE(hit.text, QStringLiteral("Guardar como"));
}

void OcrLocatorTests::find_toleratesOcrNoiseAndVariants()
{
    const QList<OcrLine> lines{
        makeLine({QStringLiteral("&Guardar"), QStringLiteral("como...")}, 10, 10)};
    // Acelerador y elipsis: el usuario dice el label limpio.
    QVERIFY(OcrTextLocator::find(lines, QStringLiteral("Guardar como")).ok());

    // Tilde perdida por el STT/OCR.
    const QList<OcrLine> conf{makeLine({QStringLiteral("Configuración")}, 10, 40)};
    QVERIFY(OcrTextLocator::find(conf, QStringLiteral("Configuracion")).ok());
}

void OcrLocatorTests::find_returnsNothingWhenTextAbsent()
{
    const QList<OcrLine> lines{
        makeLine({QStringLiteral("Guardar")}, 10, 10),
        makeLine({QStringLiteral("Cancelar")}, 10, 40)};
    const auto hit = OcrTextLocator::find(lines, QStringLiteral("Imprimir"));
    QVERIFY(!hit.ok());
    QVERIFY(hit.rect.isEmpty());
    // El cutoff por defecto (85) es más exigente que el de FuzzyMatch (75):
    // un click a ciegas no se arriesga con un parecido flojo.
    QVERIFY(!OcrTextLocator::find(lines, QStringLiteral("Guardando")).ok());
    QVERIFY(OcrTextLocator::find(lines, QStringLiteral("Guardando"), 60).ok());
}

void OcrLocatorTests::find_prefersShortestPhraseOnTie()
{
    // "Guardar" solo y "Guardar como" en la misma línea: pedir "Guardar" tiene que
    // dar la palabra sola (match exacto), no arrastrar la frase larga.
    const QList<OcrLine> lines{
        makeLine({QStringLiteral("Guardar"), QStringLiteral("como")}, 100, 200)};
    const auto hit = OcrTextLocator::find(lines, QStringLiteral("Guardar"));
    QVERIFY(hit.ok());
    QCOMPARE(hit.text, QStringLiteral("Guardar"));
    QCOMPARE(hit.rect, QRect(100, 200, 60, 20));
}

void OcrLocatorTests::find_doesNotSpanAcrossLines()
{
    // "Guardar" al final de una línea y "como" al principio de la siguiente NO son
    // un botón "Guardar como": están en renglones distintos de la pantalla.
    const QList<OcrLine> lines{
        makeLine({QStringLiteral("Archivo"), QStringLiteral("Guardar")}, 10, 10),
        makeLine({QStringLiteral("como"), QStringLiteral("plantilla")}, 10, 40)};
    const auto hit = OcrTextLocator::find(lines, QStringLiteral("Guardar como"));
    // Puede matchear "Guardar" o "como plantilla" flojo, pero nunca una caja que
    // cruce las dos líneas.
    if (hit.ok()) QVERIFY(hit.rect.height() <= 20);
}

void OcrLocatorTests::findAll_reportsAmbiguityWhenTextRepeats()
{
    // Dos "Aceptar" en pantalla (dos diálogos). El locator los devuelve a los dos:
    // es el llamador el que debe negarse a adivinar.
    const QList<OcrLine> lines{
        makeLine({QStringLiteral("Aceptar")}, 100, 100),
        makeLine({QStringLiteral("Aceptar")}, 500, 400)};
    const auto hits = OcrTextLocator::findAll(lines, QStringLiteral("Aceptar"));
    QCOMPARE(hits.size(), 2);
    QCOMPARE(hits.at(0).score, hits.at(1).score);
    // Orden estable ante empate: el de más arriba primero.
    QVERIFY(hits.at(0).rect.y() < hits.at(1).rect.y());

    // Un solo match → sin ambigüedad.
    const QList<OcrLine> one{makeLine({QStringLiteral("Aceptar")}, 100, 100),
                             makeLine({QStringLiteral("Cancelar")}, 500, 400)};
    QCOMPARE(OcrTextLocator::findAll(one, QStringLiteral("Aceptar")).size(), 1);
}

void OcrLocatorTests::find_emptyInputs()
{
    const QList<OcrLine> lines{makeLine({QStringLiteral("Guardar")}, 10, 10)};
    QVERIFY(!OcrTextLocator::find(lines, QString()).ok());
    QVERIFY(!OcrTextLocator::find(lines, QStringLiteral("   ")).ok());
    QVERIFY(!OcrTextLocator::find({}, QStringLiteral("Guardar")).ok());
}

// Windows OCR a 1x no lee la UI a 100% (la Calculadora daba "Oció')"); a 2x sí.
// Nunca se pasa del máximo del motor (rompería el reconocimiento).
void OcrLocatorTests::upscaleFactor_doublesOnlyWhenItFits()
{
    QCOMPARE(OcrEngine::upscaleFactor(1216, 941, 10000), 2);
    QCOMPARE(OcrEngine::upscaleFactor(4480, 1440, 10000), 2);
    QCOMPARE(OcrEngine::upscaleFactor(5001, 1440, 10000), 1);
    QCOMPARE(OcrEngine::upscaleFactor(1000, 6000, 10000), 1);
    QCOMPARE(OcrEngine::upscaleFactor(0, 100, 10000), 1);
    QCOMPARE(OcrEngine::upscaleFactor(100, 100, 0), 1);
}

// Las capturas de ventana por GDI/PrintWindow traen alfa 0: como ARGB eran
// "transparentes" y el OCR las veía negras (desktop_read_text de una ventana
// devolvía "no se leyó texto"). opaqueForOcr fija el alfa sin tocar colores.
void OcrLocatorTests::opaqueForOcr_fixesZeroAlphaCaptures()
{
    QImage img(4, 2, QImage::Format_ARGB32);
    img.fill(qRgba(200, 100, 50, 0));
    const QImage out = OcrEngine::opaqueForOcr(img);
    QCOMPARE(qAlpha(out.pixel(1, 1)), 255);
    QCOMPARE(qRed(out.pixel(1, 1)), 200);
    QCOMPARE(qGreen(out.pixel(1, 1)), 100);
    QCOMPARE(qBlue(out.pixel(1, 1)), 50);
    QVERIFY(OcrEngine::opaqueForOcr(QImage()).isNull());
}

// Punta a punta con el motor real (si hay idioma OCR instalado): texto negro
// sobre fondo blanco con alfa 0, como sale de PrintWindow.
void OcrLocatorTests::ocr_readsZeroAlphaWindowCapture()
{
    if (!OcrEngine::available()) QSKIP("sin motor OCR en esta máquina");
    QImage img(640, 160, QImage::Format_ARGB32);
    img.fill(qRgba(255, 255, 255, 0));
    {
        QPainter p(&img);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        QFont f(QStringLiteral("Segoe UI"));
        f.setPixelSize(56);
        p.setFont(f);
        p.setPen(QColor(0, 0, 0, 0));          // alfa 0 también en el texto (GDI)
        p.drawText(img.rect(), Qt::AlignCenter, QStringLiteral("Guardar"));
    }
    QString err;
    const QList<OcrLine> lines = OcrEngine::recognize(img, &err);
    QVERIFY2(!lines.isEmpty(), qPrintable(err));
    QVERIFY(lines.first().text.contains(QStringLiteral("Guardar"), Qt::CaseInsensitive));
}

// Una ventana capturada en blanco (o sin texto) no puede tumbar la app.
void OcrLocatorTests::ocr_blankImageDoesNotCrash()
{
    if (!OcrEngine::available()) QSKIP("sin motor OCR en esta máquina");
    QImage img(640, 160, QImage::Format_ARGB32);
    img.fill(qRgba(255, 255, 255, 0));
    QString err;
    const QList<OcrLine> lines = OcrEngine::recognize(img, &err);
    QVERIFY(lines.isEmpty());
}

// Tesseract espera texto oscuro sobre fondo claro: una UI con tema oscuro se
// invierte y se agranda (medido: la Calculadora GTK4 oscura pasó de "7 E 9" y
// sin el 3 a leer todos los dígitos).
void OcrLocatorTests::prepareForTesseract_invertsDarkThemesAndUpscales()
{
    QImage dark(382, 504, QImage::Format_ARGB32);
    dark.fill(QColor(36, 36, 36, 255));
    int factor = 0;
    const QImage darkOut = OcrEngine::prepareForTesseract(dark, &factor);
    QCOMPARE(factor, 2);
    QCOMPARE(darkOut.size(), QSize(764, 1008));
    QVERIFY(!darkOut.hasAlphaChannel());
    QVERIFY(qGray(darkOut.pixel(10, 10)) > 200);

    QImage light(300, 200, QImage::Format_RGB32);
    light.fill(QColor(240, 240, 240));
    const QImage lightOut = OcrEngine::prepareForTesseract(light, &factor);
    QCOMPARE(factor, 2);
    QVERIFY(qGray(lightOut.pixel(10, 10)) > 200);

    // Captura grande (pantalla 4K): no se agranda, sólo se invierte si hace falta.
    QImage big(3840, 2160, QImage::Format_RGB32);
    big.fill(QColor(20, 20, 20));
    const QImage bigOut = OcrEngine::prepareForTesseract(big, &factor);
    QCOMPARE(factor, 1);
    QCOMPARE(bigOut.size(), big.size());
    QVERIFY(qGray(bigOut.pixel(5, 5)) > 200);

    QVERIFY(OcrEngine::prepareForTesseract(QImage(), &factor).isNull());
    QCOMPARE(factor, 1);
}

// --- Indra OCR (Linux, opcional) -----------------------------------------------

void OcrLocatorTests::indraReply_parsesLinesAndWords()
{
    const QByteArray json = R"({"ok":true,"lines":[
        {"text":"Archivo Editar","words":[{"text":"Archivo","box":[9.8,27.7,60.2,43.9]},
                                          {"text":"Editar","box":[72.8,27.7,114.2,43.9]}]},
        {"text":"","words":[{"text":"Guardar","box":[1000,10,1060,30]}]},
        {"text":"sin palabras","words":[]},
        {"text":"caja rota","words":[{"text":"x","box":[5,5,5,9]},{"text":"y","box":[1,2]}]}]})";
    QString err;
    const QList<OcrLine> lines = OcrEngine::parseIndraReply(json, &err);
    QVERIFY(err.isEmpty());
    QCOMPARE(lines.size(), 2);                 // líneas sin palabras válidas se descartan
    QCOMPARE(lines.at(0).text, QStringLiteral("Archivo Editar"));
    QCOMPARE(lines.at(0).words.size(), 2);
    // Hacia afuera: floor del origen, ceil del extremo.
    QCOMPARE(lines.at(0).words.at(0).rect, QRect(QPoint(9, 27), QSize(52, 17)));
    QCOMPARE(lines.at(1).text, QStringLiteral("Guardar"));   // texto vacío → de las palabras
    // Lo que devuelve sirve al localizador tal cual.
    const auto hit = OcrTextLocator::find(lines, QStringLiteral("Editar"));
    QVERIFY(hit.ok());
}

void OcrLocatorTests::indraReply_reportsErrors()
{
    QString err;
    QVERIFY(OcrEngine::parseIndraReply(R"({"ok":false,"error":"no se pudo leer"})", &err).isEmpty());
    QCOMPARE(err, QStringLiteral("no se pudo leer"));
    QVERIFY(OcrEngine::parseIndraReply("{roto", &err).isEmpty());
    QVERIFY(!err.isEmpty());
    QVERIFY(OcrEngine::parseIndraReply(R"({"ok":true,"lines":[]})", &err).isEmpty());
    QVERIFY(err.isEmpty());                   // leyó bien y no hay texto: no es error
}

void OcrLocatorTests::indraPythonPath_honorsEnvAndMissing()
{
#ifdef Q_OS_WIN
    QSKIP("Indra es sólo Linux");
#else
    QTemporaryDir dir;
    const QString fake = dir.filePath(QStringLiteral("python"));
    { QFile f(fake); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("#!/bin/sh\nexit 1\n"); }
    QFile::setPermissions(fake, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    qputenv("LLAMACODE_INDRA_PYTHON", fake.toUtf8());
    QCOMPARE(OcrEngine::indraPythonPath(), QFileInfo(fake).absoluteFilePath());
    QVERIFY(OcrEngine::available());
    qputenv("LLAMACODE_INDRA_PYTHON", dir.filePath(QStringLiteral("no-existe")).toUtf8());
    QVERIFY(OcrEngine::indraPythonPath().isEmpty());
    qputenv("LLAMACODE_INDRA_PYTHON", QByteArray());   // vacío = desactivado
    QVERIFY(OcrEngine::indraPythonPath().isEmpty());
#endif
}

static QImage guardarImage()
{
    QImage img(640, 160, QImage::Format_RGB32);
    img.fill(Qt::white);
    QPainter p(&img);
    QFont f(QStringLiteral("DejaVu Sans"));
    f.setPixelSize(48);
    p.setFont(f);
    p.setPen(Qt::black);
    p.drawText(img.rect(), Qt::AlignCenter, QStringLiteral("Guardar cambios"));
    return img;
}

// Punta a punta con el servidor real. Sólo si LC_INDRA_E2E_PYTHON apunta al venv
// de Indra (scripts/install-indra-ocr.sh): arranca el servidor residente, lee y
// mide la segunda lectura en caliente.
void OcrLocatorTests::indra_realServerReadsText()
{
#ifdef Q_OS_WIN
    QSKIP("Indra es sólo Linux");
#else
    const QByteArray python = qgetenv("LC_INDRA_E2E_PYTHON");
    if (python.isEmpty()) QSKIP("LC_INDRA_E2E_PYTHON no definido");
    qputenv("LLAMACODE_INDRA_PYTHON", python);
    QString err;
    QList<OcrLine> lines = OcrEngine::recognize(guardarImage(), &err);
    QVERIFY2(err.isEmpty(), qPrintable(err));
    QVERIFY(OcrTextLocator::find(lines, QStringLiteral("Guardar")).ok());
    QElapsedTimer t;
    t.start();
    lines = OcrEngine::recognize(guardarImage(), &err);
    QVERIFY(OcrTextLocator::find(lines, QStringLiteral("cambios")).ok());
    QVERIFY2(t.elapsed() < 1500, qPrintable(QString::number(t.elapsed())));
    qputenv("LLAMACODE_INDRA_PYTHON", QByteArray());
#endif
}

// Un "Python" que muere al arrancar (Indra mal instalado) no puede colgar el
// computer use 20 s por lectura: se detecta la muerte, se lee con Tesseract y la
// siguiente lectura ni lo intenta (backoff).
void OcrLocatorTests::indra_deadServerFallsBackFastAndBacksOff()
{
#ifdef Q_OS_WIN
    QSKIP("Indra es sólo Linux");
#else
    QTemporaryDir dir;
    const QString fake = dir.filePath(QStringLiteral("python"));
    { QFile f(fake); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("#!/bin/sh\nexit 1\n"); }
    QFile::setPermissions(fake, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    qputenv("LLAMACODE_INDRA_PYTHON", fake.toUtf8());
    QElapsedTimer t;
    t.start();
    QString err;
    QList<OcrLine> lines = OcrEngine::recognize(guardarImage(), &err);
    QVERIFY2(t.elapsed() < 5000, qPrintable(QString::number(t.elapsed())));
    const bool tesseract = !OcrEngine::languageTag().isEmpty();
    if (tesseract) QVERIFY(OcrTextLocator::find(lines, QStringLiteral("Guardar")).ok());
    else QVERIFY(!err.isEmpty());
    t.restart();
    OcrEngine::recognize(guardarImage(), &err);
    QVERIFY2(t.elapsed() < 3000, qPrintable(QString::number(t.elapsed())));   // backoff
    qputenv("LLAMACODE_INDRA_PYTHON", QByteArray());
#endif
}

QTEST_MAIN(OcrLocatorTests)
#include "test_ocr_locator.moc"
