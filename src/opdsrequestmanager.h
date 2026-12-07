#ifndef OPDSREQUESTMANAGER_H
#define OPDSREQUESTMANAGER_H

#include <QObject>
#include <QtNetwork>

class OpdsRequestManager : public QObject
{
    Q_OBJECT

public:
    OpdsRequestManager();
    ~OpdsRequestManager() {}

public:
    static QString getDefaultCatalogUrl();
    static QStringList getEffectiveCatalogUrls(const QStringList& catalogUrls);

    void doUpdate(quint64 batchId, const QString& catalogUrl,
                  const QString& currentLanguage, const QString& categoryFilter);
    void getLanguagesFromOpds(quint64 batchId, const QString& catalogUrl);
    void getCategoriesFromOpds(quint64 batchId, const QString& catalogUrl);

private:
    enum class RequestType
    {
        Entries,
        Languages,
        Categories
    };

    QNetworkAccessManager m_networkManager;

    void requestOpds(quint64 batchId, const QString& catalogUrl,
                     const QString& path, const QUrlQuery& query, RequestType type);
    void receiveContent(quint64 batchId, QString catalogUrl, RequestType type, QNetworkReply* reply);
    void emitResponse(RequestType type, quint64 batchId, const QString& catalogUrl, const QString& content);
    QNetworkReply* opdsResponseFromUrl(const QUrl& url);

signals:
    void requestReceived(quint64 batchId, const QString& catalogUrl, const QString& content);
    void languagesReceived(quint64 batchId, const QString& catalogUrl, const QString& content);
    void categoriesReceived(quint64 batchId, const QString& catalogUrl, const QString& content);
};

#endif // OPDSREQUESTMANAGER_H
