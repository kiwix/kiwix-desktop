class QMenu;

#include "webview.h"

#include <QDesktopServices>
#include <QAction>
#include <QClipboard>
#include <iostream>
#include "kiwixapp.h"
#include "webpage.h"
#include "css_constants.h"
#include <QPointer>
#include <QTimer>
#include <QToolTip>
#include <QWebEngineSettings>
#include <QWebEngineHistory>
#include <QVBoxLayout>
#include <QFileDialog>
#include <zim/error.h>
#include <zim/item.h>
#include <kiwix/tools.h>
#include <QWebChannel>
#include <QWebEngineScript>
#include "kiwixwebchannelobject.h"
#include "tableofcontentbar.h"

#include <QWebEngineContextMenuRequest>

zim::Entry getArchiveEntryFromUrl(const zim::Archive& archive, const QUrl& url);
QString askForSaveFilePath(const QString& suggestedName);

void WebViewBackMenu::showEvent(QShowEvent *)
{
    /* In Qt 5.12 CSS options for shifting this menu didn't work.
     * In particular:
     *   - toolbar->setContentsMargins(0,0,0,0);
     *   - toolbar->layout()->setContentsMargins(0,0,0,0);
     *   - QToolBar {   padding-left: }
     *   - QToolBar {   margin-left; }
     *   - QToolBar {   padding: 5px 12px 5px 12px; }
     *   - QToolBar::separator:first { width: 10px; }
     *  (that was attempts to set some spacing on left and right in toolbar
     *  so back button will be shifted right.
     *  If in Qt 6.x QToolButton shows its menu in the right position
     *  this code can be removed.
     */

    QRect geo = geometry();

    const int marginLeft = CSS::TopWidget::QToolButton::backButton::marginLeft;
    geo.moveLeft(geo.left() + marginLeft);
    geo.moveTop(geo.top() + 2);
    setGeometry(geo);
}

void WebViewForwardMenu::showEvent(QShowEvent *)
{
    QRect geo = geometry();
    geo.moveTop(geo.top() + 2);
    setGeometry(geo);
}

QString getZimIdFromUrl(QUrl url)
{
    return url.host().split('.')[0];
}

WebView::WebView(QWidget *parent)
    : QWebEngineView(parent)
{
    setAccessibleName(gt("article-content"));
    setPage(new WebPage(this));
    updateBackgroundColor();
    connect(this, &QWebEngineView::urlChanged, this, &WebView::updateBackgroundColor);
    connect(KiwixApp::instance()->getSettingsManager(), &SettingsManager::themeChanged,
            this, &WebView::updateBackgroundColor);
    QObject::connect(this, &QWebEngineView::urlChanged, this, &WebView::onUrlChanged);
    connect(this->page(), &QWebEnginePage::linkHovered, this, [=] (const QString& url) {
        m_linkHovered = url;
    });

    connect(this, &QWebEngineView::loadFinished, this, [this](bool ok) {
        if (ok) {
            setFocus(Qt::OtherFocusReason);
        }
    });

    const auto channel = new QWebChannel(this);
    const auto kiwixChannelObj = new KiwixWebChannelObject;
    page()->setWebChannel(channel, QWebEngineScript::UserWorld);
    channel->registerObject("kiwixChannelObj", kiwixChannelObj);
    
    const auto tabbar = KiwixApp::instance()->getTabWidget();
    connect(tabbar, &TabBar::currentTitleChanged, this, &WebView::onCurrentTitleChanged);
    connect(kiwixChannelObj, &KiwixWebChannelObject::headersChanged, this, &WebView::onHeadersReceived);

    const auto tocbar = KiwixApp::instance()->getMainWindow()->getTableOfContentBar();
    connect(this, &WebView::headersChanged, tocbar, &TableOfContentBar::setupTree);
    connect(tocbar, &TableOfContentBar::navigationRequested, this, &WebView::onNavigationRequested);
    connect(this, &WebView::navigationRequested, kiwixChannelObj, &KiwixWebChannelObject::navigationRequested);
}

WebView::~WebView()
{}

void WebView::updateBackgroundColor()
{
    // A new tab shows nothing but the page background, which is white by
    // default: give it the colour of the selected tab, so that they join.
    // Behind a ZIM page keep the default white, which its own style sheet
    // may rely on.
    page()->setBackgroundColor(url().isEmpty() ? themeColor("SURFACE")
                                               : QColor(Qt::white));
}

bool WebView::isWebActionEnabled(QWebEnginePage::WebAction webAction) const
{
    return page()->action(webAction)->isEnabled();
}

QMenu* WebView::getHistoryBackMenu() const
{
    QWebEngineHistory *h = history();

    const int cur = h->currentItemIndex();
    if (cur <= 0) {
        return Q_NULLPTR;
    }

    auto ret = new WebViewBackMenu();
    for (int i = cur - 1 ; i >= 0 ; i--) {
        addHistoryItemAction(ret, h->itemAt(i), i);
    }
    return ret;
}

