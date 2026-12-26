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
    void doUpdate(const QString& currentLanguage,
                  const QString& categoryFilter,
                  const QString& search,
                  const QStringList& contentTypeFilters,
                  quint64 requestId);
    void invalidateRequest(quint64 requestId);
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
    QPointer<QNetworkReply> m_entriesReply;
    quint64 m_currentRequestId = 0;

signals:
    void requestReceived(const QString&, quint64 requestId);
    void requestFailed(const QString& error, quint64 requestId);
    void languagesReceived(const QString&);
    void categoriesReceived(const QString&);

public slots:
    void receiveContent(QNetworkReply*, quint64 requestId);
    void receiveLanguages(QNetworkReply*);
    void receiveCategories(QNetworkReply*);

public:
    static QString getCatalogHost();
    static int     getCatalogPort();
};

#endif // OPDSREQUESTMANAGER_H
