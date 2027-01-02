#include "library.h"
#include "kiwixapp.h"

#include <kiwix/manager.h>
#include <kiwix/tools.h>
#include <zim/item.h>

#include <QtDebug>
#include <QtConcurrent/QtConcurrentRun>
#include <QFileInfo>


class LibraryManipulator: public kiwix::LibraryManipulator {
  public:
    LibraryManipulator(Library* p_library)
        : kiwix::LibraryManipulator(p_library->getKiwixLibrary())
        , mp_library(p_library)
    {}
    virtual ~LibraryManipulator() {}
    bool addBookToLibrary(kiwix::Book book) {
        auto ret = mp_library->mp_library->addBook(book);
        emit(mp_library->booksChanged());
        return ret;
    }
    void addBookmarkToLibrary(kiwix::Bookmark bookmark) {
        mp_library->mp_library->addBookmark(bookmark);
    }
    Library* mp_library;
};

Library::Library()
  : mp_library(kiwix::Library::create())
{
}

void Library::load(const QString& libraryDirectory)
{
    m_libraryDirectory = libraryDirectory;
    auto manager = kiwix::Manager(LibraryManipulator(this));
    manager.readFile(kiwix::appendToDirectory(m_libraryDirectory.toStdString(),"library.opds"));
    const QString bookmarksFile = QDir(libraryDirectory).filePath("library.bookmarks.xml");
    // A missing file is normal for a new profile. If an existing file cannot
    // be parsed, keep it untouched: saving the empty in-memory list would
    // otherwise destroy the user's bookmarks.
    m_bookmarksFileCanBeSaved = !QFileInfo::exists(bookmarksFile)
        || manager.readBookmarkFile(bookmarksFile.toStdString());
    if (!m_bookmarksFileCanBeSaved) {
        qWarning() << "Could not read bookmarks file; preserving it:"
                   << bookmarksFile;
    }
    emit(booksChanged());
}

Library::~Library()
{
    save();
}

QString Library::openBookFromPath(const QString &zimPath)
{
    try {
        auto& book = mp_library->getBookByPath(zimPath.toStdString());
        return QString::fromStdString(book.getId());
    } catch(std::out_of_range& e) { }

    kiwix::Manager manager(mp_library);
    auto id =  manager.addBookFromPathAndGetId(zimPath.toStdString());
    if (id == "") {
        throw std::invalid_argument("invalid zim file");
    }
    save();
    emit(booksChanged());
    return QString::fromStdString(id);
}

std::shared_ptr<zim::Archive> Library::getArchive(const QString &zimId)
{
    const auto archive =  mp_library->getArchiveById(zimId.toStdString());
    if ( ! archive ) {
        throw std::out_of_range("ZIM file doesn't exist (or cannot be opened)");
    }
    return archive;
}

std::shared_ptr<zim::Searcher> Library::getSearcher(const QString &zimId)
{
    return mp_library->getSearcherById(zimId.toStdString());
}

QIcon Library::getBookIcon(const QString &zimId)
{
    static QIcon defaultIcon = QIcon(":/icons/placeholder-icon.png");
    try
    {
        const auto& book = getBookById(zimId);
        const auto illustration = book.getIllustration(48);
        const auto& content = illustration->getData();
        QPixmap pixmap;
        pixmap.loadFromData((const uchar*)content.data(), content.size());
        return QIcon(pixmap);
    }
    catch (...)
    {
        return defaultIcon;
    }
}

QStringList Library::getBookIds() const
{
    QStringList list;
    for(auto& id: mp_library->getBooksIds()) {
        list.append(QString::fromStdString(id));
    }
    return list;
}

QStringList Library::listBookIds(const kiwix::Filter& filter, kiwix::supportedListSortBy sortBy, bool ascending) const
{
    QStringList list;
    auto bookIds = mp_library->filter(filter);
    mp_library->sort(bookIds, sortBy, ascending);
    for(auto& id: bookIds) {
        list.append(QString::fromStdString(id));
    }
    return list;
}

void Library::addBookToLibrary(kiwix::Book &book)
{
    mp_library->addBook(book);
}

void Library::removeBookFromLibraryById(const QString& id) {
    mp_library->removeBookById(id.toStdString());
}

