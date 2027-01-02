#include "contentmanager.h"

#include "kiwixapp.h"
#include <kiwix/manager.h>
#include <kiwix/tools.h>

#include <QDebug>
#include <QUrlQuery>
#include <QUrl>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QMessageBox>
#include "contentmanagermodel.h"
#include <zim/archive.h>
#include <zim/error.h>
#include <zim/item.h>
#include <QHeaderView>
#include "contentmanagerdelegate.h"
#include "node.h"
#include "rownode.h"
#include "descriptionnode.h"
#include "kiwixmessagebox.h"
#include <QtConcurrent/QtConcurrentRun>
#include "contentmanagerheader.h"
#include <QDesktopServices>

#ifndef QT_NO_DEBUG
#define DBGOUT(X) qDebug().nospace() << "DBG: " << X
#else
#define DBGOUT(X)
#endif

namespace
{


SettingsManager* getSettingsManager()
{
    return KiwixApp::instance()->getSettingsManager();
}

// Opens the directory containing the input file path.
// parent is the widget serving as the parent for the error dialog in case of
// failure.
void openFileLocation(QString path, QWidget *parent = nullptr)
{
    QFileInfo fileInfo(path);
    QDir dir = fileInfo.absoluteDir();
    bool dirOpen = dir.exists() && dir.isReadable() && QDesktopServices::openUrl(dir.absolutePath());
    if (!dirOpen) {
        QString failedText = gt("couldnt-open-location-text");
        failedText = failedText.replace("{{FOLDER}}", "<b>" + dir.absolutePath() + "</b>");
        showInfoBox(gt("couldnt-open-location"), failedText, parent);
    }
}

bool saveBinaryFile(QString filePath, QByteArray data)
{
    // QSaveFile never leaves a partially written file behind
    QSaveFile file(filePath);
    return file.open(QIODevice::WriteOnly)
        && file.write(data) == data.size()
        && file.commit();
}

void saveTorrentFile(QString filePath, QByteArray data)
{
    if ( !saveBinaryFile(filePath, data) ) {
        auto errorText = gt("failed-to-save-file");
        errorText = errorText.replace("{{PATH}}", filePath);
        throw KiwixAppError(gt("error-title"), errorText);
    }
}

void removeTorrentFile(QString bookId)
{
    try {
        QFile::remove(DownloadManager::getTorrentFilePath(bookId));
    } catch ( const KiwixAppError& ) {
        // No directory for torrent files, hence nothing to remove
    }
}

} // unnamed namespace

ContentManager::ContentManager(Library* library)
    : DownloadManager(library),
      mp_library(library),
      mp_remoteLibrary(kiwix::Library::create()),
      m_remoteLibraryManager()
{
    // mp_view will be passed to the tab who will take ownership,
    // so, we don't need to delete it.
    mp_view = new ContentManagerView();
    managerModel = new ContentManagerModel(this);
    updateModel();
    auto treeView = mp_view->getView();
    treeView->setModel(managerModel);
    treeView->show();

    auto header = new ContentManagerHeader(Qt::Orientation::Horizontal, treeView);
    treeView->setHeader(header);
    header->setSectionResizeMode(0, QHeaderView::Fixed);
    header->setSectionResizeMode(1, QHeaderView::Stretch);
    header->setSectionResizeMode(2, QHeaderView::Fixed);
    header->setSectionResizeMode(3, QHeaderView::Fixed);
    header->setSectionResizeMode(4, QHeaderView::Fixed);
    header->setDefaultAlignment(Qt::AlignLeft);
    header->setStretchLastSection(false);
    header->setSectionsClickable(true);
    header->setHighlightSections(true);
    treeView->setWordWrap(true);
    treeView->resizeColumnToContents(4);
    treeView->setColumnWidth(0, 70);
    treeView->setColumnWidth(5, 120);
    // TODO: set width for all columns based on viewport

    setCurrentLanguage(getSettingsManager()->getLanguageList());
    setCurrentCategoryFilter(getSettingsManager()->getCategoryList());
    setCurrentContentTypeFilter(getSettingsManager()->getContentType());
    connect(mp_library, &Library::booksChanged, this, [=]() {emit(this->booksChanged());});
    connect(this, &ContentManager::filterParamsChanged, this, &ContentManager::updateLibrary);
    connect(this, &ContentManager::booksChanged, this, [=]() {
        updateModel();
        setCategories();
        setLanguages();
    });
    connect(&m_remoteLibraryManager, &OpdsRequestManager::requestReceived, this, &ContentManager::updateRemoteLibrary);
    connect(&m_remoteLibraryManager, &OpdsRequestManager::requestFailed, this, [=](int updateId, const QString& errorDetails) {
        // Failures of superseded updates (including aborted ones) are ignored
        if ( updateId == m_remoteLibraryUpdateId ) {
            handleRemoteLibraryError(errorDetails);
        }
    });
    connect(mp_view, &ContentManagerView::retryRequested, this, &ContentManager::updateLibrary);
    connect(mp_view->getView(), SIGNAL(customContextMenuRequested(const QPoint &)), this, SLOT(onCustomContextMenu(const QPoint &)));
    connect(this, &ContentManager::pendingRequest, mp_view, &ContentManagerView::showLoader);
    connect(treeView, &QTreeView::doubleClicked, this, &ContentManager::openBookWithIndex);
    connect(&m_remoteLibraryManager, &OpdsRequestManager::languagesReceived, this, &ContentManager::updateLanguages);
    connect(&m_remoteLibraryManager, &OpdsRequestManager::categoriesReceived, this, &ContentManager::updateCategories);
    setCategories();
    setLanguages();

    connect(this, &DownloadManager::downloadUpdated,
            this, &ContentManager::updateDownload);

    connect(this, &DownloadManager::downloadCancelled,
            this, &ContentManager::downloadWasCancelled);

    connect(this, &DownloadManager::downloadDisappeared,
            this, &ContentManager::downloadDisappeared);

    connect(this, &DownloadManager::error, this, &ContentManager::handleError);

    startDownloadUpdaterThread();

    m_dirMonitoringPool.setMaxThreadCount(1);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged,
            this, &ContentManager::asyncUpdateLibraryFromDir);

    connect(&m_torrentFileDownloader, &MiniDownloader::downloadCompleted,
            this, &ContentManager::torrentFileDownloadComplete);

    connect(&m_torrentFileDownloader, &MiniDownloader::downloadFailed,
            this, &ContentManager::torrentFileDownloadFailed);
}

