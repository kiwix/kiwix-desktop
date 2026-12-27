#ifndef HTTPCLIENT_H
#define HTTPCLIENT_H

#include <QNetworkAccessManager>
#include <QObject>
#include <QUrl>

class QNetworkReply;

class HttpClient : public QObject
{
    Q_OBJECT

public:
    explicit HttpClient(QObject *parent = nullptr);

    QNetworkReply* get(const QUrl &url, int timeoutMs = 30000);

private:
    QNetworkAccessManager m_networkManager;
};

#endif // HTTPCLIENT_H
