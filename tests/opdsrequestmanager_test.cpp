#include "opdsrequestmanager.h"
#include "catalogsearchdebouncer.h"
#include "contentmanagerfilter.h"
#include "httpclient.h"

#include <QFile>
#include <QSignalSpy>
#include <QtTest>

class MockNetworkReply : public QNetworkReply
{
public:
    explicit MockNetworkReply(QObject *parent = nullptr)
        : QNetworkReply(parent)
    {
        const QUrl url("https://catalog.example.test/catalog/v3/entries");
        setRequest(QNetworkRequest(url));
        setUrl(url);
        setOpenMode(QIODevice::ReadOnly);
        setError(QNetworkReply::NoError, QString());
    }

    void abort() override { m_aborted = true; }
    bool isSequential() const override { return true; }
    bool wasAborted() const { return m_aborted; }

    void finishWithBody(const QByteArray& body)
    {
        m_body = body;
        m_offset = 0;
        setFinished(true);
        emit readyRead();
        emit finished();
    }

    void finishWithError(NetworkError error, const QString& message)
    {
        setError(error, message);
        setFinished(true);
        emit finished();
    }

protected:
    qint64 readData(char *data, qint64 maxSize) override
    {
        const auto remaining = m_body.size() - m_offset;
        const auto count = qMin<qint64>(remaining, maxSize);
        if (count <= 0)
            return -1;
        memcpy(data, m_body.constData() + m_offset, static_cast<size_t>(count));
        m_offset += count;
        return count;
    }

private:
    QByteArray m_body;
    qint64 m_offset = 0;
    bool m_aborted = false;
};

class MockOpdsRequestManager : public OpdsRequestManager
{
public:
    MockOpdsRequestManager()
        : OpdsRequestManager(nullptr)
    {
    }

    QStringList paths;
    QList<QUrlQuery> queries;
    QList<MockNetworkReply*> replies;

protected:
    QNetworkReply* opdsResponseFromPath(
        const QString& path, const QUrlQuery& query) override
    {
        paths.append(path);
        queries.append(query);
        auto reply = new MockNetworkReply(this);
        replies.append(reply);
        return reply;
    }
};

class OpdsRequestManagerTest : public QObject
{
    Q_OBJECT

private slots:
    void entriesQueryCombinesAndEncodesFilters()
    {
        const QString search = "C++ & culture";
        const QStringList tags = {"_pictures:yes", "_videos:no"};
        const auto query = OpdsRequestManager::buildEntriesQuery(
            "eng,fra", "education,geography", search, tags);

        QCOMPARE(query.queryItemValue("lang"), QString("eng,fra"));
        QCOMPARE(query.queryItemValue("count"), QString("-1"));
        QCOMPARE(query.queryItemValue("category"), QString("education,geography"));
        QCOMPARE(query.queryItemValue("q", QUrl::FullyDecoded), search);
        QCOMPARE(query.queryItemValue("tag"), tags.join(';'));

        const auto url = OpdsRequestManager::buildCatalogUrl(
            "catalog.example.test", 443, "/catalog/v3/entries", query);
        const auto encodedUrl = url.toString(QUrl::FullyEncoded);
        QCOMPARE(url.query(QUrl::FullyEncoded),
                 QString("lang=eng,fra&count=-1&category=education,geography"
                         "&q=C%2B%2B%20%26%20culture"
                         "&tag=_pictures:yes;_videos:no"));
        QVERIFY2(encodedUrl.contains("q=C%2B%2B%20%26%20culture"),
                 qPrintable(encodedUrl));
    }

    void searchQuerySurvivesFinalUrlDecoding_data()
    {
        QTest::addColumn<QString>("search");
        QTest::newRow("percent-escape") << QString("%41");
        QTest::newRow("literal-percent") << QString("100% complete");
        QTest::newRow("spaces") << QString("wikipedia search");
        QTest::newRow("unicode") << QString::fromUtf8("café");
        QTest::newRow("plus-and-ampersand") << QString("C++ & culture");
    }