ContentManager::~ContentManager()
{
    m_dirMonitoringPool.clear();
    m_dirMonitoringPool.waitForDone();
}

void ContentManager::updateModel()
{
    const auto bookIds = getBookIds();
    BookInfoList bookList;
    QStringList keys = {"title", "tags", "date", "id", "size", "description", "favicon"};
    for (auto bookId : bookIds) {
        auto mp = getBookInfos(bookId, keys);
        bookList.append(mp);
    }

    const DownloadManager& downloadMgr = *this;
    managerModel->setBooksData(bookList, downloadMgr);
}

void ContentManager::onCustomContextMenu(const QPoint &point)
{
    QModelIndex index = mp_view->getView()->indexAt(point);
    if (!index.isValid())
        return;
    QMenu contextMenu("optionsMenu", mp_view->getView());
    auto bookNode = static_cast<RowNode*>(index.internalPointer());
    const auto id = bookNode->getBookId();

    QAction menuDeleteBook(gt("delete-book"), this);
    QAction menuOpenBook(gt("open-book"), this);
    QAction menuDownloadBook(gt("download-book"), this);
    QAction menuPauseBook(gt("pause-download"), this);
    QAction menuResumeBook(gt("resume-download"), this);
    QAction menuCancelBook(gt("cancel-download"), this);
    QAction menuOpenFolder(gt("open-folder"), this);
    QAction menuPreviewBook(gt("preview-book-in-web-browser"), this);

    const auto bookState = getBookState(id);
    switch ( bookState ) {
    case BookState::DOWNLOAD_PAUSED:
        if ( getDownloadState(id)->getStatus() == DownloadState::PAUSED ) {
            contextMenu.addAction(&menuResumeBook);
            contextMenu.addAction(&menuCancelBook);
        }
        contextMenu.addAction(&menuPreviewBook);
        break;

    case BookState::DOWNLOADING:
        if ( getDownloadState(id)->getStatus() == DownloadState::DOWNLOADING ) {
            contextMenu.addAction(&menuPauseBook);
            contextMenu.addAction(&menuCancelBook);
        }
        contextMenu.addAction(&menuPreviewBook);
        break;

    case BookState::AVAILABLE_LOCALLY_AND_HEALTHY:
    case BookState::ERROR_MISSING_ZIM_FILE:
    case BookState::ERROR_CORRUPTED_ZIM_FILE:
        {
            const auto book = mp_library->getBookById(id);
            auto bookPath = QString::fromStdString(book.getPath());
            if ( bookState == BookState::AVAILABLE_LOCALLY_AND_HEALTHY ) {
                contextMenu.addAction(&menuOpenBook);
            }
            contextMenu.addAction(&menuDeleteBook);
            contextMenu.addAction(&menuOpenFolder);
            connect(&menuOpenFolder, &QAction::triggered, [=]() {
                openFileLocation(bookPath, mp_view);
            });
            break;
        }

    case BookState::AVAILABLE_ONLINE:
        contextMenu.addAction(&menuDownloadBook);
        contextMenu.addAction(&menuPreviewBook);
        break;

    default: break;
    }

    connect(&menuDeleteBook, &QAction::triggered, [=]() {
        eraseBook(id);
    });
    connect(&menuOpenBook, &QAction::triggered, [=]() {
        openBook(id);
    });
    connect(&menuDownloadBook, &QAction::triggered, [=]() {
        downloadBook(id);
    });
    connect(&menuPauseBook, &QAction::triggered, [=]() {
        pauseBook(id, index);
    });
    connect(&menuCancelBook, &QAction::triggered, [=]() {
        cancelBook(id);
    });
    connect(&menuResumeBook, &QAction::triggered, [=]() {
        resumeBook(id, index);
    });
    connect(&menuPreviewBook, &QAction::triggered, [=]() {
        openBookPreview(id);
    });

    contextMenu.exec(mp_view->getView()->viewport()->mapToGlobal(point));
}

void ContentManager::setLocal(bool local) {
    if (local == m_local) {
        return;
    }
    m_local = local;
    emit(filterParamsChanged());
    setCategories();
    setLanguages();
}

QStringList ContentManager::getTranslations(const QStringList &keys)
{
    QStringList translations;

    for(auto& key: keys) {
        translations.append(KiwixApp::instance()->getText(key));
    }
    return translations;
}

void ContentManager::setCategories()
{
    QStringList categories;
    if (m_local) {
        auto categoryData = mp_library->getKiwixLibrary()->getBooksCategories();
        for (auto category : categoryData) {
            auto categoryName = QString::fromStdString(category);
            categories.push_back(categoryName);
        }
        m_categories = categories;
        emit(categoriesLoaded(m_categories));
        return;
    }
    m_remoteLibraryManager.getCategoriesFromOpds();
}

void ContentManager::setLanguages()
{
    LanguageList languages;
    if (m_local) {
        auto languageData = mp_library->getKiwixLibrary()->getBooksLanguages();
        for (auto language : languageData) {
            auto langCode = QString::fromStdString(language);
            auto selfName = QString::fromStdString(kiwix::getLanguageSelfName(language));
            languages.push_back({selfName, langCode});
        }
        m_languages = languages;
        emit(languagesLoaded(m_languages));
        return;
    }
    m_remoteLibraryManager.getLanguagesFromOpds();
}

