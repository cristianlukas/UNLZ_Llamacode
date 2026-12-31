#include "DocumentExtractor.h"

#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QStandardPaths>
#include <QCryptographicHash>
#include <QProcess>
#include <QThread>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>

namespace {

// Tope de caracteres que se inlinean al contexto (presupuesto). Documentos más
// grandes se truncan con una nota.
constexpr int kMaxChars = 240000;

const QSet<QString> &imageExts()
{
    static const QSet<QString> s = {
        QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
        QStringLiteral("gif"), QStringLiteral("bmp"), QStringLiteral("webp"),
        QStringLiteral("tif"), QStringLiteral("tiff")
    };
    return s;
}

// Formatos "ricos" que requieren parser → sidecar markitdown.
const QSet<QString> &richExts()
{
    static const QSet<QString> s = {
        QStringLiteral("pdf"),
        QStringLiteral("docx"), QStringLiteral("doc"),
        QStringLiteral("xlsx"), QStringLiteral("xls"),
        QStringLiteral("pptx"), QStringLiteral("ppt"),
        QStringLiteral("odt"),  QStringLiteral("ods"), QStringLiteral("odp"),
        QStringLiteral("rtf"),  QStringLiteral("epub"),
        QStringLiteral("html"), QStringLiteral("htm")
    };
    return s;
}

// Lector en Python (extract_doc.py, embebido como recurso). Se escribe a disco y se
// corre aparte; imprime el markdown a stdout.
const QByteArray &extractScript()
{
    static const QByteArray script = [] {
        QFile f(QStringLiteral(":/src/core/extract_doc.py"));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }();
    return script;
}

QString appDataDir()
{
    const QString d = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir().mkpath(d);
    return d;
}

// Entorno propio que crea scripts/install-doc-reader.sh. En Ubuntu el Python del
// sistema no deja instalar paquetes, así que sin esto no se leía ningún PDF.
QString readerVenv()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
           + QStringLiteral("/llamacode/docreader/venv");
}

// Se resuelve en cada lectura: así una instalación nueva se usa sin reiniciar.
QString pythonExe()
{
    const QString env = QString::fromLocal8Bit(qgetenv("LLAMACODE_PYTHON"));
    if (!env.isEmpty() && QFileInfo::exists(env)) return env;
#ifdef Q_OS_WIN
    const QString own = readerVenv() + QStringLiteral("/Scripts/python.exe");
#else
    const QString own = readerVenv() + QStringLiteral("/bin/python");
#endif
    if (QFileInfo(own).isExecutable()) return own;
    for (const QString &cand : {QStringLiteral("python"), QStringLiteral("python3"),
                                QStringLiteral("py")}) {
        const QString p = QStandardPaths::findExecutable(cand);
        if (!p.isEmpty()) return p;
    }
    return {};
}

QString installHint()
{
    const QString packages = QStringLiteral("\"markitdown[pdf,docx,pptx,xlsx,xls]\" pdfplumber");
#ifdef Q_OS_WIN
    return QStringLiteral("falta el lector de documentos; instalalo con: pip install %1").arg(packages);
#else
    return QStringLiteral("falta el lector de documentos; instalalo con scripts/install-doc-reader.sh, "
                          "o con: python3 -m venv '%1' && '%1/bin/pip' install %2")
        .arg(readerVenv(), packages);
#endif
}

// Respaldo sin Python para PDF: poppler conserva la posición de las columnas, así
// que las tablas se entienden aunque no salgan como tabla.
QString popplerText(const QString &path)
{
    const QString exe = QStandardPaths::findExecutable(QStringLiteral("pdftotext"));
    if (exe.isEmpty()) return {};
    QProcess pc;
    pc.start(exe, {QStringLiteral("-layout"), QStringLiteral("-enc"), QStringLiteral("UTF-8"),
                   QFileInfo(path).absoluteFilePath(), QStringLiteral("-")});
    if (!pc.waitForFinished(60000)) {
        pc.kill();
        pc.waitForFinished(2000);
        return {};
    }
    if (pc.exitStatus() != QProcess::NormalExit || pc.exitCode() != 0) return {};
    return QString::fromUtf8(pc.readAllStandardOutput());
}

// Escribe el script embebido a AppLocalData una vez (idempotente).
QString ensureScript()
{
    const QString path = appDataDir() + QStringLiteral("/extract_doc.py");
    QFile f(path);
    const QByteArray &want = extractScript();
    bool needWrite = true;
    if (f.exists() && f.open(QIODevice::ReadOnly)) {
        needWrite = (f.readAll() != want);
        f.close();
    }
    if (needWrite && f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(want);
        f.close();
    }
    return path;
}

QString budget(const QString &s)
{
    if (s.size() <= kMaxChars) return s;
    return s.left(kMaxChars) +
           QStringLiteral("\n\n[... documento truncado a %1 caracteres ...]").arg(kMaxChars);
}

// Lectura de texto plano. Si tiene bytes nulos → binario → "".
QString readPlain(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QByteArray raw = f.read(4 * 1024 * 1024);  // cap 4MB
    if (raw.contains('\0')) return {};
    return QString::fromUtf8(raw);
}

QByteArray fileMd5(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash h(QCryptographicHash::Md5);
    if (!h.addData(&f)) return {};
    return h.result().toHex();
}

