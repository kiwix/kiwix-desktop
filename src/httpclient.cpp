#include "httpclient.h"
#include "settingsmanager.h"
#include "useragent.h"

#include <QNetworkDiskCache>
#include <QNetworkRequest>

HttpClient::HttpClient(QObject *parent)
    : QObject(parent)
    , m_networkManager(this)
{
    const QString cacheDir = getCacheDirectory("http");
    if (!cacheDir.isEmpty()) {
        auto *diskCache = new QNetworkDiskCache(&m_networkManager);
        diskCache->setCacheDirectory(cacheDir);
        m_networkManager.setCache(diskCache);
    }
}

QNetworkReply* HttpClient::get(const QUrl &url, int timeoutMs)
{
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader, kiwixUserAgent());
    if (timeoutMs > 0) {
        request.setTransferTimeout(timeoutMs);
    }
    return m_networkManager.get(request);
}