namespace
{

QString getBookTags(const kiwix::Book& b)
{
    QStringList tagList = QString::fromStdString(b.getTags()).split(';');
    QMap<QString, bool> displayTagMap;
    for(auto tag: tagList) {
      if (tag[0] == '_') {
        auto splitTag = tag.split(":");
        displayTagMap[splitTag[0]] = splitTag[1] == "yes" ? true:false;
      }
    }
    QStringList displayTagList;
    if (displayTagMap["_videos"]) displayTagList << QObject::tr("Videos");
    if (displayTagMap["_pictures"]) displayTagList << QObject::tr("Pictures");
    if (!displayTagMap["_details"]) displayTagList << QObject::tr("Introduction only");
    return displayTagList.join(", ");
}

QString getFaviconUrl(const kiwix::Book& b)
{
    std::string url;
    try {
        auto item = b.getIllustration(48);
        url = item->getUrl();
    } catch (...) {
    }
    return QString::fromStdString(url);
}

QByteArray getFaviconData(const kiwix::Book& b)
{
    QByteArray qdata;
    try {
        // Try to obtain favicons only from local books (otherwise
        // kiwix::Book::Illustration::getData() attempts to download the image
        // on its own, whereas we want that operation to be performed
        // asynchronously by ThumbnailDownloader).
        if ( b.isPathValid() ) {
            const auto illustration = b.getIllustration(48);
            const std::string data = illustration->getData();

            qdata = QByteArray::fromRawData(data.data(), data.size());
            qdata.detach(); // deep copy
        }
    } catch ( ... ) {
        return QByteArray();
    }

    return qdata;
}

QVariant getFaviconDataOrUrl(const kiwix::Book& b)
{
    const QByteArray data = getFaviconData(b);
    return !data.isNull() ? QVariant(data) : QVariant(getFaviconUrl(b));
}

QVariant getBookAttribute(const kiwix::Book& b, const QString& a)
{
    if ( a == "id" )          return QString::fromStdString(b.getId());
    if ( a == "path" )        return QString::fromStdString(b.getPath());
    if ( a == "title" )       return QString::fromStdString(b.getTitle());
    if ( a == "description" ) return QString::fromStdString(b.getDescription());
    if ( a == "date" )        return QString::fromStdString(b.getDate());
    if ( a == "url" )         return QString::fromStdString(b.getUrl(kiwix::Book::AcquisitionLinkKind::DIRECT));
    if ( a == "name" )        return QString::fromStdString(b.getName());
    if ( a == "favicon")      return getFaviconDataOrUrl(b);
    if ( a == "size" )        return QString::number(b.getSize());
    if ( a == "tags" )        return getBookTags(b);

    return QVariant();
}

ContentManager::BookState getStateOfLocalBook(const kiwix::Book& book)
{
    if ( !book.isPathValid() ) {
        return ContentManager::BookState::ERROR_MISSING_ZIM_FILE;
    }

    // XXX: When a book is detected to be corrupted, information about that
    // XXX: has to be recorded somewhere so that we can return
    // XXX: ERROR_CORRUPTED_ZIM_FILE here

    return ContentManager::BookState::AVAILABLE_LOCALLY_AND_HEALTHY;
}

} // unnamed namespace

ContentManager::BookInfo ContentManager::getBookInfos(QString id, const QStringList &keys)
{
    const kiwix::Book* b = nullptr;
    bool preferRemote = false;
    try {
        b = &mp_library->getBookById(id);
        if ( mp_library->isBookBeingDownloaded(id) ) {
            // The book is still being downloaded and has been entered into the
            // local library for technical reasons only. Get the book info from
            // the remote library, if possible.
            preferRemote = true;
        }
    } catch (...) {}

    if ( !b || preferRemote ) {
        try {
            b = &mp_remoteLibrary->getBookById(id.toStdString());
        } catch(...) {}
    }

    BookInfo values;
    for(auto& key: keys){
        values.insert(key, b ? getBookAttribute(*b, key) : "");
    }

    return values;
}

ContentManager::BookState ContentManager::getBookState(QString bookId)
{
    if ( const auto downloadState = DownloadManager::getDownloadState(bookId) ) {
        return downloadState->getStatus() == DownloadState::PAUSED
             ? BookState::DOWNLOAD_PAUSED
             : BookState::DOWNLOADING;
             // TODO: a download may be in error state
    }

    try {
        const kiwix::Book& b = mp_library->getBookById(bookId);
        return !mp_library->isBookBeingDownloaded(bookId)
             ? getStateOfLocalBook(b)
             : BookState::ERROR_MISSING_ZIM_FILE;
    } catch (...) {}

    try {
        const kiwix::Book& b = mp_remoteLibrary->getBookById(bookId.toStdString());
        return !b.getUrl(kiwix::Book::AcquisitionLinkKind::BITTORRENT).empty()
             ? BookState::AVAILABLE_ONLINE
             : BookState::METADATA_ONLY;
    } catch (...) {}

    return BookState::INVALID;
}

void ContentManager::openBookWithIndex(const QModelIndex &index)
{
    auto bookNode = static_cast<Node*>(index.internalPointer());
    const QString bookId = bookNode->getBookId();
    if ( getBookState(bookId) == BookState::AVAILABLE_LOCALLY_AND_HEALTHY ) {
        openBook(bookId);
    }
}

void ContentManager::openBook(const QString &id)
{
    QUrl url("zim://"+id+".zim/");
    try {
        KiwixApp::instance()->openUrl(url, true);
    } catch (const std::exception& e) {
        auto tabBar = KiwixApp::instance()->getTabWidget();
        tabBar->closeTab(1);
        auto text = gt("zim-open-fail-text");
        text = text.replace("{{ZIM}}", QString::fromStdString(mp_library->getBookById(id).getPath()));
        auto title = gt("zim-open-fail-title");
        KiwixApp::instance()->showMessage(text, title, QMessageBox::Warning);
        mp_library->removeBookFromLibraryById(id);
        tabBar->setCurrentIndex(0);
        emit(booksChanged());
    }
}

