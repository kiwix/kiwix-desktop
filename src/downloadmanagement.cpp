#include "downloadmanagement.h"

#include "kiwixapp.h"
#include "kiwixmessagebox.h"
#include "useragent.h"

#include <libtorrent/alert_types.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/settings_pack.hpp>

#include <QStorageInfo>
#include <QThread>

////////////////////////////////////////////////////////////////////////////////
// DowloadState
////////////////////////////////////////////////////////////////////////////////

namespace
{

std::string getDirPath(const std::string& path)
{
    QFileInfo f(QString::fromStdString(path));
    return f.absoluteDir().path().toStdString();
}

DownloadState::Status getDownloadStatus(QString status)
{
    if ( status == "active" )    return DownloadState::DOWNLOADING;
    if ( status == "paused" )    return DownloadState::PAUSED;
    if ( status == "waiting" )   return DownloadState::WAITING;
    if ( status == "error" )     return DownloadState::DOWNLOAD_ERROR;
    return DownloadState::UNKNOWN;
}

} // unnamed namespace

// Uses binary (base 1024) units with the IEC names (KiB, MiB, ...).
QString beautifyBytesValue(double bytes)
{
    const QStringList units = {"bytes", "KiB", "MiB", "GiB",
                               "TiB", "PiB", "EiB"};
    int unitIndex = 0;
    // Values that would be rounded up to 1024 go to the next unit.
    while (bytes >= 1023.5 && unitIndex < units.size() - 1) {
        bytes /= 1024;
        unitIndex++;
    }

    // One decimal for values displayed as less than 10, none otherwise.
    // Bytes are always displayed as a whole number.
    const int decimals = unitIndex > 0 && bytes < 9.95 ? 1 : 0;
    return QString::number(bytes, 'f', decimals) + " " + units[unitIndex];
}

bool DownloadState::isLateUpdateInfo(const DownloadInfo& info) const
{
    if ( ! stateChangeHasBeenRequested() )
       return false;

    const auto updateRequestTime = info["updateRequestTime"].toDouble();
    return updateRequestTime < lastUpdated.time_since_epoch().count();
}

void DownloadState::update(const DownloadInfo& info)
{
    const auto completedBytes = info["completedLength"].toDouble();
    const auto totalBytes = info["totalLength"].toDouble();
    const double percentage = totalBytes > 0.0 ? (completedBytes / totalBytes) : 0.0;

    progress = QString::number(100 * percentage, 'g', 3).toDouble();
    completedLength = beautifyBytesValue(completedBytes);
    downloadSpeed = beautifyBytesValue(info["downloadSpeed"].toDouble()) + "/s";
    if ( !isLateUpdateInfo(info) ) {
        status = getDownloadStatus(info["status"].toString());
    }
    lastUpdated = std::chrono::steady_clock::now();
}

double DownloadState::timeSinceLastUpdate() const
{
    typedef std::chrono::duration<double> Seconds;

    const auto dt = std::chrono::steady_clock::now() - lastUpdated;
    return std::chrono::duration_cast<Seconds>(dt).count();
}

QString DownloadState::getDownloadSpeed() const
{
    return timeSinceLastUpdate() > 2.0 ? "---" : downloadSpeed;
}

std::shared_ptr<DownloadState> DownloadState::createRestored()
{
    const auto d = std::make_shared<DownloadState>(PAUSED);
    d->restored = true;
    d->mustReportFailure = false; // not until the user resumes the download
    return d;
}

void DownloadState::resumptionFailed()
{
    status = PAUSED;
    lastUpdated = std::chrono::steady_clock::now();
}

void DownloadState::changeState(Action action)
{
    const auto oldStatus = status;
    if ( action == START ) {
        assert(status == NEWBORN || status == RESUME_REQUESTED);
        status = UNKNOWN;
    } else if ( action == PAUSE ) {
        if ( status == DOWNLOADING ) {
            status = PAUSE_REQUESTED;
        }
    } else if ( action == RESUME ) {
        if ( status == PAUSED ) {
            status = RESUME_REQUESTED;
        }
    } else if ( action == CANCEL ) {
        // This must be possible also while the torrent file is being fetched,
        // since otherwise the download would be started when the file arrives
        if ( status == DOWNLOADING || status == PAUSED || status == UNKNOWN
          || status == NEWBORN || status == RESUME_REQUESTED ) {
            status = CANCEL_REQUESTED;
        }
    }

    if ( status != oldStatus ) {
        lastUpdated = std::chrono::steady_clock::now();
    }
}

////////////////////////////////////////////////////////////////////////////////
// DowloadManager
////////////////////////////////////////////////////////////////////////////////

