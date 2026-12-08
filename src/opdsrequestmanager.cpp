#include "opdsrequestmanager.h"
#include "kiwixapp.h"
#include "useragent.h"

#include <QDir>
#include <QNetworkDiskCache>
#include <QStandardPaths>

OpdsRequestManager::OpdsRequestManager()
{
    const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (!cacheDir.isEmpty()) {
        const QString opdsCacheDir = QDir(cacheDir).filePath("opds");
        QDir().mkpath(opdsCacheDir);
        auto *diskCache = new QNetworkDiskCache(&m_networkManager);
        diskCache->setCacheDirectory(opdsCacheDir);
        m_networkManager.setCache(diskCache);
    }
}

QString OpdsRequestManager::getCatalogHost()
{
    const char* const envVarVal = getenv("KIWIX_CATALOG_HOST");
    return envVarVal
         ? envVarVal
         // TODO: switch back to "opds.library.kiwix.org" before the release
         // (the /catalog/v3 feeds are only served by the nightly catalog yet)
         : "opds.nightly.library.kiwix.org";
}

int OpdsRequestManager::getCatalogPort()
{
    const char* const envVarVal = getenv("KIWIX_CATALOG_PORT");
    return envVarVal
         ? atoi(envVarVal)
         : 443;
}

void OpdsRequestManager::doUpdate(const QString& currentLanguage, const QString& categoryFilter)
{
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
        receiveContent(mp_reply);
    });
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
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader, kiwixUserAgent());
    return m_networkManager.get(request);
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

void OpdsRequestManager::receiveLanguages(QNetworkReply *mp_reply)
{
    emit(languagesReceived(replyContent(mp_reply)));
}

void OpdsRequestManager::receiveCategories(QNetworkReply *mp_reply)
{
    emit(categoriesReceived(replyContent(mp_reply)));
}

void OpdsRequestManager::receiveContent(QNetworkReply *mp_reply)
{
    emit(requestReceived(replyContent(mp_reply)));
}