void ContentManager::openBookPreview(const QString &id)
{
    try {
        const std::string &downloadUrl =
            mp_remoteLibrary->getBookById(id.toStdString()).getUrl(kiwix::Book::AcquisitionLinkKind::DIRECT);

        /* Extract the Zim name from the book's download URL */
        const auto zimNameStartIndex = downloadUrl.find_last_of('/') + 1;
        const std::string& zimName = downloadUrl.substr(
            zimNameStartIndex,
            downloadUrl.find(".zim", zimNameStartIndex) - zimNameStartIndex);

        const QUrl previewUrl = getRemoteLibraryUrl() + "/viewer#" + zimName.c_str();
        QDesktopServices::openUrl(previewUrl);
    } catch (...) {}
}

void ContentManager::removeDownload(QString bookId)
{
    DownloadManager::removeDownload(bookId);
    managerModel->setDownloadState(bookId, nullptr);
}

// Handles downloads that couldn't be started or restored. Any files on the disk
// are left alone: they may not belong to the download, and if they do, they are
// reused when the book is downloaded again.
void ContentManager::downloadDisappeared(QString bookId)
{
    removeDownload(bookId);
    try {
        if ( !mp_library->isBookBeingDownloaded(bookId) )
            return;
    } catch ( const std::out_of_range& ) {
        // If the download has disappeared as a result of some
        // obscure chain of events, the book may have disappeared too.
        return;
    }

    removeTorrentFile(bookId);
    mp_library->removeBookFromLibraryById(bookId);
    mp_library->save();
    emit(mp_library->booksChanged());
}

void ContentManager::downloadCompleted(QString bookId, QString path)
{
    removeDownload(bookId);
    removeTorrentFile(bookId);
    kiwix::Book bCopy(mp_library->getBookById(bookId));
    bCopy.setPath(QDir::toNativeSeparators(path).toStdString());
    bCopy.setPathValid(true);
    // removing book url so that download link in kiwix-serve is not displayed.
    bCopy.setUrl(kiwix::Book::AcquisitionLinkKind::DIRECT, "");
    mp_library->getKiwixLibrary()->addOrUpdateBook(bCopy);
    mp_library->save();
    mp_library->bookmarksChanged();
    if (!m_local) {
        emit(oneBookChanged(bookId));
    } else {
        emit(mp_library->booksChanged());
    }
}

void ContentManager::updateDownload(QString bookId, const DownloadInfo& downloadInfo)
{
    const auto downloadState = DownloadManager::getDownloadState(bookId);
    if ( downloadState ) {
        const auto downloadPath = downloadInfo["path"].toString();
        if ( downloadInfo["status"].toString() == "completed" ) {
            downloadCompleted(bookId, downloadPath);
        } else {
            mp_library->updateBookBeingDownloaded(bookId, downloadPath);
            const bool wasPaused = downloadState->getStatus() == DownloadState::PAUSED;
            downloadState->update(downloadInfo);
            managerModel->updateDownload(bookId);

            // Report the failure only once after the download has been started
            // or resumed
            const bool isPaused = downloadState->getStatus() == DownloadState::PAUSED;
            if ( downloadInfo["status"].toString() == "error" && isPaused && !wasPaused ) {
                reportDownloadFailure(bookId, downloadInfo["error"].toString());
            }
        }
    }
}

void ContentManager::reportDownloadFailure(QString bookId, QString errorText)
{
    std::cerr << "The download of book " << bookId.toStdString()
              << " failed: " << errorText.toStdString() << std::endl;

    const auto& book = mp_library->getBookById(bookId);
    auto text = gt("download-failed-text");
    text = text.replace("{{ZIM}}", QString::fromStdString(book.getTitle()));
    text = text.replace("{{ERROR}}", errorText);
    handleError(gt("error-title"), text);
}

void ContentManager::handleError(QString errSummary, QString errDetails)
{
    showErrorBox(KiwixAppError(errSummary, errDetails), mp_view);
}

void ContentManager::downloadBook(const QString &id)
{
    kiwix::Book book = getRemoteOrLocalBook(id);
    const auto downloadPath = getSettingsManager()->getDownloadDir();

    try {
        DownloadManager::checkThatBookCanBeDownloaded(book, downloadPath);
    } catch ( const KiwixAppError& err ) {
        showErrorBox(err, mp_view);
        return;
    }

    mp_library->addBookBeingDownloaded(book, downloadPath);
    mp_library->save();

    DownloadManager::addRequest(DownloadState::CREATE, id);
    const auto downloadState = DownloadManager::getDownloadState(id);
    managerModel->setDownloadState(id, downloadState);

    const auto url = book.getUrl(kiwix::Book::AcquisitionLinkKind::BITTORRENT);
    qInfo() << "Getting torrent file " << QString::fromStdString(url) << " ...";
    m_torrentFileDownloader.addDownload(QString::fromStdString(url), id);
}

void ContentManager::torrentFileDownloadComplete(QString id,
                                                 QString url,
                                                 QByteArray torrentFileData)
{
    try {
        const auto torrentFilePath = DownloadManager::getTorrentFilePath(id);
        saveTorrentFile(torrentFilePath, torrentFileData);
        qInfo() << "Obtained torrent file " << url;
        DownloadManager::addRequest(DownloadState::START, id);
    } catch (const KiwixAppError& err) {
        downloadDisappeared(id);
        emit error(err.summary(), err.details());
    }
}

void ContentManager::torrentFileDownloadFailed(QString id, QString url)
{
    qInfo() << "Failed to obtain torrent file " << url;
    downloadDisappeared(id);

    auto errorText = gt("failed-to-fetch-torrent-file");
    errorText = errorText.replace("{{URL}}", url);
    emit error(gt("error-title"), errorText);
}

// This function is called asynchronously in a worker thread processing all
// download operations. The call is initiated in torrentFileDownloadComplete().
void ContentManager::startDownload(QString id)
{
    const kiwix::Book book = mp_library->getBookById(id);
    try {
        DownloadManager::startDownload(book);
    } catch ( const KiwixAppError& err ) {
        // Must be handled in the main thread, hence the signal
        emit DownloadManager::downloadDisappeared(id);
        emit error(err.summary(), err.details());
        return;
    }

    emit(oneBookChanged(id));
}

