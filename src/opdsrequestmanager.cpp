#include "opdsrequestmanager.h"
#include "useragent.h"

#include <cstdlib>

namespace
{

const QString DEFAULT_CATALOG_HOST = QStringLiteral("opds.nightly.library.kiwix.org");

QString catalogUrlFromHostAndPort(const QString& host, int port)
{
    QString url = QStringLiteral("%1://%2")
        .arg(port == 443 ? QStringLiteral("https") : QStringLiteral("http"), host);
    if (port != 443) {
        url += QStringLiteral(":%1").arg(port);
    }
    return url;
}

bool isValidCatalogUrl(const QString& catalogUrl)
{
    const QUrl url(catalogUrl);
    const QString scheme = url.scheme().toLower();
    return url.isValid()
        && (scheme == QStringLiteral("http") || scheme == QStringLiteral("https"))
        && !url.host().isEmpty();
}

QUrl catalogApiUrl(const QString& catalogUrl, const QString& version,
                   const QString& path, const QUrlQuery& query)
{
    QUrl url(catalogUrl);
    QString basePath = url.path();
    while (basePath.endsWith(QLatin1Char('/'))) {
        basePath.chop(1);
    }
    url.setPath(basePath + QStringLiteral("/catalog/") + version + path);
    url.setQuery(query);
    return url;
}

QString replyContent(QNetworkReply* reply)
{
    QString content;
    if (reply->error() != QNetworkReply::OperationCanceledError) {
        content = reply->readAll().data();
    }
    reply->deleteLater();
    return content;
}

} // unnamed namespace

OpdsRequestManager::OpdsRequestManager()
{
}

QString OpdsRequestManager::getDefaultCatalogUrl()
{
    // TODO: switch back to "https://opds.library.kiwix.org" before the release
    // (the /catalog/v3 feeds are only served by the nightly catalog yet)
    return QStringLiteral("https://") + DEFAULT_CATALOG_HOST;
}

QStringList OpdsRequestManager::getEffectiveCatalogUrls(const QStringList& catalogUrls)
{
    const char* const envHost = getenv("KIWIX_CATALOG_HOST");
    const char* const envPort = getenv("KIWIX_CATALOG_PORT");
    if (!envHost && !envPort) {
        return catalogUrls;
    }

    const QString host = envHost
        ? QString::fromLocal8Bit(envHost)
        : DEFAULT_CATALOG_HOST;
    const int port = envPort ? atoi(envPort) : 443;

    QStringList urls;
    urls << catalogUrlFromHostAndPort(host, port);
    return urls;
}

void OpdsRequestManager::doUpdate(quint64 batchId, const QString& catalogUrl,
                                  const QString& currentLanguage,
                                  const QString& categoryFilter)
{
    QUrlQuery query;

    if (currentLanguage != "") {
        query.addQueryItem("lang", currentLanguage);
    }

    // Request all results (no pagination)
    query.addQueryItem("count", QString::number(-1));

    if (categoryFilter != "") {
        query.addQueryItem("category", categoryFilter);
    }

    requestOpds(batchId, catalogUrl, QStringLiteral("/entries"), query, RequestType::Entries);
}

void OpdsRequestManager::getLanguagesFromOpds(quint64 batchId, const QString& catalogUrl)
{
    requestOpds(batchId, catalogUrl, QStringLiteral("/languages"), QUrlQuery(), RequestType::Languages);
}

void OpdsRequestManager::getCategoriesFromOpds(quint64 batchId, const QString& catalogUrl)
{
    requestOpds(batchId, catalogUrl, QStringLiteral("/categories"), QUrlQuery(), RequestType::Categories);
}

void OpdsRequestManager::requestOpds(quint64 batchId, const QString& catalogUrl,
                                     const QString& path, const QUrlQuery& query,
                                     RequestType type)
{
    if (!isValidCatalogUrl(catalogUrl)) {
        emitResponse(type, batchId, catalogUrl, QString());
        return;
    }

    const QUrl url = catalogApiUrl(catalogUrl, QStringLiteral("v3"), path, query);
    QNetworkReply* reply = opdsResponseFromUrl(url);
    connect(reply, &QNetworkReply::finished, this,
            [this, batchId, catalogUrl, path, query, type, reply]() {
        if (reply->error() == QNetworkReply::NoError) {
            receiveContent(batchId, catalogUrl, type, reply);
            return;
        }
        /* The /catalog/v3 API is not available on every OPDS catalog
           (e.g. kiwix-serve instances and older catalogs only provide
           /catalog/v2). Retry once against the v2 endpoint. */
        reply->deleteLater();
        const QUrl fallbackUrl = catalogApiUrl(catalogUrl, QStringLiteral("v2"), path, query);
        QNetworkReply* fallbackReply = opdsResponseFromUrl(fallbackUrl);
        connect(fallbackReply, &QNetworkReply::finished, this,
                [this, batchId, catalogUrl, type, fallbackReply]() {
            receiveContent(batchId, catalogUrl, type, fallbackReply);
        });
    });
}

QNetworkReply* OpdsRequestManager::opdsResponseFromUrl(const QUrl& url)
{
    qInfo() << "Downloading" << url.toString(QUrl::FullyEncoded);
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader, kiwixUserAgent());
    return m_networkManager.get(request);
}

void OpdsRequestManager::receiveContent(quint64 batchId, QString catalogUrl,
                                        RequestType type, QNetworkReply* reply)
{
    emitResponse(type, batchId, catalogUrl, replyContent(reply));
}

void OpdsRequestManager::emitResponse(RequestType type, quint64 batchId,
                                      const QString& catalogUrl, const QString& content)
{
    switch (type) {
    case RequestType::Entries:
        emit requestReceived(batchId, catalogUrl, content);
        break;
    case RequestType::Languages:
        emit languagesReceived(batchId, catalogUrl, content);
        break;
    case RequestType::Categories:
        emit categoriesReceived(batchId, catalogUrl, content);
        break;
    }
}
