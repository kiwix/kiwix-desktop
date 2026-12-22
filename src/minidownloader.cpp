#include "minidownloader.h"
#include "useragent.h"
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QPixmap>
#include <QIcon>

MiniDownloader::MiniDownloader()
{
    connect(this, &MiniDownloader::downloadCompleted,
            this, &MiniDownloader::startNextDownload);
    connect(this, &MiniDownloader::downloadFailed,
            this, &MiniDownloader::startNextDownload);
}

MiniDownloader::~MiniDownloader()
{
}

void MiniDownloader::addDownload(QString url, DownloadId downloadId)
{
    m_downloadQueue.append({downloadId, url});
    if (!m_isDownloading)
        startNextDownload();
}

void MiniDownloader::startNextDownload()
{
    if (m_downloadQueue.size() == 0) {
        m_isDownloading = false;
        return;
    }
    m_isDownloading = true;
    download(m_downloadQueue.takeFirst());
}

void MiniDownloader::download(DownloadInfo downloadInfo)
{
    QNetworkRequest req(downloadInfo.second);
    req.setHeader(QNetworkRequest::UserAgentHeader, kiwixUserAgent());
    req.setTransferTimeout(30000);
    auto reply = manager.get(req);
    connect(reply, &QNetworkReply::finished, this, [=](){
        fileDownloaded(reply, downloadInfo);
    });
}

void MiniDownloader::fileDownloaded(QNetworkReply *pReply, DownloadInfo downloadInfo)
{
    if ( pReply->error() == QNetworkReply::NoError ) {
        auto downloadedData = pReply->readAll();
        emit downloadCompleted(downloadInfo.first, downloadInfo.second, downloadedData);
    } else {
        emit downloadFailed(downloadInfo.first, downloadInfo.second);
    }
    pReply->deleteLater();
}