const kiwix::Book& ContentManager::getRemoteOrLocalBook(const QString &id)
{
    try {
        return mp_remoteLibrary->getBookById(id.toStdString());
    } catch (...) {
        return mp_library->getBookById(id);
    }
}

QString ContentManager::getRemoteLibraryUrl() const
{
    auto host = m_remoteLibraryManager.getCatalogHost();
    auto port = m_remoteLibraryManager.getCatalogPort();
    return port == 443 ? "https://" + host
                        : "http://" + host + ":" + QString::number(port);
}

static const char MSG_FOR_PREVENTED_RMSTAR_OPERATION[] = R"(
    BUG: Errare humanum est.
    BUG: Kiwix developers are human, but we try to ensure that our mistakes
    BUG: don't cause harm to our users.
    BUG: If we didn't detect this situation we could have erased a lot of files
    BUG: on your computer.
)";

void ContentManager::eraseBookFilesFromComputer(const std::string& bookPath, bool moveToTrash)
{
    const std::string dirPath = kiwix::removeLastPathElement(bookPath);
    const std::string fileName = kiwix::getLastPathElement(bookPath);
    const std::string fileGlob = fileName + "*";

    if ( fileGlob == "*" ) {
        std::cerr << MSG_FOR_PREVENTED_RMSTAR_OPERATION << std::endl;
        return;
    }

    QDir dir(QString::fromStdString(dirPath), QString::fromStdString(fileGlob));
    QStringList files;
    const QString qFileName = QString::fromStdString(fileName);
    const bool isLegacySplit = qFileName.endsWith(".zim")
            && !dir.exists(qFileName) && dir.exists(qFileName + "aa");
    if ( qFileName.endsWith(".zimaa") || isLegacySplit ) {
        // A split ZIM: collect all of its parts, even after a gap.
        // libzim < 9.7.0 stores the path of book.zimaa as book.zim
        const QString stem = isLegacySplit ? qFileName : qFileName.chopped(2);
        for (int i = 0; i < 26 * 26; ++i) {
            const QString part = stem + QChar('a' + i / 26) + QChar('a' + i % 26);
            if ( dir.exists(part) )
                files.append(part);
        }
    } else if ( qFileName.endsWith(".zim") ) {
        files.append(qFileName);
    } else {
        files = dir.entryList();
    }
    for(const QString& file: files) {
        if (moveToTrash)
            QFile::moveToTrash(dir.filePath(file));
        else
            dir.remove(file);
    }
}

QString formatText(QString text)
{
    QString finalText = "<br><br><i>";
    finalText += text;
    finalText += "</i>";
    return finalText;
}

void ContentManager::reallyEraseBook(const QString& id, bool moveToTrash)
{
    auto tabBar = KiwixApp::instance()->getTabWidget();
    tabBar->closeTabsByZimId(id);
    eraseBookFilesFromComputer(mp_library->getBookFilePath(id), moveToTrash);
    mp_library->removeBookFromLibraryById(id);
    mp_library->save();
    emit mp_library->bookmarksChanged();
    if (m_local) {
        emit(bookRemoved(id));
    } else {
        emit(oneBookChanged(id));
    }
    getSettingsManager()->deleteSettings(id);
    emit booksChanged();
}

void ContentManager::eraseBook(const QString& id)
{
    auto text = gt("delete-book-text");
    const auto moveToTrash = getSettingsManager()->getMoveToTrash();
    if (moveToTrash) {
        text += formatText(gt("move-files-to-trash-text"));
    } else {
        text += formatText(gt("perma-delete-files-text"));
    }
    text = text.replace("{{ZIM}}", QString::fromStdString(mp_library->getBookById(id).getTitle()));
    showConfirmBox(gt("delete-book"), text, mp_view, [=]() {
        reallyEraseBook(id, moveToTrash);
    });
}

void ContentManager::pauseBook(const QString& id, QModelIndex index)
{
    DownloadManager::addRequest(DownloadState::PAUSE, id);
    managerModel->triggerDataUpdateAt(index);
}

void ContentManager::resumeBook(const QString& id, QModelIndex index)
{
    DownloadManager::addRequest(DownloadState::RESUME, id);
    managerModel->triggerDataUpdateAt(index);
}

void ContentManager::cancelBook(const QString& id)
{
    auto text = gt("cancel-download-text");
    text = text.replace("{{ZIM}}", QString::fromStdString(mp_library->getBookById(id).getTitle()));
    showConfirmBox(gt("cancel-download"), text, mp_view, [=]() {
        DownloadManager::addRequest(DownloadState::CANCEL, id);
    });
}

void ContentManager::downloadWasCancelled(const QString& id)
{
    removeDownload(id);
    removeTorrentFile(id);

    // incompleted downloaded file should be perma deleted
    QFile::remove(QString::fromStdString(mp_library->getBookFilePath(id)));
    mp_library->removeBookFromLibraryById(id);
    mp_library->save();
    if (m_local) {
        emit(mp_library->booksChanged());
    } else {
        emit(oneBookChanged(id));
    }
}

void ContentManager::setCurrentLanguage(FilterList langPairList)
{
    QStringList languageList;
    for (auto &langPair : langPairList) {
        languageList.append(langPair.second);
    }
    languageList.sort();
    for (auto &language : languageList) {
        if (language.length() == 2) {
          try {
            language = QString::fromStdString(
                         kiwix::converta2toa3(language.toStdString()));
          } catch (std::out_of_range&) {}
        }
    }
    auto newLanguage = languageList.join(",");
    if (m_currentLanguage == newLanguage)
        return;
    m_currentLanguage = newLanguage;
    getSettingsManager()->setLanguage(langPairList);
    emit(currentLangChanged());
    emit(filterParamsChanged());
}

