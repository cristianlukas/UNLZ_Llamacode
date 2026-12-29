#include "ProactiveTechnicalSources.h"

#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

namespace ProactiveTechnicalSources {
namespace {

constexpr auto kSourcePrefix = "github-release:";
constexpr auto kPublicAccount = "public-github";
constexpr auto kNoReleaseCursor = "no-published-release";

QVariantMap fetchLatestRelease(QNetworkAccessManager &network, const QString &repository)
{
    const QString normalized = normalizedRepository(repository);
    if (normalized.isEmpty())
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("invalid_repository")}};

    QUrl url;
    url.setScheme(QStringLiteral("https"));
    url.setHost(QStringLiteral("api.github.com"));
    url.setPath(QStringLiteral("/repos/%1/releases").arg(normalized));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("per_page"), QStringLiteral("10"));
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("LlamaCode-INJI/1.0"));
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);

    QNetworkReply *reply = network.get(request);
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    bool timedOut = false;
    bool oversized = false;
    QObject::connect(&timeout, &QTimer::timeout, &loop, [&]() {
        timedOut = true;
        reply->abort();
    });
    QObject::connect(reply, &QNetworkReply::readyRead, &loop, [&]() {
        if (reply->bytesAvailable() > 512 * 1024) {
            oversized = true;
            reply->abort();
        }
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timeout.start(5000);
    loop.exec();
    timeout.stop();

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray body = reply->readAll();
    const QNetworkReply::NetworkError networkError = reply->error();
    reply->deleteLater();
    if (oversized)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("invalid_response")}};
    if (timedOut)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("request_timeout")}};
    if (status == 404)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("resource_not_found")}};
    if (status == 403 || status == 429)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("rate_limited")}};
    if (networkError != QNetworkReply::NoError)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("network_unavailable")}};
    if (status < 200 || status >= 300)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("service_unavailable")}};

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(body, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isArray())
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("invalid_response")}};
    QJsonObject release;
    for (const QJsonValue &value : document.array()) {
        const QJsonObject candidate = value.toObject();
        if (!candidate.value(QStringLiteral("draft")).toBool()
            && !candidate.value(QStringLiteral("prerelease")).toBool()) {
            release = candidate;
            break;
        }
    }
    if (release.isEmpty())
        return {{QStringLiteral("ok"), true},
                {QStringLiteral("noRelease"), true}};
    const QString id = release.value(QStringLiteral("id")).toVariant().toString().trimmed();
    const QString tag = release.value(QStringLiteral("tag_name")).toString().trimmed();
    const QString htmlUrl = release.value(QStringLiteral("html_url")).toString().trimmed();
    const QString publishedAt = release.value(QStringLiteral("published_at")).toString().trimmed();
    if (id.isEmpty() || tag.isEmpty() || !QDateTime::fromString(publishedAt, Qt::ISODate).isValid())
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("invalid_response")}};
    QUrl releaseUrl(htmlUrl);
    if (!releaseUrl.isValid() || releaseUrl.scheme() != QLatin1String("https")
        || releaseUrl.host().compare(QLatin1String("github.com"), Qt::CaseInsensitive) != 0
        || !releaseUrl.userInfo().isEmpty()
        || !releaseUrl.path().toLower().startsWith(
            QStringLiteral("/%1/releases/tag/").arg(normalized).toLower()))
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("invalid_response")}};

    return {{QStringLiteral("ok"), true},
            {QStringLiteral("id"), id},
            {QStringLiteral("tag"), tag.left(256)},
            {QStringLiteral("name"), release.value(QStringLiteral("name")).toString().trimmed().left(240)},
            {QStringLiteral("body"), release.value(QStringLiteral("body")).toString().trimmed().left(2048)},
            {QStringLiteral("publishedAt"), publishedAt},
            {QStringLiteral("htmlUrl"), releaseUrl.toString(QUrl::FullyEncoded)}};
}

QVariantMap failedPoll(const QVariantMap &grant, const QString &error)
{
    return {{QStringLiteral("sourceId"), grant.value(QStringLiteral("sourceId"))},
            {QStringLiteral("accountId"), grant.value(QStringLiteral("accountId"))},
            {QStringLiteral("resourceId"), grant.value(QStringLiteral("resourceId"))},
            {QStringLiteral("ok"), false},
            {QStringLiteral("error"), error}};
}

} // namespace

QString normalizedRepository(const QString &repository)
{
    const QString candidate = repository.trimmed();
    static const QRegularExpression pattern(
        QStringLiteral("^[A-Za-z0-9_.-]{1,39}/[A-Za-z0-9_.-]{1,100}$"));
    if (!pattern.match(candidate).hasMatch() || candidate.contains(QStringLiteral("..")))
        return {};
    return candidate.toLower();
}

QVariantMap poll(const QVariantList &grants, const QHash<QString, QString> &cursors,
                 const QDateTime &nowUtc)
{
    QNetworkAccessManager network;
    return pollUsingFetcher(grants, cursors, nowUtc,
                            [&network](const QString &repository) {
        return fetchLatestRelease(network, repository);
    });
}