DownloadManager::DownloadManager(const Library* lib)
    : mp_library(lib)
{
    lt::settings_pack settings;
    settings.set_str(lt::settings_pack::user_agent, kiwixUserAgent().toStdString());
    // By default libtorrent only sends the User-Agent with the first request
    // of each web seed connection
    settings.set_bool(lt::settings_pack::always_send_user_agent, true);
    m_libtorrentSession.apply_settings(settings);

    restoreDownloads();
}

DownloadManager::~DownloadManager()
{
    if ( mp_downloadUpdaterThread )
    {
        QThread* t = mp_downloadUpdaterThread;
        mp_downloadUpdaterThread = nullptr; // tell the thread to terminate

        // At this point the thread may be stuck waiting for data.
        // Let's wake it up.
        m_requestQueue.enqueue({DownloadState::UPDATE, ""});
        t->wait();
    }
}

void DownloadManager::processDownloadActions()
{
   while ( mp_downloadUpdaterThread != nullptr ) {
        const Request req = m_requestQueue.dequeue();
        if ( !req.bookId.isEmpty() ) {
            switch ( req.action ) {
            case DownloadState::CREATE: /* nothing to do */;        break;
            case DownloadState::START:  startDownload(req.bookId);  break;
            case DownloadState::PAUSE:  pauseDownload(req.bookId);  break;
            case DownloadState::RESUME: resumeDownload(req.bookId); break;
            case DownloadState::CANCEL: cancelDownload(req.bookId); break;
            case DownloadState::UPDATE: updateDownload(req.bookId); break;
            }
        }
    }
}

void DownloadManager::startDownloadUpdaterThread()
{
    // so that DownloadInfo can be copied across threads
    qRegisterMetaType<DownloadInfo>("DownloadInfo");

    mp_downloadUpdaterThread = QThread::create([=]() {
        processDownloadActions();
    });

    mp_downloadUpdaterThread->start();

    QTimer *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, [this]() {
            requestDownloadUpdates();
    });
    timer->start(1000);
}

void DownloadManager::requestDownloadUpdates()
{
    if ( m_requestQueue.isEmpty() ) {
        for ( const auto& bookId : m_downloads.keys() ) {
            const auto ds = getDownloadState(bookId);
            if ( ds && ds->getStatus() != DownloadState::NEWBORN ) {
                addRequest(DownloadState::UPDATE, bookId);
            }
        }
    }
}

namespace
{

lt::add_torrent_params makeLibtorrentParams(const kiwix::Book& book)
{
    lt::add_torrent_params params;
    const auto qtBookId = QString::fromStdString(book.getId());
    const auto torrentFile = DownloadManager::getTorrentFilePath(qtBookId);
    params.ti = std::make_shared<lt::torrent_info>(torrentFile.toStdString());
    params.save_path = getDirPath(book.getPath());
    params.flags = lt::torrent_flags::default_flags
                   & ~lt::torrent_flags::auto_managed
                   & ~lt::torrent_flags::paused;
    return params;
}

} // unnamed namespace

std::shared_ptr<DownloadState> DownloadManager::restoreDownload(const kiwix::Book& b)
{
    const auto d = DownloadState::createRestored();

    // If the torrent file is missing or damaged the download is left without
    // a torrent handle. The torrent file is then downloaded again when the
    // user resumes the download.
    try {
        const auto p = makeLibtorrentParams(b);
        const auto th = m_libtorrentSession.add_torrent(p);
        th.force_recheck();
        th.pause();
        d->torrentHandle = th;
    } catch ( const std::exception& e ) {
        std::cerr << "Failed to restore the download of book "
                  << b.getId() << ": " << e.what() << std::endl;
    }

    return d;
}

void DownloadManager::restoreDownloads()
{
    for ( const auto& bookId : mp_library->getBookIds() ) {
        if ( mp_library->isBookBeingDownloaded(bookId) ) {
            const kiwix::Book& book = mp_library->getBookById(bookId);
            const auto newDownload = restoreDownload(book);
            m_downloads.set(bookId, newDownload);
        }
    }
}

void DownloadManager::collectFileErrors()
{
    std::vector<lt::alert*> alerts;
    m_libtorrentSession.pop_alerts(&alerts);
    for ( const auto alert : alerts ) {
        const auto fileErrorAlert = lt::alert_cast<lt::file_error_alert>(alert);
        if ( !fileErrorAlert )
            continue;

        const auto errorText = fileErrorAlert->error.message();
        for ( const auto& bookId : m_downloads.keys() ) {
            const auto ds = getDownloadState(bookId);
            if ( ds && ds->torrentHandle == fileErrorAlert->handle ) {
                ds->fileError = QString::fromLocal8Bit(errorText.c_str());
            }
        }
    }
}