void ContentManager::setCurrentCategoryFilter(QStringList categoryList)
{
    categoryList.sort();
    if (m_categoryFilter == categoryList.join(","))
        return;
    m_categoryFilter = categoryList.join(",");
    getSettingsManager()->setCategory(categoryList);
    emit(filterParamsChanged());
}

void ContentManager::setCurrentContentTypeFilter(FilterList contentTypeFiltersPairList)
{
    QStringList contentTypeFilters;
    for (auto &ctfPair : contentTypeFiltersPairList) {
        contentTypeFilters.append(ctfPair.second);
    }
    m_contentTypeFilters = contentTypeFilters;
    getSettingsManager()->setContentType(contentTypeFiltersPairList);
    emit(filterParamsChanged());
}

void ContentManager::updateLibrary() {
    if (m_local) {
        emit(pendingRequest(false));
        emit(booksChanged());
        return;
    }
    ++m_remoteLibraryUpdateId;
    try {
        emit(pendingRequest(true));
        m_remoteLibraryManager.doUpdate(m_remoteLibraryUpdateId, m_currentLanguage, m_categoryFilter);
    } catch (const std::runtime_error& e) {
        handleRemoteLibraryError(e.what());
    }
}

namespace
{

// Technical description of the problem, intended for the log
QString describeInvalidCatalog(const QString& content, const QString& url)
{
    return QString("%1 replied with an invalid catalog (%2 characters): %3")
               .arg(url, QString::number(content.size()), content.left(200));
}

} // unnamed namespace

void ContentManager::updateRemoteLibrary(int updateId, const QString& content) {
    if ( updateId != m_remoteLibraryUpdateId ) {
        // Another update has been requested in the meantime
        return;
    }

    (void) QtConcurrent::run([=]() {
        const auto library = kiwix::Library::create();
        kiwix::Manager manager(library);
        const bool isValid = manager.readOpds(content.toStdString(), getRemoteLibraryUrl().toStdString());

        // This is a worker thread, so let the main thread handle the result
        QMetaObject::invokeMethod(this, [=]() {
            if ( updateId != m_remoteLibraryUpdateId ) {
                // Another update has been requested during parsing
                return;
            }
            // An invalid catalog must not leave the previous library in use
            setRemoteLibrary(isValid ? library : kiwix::Library::create());
            if ( !isValid ) {
                handleRemoteLibraryError(describeInvalidCatalog(content, getRemoteLibraryUrl()));
            }
        }, Qt::QueuedConnection);
    });
}

void ContentManager::setRemoteLibrary(kiwix::LibraryPtr library)
{
    mp_remoteLibrary = library;
    emit(booksChanged());
    emit(pendingRequest(false));
}

void ContentManager::handleRemoteLibraryError(const QString& errorDetails)
{
    qWarning() << "Failed to load the online catalog:" << errorDetails;
    // The user may have switched to the local files in the meantime
    if ( !m_local ) {
        mp_view->showError(gt("catalog-error-text"));
    }
}

void ContentManager::updateLanguages(const QString& content) {
    auto languages = kiwix::readLanguagesFromFeed(content.toStdString());
    LanguageList tempLanguages;
    for (auto language : languages) {
        auto code = QString::fromStdString(language.first);
        auto title = QString::fromStdString(language.second);
        tempLanguages.push_back({title, code});
    }
    m_languages = tempLanguages;
    emit(languagesLoaded(m_languages));
}

void ContentManager::updateCategories(const QString& content) {;
    auto categories = kiwix::readCategoriesFromFeed(content.toStdString());
    QStringList tempCategories;
    for (auto catg : categories) {
        tempCategories.push_back(QString::fromStdString(catg));
    }
    m_categories = tempCategories;
    emit(categoriesLoaded(m_categories));
}

void ContentManager::setSearch(const QString &search)
{
    m_searchQuery = search;
    emit(booksChanged());
}

QStringList ContentManager::getBooksVisibleInLocalLibrary(kiwix::Filter filter) const
{
    filter.local(true);
    QStringList list;
    for ( const auto& bookId : mp_library->listBookIds(filter, m_sortBy, m_sortOrderAsc) ) {
        // Books being downloaded are listed too, since they
        // may be missing from the online catalog
        if ( mp_library->getBookById(bookId).isPathValid()
          || mp_library->isBookBeingDownloaded(bookId) ) {
            list.append(bookId);
        }
    }
    return list;
}

QStringList ContentManager::getBookIds()
{
    kiwix::Filter filter;
    std::vector<std::string> acceptTags, rejectTags;

    for (auto &contentTypeFilter : m_contentTypeFilters) {
        acceptTags.push_back(contentTypeFilter.toStdString());
    }

    filter.acceptTags(acceptTags);
    filter.rejectTags(rejectTags);
    filter.query(m_searchQuery.toStdString());
    if (m_currentLanguage != "")
        filter.lang(m_currentLanguage.toStdString());
    if (m_categoryFilter != "")
        filter.category(m_categoryFilter.toStdString());

    if (m_local) {
        return getBooksVisibleInLocalLibrary(filter);
    } else {
        filter.remote(true);
        auto bookIds = mp_remoteLibrary->filter(filter);
        mp_remoteLibrary->sort(bookIds, m_sortBy, m_sortOrderAsc);
        QStringList list;
        for(auto& bookId:bookIds) {
            list.append(QString::fromStdString(bookId));
        }
        return list;
    }
}

void ContentManager::setSortBy(const QString& sortBy, const bool sortOrderAsc)
{
    if (sortBy == "unsorted") {
        m_sortBy = kiwix::UNSORTED;
    } else if (sortBy == "title") {
        m_sortBy = kiwix::TITLE;
    } else if (sortBy == "size") {
        m_sortBy = kiwix::SIZE;
    } else if (sortBy == "date") {
        m_sortBy = kiwix::DATE;
    }
    m_sortOrderAsc = sortOrderAsc;
    emit(booksChanged());
}

////////////////////////////////////////////////////////////////////////////////
// Directory monitoring stuff
////////////////////////////////////////////////////////////////////////////////

