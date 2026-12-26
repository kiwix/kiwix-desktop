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

void OpdsRequestManager::invalidateRequest(quint64 requestId)
{
    m_currentRequestId = requestId;
    auto reply = m_entriesReply;
    m_entriesReply = nullptr;
    if (reply) {
        reply->abort();
    }
}

void OpdsRequestManager::doUpdate(const QString& currentLanguage,
                                  const QString& categoryFilter,
                                  const QString& search,
                                  const QStringList& contentTypeFilters,
                                  quint64 requestId)
{
    invalidateRequest(requestId);

    const auto query = buildEntriesQuery(
        currentLanguage, categoryFilter, search, contentTypeFilters);
    auto mp_reply = opdsResponseFromPath("/catalog/v3/entries", query);
    m_entriesReply = mp_reply;
    connect(mp_reply, &QNetworkReply::finished, this, [=]() {
        receiveContent(mp_reply, requestId);
    });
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

void OpdsRequestManager::receiveLanguages(QNetworkReply *mp_reply)
{
    emit(languagesReceived(replyContent(mp_reply)));
}

void OpdsRequestManager::receiveCategories(QNetworkReply *mp_reply)
{
    emit(categoriesReceived(replyContent(mp_reply)));
}

void OpdsRequestManager::receiveContent(QNetworkReply *mp_reply, quint64 requestId)
{
    if (requestId != m_currentRequestId) {
        mp_reply->deleteLater();
        return;
    }

    m_entriesReply = nullptr;
    if (mp_reply->error() != QNetworkReply::NoError) {
        const auto error = mp_reply->errorString();
        mp_reply->deleteLater();
        emit(requestFailed(error, requestId));
        return;
    }

    emit(requestReceived(replyContent(mp_reply), requestId));
}