// Si cambia el lector, lo guardado con el anterior se vuelve a leer.
QByteArray readerVersion()
{
    static const QByteArray v = ":" + QCryptographicHash::hash(
        extractScript(), QCryptographicHash::Md5).toHex().left(8);
    return v;
}

// Conexión de cache per-thread (markitdown puede correr en worker o main).
QSqlDatabase cacheDb()
{
    const QString conn = QStringLiteral("doc_extract_%1")
                             .arg(reinterpret_cast<quintptr>(QThread::currentThreadId()));
    if (QSqlDatabase::contains(conn)) return QSqlDatabase::database(conn);
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
    db.setDatabaseName(appDataDir() + QStringLiteral("/doc_extract_cache.db"));
    if (db.open()) {
        QSqlQuery q(db);
        q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS doc_md ("
                              "key TEXT PRIMARY KEY, md TEXT)"));
        // Lecturas hechas con una versión anterior del lector: ya no sirven.
        q.prepare(QStringLiteral("DELETE FROM doc_md WHERE key NOT LIKE ?"));
        q.addBindValue(QLatin1Char('%') + QString::fromLatin1(readerVersion()));
        q.exec();
    }
    return db;
}

QString cacheGet(const QByteArray &key)
{
    if (key.isEmpty()) return {};
    QSqlDatabase db = cacheDb();
    if (!db.isOpen()) return {};
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT md FROM doc_md WHERE key=?"));
    q.addBindValue(QString::fromLatin1(key));
    if (q.exec() && q.next()) return q.value(0).toString();
    return {};
}

void cachePut(const QByteArray &key, const QString &md)
{
    if (key.isEmpty()) return;
    QSqlDatabase db = cacheDb();
    if (!db.isOpen()) return;
    QSqlQuery q(db);
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO doc_md(key, md) VALUES(?, ?)"));
    q.addBindValue(QString::fromLatin1(key));
    q.addBindValue(md);
    q.exec();
}

// Corre el lector en Python. Devuelve "" y el motivo si no pudo. partial: quedaron
// páginas escaneadas sin leer (el texto lo avisa).
QString runReader(const QString &path, QString *why, bool *partial)
{
    const QString py = pythonExe();
    if (py.isEmpty()) {
        *why = installHint();
        return {};
    }
    QProcess pc;
    pc.start(py, {ensureScript(), QFileInfo(path).absoluteFilePath()});
    if (!pc.waitForStarted(10000)) {
        *why = QStringLiteral("no se pudo iniciar Python");
        return {};
    }
    // Documentos grandes: hasta 120s (el lector corta solo a los 90).
    if (!pc.waitForFinished(120000)) {
        pc.kill();
        pc.waitForFinished(2000);
        *why = QStringLiteral("la extracción tardó demasiado");
        return {};
    }
    if (pc.exitStatus() != QProcess::NormalExit) {
        *why = QStringLiteral("la extracción se interrumpió");
        return {};
    }
    const QString stderrTxt = QString::fromUtf8(pc.readAllStandardError()).trimmed();
    if (pc.exitCode() == 2) {
        *why = installHint();
        return {};
    }
    if (pc.exitCode() != 0) {
        *why = stderrTxt.isEmpty() ? QStringLiteral("fallo de extracción") : stderrTxt.right(500);
        return {};
    }
    *partial = stderrTxt.contains(QLatin1String("PARCIAL"));
    const QString text = QString::fromUtf8(pc.readAllStandardOutput());
    if (text.trimmed().isEmpty())
        *why = QStringLiteral("sin texto extraíble");
    return text;
}

// Extrae un documento rico: lector en Python y, si falta, poppler para los PDF.
QString extractRich(const QString &path, QString *err)
{
    QByteArray key = fileMd5(path);
    if (!key.isEmpty()) key += readerVersion();
    const QString hit = cacheGet(key);
    if (!hit.isEmpty()) return hit;

    QString why;
    bool partial = false;
    const QString md = runReader(path, &why, &partial);
    if (!md.trimmed().isEmpty()) {
        const QString out = budget(md);
        // Al instalar el OCR tiene que volver a leerse.
        if (!partial) cachePut(key, out);
        return out;
    }
    if (QFileInfo(path).suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0) {
        // Sin caché: al instalar el lector tiene que volver a leerse bien.
        const QString plain = popplerText(path);
        if (!plain.trimmed().isEmpty()) {
            qWarning("DocumentExtractor: PDF leído con pdftotext (%s)", qPrintable(why));
            return budget(plain);
        }
    }
    if (err) *err = why;
    return {};
}

}  // namespace

namespace DocumentExtractor {

QString python() { return pythonExe(); }

bool isImage(const QString &path)
{
    return imageExts().contains(QFileInfo(path).suffix().toLower());
}

bool isRich(const QString &path)
{
    return richExts().contains(QFileInfo(path).suffix().toLower());
}

QString extract(const QString &path, QString *err)
{
    if (err) err->clear();
    const QString ext = QFileInfo(path).suffix().toLower();

    if (imageExts().contains(ext))
        return {};  // visión, no se extrae texto

    if (richExts().contains(ext))
        return extractRich(path, err);

    // Texto plano / código: lectura directa.
    const QString t = readPlain(path);
    if (!t.isEmpty())
        return budget(t);

    // Vacío o binario desconocido → intentar markitdown como fallback.
    return extractRich(path, err);
}

}  // namespace DocumentExtractor