void ContentManager::setMonitoredDirectories(QStringSet dirList)
{
    for (auto path : m_watcher.directories()) {
        m_watcher.removePath(path);
    }

    // drop the pending jobs, all directories are going to be scanned anyway
    m_dirMonitoringPool.clear();
    (void) QtConcurrent::run(&m_dirMonitoringPool, [=]() {
        resetKnownZims(dirList);
    });

    for (auto dir : dirList) {
        if (dir != "") {
            m_watcher.addPath(dir);
            asyncUpdateLibraryFromDir(dir);
        }
    }
}

void ContentManager::resetKnownZims(QStringSet dirList)
{
    m_knownZimsInDir.clear();
    MonitoredZimFileInfo libraryZimFileInfo;
    libraryZimFileInfo.status = MonitoredZimFileInfo::ADDED_TO_THE_LIBRARY;
    for (auto dir : dirList) {
        if (dir != "") {
            auto& zimsInDir = m_knownZimsInDir[dir];
            for ( auto fname : mp_library->getLibraryZimsFromDir(dir) ) {
                // libzim < 9.7.0 stores the path of a split book.zimaa as book.zim
                const QString path = dir + "/" + fname;
                if ( !QFile::exists(path) && QFile::exists(path + "aa") ) {
                    // Only if it is the same book, not merely the same name
                    try {
                        const zim::Archive archive((path + "aa").toStdString());
                        const auto nativePath = QDir::toNativeSeparators(path).toStdString();
                        const auto book = mp_library->getKiwixLibrary()->getBookByPath(nativePath);
                        if ( book.getId() == std::string(archive.getUuid()) )
                            fname += "aa";
                    } catch (const std::exception&) {}
                }
                zimsInDir.insert(fname, libraryZimFileInfo);
            }
        }
    }
}

void ContentManager::asyncUpdateLibraryFromDir(QString dir)
{
    (void) QtConcurrent::run(&m_dirMonitoringPool, [=]() {
        updateLibraryFromDir(dir);
    });
}

void ContentManager::handleDisappearedZimFiles(const QString& dirPath, const QStringSet& fileNames)
{
    const auto kiwixLib = mp_library->getKiwixLibrary();
    auto& zimsInDir = m_knownZimsInDir[dirPath];
    for (const auto& file : fileNames) {
        const auto bookPath = QDir::toNativeSeparators(dirPath + "/" + file);
        try {
            DBGOUT("directory monitoring: file disappeared: " << bookPath);
            const auto book = [&]() {
                try {
                    return kiwixLib->getBookByPath(bookPath.toStdString());
                } catch (const std::out_of_range&) {
                    if ( !file.endsWith(".zimaa") || QFile::exists(bookPath.chopped(2)) )
                        throw;
                    // libzim < 9.7.0 stores the path without the trailing "aa"
                    return kiwixLib->getBookByPath(bookPath.chopped(2).toStdString());
                }
            }();
            if ( handleDisappearedBook(QString::fromStdString(book.getId())) ) {
                zimsInDir.remove(file);
            }
        } catch (const std::exception& err) {
            DBGOUT("directory monitoring: "
                   "error while dropping the disappeared book: " << err.what());
            // the book was removed by the user via the UI
            zimsInDir.remove(file);
        }
    }
}

size_t ContentManager::handleNewZimFiles(const QString& dirPath, const QStringSet& fileNames)
{
    size_t countOfSuccessfullyAddedZims = 0;
    for (const auto& file : fileNames) {
        const bool addedToLib = handleZimFileInMonitoredDirLogged(dirPath, file);
        countOfSuccessfullyAddedZims += addedToLib;
    }
    return countOfSuccessfullyAddedZims;
}

namespace
{

#ifndef QT_NO_DEBUG

// indexed by MonitoredZimFileInfo::ZimFileStatus enum
const char* monitoredDirZimFileHandlingMsgs[] = {
    "",
    "it is being downloaded by us, ignoring...",
    "the file was added to the library",
    "the file could not be added to the library",
    "it is an unchanged known bad zim file",
    "deferring the check of a bad zim file",
    "a deferred request to check the bad zim file is pending"
};

#endif

} // unnamed namespace

bool ContentManager::handleZimFileInMonitoredDirLogged(QString dir, QString fileName)
{
    DBGOUT("ContentManager::handleZimFileInMonitoredDir(" << dir << ", " << fileName << ")");
    const int status = handleZimFileInMonitoredDir(dir, fileName);
    DBGOUT("\t" << monitoredDirZimFileHandlingMsgs[status]);
    return status == MonitoredZimFileInfo::ADDED_TO_THE_LIBRARY;
}

bool ContentManager::MonitoredZimFileInfo::fileKeepsBeingModified() const
{
    // A file is considered stable if it has stayed unchanged for at least
    // this long.
    const qint64 FILE_STABILITY_DURATION_MS = 1000;

    const QDateTime now = QDateTime::currentDateTime();
    return this->lastModified > now.addMSecs(-FILE_STABILITY_DURATION_MS);
}

bool ContentManager::MonitoredZimFileInfo::failedRecently() const
{
    // A file that couldn't be added is watched for changes for this long,
    // since copying it may have only paused.
    const qint64 RETRY_WINDOW_MS = 30000;

    const QDateTime now = QDateTime::currentDateTime();
    return this->lastFailure.isValid()
        && this->lastFailure > now.addMSecs(-RETRY_WINDOW_MS);
}

void ContentManager::MonitoredZimFileInfo::updateStatus(const MonitoredZimFileInfo& prevInfo)
{
    Q_ASSERT(prevInfo.status != ADDED_TO_THE_LIBRARY);

    if ( prevInfo.status == PROCESS_LATER ) {
        this->status = DEFERRED_PROCESSING_ALREADY_PENDING;
    } else if ( this->lastModified == prevInfo.lastModified
             && this->size == prevInfo.size
             && this->splitPartsState == prevInfo.splitPartsState ) {
        this->status = prevInfo.failedRecently()
                     ? PROCESS_LATER
                     : UNCHANGED_KNOWN_BAD_ZIM_FILE;
    } else if ( this->fileKeepsBeingModified() ) {
        this->status = PROCESS_LATER;
    } else {
        this->status = PROCESS_NOW;
    }
}

