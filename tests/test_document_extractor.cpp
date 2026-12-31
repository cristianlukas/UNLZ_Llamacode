// Unit tests de DocumentExtractor (sin sidecar Python):
//   - isImage por extensión.
//   - extract de texto plano / código → lectura directa.
//   - imágenes → "" (las maneja visión).
//   - budget: documentos enormes se truncan con nota.
//   - formatos ricos, con un lector falso: caché por versión, avisos y respaldo con
//     pdftotext. Las tablas se prueban en tests/test_extract_doc.py.

#include <QtTest>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QThread>
#include "core/DocumentExtractor.h"

class DocExtractorTests : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void isImage_byExtension();
    void isRich_byExtension();
    void extract_plainText();
    void extract_codeFile();
    void extract_imageReturnsEmpty();
    void extract_truncatesHugeDoc();
    void rich_usesReaderAndCaches();
    void rich_oldCacheIsDropped();
    void rich_pdfFallsBackToPoppler();
    void rich_partialReadingIsNotCached();
    void rich_missingReaderSaysHowToInstall();

private:
    QString write(const QString &name, const QByteArray &data);
    QString fakePython(const QByteArray &body);
    QTemporaryDir m_dir;
};

QString DocExtractorTests::write(const QString &name, const QByteArray &data)
{
    const QString p = m_dir.filePath(name);
    QFile f(p);
    if (f.open(QIODevice::WriteOnly)) { f.write(data); f.close(); }
    return p;
}

void DocExtractorTests::isImage_byExtension()
{
    QVERIFY(DocumentExtractor::isImage("foto.PNG"));
    QVERIFY(DocumentExtractor::isImage("x.jpeg"));
    QVERIFY(!DocumentExtractor::isImage("notas.txt"));
}

// isRich decide a qué archivos el indexador del RAG híbrido le paga la extracción
// (include_docs). Código y texto plano NO son ricos: se leen directo.
void DocExtractorTests::isRich_byExtension()
{
    QVERIFY(DocumentExtractor::isRich("manual.PDF"));
    QVERIFY(DocumentExtractor::isRich("spec.docx"));
    QVERIFY(DocumentExtractor::isRich("hoja.xlsx"));
    QVERIFY(DocumentExtractor::isRich("pagina.html"));
    QVERIFY(!DocumentExtractor::isRich("main.cpp"));
    QVERIFY(!DocumentExtractor::isRich("notas.md"));
    QVERIFY(!DocumentExtractor::isRich("foto.png"));
}

void DocExtractorTests::extract_plainText()
{
    const QString p = write("notas.txt", "hola mundo\nsegunda linea");
    QString err;
    const QString out = DocumentExtractor::extract(p, &err);
    QCOMPARE(out, QStringLiteral("hola mundo\nsegunda linea"));
    QVERIFY(err.isEmpty());
}

void DocExtractorTests::extract_codeFile()
{
    const QString p = write("main.py", "def f():\n    return 42\n");
    const QString out = DocumentExtractor::extract(p);
    QVERIFY(out.contains("return 42"));
}

void DocExtractorTests::extract_imageReturnsEmpty()
{
    const QString p = write("img.png", QByteArray("\x89PNG\r\n", 6));
    QString err;
    const QString out = DocumentExtractor::extract(p, &err);
    QVERIFY(out.isEmpty());
}

void DocExtractorTests::extract_truncatesHugeDoc()
{
    const QString p = write("big.txt", QByteArray(300000, 'a'));  // > 240k cap
    const QString out = DocumentExtractor::extract(p);
    QVERIFY(out.size() < 300000);
    QVERIFY(out.contains("truncado"));
}

