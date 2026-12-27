#include "opdsrequestmanager.h"
#include "kiwixapp.h"

OpdsRequestManager::OpdsRequestManager()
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

void OpdsRequestManager::doUpdate(int updateId, const QString& currentLanguage, const QString& categoryFilter)
{
    // The result of the previous update (if any) is no longer needed.
    // Note that abort() results in requestFailed() with the id of that update.
    if (mp_contentReply) {
        mp_contentReply->abort();
    }

    QUrlQuery query;

    // Service worker ZIM files are not (yet) supported
    QStringList excludeTags("_sw:yes");

    // Add filter by language (if necessary)
    if (currentLanguage != "") {
        query.addQueryItem("lang", currentLanguage);
    }

    // Request all results (no pagination)
    query.addQueryItem("count", QString::number(-1));

    // Add filter by category (if necessary)
    if (categoryFilter != "") {
        query.addQueryItem("category", categoryFilter);
    }

    auto mp_reply = opdsResponseFromPath("/catalog/v3/entries", query);
    connect(mp_reply, &QNetworkReply::finished, this, [=]() {
        receiveContent(updateId, mp_reply);
    });
    mp_contentReply = mp_reply;
}

QNetworkReply* OpdsRequestManager::opdsResponseFromPath(const QString &path, const QUrlQuery &query)
{
    QUrl url;
    const int port = getCatalogPort();
    url.setScheme(port == 443 ? "https" : "http");
    url.setHost(getCatalogHost());
    url.setPort(port);
    url.setPath(path);
    url.setQuery(query);
    qInfo() << "Downloading" << url.toString(QUrl::FullyEncoded);
    return KiwixApp::instance()->getHttpClient()->get(url);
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
    if (mp_reply->error() == QNetworkReply::NoError) {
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
    const bool ok = (mp_reply->error() == QNetworkReply::NoError);
    const QString content = replyContent(mp_reply);
    if (ok) {
        emit(languagesReceived(content));
    } else {
        emit(languagesFetchFailed());
    }
}

void OpdsRequestManager::receiveCategories(QNetworkReply *mp_reply)
{
    emit(categoriesReceived(replyContent(mp_reply)));
}

void OpdsRequestManager::receiveContent(int updateId, QNetworkReply *mp_reply)
{
    if (mp_reply->error() != QNetworkReply::NoError) {
        const auto details = getErrorDetails(*mp_reply);
        mp_reply->deleteLater();
        emit(requestFailed(updateId, details));
        return;
    }
    emit(requestReceived(updateId, replyContent(mp_reply)));
}

