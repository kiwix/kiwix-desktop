class QMenu;

#include "tabbar.h"

#include "kiwixapp.h"
#include "css_constants.h"
#include <QAction>
#include <QTimer>
#include <QWebEngineHistory>
#include <QWebEnginePage>
#include <QToolButton>
#include <QToolTip>
#include <QCursor>
#include <QPainter>
#define QUITIFNULL(VIEW) if (nullptr==(VIEW)) { return; }
#define CURRENTIFNULL(VIEW) if(nullptr==VIEW) { VIEW = currentZimView();}

QString getZimIdFromUrl(QUrl url);

namespace
{

// The number of closed tabs that can be reopened. Enough to undo a series
// of closes, while the list cannot grow without bound in a long session.
const int MAX_CLOSED_TABS = 25;

QAction* getAction(KiwixApp::Actions action) {
    return KiwixApp::instance()->getAction(action);
}

} // unnamed namespace

TabBar::TabBar(QWidget *parent) :
    QTabBar(parent)
{
    QTabBar::setDrawBase(false);
    setTabsClosable(true);
    setElideMode(Qt::ElideNone);
    setDocumentMode(true);
    setFocusPolicy(Qt::NoFocus);
    setMovable(true);
    setIconSize(QSize(30, 30));
    connect(this, &QTabBar::currentChanged, this, &TabBar::onCurrentChanged, Qt::QueuedConnection);
    connect(this, &QTabBar::currentChanged, this, &TabBar::adjustTabButtonPositions, Qt::QueuedConnection);

    connect(getAction(KiwixApp::NextTabAction), &QAction::triggered, this, &TabBar::moveToNextTab);
    connect(getAction(KiwixApp::PreviousTabAction), &QAction::triggered, this, &TabBar::moveToPreviousTab);
    connect(getAction(KiwixApp::CloseCurrentTabAction), &QAction::triggered,
            this, [=]() {
                this->closeTab(currentIndex());
            });
    connect(getAction(KiwixApp::ReopenClosedTabAction), &QAction::triggered,
            this, &TabBar::reopenClosedTab);
    connect(getAction(KiwixApp::OpenHomePageAction), &QAction::triggered,
            this, &TabBar::openHomePage);
    connect(getAction(KiwixApp::SettingAction), &QAction::triggered,
            this, &TabBar::openOrSwitchToSettingsTab);
    connect(KiwixApp::instance()->getSettingsManager(), &SettingsManager::themeChanged,
            this, &TabBar::updateIcons);

    for (int i = 0 ; i <= 9 ; i++) {
        QAction *a = new QAction(this);
        a->setShortcut(QKeySequence(Qt::ALT | (Qt::Key_0 + i)));
        addAction(a);
        connect(a, &QAction::triggered, this, [=](){
            const int tabIndex = i == 0 ? 9 : i - 1;
            if (tabIndex < realTabCount()) {
                setCurrentIndex(tabIndex);
            }
        });
    }

    // the slot relies the connection will be direct to reverting back the tab
    connect(this, SIGNAL(tabMoved(int,int)),
            this, SLOT(onTabMoved(int,int)), Qt::DirectConnection);
}

void TabBar::openHomePage() {
    auto current = this->currentWebView();
    QUITIFNULL(current);
    current->setUrl("zim://" + current->zimId() + ".zim/");
}

void TabBar::openOrSwitchToSettingsTab()
{
    SettingsView* view = KiwixApp::instance()->getSettingsManager()->getView();
    for (int i = 0 ; i < mp_stackedWidget->count(); i++) {
        if (mp_stackedWidget->widget(i) == view) {
            setCurrentIndex(i);
            return;
        }
    }
    int index = currentIndex() + 1;
    mp_stackedWidget->insertWidget(index, view);
    emit tabDisplayed(TabType::SettingsTab);
    insertTab(index, themeAwareIcon("settings"), gt("settings"));
    setCloseTabButton(index);
    setCurrentIndex(index);
    KiwixApp::instance()->saveListOfOpenTabs();
    adjustTabButtonPositions();
}

void TabBar::setStackedWidget(QStackedWidget *widget) {
    mp_stackedWidget = widget;
    connect(this, &QTabBar::currentChanged,
            widget, &QStackedWidget::setCurrentIndex);
}