QVariantMap pollUsingFetcher(const QVariantList &grants,
                             const QHash<QString, QString> &cursors,
                             const QDateTime &nowUtc,
                             const ReleaseFetcher &fetcher)
{
    QVariantList events;
    QVariantList polls;
    if (!nowUtc.isValid() || !fetcher)
        return {{QStringLiteral("events"), events}, {QStringLiteral("polls"), polls}};

    QSet<QString> visited;
    for (const QVariant &value : grants) {
        const QVariantMap grant = value.toMap();
        const QString repository = normalizedRepository(
            grant.value(QStringLiteral("resourceId")).toString());
        const QString sourceId = grant.value(QStringLiteral("sourceId")).toString();
        if (!grant.value(QStringLiteral("enabled")).toBool()
            || !grant.value(QStringLiteral("authorized")).toBool()
            || grant.value(QStringLiteral("accountId")).toString() != QLatin1String(kPublicAccount)
            || repository.isEmpty()
            || sourceId != QLatin1String(kSourcePrefix) + repository)
            continue;
        if (visited.contains(sourceId)) continue;
        visited.insert(sourceId);

        const QVariantMap release = fetcher(repository);
        if (!release.value(QStringLiteral("ok")).toBool()) {
            polls.append(failedPoll(grant,
                release.value(QStringLiteral("error"), QStringLiteral("request_failed")).toString()));
            continue;
        }
        const QString currentCursor = cursors.value(sourceId);
        if (release.value(QStringLiteral("noRelease")).toBool()) {
            polls.append(QVariantMap{
                {QStringLiteral("sourceId"), sourceId},
                {QStringLiteral("accountId"), QString::fromLatin1(kPublicAccount)},
                {QStringLiteral("resourceId"), repository},
                {QStringLiteral("ok"), true},
                {QStringLiteral("cursor"), currentCursor.isEmpty()
                     ? QString::fromLatin1(kNoReleaseCursor) : currentCursor},
                {QStringLiteral("lastSuccessUtc"), nowUtc.toUTC().toString(Qt::ISODateWithMs)}});
            continue;
        }

        const QString id = release.value(QStringLiteral("id")).toString().trimmed();
        const QString tag = release.value(QStringLiteral("tag")).toString().trimmed();
        const QString name = release.value(QStringLiteral("name")).toString().trimmed();
        const QString body = release.value(QStringLiteral("body")).toString().trimmed();
        const QString publishedAt = release.value(QStringLiteral("publishedAt")).toString().trimmed();
        const QString htmlUrl = release.value(QStringLiteral("htmlUrl")).toString().trimmed();
        const QString nextCursor = QStringLiteral("release:%1:%2").arg(id, tag);
        QUrl releaseUrl(htmlUrl);
        const bool validRelease = !id.isEmpty() && !tag.isEmpty()
            && QDateTime::fromString(publishedAt, Qt::ISODate).isValid()
            && releaseUrl.isValid() && releaseUrl.scheme() == QLatin1String("https")
            && releaseUrl.host().compare(QLatin1String("github.com"), Qt::CaseInsensitive) == 0
            && releaseUrl.userInfo().isEmpty()
            && (releaseUrl.port(-1) == -1 || releaseUrl.port(-1) == 443)
            && releaseUrl.path().toLower().startsWith(
                QStringLiteral("/%1/releases/tag/").arg(repository).toLower());
        if (!validRelease) {
            polls.append(failedPoll(grant, QStringLiteral("invalid_response")));
            continue;
        }

        const QString newVersion = QStringLiteral("release:") + id + QLatin1Char(':') + tag;
        const bool hasBaseline = !currentCursor.isEmpty();
        if (hasBaseline && currentCursor != nextCursor) {
            const QString releaseName = name.isEmpty() ? tag : name;
            const QString summary = QStringLiteral(
                "Se publicó %1 (%2) en %3. Notas de versión: %4")
                .arg(releaseName.left(240), tag.left(256), repository,
                     body.isEmpty() ? QStringLiteral("sin notas publicadas") : body.left(2048));
            events.append(QVariantMap{
                {QStringLiteral("sourceId"), sourceId},
                {QStringLiteral("accountId"), QString::fromLatin1(kPublicAccount)},
                {QStringLiteral("resourceId"), repository},
                {QStringLiteral("sourceVersion"), newVersion},
                {QStringLiteral("dedupeKey"), QStringLiteral("github-release:%1").arg(id)},
                {QStringLiteral("occurredAtUtc"), publishedAt},
                {QStringLiteral("kind"), QStringLiteral("github.release_published")},
                {QStringLiteral("actionClass"), QStringLiteral("local_analysis")},
                {QStringLiteral("evidence"), QVariantMap{
                     {QStringLiteral("title"), QStringLiteral("%1 · %2").arg(repository, releaseName).left(160)},
                     {QStringLiteral("summary"), summary.left(4096)},
                     {QStringLiteral("uri"), releaseUrl.toString(QUrl::FullyEncoded)},
                     {QStringLiteral("sourceLabel"), QStringLiteral("GitHub Releases · %1").arg(repository)},
                     {QStringLiteral("releaseId"), id},
                     {QStringLiteral("tag"), tag.left(256)},
                     {QStringLiteral("contentTrust"), QStringLiteral("external_untrusted")}}}});
        }
        polls.append(QVariantMap{
            {QStringLiteral("sourceId"), sourceId},
            {QStringLiteral("accountId"), QString::fromLatin1(kPublicAccount)},
            {QStringLiteral("resourceId"), repository},
            {QStringLiteral("ok"), true},
            {QStringLiteral("cursor"), nextCursor},
            {QStringLiteral("lastSuccessUtc"), nowUtc.toUTC().toString(Qt::ISODateWithMs)}});
    }
    return {{QStringLiteral("events"), events}, {QStringLiteral("polls"), polls}};
}

} // namespace ProactiveTechnicalSources