namespace
{

const char BEINGDOWNLOADEDSUFFIX[] = ".beingdownloadedbykiwix";

std::string pseudoPathOfAFileBeingDownloaded(const std::string& path)
{
    return path + BEINGDOWNLOADEDSUFFIX;
}

std::string dropSuffix(const std::string& str, const std::string& suffix)
{
    const size_t s = suffix.size();
    const size_t n = str.size();
    return n > s && str.substr(n - s, s) == suffix
         ? str.substr(0, n - s)
         : str;
}

} // unnamed namespace

std::string Library::getBookFilePath(const QString& bookId) const
{
    return dropSuffix(getBookById(bookId).getPath(), BEINGDOWNLOADEDSUFFIX);
}

void Library::addBookBeingDownloaded(const kiwix::Book& book, QString downloadDir)
{
    const QString downloadUrl = QString::fromStdString(book.getUrl(kiwix::Book::AcquisitionLinkKind::DIRECT));

    // XXX: This works if the URL is a direct link to a ZIM file
    // XXX: rather than to a torrent or a metalink file. In those cases
    // XXX: the file name of the download will be discovered after the
    // XXX: the metalink or torrent file is downloaded. Then the real
    // XXX: file name of a book must be set via updateBookBeingDownloaded();
    const QString fileName = downloadUrl.split('/').back();

    const QString path = QDir(downloadDir).absoluteFilePath(fileName);
    const std::string stlPath = QDir::toNativeSeparators(path).toStdString();

    kiwix::Book bookCopy(book);
    bookCopy.setPath(pseudoPathOfAFileBeingDownloaded(stlPath));
    addBookToLibrary(bookCopy);
}

void Library::updateBookBeingDownloaded(const QString& bookId, const QString& bookPath)
{
    if ( bookPath.isEmpty() )
        return;

    const kiwix::Book& book = getBookById(bookId);
    const auto bookPseudoPath = pseudoPathOfAFileBeingDownloaded(bookPath.toStdString());
    if ( bookPseudoPath != book.getPath() ) {
        kiwix::Book bookCopy(book);
        bookCopy.setPath(bookPseudoPath);
        mp_library->addOrUpdateBook(bookCopy);
        save();
    }
}

bool Library::isBeingDownloadedByUs(QString path) const
{
    const auto fakePath = pseudoPathOfAFileBeingDownloaded(path.toStdString());
    try {
        mp_library->getBookByPath(fakePath);
        return true;
    } catch ( const std::out_of_range& ) {
        return false;
    }
}

bool Library::isBookBeingDownloaded(const QString& bookId) const
{
    const auto path = QString::fromStdString(getBookById(bookId).getPath());
    return path.endsWith(BEINGDOWNLOADEDSUFFIX);
}

void Library::addBookmark(kiwix::Bookmark &bookmark)
{
    mp_library->addBookmark(bookmark);
    emit bookmarksChanged();
}

void Library::removeBookmark(const QString &zimId, const QString &url)
{
    mp_library->removeBookmark(zimId.toStdString(), url.toStdString());
    emit bookmarksChanged();
}

void Library::save()
{
    if (m_libraryDirectory.isEmpty()) {
        return;
    }
    mp_library->writeAsOPDS(kiwix::appendToDirectory(m_libraryDirectory.toStdString(),"library.opds"));
    if (m_bookmarksFileCanBeSaved) {
        mp_library->writeBookmarksToFile(
            kiwix::appendToDirectory(m_libraryDirectory.toStdString(), "library.bookmarks.xml"));
    }
}

Library::QStringSet Library::getLibraryZimsFromDir(QString dir) const
{
    QStringSet zimsInDir;
    for (const auto& id : mp_library->getBooksIds()) {
        QString filePath;
        try {
            // This may run outside of the GUI thread
            const auto book = mp_library->getBookByIdThreadSafe(id);
            filePath = QString::fromStdString(book.getPath());
        } catch (const std::out_of_range&) {
            continue; // the book was removed in the meantime
        }
        if ( filePath.endsWith(BEINGDOWNLOADEDSUFFIX) )
                continue;
        const QFileInfo fileInfo(filePath);
        if (fileInfo.absoluteDir() == dir) {
            zimsInDir.insert(fileInfo.fileName());
        }
    }
    return zimsInDir;
}

bool Library::readBookMarksFile(const std::string &filename)
{
    kiwix::Manager manager(mp_library);
    if (!manager.readBookmarkFile(filename))
        return false;

    m_bookmarksFileCanBeSaved = true;
    emit bookmarksChanged();
    return true;
}

const kiwix::Book &Library::getBookById(QString id) const
{
    return mp_library->getBookById(id.toStdString());
}