void DownloadManager::checkForFailure(const QString& bookId)
{
    const auto ds = getDownloadState(bookId);
    if ( !ds || !ds->torrentHandle.is_valid() || !ds->mustReportFailure )
        return;

    // If data can't be written (e.g. because the disk is full) libtorrent may
    // merely switch the torrent to the upload mode. Then the torrent is still
    // reported as being downloaded though nothing is downloaded any more.
    const auto th = ds->torrentHandle;
    const auto st = th.status();

    // This must be done after obtaining the status. Otherwise an error occurring
    // in between would be reported without its reason.
    collectFileErrors();

    const bool isInUploadMode = bool(st.flags & lt::torrent_flags::upload_mode);
    if ( !st.errc && !isInUploadMode )
        return;

    th.pause();
    ds->mustReportFailure = false;
    const auto errorText = st.errc
                         ? QString::fromLocal8Bit(st.errc.message().c_str())
                         : ds->fileError;
    std::cerr << "The download of book " << bookId.toStdString()
              << " failed: " << errorText.toStdString() << std::endl;
    emit downloadFailed(bookId, errorText);
}

void DownloadManager::updateDownload(QString bookId)
{
    const auto updateRequestTime = std::chrono::steady_clock::now();
    DownloadInfo downloadInfo;
    try {
        checkForFailure(bookId);
        downloadInfo = getDownloadInfo(bookId);
    } catch ( ... ) {
        // Either the download is not known to libtorrent (because it couldn't
        // be restored) or it has just been cancelled
        return;
    }

    downloadInfo["updateRequestTime"] = double(updateRequestTime.time_since_epoch().count());
    emit downloadUpdated(bookId, downloadInfo);
}

namespace
{

QString torrentStatus2QString(const lt::torrent_status& status)
{
    if ( status.flags & lt::torrent_flags::paused ) {
        return "paused";
    }

    switch(status.state){
    case lt::torrent_status::checking_files:
    case lt::torrent_status::downloading_metadata:
    case lt::torrent_status::downloading:
        return "active";

    case lt::torrent_status::finished:
    case lt::torrent_status::seeding:
        return "completed";

    default:
        return "unknown";
    }
}

} // unnamed namespace

DownloadInfo DownloadManager::getDownloadInfo(QString bookId) const
{
    const auto ds = getDownloadState(bookId);
    if ( !ds || !ds->torrentHandle.is_valid() ) {
        throw std::runtime_error("No such download");
    }

    const auto th = ds->torrentHandle;
    const auto st = th.status(th.query_save_path|th.query_name);
    const auto filePath = st.save_path + "/" + st.name;
    return {
             { "status"          , torrentStatus2QString(st)   },
             { "completedLength" , QString::number(st.total_done) },
             { "totalLength"     , QString::number(st.total)     },
             { "downloadSpeed"   , QString::number(st.download_rate)   },
             { "path"            , QString::fromStdString(filePath)     }
    };
}

namespace
{

void throwDownloadUnavailableError()
{
    throw KiwixAppError(gt("download-unavailable"),
                        gt("download-unavailable-text"));
}

uint64_t getMaxFileSize(const QStorageInfo& storageInfo)
{
    const uint64_t GiB = 1024UL*1024UL*1024UL;

    // Maximum file size limits of filesystems that are expected to be
    // encountered in practice and cause problems should be entered below
    static const QMap<QByteArray, uint64_t> problematicFileSystems = {
// The output of QStorageInfo::fileSystemType() is platform dependent
#ifdef _WIN32
        // XXX: find out the real name for FAT32 as reported under Windows
        { "FAT32", 4*GiB - 1 }
#else
        { "vfat",  4*GiB - 1 }
#endif
    };

    const uint64_t virtuallyNoLimit = std::numeric_limits<uint64_t>::max();
    const auto fsType = storageInfo.fileSystemType();
    return problematicFileSystems.value(fsType, virtuallyNoLimit);
}

void checkThatBookCanBeSaved(const kiwix::Book& book, QString targetDir)
{
    const QFileInfo targetDirInfo(targetDir);
    if ( !targetDirInfo.isDir() ) {
        throw KiwixAppError(gt("download-storage-error"),
                            gt("download-dir-missing"));
    }

    // XXX: This may lie under Windows
    // XXX: (see https://doc.qt.io/qt-5/qfile.html#platform-specific-issues)
    if ( !targetDirInfo.isWritable() ) {
        throw KiwixAppError(gt("download-storage-error"),
                            gt("download-dir-not-writable"));
    }

    QStorageInfo storage(targetDir);
    auto bytesAvailable = storage.bytesAvailable();
    if (bytesAvailable == -1 || book.getSize() > (unsigned long long) bytesAvailable) {
        throw KiwixAppError(gt("download-storage-error"),
                            gt("download-storage-error-text"));
    }

    if ( book.getSize() > getMaxFileSize(storage) ) {
        throw KiwixAppError(gt("download-storage-error"),
                            gt("download-exceeds-max-file-size"));
    }
}

} // unnamed namespace


