#include "opdsrequestmanager.h"
#include "httpclient.h"

#include <utility>

OpdsRequestManager::OpdsRequestManager(HttpClient* httpClient)
    : mp_httpClient(httpClient)
{
}

QString OpdsRequestManager::getCatalogHost()
{
    const char* const envVarVal = getenv("KIWIX_CATALOG_HOST");
    return envVarVal
         ? envVarVal
         : "opds.library.kiwix.org";
}

int OpdsRequestManager::getCatalogPort()
{
    const char* const envVarVal = getenv("KIWIX_CATALOG_PORT");
    return envVarVal
         ? atoi(envVarVal)
         : 443;
}

QUrlQuery OpdsRequestManager::buildEntriesQuery(
        const QString& currentLanguage,
        const QString& categoryFilter,
        const QString& search,
        const QStringList& contentTypeFilters)
{
    QUrlQuery query;

    if (!currentLanguage.isEmpty()) {
        query.addQueryItem("lang", currentLanguage);
    }

    query.addQueryItem("count", QString::number(-1));

    if (!categoryFilter.isEmpty()) {
        query.addQueryItem("category", categoryFilter);
    }

    if (!search.isEmpty()) {
        query.addQueryItem("q", QString::fromLatin1(QUrl::toPercentEncoding(search)));
    }

    if (!contentTypeFilters.isEmpty()) {
        query.addQueryItem("tag", contentTypeFilters.join(';'));
    }

    return query;
}

QUrl OpdsRequestManager::buildCatalogUrl(const QString& host,
                                         int port,
                                         const QString& path,
                                         const QUrlQuery& query)
{
    QUrl url;
    url.setScheme(port == 443 ? "https" : "http");
    url.setHost(host);
    url.setPort(port);
    url.setPath(path);

    QString encodedQuery = query.query(QUrl::FullyEncoded);
    // Query decoders commonly treat '+' as a space.
    encodedQuery.replace("+", "%2B");
    url.setQuery(encodedQuery, QUrl::StrictMode);

    return url;
}

bool OpdsRequestManager::readCatalogFeed(const QString& content,
                                         const QString& contentOriginUri,
                                         kiwix::LibraryPtr& library)
{
    auto parsedLibrary = kiwix::Library::create();
    kiwix::Manager manager(parsedLibrary);
    if (!manager.readOpds(content.toStdString(),
                          contentOriginUri.toStdString())) {
        return false;
    }

    library = std::move(parsedLibrary);
    return true;
}

void OpdsRequestManager::invalidateRequest(int updateId)
{
    m_currentUpdateId = updateId;
    // abort() synchronously triggers receiveContent()
    const auto reply = mp_contentReply;
    mp_contentReply = nullptr;
    if (reply) {
        reply->abort();
    }
}

void OpdsRequestManager::doUpdate(int updateId,
                                  const QString& currentLanguage,
                                  const QString& categoryFilter,
                                  const QString& search,
                                  const QStringList& contentTypeFilters)
{
    invalidateRequest(updateId);

    const auto query = buildEntriesQuery(
        currentLanguage, categoryFilter, search, contentTypeFilters);
    auto mp_reply = opdsResponseFromPath("/catalog/v3/entries", query);
    connect(mp_reply, &QNetworkReply::finished, this, [=]() {
        receiveContent(updateId, mp_reply);
    });
    mp_contentReply = mp_reply;
}

QNetworkReply* OpdsRequestManager::opdsResponseFromPath(const QString &path, const QUrlQuery &query)
{
    const int port = getCatalogPort();
    const auto url = buildCatalogUrl(getCatalogHost(), port, path, query);
    qInfo() << "Downloading" << url.toString(QUrl::FullyEncoded);
    return mp_httpClient->get(url);
}

void OpdsRequestManager::getLanguagesFromOpds()
{
    auto mp_reply = opdsResponseFromPath("/catalog/v3/languages");
    connect(mp_reply, &QNetworkReply::finished, this, [=]() {
        receiveLanguages(mp_reply);
    });
}

void OpdsRequestManager::getCategoriesFromOpds()
{
    auto mp_reply = opdsResponseFromPath("/catalog/v3/categories");
    connect(mp_reply, &QNetworkReply::finished, this, [=]() {
        receiveCategories(mp_reply);
    });
}

QString replyContent(QNetworkReply *mp_reply)
{
    QString content;
    if (mp_reply->error() != QNetworkReply::OperationCanceledError) {
        content = mp_reply->readAll().data();
    }
    mp_reply->deleteLater();
    mp_reply = nullptr;
    return content;
}

// Technical description of the failure, intended for the log
QString getErrorDetails(const QNetworkReply& reply)
{
    const auto httpStatus = reply.attribute(QNetworkRequest::HttpStatusCodeAttribute);
    return QString("%1 (error code: %2, HTTP status: %3, URL: %4)")
               .arg(reply.errorString(),
                    QString::number(reply.error()),
                    httpStatus.isValid() ? httpStatus.toString() : "none",
                    reply.url().toString(QUrl::FullyEncoded));
}

void OpdsRequestManager::receiveLanguages(QNetworkReply *mp_reply)
{
    emit(languagesReceived(replyContent(mp_reply)));
}

void OpdsRequestManager::receiveCategories(QNetworkReply *mp_reply)
{
    emit(categoriesReceived(replyContent(mp_reply)));
}

void OpdsRequestManager::receiveContent(int updateId, QNetworkReply *mp_reply)
{
    if (updateId != m_currentUpdateId) {
        // Results of superseded updates (including aborted ones) are ignored
        mp_reply->deleteLater();
        return;
    }

    mp_contentReply = nullptr;
    if (mp_reply->error() != QNetworkReply::NoError) {
        const auto details = getErrorDetails(*mp_reply);
        mp_reply->deleteLater();
        emit(requestFailed(updateId, details));
        return;
    }
    emit(requestReceived(updateId, replyContent(mp_reply)));
}

