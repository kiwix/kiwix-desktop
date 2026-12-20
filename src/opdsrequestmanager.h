#ifndef OPDSREQUESTMANAGER_H
#define OPDSREQUESTMANAGER_H

#include <QObject>
#include <QtNetwork>
#include <kiwix/library.h>
#include <kiwix/manager.h>

class OpdsRequestManager : public QObject
{
    Q_OBJECT

public:
    OpdsRequestManager();
    ~OpdsRequestManager() {}

public:
    // updateId is passed back via requestReceived() or requestFailed()
    void doUpdate(int updateId, const QString& currentLanguage, const QString& categoryFilter);
    void getLanguagesFromOpds();
    void getCategoriesFromOpds();

private:
    QPointer<QNetworkReply> mp_contentReply; // reply to the latest doUpdate()
    QNetworkReply* opdsResponseFromPath(const QString &path, const QUrlQuery &query = QUrlQuery());

signals:
    void requestReceived(int updateId, const QString& content);
    void requestFailed(int updateId, const QString& errorDetails);
    void languagesReceived(const QString&);
    void languagesFetchFailed();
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
