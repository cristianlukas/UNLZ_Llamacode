#include "ProactiveLocalSources.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QQueue>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace ProactiveLocalSources {
namespace {
constexpr int kMaxFiles = 5000;
constexpr int kMaxDirectories = 2000;
constexpr int kMaxDepth = 12;
constexpr qint64 kPollIntervalMs = 5LL * 60 * 1000;
constexpr qint64 kFreshnessThresholdMs = 15LL * 60 * 1000;
const QString kSourcePrefix = QStringLiteral("local-files:");

struct PendingDirectory {
    QString path;
    int depth = 0;
};

struct FileFingerprint {
    QString relativePath;
    qint64 size = 0;
    qint64 modifiedAtMs = 0;
};

bool ignoredDirectory(const QString &name)
{
    static const QSet<QString> ignored{
        QStringLiteral(".git"), QStringLiteral(".hg"), QStringLiteral(".svn"),
        QStringLiteral("node_modules"), QStringLiteral("build"),
        QStringLiteral("build_debug"), QStringLiteral("build_release"),
        QStringLiteral("dist"), QStringLiteral("target"),
        QStringLiteral(".cache"), QStringLiteral(".venv"), QStringLiteral("venv")};
    return ignored.contains(name.toLower());
}

QString cursorKey(const QString &responsibilityId, const QString &sourceId)
{
    return responsibilityId + QLatin1Char('\n') + sourceId;
}

QVariantMap failedPoll(const QVariantMap &grant, const QString &error)
{
    return {{QStringLiteral("responsibilityId"), grant.value(QStringLiteral("responsibilityId"))},
            {QStringLiteral("sourceId"), grant.value(QStringLiteral("sourceId"))},
            {QStringLiteral("accountId"), QStringLiteral("local")},
            {QStringLiteral("resourceId"), grant.value(QStringLiteral("resourceId"))},
            {QStringLiteral("ok"), false}, {QStringLiteral("error"), error.left(96)}};
}

QString makeCursor(const QString &digest, int fileCount)
{
    return QStringLiteral("v1:%1:%2").arg(digest).arg(fileCount);
}

bool parseCursor(const QString &value, QString *digest, int *fileCount)
{
    static const QRegularExpression pattern(QStringLiteral("^v1:([0-9a-f]{64}):([0-9]{1,5})$"));
    const QRegularExpressionMatch match = pattern.match(value);
    if (!match.hasMatch()) return false;
    bool countOk = false;
    const int count = match.captured(2).toInt(&countOk);
    if (!countOk || count < 0 || count > kMaxFiles) return false;
    if (digest) *digest = match.captured(1);
    if (fileCount) *fileCount = count;
    return true;
}
} // namespace

QString sourceIdForDirectory(const QString &canonicalDirectory)
{
    const QString path = canonicalDirectory.trimmed();
    if (path.isEmpty()) return {};
    const QByteArray digest = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256)
                                  .toHex().left(32);
    return kSourcePrefix + QString::fromLatin1(digest);
}

QVariantMap scanDirectorySnapshot(const QString &rawDirectory)
{
    const QFileInfo rootInfo(rawDirectory);
    const QString root = rootInfo.canonicalFilePath();
    if (!rootInfo.isDir() || !rootInfo.isReadable() || root.isEmpty()
        || QDir::cleanPath(rawDirectory) != QDir::cleanPath(root) || QDir(root).isRoot())
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("directory_unavailable")}};

    QQueue<PendingDirectory> pending;
    pending.enqueue({root, 0});
    QVector<FileFingerprint> files;
    int directories = 0;
    while (!pending.isEmpty()) {
        const PendingDirectory current = pending.dequeue();
        QDir directory(current.path);
        if (!directory.isReadable())
            return {{QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("directory_not_readable")}};
        const QFileInfoList entries = directory.entryInfoList(
            QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System
                | QDir::NoSymLinks,
            QDir::Name | QDir::DirsFirst);
        for (const QFileInfo &entry : entries) {
            if (entry.isSymLink()) continue;
            if (entry.isDir()) {
                if (ignoredDirectory(entry.fileName())) continue;
                if (current.depth >= kMaxDepth || ++directories > kMaxDirectories)
                    return {{QStringLiteral("ok"), false},
                            {QStringLiteral("error"), QStringLiteral("directory_scan_limit")}};
                pending.enqueue({entry.absoluteFilePath(), current.depth + 1});
                continue;
            }
            if (!entry.isFile()) continue;
            if (files.size() >= kMaxFiles)
                return {{QStringLiteral("ok"), false},
                        {QStringLiteral("error"), QStringLiteral("file_scan_limit")}};
            files.append({QDir(root).relativeFilePath(entry.absoluteFilePath()),
                          entry.size(), entry.lastModified().toMSecsSinceEpoch()});
        }
    }

    std::sort(files.begin(), files.end(), [](const FileFingerprint &left,
                                             const FileFingerprint &right) {
        return left.relativePath < right.relativePath;
    });
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const FileFingerprint &file : files) {
        const QByteArray path = file.relativePath.toUtf8();
        hash.addData(QByteArray::number(path.size()));
        hash.addData(QByteArrayLiteral(":"));
        hash.addData(path);
        hash.addData(QByteArrayLiteral(":"));
        hash.addData(QByteArray::number(file.size));
        hash.addData(QByteArrayLiteral(":"));
        hash.addData(QByteArray::number(file.modifiedAtMs));
        hash.addData(QByteArrayLiteral("\n"));
    }
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("digest"), QString::fromLatin1(hash.result().toHex())},
            {QStringLiteral("fileCount"), files.size()}};
}