void DownloadManager::checkThatBookCanBeDownloaded(const kiwix::Book& book, const QString& downloadDirPath)
{
    if ( book.getUrl(kiwix::Book::AcquisitionLinkKind::BITTORRENT).empty() )
        throwDownloadUnavailableError();

    checkThatBookCanBeSaved(book, downloadDirPath);
}

void DownloadManager::startDownload(const kiwix::Book& book)
{
    const QString bookId = QString::fromStdString(book.getId());
    try {
        const auto params = makeLibtorrentParams(book);
        const auto downloadState = getDownloadState(bookId);
        downloadState->torrentHandle = m_libtorrentSession.add_torrent(params);
        downloadState->hasStarted = true;
        downloadState->mustReportFailure = true;
    } catch ( const std::exception& e ) {
        std::cerr << "Failed to start the download of book " << book.getId()
                  << ": " << e.what() << std::endl;
        throw KiwixAppError(gt("error-title"), gt("bad-torrent-file"));
    }
}

void DownloadManager::addRequest(Action action, QString bookId)
{
    if ( action == DownloadState::CREATE ) {
        m_downloads.set(bookId, std::make_shared<DownloadState>());
    } else if ( const auto downloadState = getDownloadState(bookId) ) {
        m_requestQueue.enqueue({action, bookId});
        if ( action != DownloadState::UPDATE ) {
            downloadState->changeState(action);
        }
    }
}

void DownloadManager::handleStartFailure(QString bookId)
{
    const auto ds = getDownloadState(bookId);
    if ( ds && ds->isRestored() ) {
        ds->resumptionFailed();
        emit downloadStateChanged(bookId);
    } else {
        addRequest(DownloadState::CANCEL, bookId);
    }
}

// The pause, resume and cancel actions are no-ops if there is no download
// state. This happens when the completion of the download has been detected
// (and its state removed) before the action was handled (e.g. triggered
// through a context menu that stayed open for a long time).

void DownloadManager::pauseDownload(const QString& bookId)
{
    const auto ds = getDownloadState(bookId);
    if ( ds && ds->torrentHandle.is_valid() ) {
        const auto th = ds->torrentHandle;
        th.pause();
    }
}

void DownloadManager::resumeDownload(const QString& bookId)
{
    const auto ds = getDownloadState(bookId);
    if ( ds ) {
        if ( ds->torrentHandle.is_valid() ) {
            // Try again if the download has failed
            collectFileErrors();
            ds->fileError.clear();
            ds->mustReportFailure = true;
            ds->torrentHandle.clear_error();
            ds->torrentHandle.unset_flags(lt::torrent_flags::upload_mode);
            ds->torrentHandle.resume();
        } else {
            emit torrentFileNeeded(bookId);
        }
    }
}

void DownloadManager::cancelDownload(const QString& bookId)
{
    const auto ds = getDownloadState(bookId);
    if ( ds ) {
        if ( ds->torrentHandle.is_valid() ) {
            m_libtorrentSession.remove_torrent(ds->torrentHandle);
        }
        emit downloadCancelled(bookId);
    }
}

void DownloadManager::removeDownload(QString bookId)
{
    const auto ds = getDownloadState(bookId);
    if ( ds && ds->torrentHandle.is_valid() ) {
        m_libtorrentSession.remove_torrent(ds->torrentHandle);
    }
    m_downloads.remove(bookId);
}

namespace
{

QString getTorrentFileDir()
{
    // XXX: Here getDataDirectory() returns a different value from
    // XXX: the one obtained for m_libraryDirectory in kiwixapp.cpp
    // XXX: (because the application name is changed later on)
    // const QDir dataDir(getDataDirectory());
    const QDir dataDir(KiwixApp::instance()->getLibraryDirectory());
    const auto torrentFileDir = dataDir.absoluteFilePath("torrent_files");
    if ( !QDir().mkpath(torrentFileDir) ) {
        auto errorText = gt("no-such-directory");
        errorText = errorText.replace("{{PATH}}", torrentFileDir);
        throw KiwixAppError(gt("error-title"), errorText);
    }
    return torrentFileDir;
}

} // unnamed namespace

QString DownloadManager::getTorrentFilePath(QString bookId)
{
    const QDir dir(getTorrentFileDir());
    return dir.filePath(bookId + ".torrent");
}