void TabBar::setContentManagerView(ContentManagerView* view)
{
    mp_stackedWidget->addWidget(view);
    mp_stackedWidget->show();
    int idx = addTab(themeAwareIcon("kiwix-logo"), "");
    setTabButton(idx, RightSide, nullptr);
}

void TabBar::setNewTabButton(QAction* newTabAction)
{
    QToolButton *tb = new QToolButton();
    tb->setObjectName("newTabButton");
    tb->setDefaultAction(newTabAction);
    tb->setIcon(themeAwareIcon("new-tab-icon"));
    int idx = addTab("");
    setTabEnabled(idx, false);
    setTabButton(idx, QTabBar::LeftSide, tb);
    // The style decides on which side the close button is, so there may be
    // no button on the right side.
    if (QWidget *closeButton = tabButton(idx, QTabBar::RightSide))
        closeButton->deleteLater();
    setTabButton(idx, QTabBar::RightSide, Q_NULLPTR);
    adjustTabButtonPositions();
}

// Returns the count of real tabs with content (excluding the last pseudo-tab
// that acts as a button for creating new empty tabs; BTW what is the use for
// such empty tabs?)
int TabBar::realTabCount() const
{
    return count() < 1 ? 0 : count() - 1;
}

void TabBar::moveToNextTab()
{
    const int index = currentIndex();
    setCurrentIndex(index == realTabCount() - 1 ? 0 : index + 1);
}

void TabBar::moveToPreviousTab()
{
    const int index = currentIndex();
    setCurrentIndex(index <= 0 ? realTabCount() - 1 : index - 1);
}

void TabBar::scrollNextTab()
{
    const int index = currentIndex();
    setCurrentIndex(index == realTabCount() - 1 ? index : index + 1);
}

void TabBar::scrollPreviousTab()
{
    const int index = currentIndex();
    setCurrentIndex(index <= 0 ? index : index - 1);
}

void TabBar::setCloseTabButton(int index)
{
    Q_ASSERT(index > 0 && index < realTabCount());

    QToolButton *tb = new QToolButton(this);
    tb->setObjectName("closeTabButton");
    QAction *a = new QAction(themeAwareIcon("close"), gt("close-tab"), tb);
    a->setToolTip(getAction(KiwixApp::CloseCurrentTabAction)->toolTip());
    tb->setDefaultAction(a);
    setTabButton(index, QTabBar::RightSide, tb);
    adjustTabButtonPositions();
    connect(tb, &QToolButton::triggered, this, [=]() {
        for ( int i = 0; i < realTabCount(); ++i ) {
            if ( tb == tabButton(i, QTabBar::RightSide) ) {
                closeTab(i);
                return;
            }
        }
    });
}

ZimView* TabBar::createNewTab(bool setCurrent, bool nextToCurrentTab)
{
    const int index = nextToCurrentTab ? currentIndex() + 1 : realTabCount();
    return createNewTabAt(index, setCurrent);
}

ZimView* TabBar::createNewTabAt(int index, bool setCurrent)
{
    auto tab = new ZimView(this, this);
    mp_stackedWidget->insertWidget(index, tab);
    insertTab(index, "");
    setCloseTabButton(index);
    if (setCurrent) {
        setCurrentIndex(index);
    }

    connect(tab, &ZimView::webActionEnabledChanged,
            this, &TabBar::onWebviewHistoryActionChanged);

    KiwixApp::instance()->saveListOfOpenTabs();
    return tab;
}

void TabBar::openUrl(const QUrl& url, bool newTab)
{
    WebView* webView = currentWebView();
    if (newTab || !webView) {
        webView = createNewTab(true, true)->getWebView();
    }
    QUITIFNULL(webView);
    webView->setUrl(url);
}

void TabBar::setTitleOf(const QString& title, ZimView* tab)
{
    CURRENTIFNULL(tab);
    int idx = mp_stackedWidget->indexOf(tab);
    if (idx < 0)
        return;

    QString t = title;

    if (title.startsWith("zim://")) {
        auto url = QUrl(title);
        t = url.path();
    }

    setTabToolTip(idx, t);

    /* we don't use setTabText() because Qt can't draw text with
     * fade-out gradient selectively (only for large texts).
     * So we just store tab's title, and will draw it later ourselves.
     */
    setTabData(idx, QVariant::fromValue(t));

    // need to initiate repaint
    // because setTabData() didn't do it as setTabText() before.
    repaint();
}

