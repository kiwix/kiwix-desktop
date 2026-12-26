#include "kprofile.h"

#include "kiwixapp.h"
#include "kiwixmessagebox.h"
#include "useragent.h"

#include <QFileDialog>
#include <QWebEngineSettings>
#include <QWebEngineScript>
#include <QWebEngineScriptCollection>
#include <QDesktopServices>
#include <QTemporaryFile>
#include <QPointer>
#include <QTimer>

namespace
{

QWebEngineScript getScript(QString filename,
    QWebEngineScript::InjectionPoint point = QWebEngineScript::DocumentReady)
{
    QWebEngineScript script;
    script.setInjectionPoint(point);
    script.setWorldId(QWebEngineScript::UserWorld);

    script.setSourceCode(getFileContent(filename));
    return script;
}

bool confirmOverwriting(const QString& filePath)
{
    const QString text = gt("overwrite-file-text")
                            .replace("{{FILE}}", QFileInfo(filePath).fileName().toHtmlEscaped());
    return showKiwixMessageBox(gt("overwrite-file"), text,
                               KiwixApp::instance()->getMainWindow(),
                               gt("yes"), gt("no")) == KiwixMessageBox::YesClicked;
}

}

QString askForSaveFilePath(const QString& suggestedName)
{
    const auto app = KiwixApp::instance();
    const QString suggestedPath = app->getPrevSaveDir() + "/" + suggestedName;
    const QString suffix = QFileInfo(suggestedName).suffix();
    const QString extension = suffix.isEmpty() ? "" : "." + suffix;
    const QString filter = extension.isEmpty() ? "" : "(*" + extension + ")";
    QString fileName = QFileDialog::getSaveFileName(
            app->getMainWindow(), gt("save-file-as-window-title"),
            suggestedPath, filter);

    if (fileName.isEmpty())
        return QString();

    if (!fileName.endsWith(extension, Qt::CaseInsensitive)) {
        fileName.append(extension);
        // The dialog could only ask about overwriting the name it returned.
        if (QFileInfo::exists(fileName) && !confirmOverwriting(fileName))
            return QString();
    }
    app->savePrevSaveDir(QFileInfo(fileName).absolutePath());
    return fileName;
}

KProfile::KProfile(QObject *parent) :
    QWebEngineProfile(parent)
{
    connect(this, &QWebEngineProfile::downloadRequested, this, &KProfile::startDownload);
    installUrlSchemeHandler("zim", &m_schemeHandler);
    setHttpUserAgent(kiwixUserAgent() + QStringLiteral(" KiwixCamera/1"));
    settings()->setAttribute(QWebEngineSettings::FullScreenSupportEnabled, true);
    setUrlRequestInterceptor(new ExternalReqInterceptor(this));

    scripts()->insert(getScript(":/js/headerAnchor.js"));
    scripts()->insert(getScript(":/qtwebchannel/qwebchannel.js",
                      QWebEngineScript::DocumentCreation));
}

namespace
{

void setDownloadFilePath(QWebEngineDownloadRequest* download, QString filePath)
{
    download->setDownloadFileName(filePath);
}

QString getDownloadFilePath(QWebEngineDownloadRequest* download)
{
    return download->downloadFileName();
}

} // unnamed namespace

void KProfile::openFile(QWebEngineDownloadRequest* download)
{
    const QString defaultFileName = getDownloadFilePath(download);
    QTemporaryFile tempFile(QDir::tempPath() + "/XXXXXX." + QFileInfo(defaultFileName).suffix());
    tempFile.setAutoRemove(false);
    if (tempFile.open()) {
        QString tempFilePath = tempFile.fileName();
        tempFile.close();
        setDownloadFilePath(download, tempFilePath);
        connect(download, &QWebEngineDownloadRequest::isFinishedChanged, [=]() {
            if (download->state() != QWebEngineDownloadRequest::DownloadCompleted
             || !QDesktopServices::openUrl(QUrl::fromLocalFile(tempFilePath)))
                showInfoBox(gt("error-title"), gt("error-opening-file"), KiwixApp::instance()->getMainWindow());
        });
        download->accept();
    } else {
        logger->error("tmp file err");
        download->cancel();
    }
}

void KProfile::saveFile(QWebEngineDownloadRequest* download)
{
    const QString defaultFileName = getDownloadFilePath(download);
    const QString fileName = askForSaveFilePath(defaultFileName);
    if (fileName.isEmpty()) {
        download->cancel();
        return;
    }

    setDownloadFilePath(download, fileName);
    connect(download, &QWebEngineDownloadRequest::isFinishedChanged, this, [=]() {
        downloadFinished(download);
    });
    download->accept();
}

void KProfile::downloadFinished(QWebEngineDownloadRequest* download)
{
    // The finished signal is also emitted for downloads that failed.
    if (download->state() != QWebEngineDownloadRequest::DownloadCompleted) {
        showInfoBox(gt("error-title"),
                    gt("error-saving-file"),
                    KiwixApp::instance()->getMainWindow()
        );
        return;
    }

    showInfoBox(gt("download-finished"),
                gt("download-finished-message"),
                KiwixApp::instance()->getMainWindow()
    );
}

void KProfile::startDownload(QWebEngineDownloadRequest* download)
{
    const QPointer<QWebEnginePage> page = download->page();
    const auto res = showKiwixMessageBox(
                            gt("save-or-open"),
                            gt("save-or-open-text"),
                            KiwixApp::instance()->getMainWindow(),
                            gt("save-file"),
                            gt("open-file")
    );

    if (res == KiwixMessageBox::YesClicked) {
        saveFile(download);
    } else if (res == KiwixMessageBox::NoClicked) {
        openFile(download);
    } else {
        download->cancel();
    }

    // When a link is opened in a new tab, the tab is created before it is
    // known that the target will be downloaded, and nothing gets loaded in it.
    // The page is still in use by the caller, hence the delay.
    const auto tabBar = KiwixApp::instance()->getTabWidget();
    QTimer::singleShot(0, tabBar, [=]() { tabBar->closeTabIfEmpty(page); });
}

void ExternalReqInterceptor::interceptRequest(QWebEngineUrlRequestInfo &info)
{
    const QString reqUrl = info.requestUrl().toString();
    if (!reqUrl.startsWith("zim://"))
    {
        logger->debug("Blocked external request to URL: %s", qPrintable(reqUrl));
        info.block(true);
    }
}