QMenu* WebView::getHistoryForwardMenu() const
{
    QWebEngineHistory *h = history();

    const int cur = h->currentItemIndex();
    if (cur + 1 >= h->count()) {
        return Q_NULLPTR;
    }

    auto ret = new WebViewForwardMenu();
    for (int i = cur + 1 ; i < h->count() ; i++) {
        addHistoryItemAction(ret, h->itemAt(i), i);
    }
    return ret;
}

namespace
{

/**
 * @brief Get the Zim Item object corresponding to the given url.
 * 
 * @param url QUrl
 * @return zim::Item
 * 
 * @exception throws exception if zimId is invalid, archive doesn't exist,
 * entry is invalid or not found, or entry is redirect.
 */
zim::Item getZimItem(const QUrl& url)
{
    const auto app = KiwixApp::instance();
    const auto library = app->getLibrary();
    const auto archive = library->getArchive(getZimIdFromUrl(url));
    const auto entry = getArchiveEntryFromUrl(*archive, url);
    return entry.getItem(true);
}

bool isHTMLContent(const zim::Item& item)
{
    auto mimeType = QByteArray::fromStdString(item.getMimetype());
    mimeType = mimeType.split(';')[0];
    return mimeType == "text/html";
}

// An article would be saved without its images and styles, so only links to
// other files (e.g. an .epub) can be saved.
bool isSaveableLink(const QUrl& url)
{
    try {
        return !isHTMLContent(getZimItem(url));
    } catch (...) {
        return false;
    }
}

}

void WebView::saveViewContent()
{
    try {
        const auto item = getZimItem(url());

        /* We have to sanitize here, as parsing will start once we pass the file
           name to either save or download method.
        */
        const QString suggestedFileName = QString::fromStdString(kiwix::getSlugifiedFileName(item.getTitle()));
        if (isHTMLContent(item))
        {
            const QString fileName = askForSaveFilePath(suggestedFileName + ".pdf");
            if (!fileName.isEmpty())
                page()->printToPdf(fileName);
        }
        else
            page()->download(this->url(), suggestedFileName);
    }
    catch (...) { /* Blank */}
}

void WebView::onCurrentTitleChanged()
{
    const auto tabbar = KiwixApp::instance()->getTabWidget();
    const auto noAnchorUrl = url().url(QUrl::RemoveFragment);
    const auto headersValid = m_headers["url"].toString() == noAnchorUrl;

    /* If headers not valid for this webview, then we are loading and the emit 
       will be handled by KiwixWebChannelObject::headersChanged.
    */
    if (tabbar->currentWebView() == this && headersValid)
        emit headersChanged(m_headers);
}

void WebView::onHeadersReceived(const QString& headersJSONStr)
{
    const auto tabbar = KiwixApp::instance()->getTabWidget();
    m_headers = QJsonDocument::fromJson(headersJSONStr.toUtf8()).object();
    
    if (tabbar->currentWebView() == this)
        emit headersChanged(m_headers);
}

void WebView::onNavigationRequested(const QString &url, const QString &anchor)
{
    const auto tabbar = KiwixApp::instance()->getTabWidget();
    if (tabbar->currentWebView() == this)
        emit navigationRequested(url, anchor);
}

void WebView::addHistoryItemAction(QMenu *menu,
                                   const QWebEngineHistoryItem &item,
                                   int n) const
{
    QAction *a = menu->addAction(item.title());
    a->setData(QVariant::fromValue(n));
    connect(a, &QAction::triggered, this, &WebView::gotoTriggeredHistoryItemAction);
}

void WebView::gotoTriggeredHistoryItemAction()
{
    QAction *a = qobject_cast<QAction*>(QObject::sender());
    if (!a)
        return;

    int n = a->data().toInt();
    QWebEngineHistory *h = history();
    if (n < 0 || n >= h->count())
        return;

    h->goToItem(h->itemAt(n));
}


QWebEngineView* WebView::createWindow(QWebEnginePage::WebWindowType type)
{
    if ( type==QWebEnginePage::WebBrowserBackgroundTab
      || type==QWebEnginePage::WebBrowserTab )
    {
        auto tabWidget = KiwixApp::instance()->getTabWidget();
        auto webView = tabWidget->createNewTab(false, true)->getWebView();
        webView->mp_opener = this;
        return webView;
    }
    return nullptr;
}