void TabBar::setIconOf(const QIcon &icon, ZimView *tab)
{
    CURRENTIFNULL(tab);
    setTabIcon(mp_stackedWidget->indexOf(tab), icon);
}

QString TabBar::currentZimId()
{
    if (WebView *w = currentWebView())
        return w->zimId();
    return "";
}

QString TabBar::currentArticleUrl()
{
    if (WebView *w = currentWebView())
        return w->url().path();
    return "";
}

QString TabBar::currentArticleTitle()
{
    if (WebView *w = currentWebView())
        return w->title();
    return "";
}

QSize TabBar::tabSizeHint(int index) const
{
    // Qt may call this from the QTabBar setters used in our constructor,
    // i.e. before setStackedWidget() has been called.
    QWidget *w = mp_stackedWidget ? mp_stackedWidget->widget(index) : nullptr;

    if ((w && qobject_cast<ContentManagerView*>(w)) || index >= count() - 1)
        return QSize(36, 36); // the "Library" tab is only icon

    return QSize(205, 36); // "Settings" and content tabs have text
}

void TabBar::openFindInPageBar()
{
    if (ZimView *zv = currentZimView())
        zv->openFindInPageBar();
}

void TabBar::triggerWebPageAction(QWebEnginePage::WebAction action, ZimView *widget)
{
    CURRENTIFNULL(widget);
    QUITIFNULL(widget);
    widget->getWebView()->triggerPageAction(action);
    widget->getWebView()->setFocus();
}

void TabBar::closeTabsByZimId(const QString &id)
{
    // 0th tab is always (unless this comment becomes outdated by the time you
    // read it) the library tab, so iteration could start from 1, however we
    // shouldn't try to save CPU cycles at the cost of the code breaking
    // should this comment indeed become outdated ;)
    // Iterate backwards since closing a tab shifts the tabs after it.
    for (int i = realTabCount() - 1 ; i >= 0 ; --i ) {
        auto *zv = qobject_cast<ZimView*>(mp_stackedWidget->widget(i));
        if (zv && zv->getWebView()->zimId() == id) {
            closeTab(i);
        }
    }

    // The book is being deleted, so its closed tabs can't be reopened
    m_closedTabs.removeIf([&id](const ClosedTab& tab) {
        return getZimIdFromUrl(tab.url) == id;
    });
    getAction(KiwixApp::ReopenClosedTabAction)->setEnabled(!m_closedTabs.isEmpty());
}

void TabBar::closeTabIfEmpty(QWebEnginePage *page)
{
    // url() can't be used here, it may already be set to the address that
    // is being opened.
    if (!page || !page->history()->currentItem().url().isEmpty())
        return;

    // Nothing was loaded in the tab, but a script may have filled it, for
    // example after window.open('').
    page->runJavaScript("document.body != null && document.body.hasChildNodes()",
                        [=](const QVariant& hasContent) {
        // The result is invalid if the page is being destroyed
        if (hasContent.isValid() && !hasContent.toBool())
            closeTabAndReturnToOpener(page);
    });
}

void TabBar::closeTabAndReturnToOpener(const QWebEnginePage *page)
{
    for (int i = realTabCount() - 1 ; i >= 0 ; --i ) {
        auto *zv = qobject_cast<ZimView*>(mp_stackedWidget->widget(i));
        if (!zv || zv->getWebView()->page() != page)
            continue;

        if (i == currentIndex()) {
            const auto opener = zv->getWebView()->opener();
            const int openerIndex = opener
                                  ? mp_stackedWidget->indexOf(opener->parentWidget())
                                  : -1;
            setCurrentIndex(openerIndex >= 0 ? openerIndex : i - 1);
        }
        closeTab(i);
        return;
    }
}

QStringList TabBar::getTabUrls() const {
    QStringList idList;
    for (int index = 0; index <= mp_stackedWidget->count(); index++)
    {
        if (ZimView* zv = qobject_cast<ZimView*>(mp_stackedWidget->widget(index)))
            idList.push_back(zv->getWebView()->url().url());
        else if (qobject_cast<SettingsView*>(mp_stackedWidget->widget(index)))
            idList.push_back("SettingsTab");
    }
    return idList;
}

QStringList TabBar::getTabZimIds() const
{ 
    QStringList idList;
    for (int index = 0; index <= mp_stackedWidget->count(); index++)
        if (ZimView* zv = qobject_cast<ZimView*>(mp_stackedWidget->widget(index)))
            idList.push_back(zv->getWebView()->zimId());
    return idList;
}

