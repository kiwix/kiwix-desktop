#ifndef DOWNLOADMANAGEMENT_H
#define DOWNLOADMANAGEMENT_H

#include <QObject>
#include <QMap>
#include <QMutex>
#include <QMutexLocker>
#include <QString>
#include <QVariant>
#include <QWaitCondition>

#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/session.hpp>

#include <chrono>
#include <memory>
#include <queue>

#include "library.h"

typedef QMap<QString, QVariant> DownloadInfo;

// Returns a human-readable representation of a size in bytes
QString beautifyBytesValue(double bytes);

template<class T>
class ThreadSafePriorityQueue
{
public:
    void enqueue(const T& x)
    {
        const QMutexLocker threadSafetyGuarantee(&m_mutex);
        m_queue.push(x);
        m_queueIsNotEmpty.wakeAll();
    }

    T dequeue()
    {
        const QMutexLocker threadSafetyGuarantee(&m_mutex);
        if ( m_queue.empty() )
            m_queueIsNotEmpty.wait(&m_mutex);

        const T ret = m_queue.top();
        m_queue.pop();
        return ret;
    }

    bool isEmpty() const
    {
        const QMutexLocker threadSafetyGuarantee(&m_mutex);
        return m_queue.empty();
    }

private: // data
    mutable QMutex  m_mutex;
    std::priority_queue<T> m_queue;
    QWaitCondition  m_queueIsNotEmpty;
};

class DownloadState
{
public: // types
    enum Action {
        CREATE,
        UPDATE,
        START,
        PAUSE,
        RESUME,
        CANCEL
    };

    enum Status {
        NEWBORN,
        UNKNOWN,
        WAITING,
        DOWNLOAD_ERROR,
        DOWNLOADING,
        PAUSE_REQUESTED,
        PAUSED,
        RESUME_REQUESTED,
        CANCEL_REQUESTED
    };

public: // data

    // Invalid if the download hasn't been started yet or couldn't be restored
    // at startup
    lt::torrent_handle torrentHandle;

    // Whether the download has really started in this session. Unlike the
    // validity of torrentHandle, this doesn't change on cancellation.
    bool hasStarted = false;

    double progress = 0;
    QString completedLength;

    // The data members below are used only by the download updater thread

    // The latest file error reported by libtorrent
    QString fileError;
    // Whether the user must be notified if the download fails. This is done
    // only once after the download has been started or resumed.
    bool mustReportFailure = true;

public: // functions
    explicit DownloadState(Status s = NEWBORN) : status(s) {}

    // A download started in an earlier session of the application
    static std::shared_ptr<DownloadState> createRestored();
    bool isRestored() const { return restored; }

    void update(const DownloadInfo& info);
    QString getDownloadSpeed() const;
    Status getStatus() const { return status; }
    void changeState(Action action);
    void resumptionFailed();

    // Whether the START action is expected
    bool isWaitingToBeStarted() const
    {
        return status == NEWBORN
            || (status == RESUME_REQUESTED && !torrentHandle.is_valid());
    }

    bool stateChangeHasBeenRequested() const
    {
       return status == PAUSE_REQUESTED
           || status == RESUME_REQUESTED
           || status == CANCEL_REQUESTED;
    }
    bool isLateUpdateInfo(const DownloadInfo& info) const;

    // time in seconds since last update
    double timeSinceLastUpdate() const;

private: // data
    Status status;
    bool restored = false;
    QString downloadSpeed;
    std::chrono::steady_clock::time_point lastUpdated;
};

class DownloadManager : public QObject
{
    Q_OBJECT

public: // types
    typedef std::shared_ptr<DownloadState> DownloadStatePtr;
    typedef DownloadState::Action Action;

private:
    // BookId -> DownloadState map
    class Downloads
    {
    private:
        typedef QMap<QString, DownloadStatePtr> ImplType;

    public:
        void set(const QString& id, DownloadStatePtr d) {
            const QMutexLocker threadSafetyGuarantee(&mutex);
            impl[id] = d;
        }

        DownloadStatePtr value(const QString& id) const {
            const QMutexLocker threadSafetyGuarantee(&mutex);
            return impl.value(id);
        }

        QList<QString> keys() const {
            const QMutexLocker threadSafetyGuarantee(&mutex);
            return impl.keys();
        }

        void remove(const QString& id) {
            const QMutexLocker threadSafetyGuarantee(&mutex);
            impl.remove(id);
        }

    private:
        ImplType impl;
        mutable QMutex mutex;
    };

public: // functions
    explicit DownloadManager(const Library* lib);
    virtual ~DownloadManager();

    void startDownloadUpdaterThread();

    DownloadInfo getDownloadInfo(QString bookId) const;
    void restoreDownloads();

    void addRequest(Action action, QString bookId);

    // A new download that cannot be started is cancelled, whereas a restored
    // one returns to the paused state, so that the data that has already been
    // downloaded is preserved and the user can try again.
    // Must be called in the main thread.
    void handleStartFailure(QString bookId);

    // Throws a KiwixAppError in case of any foreseeable problem preventing a
    // successful download
    void checkThatBookCanBeDownloaded(const kiwix::Book& book, const QString& downloadDirPath);

    void removeDownload(QString bookId);

    DownloadStatePtr getDownloadState(QString bookId) const
    {
        return m_downloads.value(bookId);
    }

    static QString getTorrentFilePath(QString bookId);

signals:
    void error(QString errSummary, QString errDetails);
    void downloadUpdated(QString bookId, const DownloadInfo& );
    void downloadCancelled(QString bookId);
    // The download has been paused because of an error
    void downloadFailed(QString bookId, QString errorText);
    void downloadStateChanged(QString bookId);
    // The torrent file must be obtained (again), whereupon
    // a START request must be added
    void torrentFileNeeded(QString bookId);

protected:
    void startDownload(const kiwix::Book& book);

private: // types
    struct Request
    {
        Action  action;
        QString bookId;

        bool operator<(const Request& other) const {
            return this->action < other.action;
        }
    };

    typedef ThreadSafePriorityQueue<Request> RequestQueue;

private: // functions
    void processDownloadActions();
    virtual void startDownload(QString bookId) = 0;
    void pauseDownload(const QString& bookId);
    void resumeDownload(const QString& bookId);
    void updateDownload(QString bookId);
    void collectFileErrors();
    void checkForFailure(const QString& bookId);
    void cancelDownload(const QString& bookId);
    std::shared_ptr<DownloadState> restoreDownload(const kiwix::Book& b);
    void requestDownloadUpdates();

private: // data
    const Library* const     mp_library;
    Downloads                m_downloads;
    QThread*                 mp_downloadUpdaterThread = nullptr;
    RequestQueue             m_requestQueue;
    lt::session              m_libtorrentSession;
};

#endif // DOWNLOADMANAGEMENT_H