void WebView::onUrlChanged(const QUrl& url) {
    auto zimId = getZimIdFromUrl(url);
    auto app = KiwixApp::instance();
    app->saveListOfOpenTabs();
    if (m_currentZimId == zimId ) {
        return;
    }
    m_currentZimId = zimId;
    emit zimIdChanged(m_currentZimId);
    m_icon = app->getLibrary()->getBookIcon(m_currentZimId);
    auto zoomFactor = app->getSettingsManager()->getZoomFactorByZimId(zimId);
    this->setZoomFactor(zoomFactor);
    emit iconChanged(m_icon);
}

void WebView::wheelEvent(QWheelEvent *event) {
    if ((event->modifiers() & Qt::ControlModifier) != 0)
    {
        if (event->angleDelta().y() > 0) {
            KiwixApp::instance()->getAction(KiwixApp::ZoomInAction)->activate(QAction::Trigger);
        } else if (event->angleDelta().y() < 0) {
            KiwixApp::instance()->getAction(KiwixApp::ZoomOutAction)->activate(QAction::Trigger);
        }
    }
}


namespace
{

typedef WebView::SaveableMedia SaveableMedia;

SaveableMedia makeSaveableMedia(const QString& actionText, const QUrl& url)
{
    // Anything else (e.g. external resources) can't be downloaded.
    if (url.scheme() == "zim" || url.scheme() == "data")
        return {actionText, url};
    return {};
}

SaveableMedia getReportedMedia(const QWebEngineContextMenuRequest& request)
{
    switch (request.mediaType()) {
    case QWebEngineContextMenuRequest::MediaTypeImage:
        return makeSaveableMedia(gt("save-image-as"), request.mediaUrl());
    case QWebEngineContextMenuRequest::MediaTypeVideo:
        return makeSaveableMedia(gt("save-video-as"), request.mediaUrl());
    case QWebEngineContextMenuRequest::MediaTypeAudio:
        return makeSaveableMedia(gt("save-audio-as"), request.mediaUrl());
    default:
        return {};
    }
}

// Script returning the type and the URL of the video or audio element at the
// given position, even if it is covered by other elements.
QString getCoveredMediaScript(const QPointF& pos)
{
    return QString(
        "(() => {"
        "  const e = document.elementsFromPoint(%1, %2)"
        "                    .find(e => e instanceof HTMLMediaElement);"
        "  return e ? [e.localName, e.currentSrc] : [];"
        "})()").arg(pos.x()).arg(pos.y());
}

// Converts the result of the above script
SaveableMedia getCoveredMedia(const QVariant& scriptResult)
{
    const auto typeAndUrl = scriptResult.toStringList();
    if (typeAndUrl.size() != 2)
        return {};

    const bool isVideo = typeAndUrl[0] == "video";
    return makeSaveableMedia(gt(isVideo ? "save-video-as" : "save-audio-as"),
                             QUrl(typeAndUrl[1]));
}

} // unnamed namespace

void WebView::contextMenuEvent(QContextMenuEvent *event)
{
    const QPoint globalPos = event->globalPos();
    const auto& request = *lastContextMenuRequest();
    const QString link = request.linkUrl().toString();
    const auto media = getReportedMedia(request);

    // Video players often cover the video with other elements (e.g. a poster
    // shown until the video is played), in which case the web engine reports
    // no media or only the image of the poster.
    const QPointer<WebView> self(this);
    const auto callback = [self, link, media, globalPos](const QVariant& result) {
        if (!self)
            return;

        // Don't run the event loop of the menu inside of this callback.
        QTimer::singleShot(0, self, [self, link, media, result, globalPos]() {
            // The user may have switched to another tab in the meantime.
            if (self->isVisible())
                self->showContextMenu(link, media, getCoveredMedia(result), globalPos);
        });
    };
    page()->runJavaScript(getCoveredMediaScript(QPointF(event->pos()) / zoomFactor()),
                          QWebEngineScript::UserWorld, callback);
}

void WebView::showContextMenu(const QString& link,
                              const SaveableMedia& media,
                              const SaveableMedia& coveredMedia,
                              const QPoint& globalPos)
{
    const bool hasCoveredMedia = !coveredMedia.url.isEmpty()
                              && coveredMedia.url != media.url;
    // The covering element may have nothing to do with the media below it
    // (e.g. a sticky header), so the article can be saved in that case too.
    const bool canSavePage = media.url.isEmpty() || hasCoveredMedia;

    QMenu* menu = link.isEmpty() ? createStandardContextMenu(canSavePage)
                                 : createLinkContextMenu(link);
    connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);

    if (!media.url.isEmpty())
        addDownloadAction(menu, media.actionText, media.url);
    if (hasCoveredMedia)
        addDownloadAction(menu, coveredMedia.actionText, coveredMedia.url);

#if defined(QT_TEXTTOSPEECH_LIB)
    const auto app = KiwixApp::instance();
    menu->addAction(app->getAction(KiwixApp::ReadArticleAction));
    if (page()->hasSelection())
        menu->addAction(app->getAction(KiwixApp::ReadTextAction));