void TabBar::closeTab(int index)
{
    // The first and last tabs (i.e. the library tab and the + (new tab) button)
    // cannot be closed
    if (index <= 0 || index >= this->realTabCount())
        return;

    // Save tab info before closing
    if (ZimView* zv = qobject_cast<ZimView*>(mp_stackedWidget->widget(index))) {
        WebView* webView = zv->getWebView();
        const QUrl url = webView->url();
        // A tab where nothing was loaded has nothing to reopen. url() can't be
        // used to check that, see closeTabIfEmpty().
        if (!webView->history()->currentItem().url().isEmpty()) {
            // scrollPosition() is in zoomed pixels, window.scrollTo() takes
            // CSS pixels
            const QPointF scroll = webView->page()->scrollPosition() / webView->zoomFactor();
            m_closedTabs.push({url, index, scroll});
            if (m_closedTabs.size() > MAX_CLOSED_TABS)
                m_closedTabs.removeFirst();
            getAction(KiwixApp::ReopenClosedTabAction)->setEnabled(true);
        }
    }

    if ( index == currentIndex() ) {
        setCurrentIndex(index + 1 == realTabCount() ? index - 1 : index + 1);
    }

    QWidget *view = mp_stackedWidget->widget(index);
    mp_stackedWidget->removeWidget(view);
    view->setParent(nullptr);
    removeTab(index);
    view->close();
    view->deleteLater();

    KiwixApp::instance()->saveListOfOpenTabs();
    adjustTabButtonPositions();
}

void TabBar::reopenClosedTab()
{
    if (m_closedTabs.isEmpty())
        return;

    const ClosedTab tab = m_closedTabs.pop();
    getAction(KiwixApp::ReopenClosedTabAction)->setEnabled(!m_closedTabs.isEmpty());
    // Other tabs may have been closed since: then open it at the end
    const int index = qMin(tab.index, realTabCount());
    WebView* webView = createNewTabAt(index, true)->getWebView();
    if (!tab.scrollPosition.isNull()) {
        const QString script = QString("window.scrollTo(%1, %2);")
                                   .arg(tab.scrollPosition.x())
                                   .arg(tab.scrollPosition.y());
        connect(webView, &QWebEngineView::loadFinished, webView, [webView, script](bool ok) {
            if (ok)
                webView->page()->runJavaScript(script);
        }, Qt::SingleShotConnection);
    }
    webView->setUrl(tab.url);
}

void TabBar::onCurrentChanged(int index)
{
    if (index == -1)
        return;

    // if somehow the last tab (+ button) became active, switch to the previous
    if (index >= realTabCount()) {
        setCurrentIndex(realTabCount() - 1);
        return;
    }

    QWidget *w = mp_stackedWidget->widget(index);

    if (qobject_cast<SettingsView*>(w)) {
        emit webActionEnabledChanged(QWebEnginePage::Back, false);
        emit webActionEnabledChanged(QWebEnginePage::Forward, false);
        emit tabDisplayed(TabType::SettingsTab);
        QTimer::singleShot(0, [=](){emit currentTitleChanged("");});
    } else if (auto zv = qobject_cast<ZimView*>(w)) {
        auto view = zv->getWebView();
        emit webActionEnabledChanged(QWebEnginePage::Back, view->isWebActionEnabled(QWebEnginePage::Back));
        emit webActionEnabledChanged(QWebEnginePage::Forward, view->isWebActionEnabled(QWebEnginePage::Forward));
        emit tabDisplayed(TabType::ZimViewTab);
        QTimer::singleShot(0, [=](){emit currentTitleChanged(view->title());});
    } else if (qobject_cast<ContentManagerView*>(w)) {
        emit webActionEnabledChanged(QWebEnginePage::Back, false);
        emit webActionEnabledChanged(QWebEnginePage::Forward, false);
        emit tabDisplayed(TabType::LibraryTab);
        QTimer::singleShot(0, [=](){emit currentTitleChanged("");});
    }
    else {
        Q_ASSERT(false);
        // In the future, other types of tabs can be added.
        // For example, About dialog, or Kiwix Server control panel.
    }

    KiwixApp::instance()->saveCurrentTabIndex();
}