    void searchQuerySurvivesFinalUrlDecoding()
    {
        QFETCH(QString, search);

        const auto query = OpdsRequestManager::buildEntriesQuery(
            QString(), QString(), search, QStringList());
        QCOMPARE(query.queryItemValue("q", QUrl::FullyDecoded), search);

        const auto url = OpdsRequestManager::buildCatalogUrl(
            "catalog.example.test", 443, "/catalog/v3/entries", query);
        const QUrlQuery finalQuery(url);
        QCOMPARE(finalQuery.queryItemValue("q", QUrl::FullyDecoded), search);

        const auto encodedSearch = QString::fromLatin1(QUrl::toPercentEncoding(search));
        QVERIFY2(url.query(QUrl::FullyEncoded).contains("q=" + encodedSearch),
                 qPrintable(url.toString(QUrl::FullyEncoded)));
    }

    void entriesQueryClearsOptionalFilters()
    {
        const auto query = OpdsRequestManager::buildEntriesQuery(
            QString(), QString(), QString(), QStringList());

        const auto items = query.queryItems();
        QCOMPARE(items.size(), 1);
        QCOMPARE(items.constFirst().first, QString("count"));
        QCOMPARE(items.constFirst().second, QString("-1"));
    }

    void onlineSearchDebouncesRapidChangesAndClear()
    {
        CatalogSearchDebouncer debouncer;
        QSignalSpy changed(&debouncer, &CatalogSearchDebouncer::onlineSearchChanged);
        QSignalSpy ready(&debouncer, &CatalogSearchDebouncer::onlineSearchReady);
        debouncer.setLocal(false);

        debouncer.setSearch("w");
        QCOMPARE(changed.count(), 1);
        QCOMPARE(ready.count(), 0);
        QTest::qWait(150);

        debouncer.setSearch("wikipedia");
        QCOMPARE(changed.count(), 2);
        QTest::qWait(200);
        QCOMPARE(ready.count(), 0);

        QTRY_COMPARE(ready.count(), 1);
        QCOMPARE(ready.constFirst().constFirst().toString(), QString("wikipedia"));
        QTest::qWait(350);
        QCOMPARE(ready.count(), 1);

        debouncer.setSearch(QString());
        QTRY_COMPARE(ready.count(), 2);
        QCOMPARE(ready.at(1).at(0).toString(), QString());

        debouncer.setSearch("retry");
        QVERIFY(debouncer.isActive());
        debouncer.flush();
        QCOMPARE(ready.count(), 3);
        QCOMPARE(ready.at(2).at(0).toString(), QString("retry"));
        QVERIFY(!debouncer.isActive());
    }

    void localSearchIsImmediateAndCancelsOnlineDebounce()
    {
        CatalogSearchDebouncer debouncer;
        QSignalSpy ready(&debouncer, &CatalogSearchDebouncer::onlineSearchReady);
        QSignalSpy localReady(&debouncer, &CatalogSearchDebouncer::localSearchReady);

        debouncer.setLocal(false);
        debouncer.setSearch("obsolete");
        QVERIFY(debouncer.isActive());
        debouncer.setLocal(true);
        QVERIFY(!debouncer.isActive());

        debouncer.setSearch("local");
        QCOMPARE(localReady.count(), 1);
        QCOMPARE(localReady.constFirst().constFirst().toString(), QString("local"));
        debouncer.setSearch(QString());
        QCOMPARE(localReady.count(), 2);
        QCOMPARE(localReady.at(1).at(0).toString(), QString());

        QTest::qWait(350);
        QCOMPARE(ready.count(), 0);
    }

