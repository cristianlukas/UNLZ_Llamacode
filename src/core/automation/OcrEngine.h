#pragma once

#include "OcrTypes.h"

#include <QImage>
#include <QList>
#include <QString>

// OCR local vía Windows.Media.Ocr (WinRT) en Windows o Tesseract en Linux (o
// Indra OCR, si está instalado; ver indraPythonPath()).
//
// En Windows no agrega dependencias: usa el motor y los idiomas del sistema. En
// Linux Tesseract es una dependencia pequeña del sistema y también corre en CPU;
// sólo se usa para labels de UI, no como OCR fotográfico.
//
// Es un ÚLTIMO RECURSO dentro de la automatización: UIA (desktop_controls) ve el
// árbol real de controles y siempre es preferible. Esto es para donde UIA es
// ciego.
namespace OcrEngine {

// ¿Hay un motor OCR utilizable? Depende de que Windows tenga un idioma instalado
// o de que Linux tenga tesseract-ocr y spa/eng. Barato: cachea el resultado.
bool available();

// Idioma que se va a usar (BCP-47, ej "es-MX"), o "" si no hay motor. Para
// diagnosticar "¿por qué no lee mis botones en español?".
QString languageTag();

// Nombre legible del idioma del motor (ej "Español (México)"), o "" si no hay.
// Es lo que se muestra en la UI: "es-MX" no le dice nada a nadie.
QString languageName();

// Reconoce el texto de `image`. Los rects vuelven en PÍXELES DE LA IMAGEN — el
// llamador los traduce a pantalla (ver DesktopAutomationBackend::readText).
// Devuelve {} y setea `error` si no hay motor o falla el reconocimiento.
//
// Bloquea hasta terminar (decenas de ms para una pantalla): la API de WinRT es
// async y se la espera en un hilo MTA propio, porque bloquear la espera en el
// hilo STA de la GUI deadlockea.
QList<OcrLine> recognize(const QImage &image, QString *error = nullptr);

// Copia OPACA (alfa 255) con los mismos colores. Las capturas de ventana por
// GDI/PrintWindow traen el canal alfa en 0: como ARGB eran "transparentes" y el
// OCR (BGRA premultiplicado) las veía negras → desktop_read_text y
// desktop_click_text sobre una ventana no leían nada. Pura; independiente del
// motor (también la usa Linux).
QImage opaqueForOcr(const QImage &image);

// Cuánto agrandar la captura antes del OCR: 2 si entra en `maxDim`, si no 1.
// Windows.Media.Ocr a 1x no lee la UI a 100% (texto de ~12 px): sobre la
// Calculadora devolvía 4 renglones basura ("Oció')"); a 2x lee títulos, menús y
// botones. Los rects se devuelven divididos por el factor (píxeles de la imagen
// original), así que los llamadores no cambian. Pura.
int upscaleFactor(int width, int height, int maxDim);

// La captura que se le pasa a Tesseract: opaca, invertida si es oscura (temas
// oscuros: Tesseract espera texto oscuro sobre fondo claro) y agrandada con
// upscaleFactor. Medido sobre la Calculadora GTK4 de GNOME con tema oscuro: tal
// cual leía "€ ( ) mod n / 7 E 9" y perdía el 3; así lee "7 8 9 / 4 5 6 / 1 2 3 / 0".
// *factor recibe el agrandado para devolver los rects en la escala original. Pura.
QImage prepareForTesseract(const QImage &image, int *factor);

// --- Indra OCR (Linux, opcional) -------------------------------------------
// Si está instalado (scripts/install-indra-ocr.sh), recognize() lo usa ANTES que
// Tesseract: medido sobre apps GTK reales ubica 47% de los controles vs 34% y
// tarda ~40 ms vs ~200 ms por captura (docs/pruebas-ia-local.md). Corre como un
// servidor residente (tools/ocr/indra_ocr_server.py) en un socket Unix; ante
// cualquier falla se cae a Tesseract y no se reintenta por unos minutos.

// Python del venv de Indra, o "" si no está instalado. LLAMACODE_INDRA_PYTHON
// lo fuerza (vacío o inexistente = desactivado); si no,
// $XDG_DATA_HOME/llamacode/indra-ocr/venv/bin/python.
QString indraPythonPath();

// Respuesta del servidor ({"ok":true,"lines":[{"text","words":[{"text","box"}]}]})
// → líneas con rects en píxeles de la imagen (x0/y0 hacia abajo, x1/y1 hacia
// arriba, para no achicar la caja). `ok`=false o JSON roto: {} y `error`. Pura.
QList<OcrLine> parseIndraReply(const QByteArray &json, QString *error = nullptr);

}   // namespace OcrEngine