void TabBar::fullScreenRequested(QWebEngineFullScreenRequest request)
{
    if (request.toggleOn()) {
        if (m_fullScreenWindow)
            return;
        request.accept();
        m_fullScreenWindow.reset(new FullScreenWindow(this->currentWebView()));
    } else {
        if (!m_fullScreenWindow)
            return;
        request.accept();
        m_fullScreenWindow.reset();
    }
}

void TabBar::on_webview_titleChanged(const QString& title)
{
    ZimView* tab = qobject_cast<ZimView*>(sender()->parent());
    if (! tab)
        return;

    setTitleOf(title, tab);

    if (currentZimView() == tab)
        emit currentTitleChanged(title);
}

void TabBar::onWebviewHistoryActionChanged(QWebEnginePage::WebAction action, bool enabled)
{
    ZimView *zv = qobject_cast<ZimView*>(sender());

    if (!zv || zv != this->currentZimView())
        return;

    emit webActionEnabledChanged(action, enabled);
}

void TabBar::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::MiddleButton) {
        closeTab(this->tabAt(event->pos()));
    } else {
       QTabBar::mousePressEvent(event);
    }
}

void TabBar::paintEvent(QPaintEvent *e)
{
    /* first, let Qt draw QTabBar normally.
     * QTabbar will leave tabs titles empty because we didn't set these values into QTabBar.
     */
    QTabBar::paintEvent(e);

    // Then, for each tab, we draw titles, using fade-out effect when needed.
    QPainter p(this);

    for (int i = 0; i < count(); ++i) {
        QString tab_title = tabData(i).toString();
        if (tab_title.isEmpty())
            continue;

        /* See the implementation of QTabBar for better understanding this code:
         * <QTDIR>/5.12.6/Src/qtbase/src/widgets/widgets/qtabbar.cpp
         * in particular, QTabBar::initStyleOption()
         */
        QStyleOptionTab tabopt;
        initStyleOption(&tabopt, i);

        bool need_fade_out = false;
        bool textRightToLeft = tab_title.isRightToLeft();
        bool appRightToLeft = QWidget::isRightToLeft();

        const int padding = CSS::QTabBar::tab::padding;
        QRect tabTextRect = style()->subElementRect(QStyle::SE_TabBarTabText, &tabopt, this);
        // Qt6 correctly adds left and right padding but now incorrectly adds
        // top or bottom padding.
        tabTextRect.setY(tabTextRect.y() - padding);
        QRect fontTextRect = fontMetrics().boundingRect(tab_title);

        if (fontTextRect.width() > tabTextRect.width())
            need_fade_out = true;

        if (need_fade_out) {
            // draw the most of tab text extent with the normal color,
            // and draw the rest with alpha channel gradient
            QColor c0 = tabopt.palette.brush(QPalette::ButtonText).color();
            QColor c1(c0);

            c0.setAlpha(255);   // color of font
            c1.setAlpha(0);     // transparent

            const int mid_Y = tabTextRect.center().y();
            QLinearGradient gr;

            if (textRightToLeft) {
                // arabic right-to-left text
                gr.setStart(tabTextRect.x(), mid_Y);
                gr.setFinalStop(tabTextRect.x() + 0.2 * tabTextRect.width(), mid_Y);
                gr.setColorAt(0.0, c1);
                gr.setColorAt(1.0, c0);
            }
            else {
                // normal left-to-right text direction
                gr.setStart(tabTextRect.x() + 0.8 * tabTextRect.width(), mid_Y);
                gr.setFinalStop(tabTextRect.right(), mid_Y);
                gr.setColorAt(0.0, c0);
                gr.setColorAt(1.0, c1);
            }
            tabopt.palette.setBrush(QPalette::ButtonText, QBrush(gr));
        }

        int align = Qt::AlignVCenter;
        if (need_fade_out) {
            /* 
               We align LTR text in LTR app to the left, while RTL text in RTL app
               to the right. Since Qt mirror alignment, we can simply do ALignLeft
               for both cases. When text and app direction doesn't match, we flip
               the text alignment.
            */
            align |= (textRightToLeft == appRightToLeft) ? Qt::AlignLeft : Qt::AlignRight;
        }

        style()->drawItemText(&p, tabTextRect, align,
                  tabopt.palette, true, tab_title, QPalette::ButtonText);
    }
}

void TabBar::tabRemoved(int index)
{
    QTabBar::tabRemoved(index);
    adjustTabButtonPositions();
    emit tabRemovedSignal(index);
}