    void debouncedSearchInvalidatesStaleRequest()
    {
        CatalogSearchDebouncer debouncer;
        MockOpdsRequestManager manager;
        QSignalSpy failed(&manager, &OpdsRequestManager::requestFailed);
        quint64 requestId = 1;
        debouncer.setLocal(false);
        manager.doUpdate("eng", "education", "old", QStringList(), requestId);
        auto staleReply = manager.replies.constLast();

        connect(&debouncer, &CatalogSearchDebouncer::onlineSearchChanged,
                &manager, [&manager, &requestId](const QString&) {
            manager.invalidateRequest(++requestId);
        });
        connect(&debouncer, &CatalogSearchDebouncer::onlineSearchReady,
                &manager, [&manager, &requestId](const QString& search) {
            manager.doUpdate("eng", "education", search, QStringList(),
                             ++requestId);
        });

        debouncer.setSearch("new");
        QVERIFY(staleReply->wasAborted());
        QCOMPARE(manager.paths.size(), 1);
        staleReply->finishWithError(QNetworkReply::HostNotFoundError,
                                    "obsolete failure");
        QCOMPARE(failed.count(), 0);

        QTRY_COMPARE(manager.paths.size(), 2);
        QCOMPARE(manager.queries.constLast().queryItemValue("q"),
                 QString("new"));
    }

    void immediateFilterUpdateCancelsPendingSearch()
    {
        CatalogSearchDebouncer debouncer;
        MockOpdsRequestManager manager;
        quint64 requestId = 1;
        debouncer.setLocal(false);
        manager.doUpdate("eng", "education", QString(), QStringList(),
                         requestId);

        debouncer.setSearch("wikipedia");
        debouncer.cancel();
        manager.doUpdate("eng", "geography", "wikipedia", QStringList(),
                         ++requestId);

        QCOMPARE(manager.paths.size(), 2);
        QCOMPARE(manager.queries.constLast().queryItemValue("category"),
                 QString("geography"));
        QTest::qWait(350);
        QCOMPARE(manager.paths.size(), 2);
    }

    void invalidCatalogFeedPreservesPreviousLibrary()
    {
        QFile fixture(OPDS_FIXTURE_PATH);
        QVERIFY(fixture.open(QIODevice::ReadOnly));
        const auto fixtureContent = QString::fromUtf8(fixture.readAll());

        auto library = kiwix::Library::create();
        QVERIFY(OpdsRequestManager::readCatalogFeed(
            fixtureContent, "https://catalog.example.test/", library));
        const auto previousLibrary = library;

        QVERIFY(!OpdsRequestManager::readCatalogFeed(
            "<invalid", "https://catalog.example.test/", library));
        QVERIFY(library == previousLibrary);
        QCOMPARE(library->filter(kiwix::Filter()).size(), size_t(5));
    }

    void localLibraryFilteringRetainsAllCriteria()
    {
        QFile fixture(OPDS_FIXTURE_PATH);
        QVERIFY(fixture.open(QIODevice::ReadOnly));
        const auto fixtureContent = fixture.readAll();

        auto sourceLibrary = kiwix::Library::create();
        QVERIFY(OpdsRequestManager::readCatalogFeed(
            QString::fromUtf8(fixtureContent), "https://catalog.example.test/",
            sourceLibrary));

        auto library = kiwix::Library::create();
        kiwix::LibraryManipulator manager(library);
        const QStringList fixtureBookIds = {
            "matching-book", "rejected-tag-book", "rejected-language-book",
            "rejected-category-book", "rejected-search-book"
        };
        for (const auto& bookId : fixtureBookIds) {
            auto book = sourceLibrary->getBookById(bookId.toStdString());
            book.setPath("/mock/" + bookId.toStdString() + ".zim");
            book.setPathValid(true);
            QVERIFY(manager.addBookToLibrary(book));
        }

        QCOMPARE(library->filter(kiwix::Filter()).size(), size_t(5));
        QCOMPARE(library->filter(kiwix::Filter().local(true).valid(true)).size(),
                 size_t(5));
        QCOMPARE(library->filter(kiwix::Filter()
                                     .acceptTags({"_pictures:yes", "_videos:no"})
                                     .local(true).valid(true)).size(), size_t(4));
        QCOMPARE(library->filter(kiwix::Filter().lang("eng")
                                     .local(true).valid(true)).size(), size_t(4));
        QCOMPARE(library->filter(kiwix::Filter().category("education")
                                     .local(true).valid(true)).size(), size_t(4));
        QCOMPARE(library->filter(kiwix::Filter().query("Matching")
                                     .local(true).valid(true)).size(), size_t(4));

        const auto filter = ContentManagerFilters::makeLocalBookFilter(
            {"_pictures:yes", "_videos:no"}, "Matching", "eng", "education");
        const auto bookIds = library->filter(filter);

        QCOMPARE(bookIds.size(), size_t(1));
        QCOMPARE(QString::fromStdString(bookIds.front()), QString("matching-book"));
    }

