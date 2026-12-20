#ifndef THUMBNAILDOWNLOADER_H
#define THUMBNAILDOWNLOADER_H

#include <QObject>
#include <QQueue>
#include <QNetworkAccessManager>
#include <QNetworkReply>

// A class for small/quick downloads
class MiniDownloader : public QObject
{
    Q_OBJECT

public:
    typedef QString DownloadId;
    typedef QPair<DownloadId, QString> DownloadInfo;

public:
    MiniDownloader();
    ~MiniDownloader();

    void addDownload(QString url, DownloadId downloadId);
    void startNextDownload();
    void clearQueue() { m_downloadQueue.clear(); }

private:
    void download(DownloadInfo downloadInfo);

signals:
    void downloadCompleted(DownloadId, QString, QByteArray);
    void downloadFailed(DownloadId, QString);

private:
    QQueue<DownloadInfo> m_downloadQueue;
    QNetworkAccessManager manager;
    bool m_isDownloading = false;

private slots:
    void fileDownloaded(QNetworkReply *pReply, DownloadInfo downloadInfo);

};

#endif // THUMBNAILDOWNLOADER_H