void TabBar::tabInserted(int index)
{
    QTabBar::tabInserted(index);
    adjustTabButtonPositions();
    emit tabInsertedSignal(index);
}

void TabBar::resizeEvent(QResizeEvent *event)
{
    QTabBar::resizeEvent(event);
    adjustTabButtonPositions();
    emit sizeChanged();
}

void TabBar::tabLayoutChange()
{
    QTabBar::tabLayoutChange();
    adjustTabButtonPositions();
}

void TabBar::updateIcons()
{
    for (int i = 0; i < count(); ++i) {
        if (mp_stackedWidget && qobject_cast<SettingsView*>(mp_stackedWidget->widget(i)))
            setTabIcon(i, themeAwareIcon("settings"));
        if (mp_stackedWidget && qobject_cast<ContentManagerView*>(mp_stackedWidget->widget(i)))
            setTabIcon(i, themeAwareIcon("kiwix-logo"));

        auto closeButton = qobject_cast<QToolButton*>(tabButton(i, QTabBar::RightSide));
        if (closeButton && closeButton->objectName() == "closeTabButton")
            closeButton->defaultAction()->setIcon(themeAwareIcon("close"));

        auto newTabButton = qobject_cast<QToolButton*>(tabButton(i, QTabBar::LeftSide));
        if (newTabButton && newTabButton->objectName() == "newTabButton")
            newTabButton->setIcon(themeAwareIcon("new-tab-icon"));
    }
}

void TabBar::adjustTabButtonPositions()
{
    const bool rtl = isRightToLeft();
    for (int i = 1; i < realTabCount(); ++i) {
        QWidget *closeBtn = tabButton(i, QTabBar::RightSide);
        if (closeBtn) {
            const QRect tab = tabRect(i);
            QRect geom = closeBtn->geometry();
            const int vMargin = (tab.height() - geom.height()) / 2;
            const int hMargin = vMargin;
            geom.moveTop(tab.top() + vMargin);
            if (rtl) {
                geom.moveLeft(tab.left() + hMargin);
            } else {
                geom.moveRight(tab.right() - hMargin);
            }
            closeBtn->setGeometry(geom);
        }
    }

    const int lastIndex = count() - 1;
    if (lastIndex >= 0) {
        QWidget *button = tabButton(lastIndex, QTabBar::LeftSide);
        if (button) {
            const QRect tab = tabRect(lastIndex);
            QRect buttonGeometry = button->geometry();
            const int vMargin = (tab.height() - buttonGeometry.height()) / 2;
            const int hMargin = (tab.width() - buttonGeometry.width()) / 2 - 1;
            buttonGeometry.moveTop(tab.top() + vMargin);
            if (rtl) {
                buttonGeometry.moveRight(tab.right() - hMargin);
            } else {
                buttonGeometry.moveLeft(tab.left() + hMargin);
            }
            button->setGeometry(buttonGeometry);
        }
    }
}

void TabBar::onTabMoved(int from, int to)
{
    // avoid infinitive recursion
    static bool reverting = false;
    if (reverting)
        return;

    // on attempt to move the last tab (+ button) just move it back
    // and the library should stick the first (zero) tab
    int last = mp_stackedWidget->count();
    if (
         (from == last || to == last) ||
         (from == 0 || to == 0)
       ) {
        reverting = true;
        moveTab(to, from);
        reverting = false;
        return;
    }

    // swap widgets
    QWidget *w_from = mp_stackedWidget->widget(from);
    mp_stackedWidget->removeWidget(w_from);
    mp_stackedWidget->insertWidget(to, w_from);

    KiwixApp::instance()->saveListOfOpenTabs();
    adjustTabButtonPositions();
}

void TabBar::reloadAllWebViews()
{
    for (int index = 0; index < mp_stackedWidget->count(); index++) {
        if (ZimView* zv = qobject_cast<ZimView*>(mp_stackedWidget->widget(index)))
            zv->getWebView()->reload();
    }
}

void TabBar::contextMenuEvent(QContextMenuEvent *event)
{
    int tabIndex = tabAt(event->pos());
    if (tabIndex == -1) {  // Clicked outside tabs
        QMenu menu(this);
        menu.addAction(getAction(KiwixApp::ReopenClosedTabAction));
        menu.exec(event->globalPos());
    }
}