QString DocExtractorTests::fakePython(const QByteArray &body)
{
    static int n = 0;
    const QString p = write(QStringLiteral("py%1.sh").arg(++n), "#!/bin/sh\n" + body + "\n");
    QFile::setPermissions(p, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    qputenv("LLAMACODE_PYTHON", p.toLocal8Bit());
    return p;
}

// El script embebido llega al intérprete y la segunda lectura sale de la caché.
void DocExtractorTests::rich_usesReaderAndCaches()
{
#ifdef Q_OS_WIN
    QSKIP("lector falso en sh");
#endif
    const QString doc = write("a.docx", QByteArray("uno ") + QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
    fakePython("grep -q 'def borderless' \"$1\" && echo \"| leido | $(basename \"$2\") |\"");
    QCOMPARE(DocumentExtractor::extract(doc).trimmed(), QStringLiteral("| leido | a.docx |"));
    fakePython("echo otra");
    QCOMPARE(DocumentExtractor::extract(doc).trimmed(), QStringLiteral("| leido | a.docx |"));
}

// Lo leído con un lector anterior (clave sin versión) no se reutiliza.
void DocExtractorTests::rich_oldCacheIsDropped()
{
#ifdef Q_OS_WIN
    QSKIP("lector falso en sh");
#endif
    const QByteArray data = QByteArray("viejo ") + QByteArray::number(QDateTime::currentMSecsSinceEpoch());
    const QString doc = write("v.docx", data);
    const QString key = QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex());
    const QString path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                         + QStringLiteral("/doc_extract_cache.db");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("t"));
        db.setDatabaseName(path);
        QVERIFY(db.open());
        QSqlQuery q(db);
        QVERIFY(q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS doc_md (key TEXT PRIMARY KEY, md TEXT)")));
        QVERIFY(q.exec(QStringLiteral("INSERT OR REPLACE INTO doc_md VALUES('%1','tabla mal leida')").arg(key)));
    }
    fakePython("echo nuevo");
    QString text;
    // La conexión es por hilo: uno nuevo la abre de cero, como al arrancar la app.
    QThread *t = QThread::create([&] { text = DocumentExtractor::extract(doc); });
    t->start();
    QVERIFY(t->wait(20000));
    delete t;
    QCOMPARE(text.trimmed(), QStringLiteral("nuevo"));
    {
        QSqlDatabase db = QSqlDatabase::database(QStringLiteral("t"));
        QSqlQuery q(db);
        QVERIFY(q.exec(QStringLiteral("SELECT count(*) FROM doc_md WHERE key='%1'").arg(key)) && q.next());
        QCOMPARE(q.value(0).toInt(), 0);
    }
    QSqlDatabase::removeDatabase(QStringLiteral("t"));
}

// Sin lector instalado un PDF se lee igual, y al instalarlo no queda lo anterior.
void DocExtractorTests::rich_pdfFallsBackToPoppler()
{
#ifdef Q_OS_WIN
    QSKIP("lector falso en sh");
#endif
    const QString bin = m_dir.filePath("bin");
    QVERIFY(QDir().mkpath(bin));
    const QString tool = write("bin/pdftotext", "#!/bin/sh\n[ \"$1\" = -layout ] && echo 'Alem    10,50'\n");
    QFile::setPermissions(tool, QFile::ReadOwner | QFile::ExeOwner);
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", bin.toLocal8Bit() + ':' + oldPath);
    const QString doc = write("b.pdf", QByteArray("%PDF ") + QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
    fakePython("exit 2");
    QString err;
    const QString plain = DocumentExtractor::extract(doc, &err);
    fakePython("echo '| Alem | 10,50 |'");
    const QString table = DocumentExtractor::extract(doc);
    qputenv("PATH", oldPath);
    QCOMPARE(plain.trimmed(), QStringLiteral("Alem    10,50"));
    QVERIFY(err.isEmpty());
    QCOMPARE(table.trimmed(), QStringLiteral("| Alem | 10,50 |"));
}

// Con páginas escaneadas sin leer: el texto llega, pero al instalar el OCR se relee.
void DocExtractorTests::rich_partialReadingIsNotCached()
{
#ifdef Q_OS_WIN
    QSKIP("lector falso en sh");
#endif
    const QString doc = write("p.docx", QByteArray("parcial ") + QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
    fakePython("echo '[Sin leer: pagina 2]'; printf PARCIAL >&2");
    QVERIFY(DocumentExtractor::extract(doc).contains(QStringLiteral("Sin leer")));
    fakePython("echo completo");
    QCOMPARE(DocumentExtractor::extract(doc).trimmed(), QStringLiteral("completo"));
}

void DocExtractorTests::rich_missingReaderSaysHowToInstall()
{
#ifdef Q_OS_WIN
    QSKIP("lector falso en sh");
#endif
    fakePython("exit 2");
    QString err;
    QVERIFY(DocumentExtractor::extract(write("c.docx", "tres"), &err).isEmpty());
    QVERIFY2(err.contains("install-doc-reader.sh") && err.contains("markitdown"), qPrintable(err));
    qunsetenv("LLAMACODE_PYTHON");
}

QTEST_MAIN(DocExtractorTests)
#include "test_document_extractor.moc"