#endif

    menu->exec(globalPos);
}


QMenu* WebView::createStandardContextMenu(bool canSavePage) {
    auto app = KiwixApp::instance();

    QMenu* menu = new QMenu(this);
    auto backAction = new QAction(gt("back"));
    backAction->setEnabled(app->getAction(KiwixApp::HistoryBackAction)->isEnabled());
    backAction->setIcon(app->getAction(KiwixApp::HistoryBackAction)->icon());
    menu->addAction(backAction);
    connect(menu, &QObject::destroyed, backAction, &QObject::deleteLater);
    connect(backAction, &QAction::triggered, this, [=](bool checked) {
        Q_UNUSED(checked);
        KiwixApp::instance()->getTabWidget()->triggerWebPageAction(QWebEnginePage::Back);
    });

    auto forwardAction = new QAction(gt("forward"));
    forwardAction->setEnabled(app->getAction(KiwixApp::HistoryForwardAction)->isEnabled());
    forwardAction->setIcon(app->getAction(KiwixApp::HistoryForwardAction)->icon());
    menu->addAction(forwardAction);
    connect(menu, &QObject::destroyed, forwardAction, &QObject::deleteLater);
    connect(forwardAction, &QAction::triggered, this, [=](bool checked) {
        Q_UNUSED(checked);
        KiwixApp::instance()->getTabWidget()->triggerWebPageAction(QWebEnginePage::Forward);
    });

    if (canSavePage)
        menu->addAction(app->getAction(KiwixApp::SavePageAsAction));
    return menu;
}

void WebView::addDownloadAction(QMenu* menu, const QString& text, const QUrl& url)
{
    const auto action = menu->addAction(text);
    connect(action, &QAction::triggered, this, [=]() {
        page()->download(url);
    });
}


QMenu* WebView::createLinkContextMenu(const QString& link) {
    QMenu* menu = new QMenu(this);

    if (!link.startsWith("zim://")) {
        auto copyLinkAction = new QAction(gt("copy-link"));
        menu->addAction(copyLinkAction);
        connect(menu, &QObject::destroyed, copyLinkAction, &QObject::deleteLater);
        connect(copyLinkAction, &QAction::triggered, this, [=](bool checked) {
            Q_UNUSED(checked);
            QApplication::clipboard()->setText(link);
        });
        auto openLinkInWebBrowserAction = new QAction(gt("open-link-in-web-browser"));
        menu->addAction(openLinkInWebBrowserAction);
        connect(menu, &QObject::destroyed, openLinkInWebBrowserAction, &QObject::deleteLater);
        connect(openLinkInWebBrowserAction, &QAction::triggered, this, [=](bool checked) {
            Q_UNUSED(checked);
            QDesktopServices::openUrl(link);
        });
    } else {
        auto openLinkNewTab = new QAction(gt("open-link-new-tab"));
        openLinkNewTab->setIcon(themeAwareIcon("new-tab-icon"));
        menu->addAction(openLinkNewTab);
        connect(menu, &QObject::destroyed, openLinkNewTab, &QObject::deleteLater);
        connect(openLinkNewTab, &QAction::triggered, this, [=](bool checked) {
            Q_UNUSED(checked);
            KiwixApp::instance()->openUrl(link, true);
        });
        if (isSaveableLink(QUrl(link)))
            addDownloadAction(menu, gt("save-link-as"), QUrl(link));
    }

    return menu;
}


bool WebView::eventFilter(QObject *src, QEvent *e)
{
    Q_UNUSED(src)
    // work around QTBUG-43602
    if (e->type() == QEvent::Wheel) {
        auto we = static_cast<QWheelEvent *>(e);
        if (we->modifiers() == Qt::ControlModifier)
            return true;
    }
    if (e->type() == QEvent::MouseButtonRelease) {
        auto me = static_cast<QMouseEvent *>(e);
        if (!m_linkHovered.startsWith("zim://")
         && (me->modifiers() == Qt::ControlModifier || me->button() == Qt::MiddleButton))
        {
            QDesktopServices::openUrl(m_linkHovered);
            return true;
        }
        if (me->button() == Qt::BackButton)
        {
            back();
            return true;
        }
        if (me->button() == Qt::ForwardButton)
        {
            forward();
            return true;
        }
    }
    return false;
}

bool WebView::event(QEvent *event)
{
    // work around QTBUG-43602
    if (event->type() == QEvent::ChildAdded) {
        auto ce = static_cast<QChildEvent *>(event);
        ce->child()->installEventFilter(this);
    } else if (event->type() == QEvent::ChildRemoved) {
        auto ce = static_cast<QChildEvent *>(event);
        ce->child()->removeEventFilter(this);
    }
    if (event->type() == QEvent::ToolTip) {
        return true;
    } else {
        return QWebEngineView::event(event);
    }
    return true;
}