    void staleEntriesResponseIsIgnored()
    {
        QFile fixture(OPDS_FIXTURE_PATH);
        QVERIFY(fixture.open(QIODevice::ReadOnly));
        const auto fixtureContent = fixture.readAll();

        MockOpdsRequestManager manager;
        QSignalSpy received(&manager, &OpdsRequestManager::requestReceived);
        QSignalSpy failed(&manager, &OpdsRequestManager::requestFailed);

        manager.doUpdate("eng", "education", QString(), QStringList(), 1);
        auto staleReply = manager.replies.constLast();
        manager.doUpdate("fra", "geography", "new query", QStringList(), 2);
        auto currentReply = manager.replies.constLast();

        QVERIFY(staleReply->wasAborted());
        QCOMPARE(manager.paths, QStringList({"/catalog/v3/entries",
                                             "/catalog/v3/entries"}));
        QCOMPARE(manager.queries.at(1).queryItemValue("q"), QString("new query"));

        staleReply->finishWithError(QNetworkReply::HostNotFoundError,
                                    "stale failure");
        QCOMPARE(received.count(), 0);
        QCOMPARE(failed.count(), 0);

        currentReply->finishWithBody(fixtureContent);
        QCOMPARE(received.count(), 1);
        QCOMPARE(received.at(0).at(0).toByteArray(), fixtureContent);
        QCOMPARE(received.at(0).at(1).toULongLong(), quint64(2));
    }

    void failedEntriesRequestCanRetrySameSearch()
    {
        QFile fixture(OPDS_FIXTURE_PATH);
        QVERIFY(fixture.open(QIODevice::ReadOnly));
        const auto fixtureContent = fixture.readAll();

        MockOpdsRequestManager manager;
        QSignalSpy received(&manager, &OpdsRequestManager::requestReceived);
        QSignalSpy failed(&manager, &OpdsRequestManager::requestFailed);
        const QString search = "same search";

        manager.doUpdate("eng", "education", search, {"_pictures:yes"}, 1);
        auto failedReply = manager.replies.constLast();
        failedReply->finishWithError(QNetworkReply::HostNotFoundError,
                                     "catalogue unavailable");
        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed.at(0).at(0).toString(), QString("catalogue unavailable"));
        QCOMPARE(failed.at(0).at(1).toULongLong(), quint64(1));
        QCOMPARE(received.count(), 0);

        manager.doUpdate("eng", "education", search, {"_pictures:yes"}, 2);
        QCOMPARE(manager.queries.size(), 2);
        QCOMPARE(manager.queries.at(0).query(QUrl::FullyEncoded),
                 manager.queries.at(1).query(QUrl::FullyEncoded));
        manager.replies.constLast()->finishWithBody(fixtureContent);

        QCOMPARE(received.count(), 1);
        QCOMPARE(received.at(0).at(1).toULongLong(), quint64(2));
    }
};

QTEST_GUILESS_MAIN(OpdsRequestManagerTest)

QNetworkReply* HttpClient::get(const QUrl&, int)
{
    return nullptr;
}

#include "opdsrequestmanager_test.moc"