QVariantMap poll(const QVariantList &grants, const QHash<QString, QString> &cursors,
                 const QDateTime &nowUtc)
{
    return pollUsingScanner(grants, cursors, nowUtc, scanDirectorySnapshot);
}

QVariantMap pollUsingScanner(const QVariantList &grants,
                             const QHash<QString, QString> &cursors,
                             const QDateTime &rawNowUtc,
                             const DirectoryScanner &scanner)
{
    QVariantList events;
    QVariantList polls;
    if (!rawNowUtc.isValid() || !scanner)
        return {{QStringLiteral("events"), events}, {QStringLiteral("polls"), polls}};
    const QDateTime nowUtc = rawNowUtc.toUTC();
    QHash<QString, QVariantMap> scanCache;
    QSet<QString> visited;
    for (const QVariant &value : grants) {
        const QVariantMap grant = value.toMap();
        const QString sourceId = grant.value(QStringLiteral("sourceId")).toString();
        const QString responsibilityId = grant.value(QStringLiteral("responsibilityId")).toString();
        const QString resourceId = grant.value(QStringLiteral("resourceId")).toString();
        const QFileInfo directory(resourceId);
        const QString canonical = directory.canonicalFilePath();
        const QString visitKey = cursorKey(responsibilityId, sourceId);
        if (visited.contains(visitKey)) continue;
        visited.insert(visitKey);
        if (responsibilityId.isEmpty() || !grant.value(QStringLiteral("enabled")).toBool()
            || !grant.value(QStringLiteral("authorized")).toBool()
            || grant.value(QStringLiteral("type")).toString() != QLatin1String("local_files")
            || grant.value(QStringLiteral("accountId")).toString() != QLatin1String("local")
            || canonical.isEmpty() || canonical != resourceId
            || sourceId != sourceIdForDirectory(canonical)) {
            polls.append(failedPoll(grant, QStringLiteral("invalid_source_grant")));
            continue;
        }

        QVariantMap snapshot = scanCache.value(canonical);
        if (snapshot.isEmpty()) {
            snapshot = scanner(canonical);
            scanCache.insert(canonical, snapshot);
        }
        if (!snapshot.value(QStringLiteral("ok")).toBool()) {
            polls.append(failedPoll(grant,
                snapshot.value(QStringLiteral("error"), QStringLiteral("scan_failed")).toString()));
            continue;
        }
        const QString digest = snapshot.value(QStringLiteral("digest")).toString();
        bool fileCountOk = false;
        const int fileCount = snapshot.value(QStringLiteral("fileCount")).toInt(&fileCountOk);
        if (!QRegularExpression(QStringLiteral("^[0-9a-f]{64}$")).match(digest).hasMatch()
            || !fileCountOk || fileCount < 0 || fileCount > kMaxFiles) {
            polls.append(failedPoll(grant, QStringLiteral("invalid_snapshot")));
            continue;
        }

        const QString nextCursor = makeCursor(digest, fileCount);
        QString previousDigest;
        int previousCount = 0;
        const QString previousCursor = cursors.value(cursorKey(responsibilityId, sourceId));
        const bool hasBaseline = parseCursor(previousCursor, &previousDigest, &previousCount);
        if (hasBaseline && previousCursor != nextCursor) {
            const QString folderName = directory.fileName().isEmpty()
                ? QStringLiteral("carpeta autorizada") : directory.fileName().left(120);
            events.append(QVariantMap{
                {QStringLiteral("sourceId"), sourceId},
                {QStringLiteral("accountId"), QStringLiteral("local")},
                {QStringLiteral("resourceId"), resourceId},
                {QStringLiteral("sourceVersion"), digest},
                {QStringLiteral("dedupeKey"), QStringLiteral("files:%1").arg(digest)},
                {QStringLiteral("occurredAtUtc"), nowUtc.toString(Qt::ISODateWithMs)},
                {QStringLiteral("kind"), QStringLiteral("local.files_changed")},
                {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
                {QStringLiteral("evidence"), QVariantMap{
                     {QStringLiteral("title"), QStringLiteral("Cambios en %1").arg(folderName)},
                     {QStringLiteral("summary"), QStringLiteral(
                          "Cambió la instantánea de metadatos de archivos autorizados; "
                          "se contabilizan %1 archivos (antes %2). No se leyó el contenido.")
                          .arg(fileCount).arg(previousCount)},
                     {QStringLiteral("sourceLabel"), QStringLiteral("Carpeta local autorizada")}}}});
        }
        polls.append(QVariantMap{
            {QStringLiteral("responsibilityId"), responsibilityId},
            {QStringLiteral("sourceId"), sourceId},
            {QStringLiteral("accountId"), QStringLiteral("local")},
            {QStringLiteral("resourceId"), resourceId},
            {QStringLiteral("ok"), true},
            {QStringLiteral("cursor"), nextCursor},
            {QStringLiteral("lastSuccessUtc"), nowUtc.toString(Qt::ISODateWithMs)},
            {QStringLiteral("pollIntervalMs"), kPollIntervalMs}});
    }
    return {{QStringLiteral("events"), events}, {QStringLiteral("polls"), polls}};
}

} // namespace ProactiveLocalSources