ContentManager::MonitoredZimFileInfo ContentManager::getMonitoredZimFileInfo(QString dir, QString fileName) const
{
    const auto bookPath = QDir::toNativeSeparators(dir + "/" + fileName);

    MonitoredZimFileInfo zimFileInfo;

    const QFileInfo fileInfo(bookPath);
    zimFileInfo.lastModified = fileInfo.lastModified();
    zimFileInfo.size = fileInfo.size();

    if ( fileName.endsWith(".zimaa") ) {
        // The other parts of a split ZIM may still be being copied after the
        // first one is complete, so they must be taken into account too.
        const QString pathStem = bookPath.chopped(2);
        for (int i = 1; i < 26 * 26; ++i) {
            const QFileInfo part(pathStem + QChar('a' + i / 26) + QChar('a' + i % 26));
            if ( !part.exists() )
                break;
            zimFileInfo.splitPartsState += QString("%1:%2;").arg(part.size())
                    .arg(part.lastModified().toMSecsSinceEpoch());
            zimFileInfo.lastModified = std::max(zimFileInfo.lastModified, part.lastModified());
        }
    }

    const auto& zimsInDir = m_knownZimsInDir[dir];
    const auto fileInfoEntry = zimsInDir.constFind(fileName);
    if ( fileInfoEntry != zimsInDir.constEnd() ) {
        zimFileInfo.updateStatus(fileInfoEntry.value());
    }

    return zimFileInfo;
}

int ContentManager::handleZimFileInMonitoredDir(QString dir, QString fileName)
{
    const auto bookPath = QDir::toNativeSeparators(dir + "/" + fileName);

    if ( mp_library->isBeingDownloadedByUs(bookPath) ) {
        return MonitoredZimFileInfo::BEING_DOWNLOADED_BY_US;
    }

    MonitoredZimFileInfo zfi = getMonitoredZimFileInfo(dir, fileName);
    if ( zfi.status == MonitoredZimFileInfo::PROCESS_LATER ) {
        deferHandlingOfZimFileInMonitoredDir(dir, fileName);
    } else if ( zfi.status == MonitoredZimFileInfo::PROCESS_NOW ) {
        kiwix::Manager manager(mp_library->getKiwixLibrary());
        const bool addedToLib = manager.addBookFromPath(bookPath.toStdString());
        zfi.status = addedToLib
                   ? MonitoredZimFileInfo::ADDED_TO_THE_LIBRARY
                   : MonitoredZimFileInfo::COULD_NOT_BE_ADDED_TO_THE_LIBRARY;
        if ( !addedToLib ) {
            zfi.lastFailure = QDateTime::currentDateTime();
        }
        m_knownZimsInDir[dir].insert(fileName, zfi);
        if ( !addedToLib ) {
            // The file may still be being copied. Its further growth won't
            // trigger QFileSystemWatcher::directoryChanged().
            deferHandlingOfZimFileInMonitoredDir(dir, fileName);
        }
    }
    return zfi.status;
}

ContentManager::QStringSet ContentManager::getLibraryZims(QString dirPath) const
{
    QStringSet zimFileNames;
    const auto& zimsInDir = m_knownZimsInDir[dirPath];
    for ( auto it = zimsInDir.begin(); it != zimsInDir.end(); ++it ) {
        if ( it.value().status == MonitoredZimFileInfo::ADDED_TO_THE_LIBRARY )
            zimFileNames.insert(it.key());
    }
    return zimFileNames;
}

void ContentManager::updateLibraryFromDir(QString dirPath)
{
    const QDir dir(dirPath);
    const QStringSet zimsPresentInLib = getLibraryZims(dirPath);

    QStringSet zimsInDir;
    for (const auto &file : dir.entryList({"*.zim", "*.zimaa"})) {
        zimsInDir.insert(file);
    }

    const QStringSet zimsNotInLib = zimsInDir - zimsPresentInLib;
    const QStringSet removedZims = zimsPresentInLib - zimsInDir;
    handleDisappearedZimFiles(dirPath, removedZims);
    const auto countOfAddedZims = handleNewZimFiles(dirPath, zimsNotInLib);
    if (!removedZims.empty() || countOfAddedZims != 0) {
        mp_library->save();
        emit(booksChanged());
    }
}

void ContentManager::handleZimFileInMonitoredDirDeferred(QString dir, QString fileName)
{
    DBGOUT("ContentManager::handleZimFileInMonitoredDirDeferred(" << dir << ", " << fileName << ")");
    auto& zimsInDir = m_knownZimsInDir[dir];
    if ( zimsInDir.value(fileName).status != MonitoredZimFileInfo::PROCESS_LATER ) {
        // this deferred check is no longer relevant
        return;
    }
    zimsInDir[fileName].status = MonitoredZimFileInfo::PROCESS_NOW;
    if ( handleZimFileInMonitoredDirLogged(dir, fileName) ) {
        mp_library->save();
        emit(booksChanged());
    }
}

void ContentManager::deferHandlingOfZimFileInMonitoredDir(QString dir, QString fname)
{
    const qint64 DEBOUNCING_DELAY_MILLISECONDS = 1000;

    m_knownZimsInDir[dir][fname].status = MonitoredZimFileInfo::PROCESS_LATER;

    QTimer::singleShot(DEBOUNCING_DELAY_MILLISECONDS, this, [=]() {
        (void) QtConcurrent::run(&m_dirMonitoringPool, [=]() {
            handleZimFileInMonitoredDirDeferred(dir, fname);
        });
    });
}

bool ContentManager::handleDisappearedBook(QString bookId)
{
    if ( KiwixApp::instance()->getTabWidget()->getTabZimIds().contains(bookId) )
        return false;

    mp_library->removeBookFromLibraryById(bookId);
    return true;
}
