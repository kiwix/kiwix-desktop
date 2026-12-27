#ifndef OPDSREQUESTMANAGER_H
#define OPDSREQUESTMANAGER_H

#include <QObject>
#include <QtNetwork>
#include <kiwix/library.h>
#include <kiwix/manager.h>

class HttpClient;

class OpdsRequestManager : public QObject
{
    Q_OBJECT

public:
    explicit OpdsRequestManager(HttpClient* httpClient);
    ~OpdsRequestManager() {}

public:
    // Cancels the update in progress (if any) and starts a new one.
    // updateId is passed back via requestReceived() or requestFailed()
    void doUpdate(int updateId,
                  const QString& currentLanguage,
                  const QString& categoryFilter,
                  const QString& search,
                  const QStringList& contentTypeFilters);
    // Cancels the update in progress (if any). Only the result of
    // the update with the specified id will be reported from now on.
    void invalidateRequest(int updateId);
    static QUrlQuery buildEntriesQuery(const QString& currentLanguage,
                                       const QString& categoryFilter,
                                       const QString& search,
                                       const QStringList& contentTypeFilters);
    static QUrl buildCatalogUrl(const QString& host,
                                int port,
                                const QString& path,
                                const QUrlQuery& query);
    static bool readCatalogFeed(const QString& content,
                                const QString& contentOriginUri,
                                kiwix::LibraryPtr& library);
    void getLanguagesFromOpds();
    void getCategoriesFromOpds();

protected:
    virtual QNetworkReply* opdsResponseFromPath(
        const QString &path, const QUrlQuery &query = QUrlQuery());

private:
    HttpClient* mp_httpClient;
    QPointer<QNetworkReply> mp_contentReply; // reply to the latest doUpdate()
    int m_currentUpdateId = 0;

signals:
    void requestReceived(int updateId, const QString& content);
    void requestFailed(int updateId, const QString& errorDetails);
    void languagesReceived(const QString&);
    void categoriesReceived(const QString&);

public slots:
    void receiveContent(int updateId, QNetworkReply*);
    void receiveLanguages(QNetworkReply*);
    void receiveCategories(QNetworkReply*);

public:
    static QString getCatalogHost();
    static int     getCatalogPort();
};

#endif // OPDSREQUESTMANAGER_H
