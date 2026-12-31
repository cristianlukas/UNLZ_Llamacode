#pragma once
#include <QString>

// Extrae texto/markdown de documentos para inlinear al contexto del LLM.
//  - Texto plano / código  → lectura directa.
//  - PDF → sidecar Python (extract_doc.py): las tablas, con o sin bordes, salen como
//    tablas markdown. Sin el lector instalado, `pdftotext -layout`.
//  - Office / HTML / EPUB → el mismo sidecar, con markitdown.
//    Se instala con scripts/install-doc-reader.sh.
//  - Imágenes → "" (las maneja la visión/mmproj, no se extrae texto).
// Cache por md5 del CONTENIDO (ediciones invalidan). Cap de tamaño.
namespace DocumentExtractor {

// Devuelve markdown/texto, o "" si no aplica (imagen) o falla.
// Si err != nullptr se setea con el motivo del fallo (vacío si ok o n/a).
QString extract(const QString &path, QString *err = nullptr);

// ¿La extensión es de imagen? (se maneja por visión, no se extrae)
bool isImage(const QString &path);

// ¿La extensión es de un formato "rico" (pdf/office/epub/html) que NO se puede
// leer como texto plano y necesita el sidecar? Lo usa el indexador del RAG
// híbrido para decidir a qué archivos vale la pena pagarles la extracción.
bool isRich(const QString &path);

// El Python del lector: LLAMACODE_PYTHON, el entorno de install-doc-reader.sh o el del
// sistema. "" si no hay ninguno. Lo usa también StudIA para indexar.
QString python();

}  // namespace DocumentExtractor
