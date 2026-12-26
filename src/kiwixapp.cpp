#include "kiwixapp.h"
#include "stylesheettemplate.h"
#include "css_constants.h"
#include "zim/error.h"
#include "zim/version.h"
#include "kiwix/tools.h"
#include "kiwix/version.h"

#include <QLocale>
#include <QLibraryInfo>
#include <QFontDatabase>
#include <QStyleFactory>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QAction>
#include <QPrinter>
#include <QPrintDialog>
#include <QGuiApplication>
#include <QStyleHints>
#include <QJsonDocument>
#include <QHash>
#include <QSet>
#include <QTemporaryDir>
#include <QDebug>
#include <thread>
#include <QMessageBox>
#if defined(Q_OS_WIN)
#include <QWindow>
#include <qpa/qplatformwindow_p.h>
#endif

const QString DEFAULT_SAVE_DIR = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);

namespace
{

const char ACTIVATION_TOKEN_ENV_VAR[] = "XDG_ACTIVATION_TOKEN";

// Other messages are file paths. A path can't contain a null character, so
// starting with it guarantees that a path is never mistaken for a token.
const QString ACTIVATION_TOKEN_MESSAGE_PREFIX = QStringLiteral("\0xdg-activation-token:");

} // unnamed namespace

////////////////////////////////////////////////////////////////////////////////
// KiwixApp
////////////////////////////////////////////////////////////////////////////////

void KiwixApp::loadAndInstallTranslations(QTranslator& translator, const QString& filename, const QString& directory) {
    if (translator.load(QLocale(), filename, "_", directory)) {
        installTranslator(&translator);
    }
}

KiwixApp::KiwixApp(int& argc, char *argv[])
    : QtSingleApplication("kiwix-desktop", argc, argv),
      mp_profile(nullptr),
      m_library(),
      mp_manager(nullptr),
      mp_mainWindow(nullptr),
      mp_nameMapper(nullptr),
      mp_server(nullptr),
      mp_session(nullptr)
{
}

void KiwixApp::init()
{
    mp_profile = std::make_unique<KProfile>();
    m_libraryDirectory = getDataDirectory();
    m_library.load(m_libraryDirectory);
    mp_nameMapper = std::make_shared<kiwix::UpdatableNameMapper>(m_library.getKiwixLibrary(), false);

    /* Place session file in our global library path */
    QDir dir(m_libraryDirectory);
    mp_session = new QSettings(dir.filePath("kiwix-desktop.session"),
                               QSettings::IniFormat, this);
    try {
        m_translation.setTranslation(QLocale());
    } catch (std::exception& e) {
        QMessageBox::critical(nullptr, "Translation error", e.what());
        return;
    }

    QString path = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
    loadAndInstallTranslations(m_qtTranslator, "qt", path);
    loadAndInstallTranslations(m_appTranslator, "kiwix-desktop", ":/i18n/");

    QFontDatabase::addApplicationFont(":/fonts/Selawik/selawkb.ttf");
    QFontDatabase::addApplicationFont(":/fonts/Selawik/selawkl.ttf");
    QFontDatabase::addApplicationFont(":/fonts/Selawik/selawksb.ttf");
    QFontDatabase::addApplicationFont(":/fonts/Selawik/selawksl.ttf");
    QFontDatabase::addApplicationFont(":/fonts/Selawik/selawk.ttf");
    QFont font("Selawik");
    font.setPixelSize(14); // same as in the style sheets
    setFont(font);

    mp_manager = new ContentManager(&m_library);
    kiwix::Filter localFilter;
    localFilter.local(true);
    localFilter.valid(true);
    mp_manager->setLocal(!m_library.listBookIds(localFilter, kiwix::UNSORTED, true).isEmpty());

    auto icon = QIcon();
    icon.addFile(":/icons/kiwix-app-icons-square.svg");
    setWindowIcon(icon);

    setApplicationName("Kiwix");
    applyTheme(m_settingsManager.getTheme());

    createActions();
    mp_mainWindow = new MainWindow;
    getTabWidget()->setContentManagerView(mp_manager->getView());
    const auto newTabAction = getAction(KiwixApp::NewTabAction);
    getTabWidget()->setNewTabButton(newTabAction);
    connect(newTabAction, &QAction::triggered, this, &KiwixApp::newTab);
    postInit();
    mp_errorDialog = new QErrorMessage(mp_mainWindow);
    setActivationWindow(mp_mainWindow);
    mp_mainWindow->show();
#ifdef Q_OS_WIN
    QWindow *window = mp_mainWindow->windowHandle();
    if (window) {
        auto nativeWindow = window->nativeInterface<QNativeInterface::Private::QWindowsWindow>();
        if (nativeWindow) {
            nativeWindow->setHasBorderInFullScreen(true);
        }
    }
#endif
    connect(this, &QtSingleApplication::messageReceived, this, [=](const QString &message) {
        if (message.startsWith(ACTIVATION_TOKEN_MESSAGE_PREFIX)) {
            useActivationToken(message.mid(ACTIVATION_TOKEN_MESSAGE_PREFIX.size()));
        } else if (!message.isEmpty()) {
            this->openZimFile(message);
        }
    });

    restoreWindowState();
}

/* Desktops usually don't let a background application bring its window to the
   foreground by itself. The application just started by the user (i.e. this one)
   may do so, therefore pass that permission on to the running instance, whose
   window is activated whenever it receives a message.
*/
void KiwixApp::openInRunningInstance(const QStringList& zimFiles)
{
    if (zimFiles.isEmpty())
        return;

    const QString token = qEnvironmentVariable(ACTIVATION_TOKEN_ENV_VAR);
    if (!token.isEmpty())
        sendMessage(ACTIVATION_TOKEN_MESSAGE_PREFIX + token);

    for (const auto& zimFile : zimFiles)
        sendMessage(zimFile);
}

void KiwixApp::useActivationToken(const QString& token)
{
    /* On Wayland, Qt takes the token from the environment (and removes it from
       there) when a window is activated. This happens right after the message
       with the token has been handled. */
    if (platformName().startsWith("wayland"))
        qputenv(ACTIVATION_TOKEN_ENV_VAR, token.toUtf8());
}

void KiwixApp::setupDirectoryMonitoring()
{
    QString monitorDir = m_settingsManager.getMonitorDir();
    QString downloadDir = m_settingsManager.getDownloadDir();
    auto dirList = QSet<QString>({monitorDir, downloadDir});
    mp_manager->setMonitoredDirectories(dirList);
}

KiwixApp::~KiwixApp()
{
    if (mp_server) {
        mp_server->stop();
    }
    if (mp_manager) {
        delete mp_manager;
    }
    if (mp_mainWindow) {
        delete mp_mainWindow;
    }
}

void KiwixApp::newTab()
{
    getTabWidget()->createNewTab(true, false);
    auto& searchBarLineEdit = getSearchBar().getLineEdit();
    searchBarLineEdit.setFocus(Qt::MouseFocusReason);
    searchBarLineEdit.clear();
    searchBarLineEdit.clearSuggestions();
    searchBarLineEdit.hideSuggestions();
}

void KiwixApp::restoreTabs()
{
    QStringList tabsToOpen = mp_session->value("reopenTabList").toStringList();

    /* Restart a new session to prevent duplicate records in openURL */
    saveListOfOpenTabs();
    if (m_settingsManager.getReopenTab())
    {
      for (const auto &zimUrl : tabsToOpen)
      {
        if (zimUrl == "SettingsTab")
          getTabWidget()->openOrSwitchToSettingsTab();
        else if (zimUrl.isEmpty())
          getTabWidget()->createNewTab(true, true);
        else
          openUrl(QUrl(zimUrl));
      }

      /* Restore current tab index. */
      getTabWidget()->setCurrentIndex(mp_session->value("currentTabIndex", 0).toInt());
    }
}

KiwixApp *KiwixApp::instance()
{
    return static_cast<KiwixApp*>(QApplication::instance());
}

QString gt(const QString &key) {
    return KiwixApp::instance()->getText(key);
}

void KiwixApp::openZimFile(const QString &zimfile)
{
    QString _zimfile;
    if (zimfile.isEmpty()) {
        QString importDir = mp_session->value("zim-import-dir").toString();
        if (importDir.isEmpty()) {
            importDir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
            if (importDir.isEmpty()) { importDir = QDir::currentPath(); }
        }

#ifdef Q_OS_LINUX
        //  Check if user has a KDE desktop environment
        if(qgetenv("XDG_CURRENT_DESKTOP") == "KDE")
        {
            //  Pick from local filesystem AND remote:/ network shares 
            //  Note: other desktop environments already do this because they link remotes in the fs table by default
            QUrl location = QFileDialog::getOpenFileUrl(
                getMainWindow(), 
                gt("open-zim"), 
                QUrl::fromLocalFile(importDir), 
                "ZIM Files (*.zim);;Split ZIM Files (*.zimaa)", 
                nullptr,
                QFileDialog::ReadOnly,
                QStringList{"file", "smb", "remote"}
            );
            if(location.isEmpty()) return;
            
            //  Check whether file is served from local network device over smb://
            if(location.scheme() == "smb")
            {
                showMessage(gt("no-samba-linux-kde"), gt("zim-open-fail-title"), QMessageBox::Warning);
                return;
            }
            else if(location.isLocalFile())
                _zimfile = location.toLocalFile();
        }
        else
            _zimfile = QFileDialog::getOpenFileName(getMainWindow(), gt("open-zim"), importDir, "ZIM Files (*.zim);;Split ZIM Files (*.zimaa)");
#else
        _zimfile = QFileDialog::getOpenFileName(getMainWindow(), gt("open-zim"), importDir, "ZIM Files (*.zim);;Split ZIM Files (*.zimaa)");
#endif
        
        if (_zimfile.isEmpty()) { return; }
        _zimfile = QDir::toNativeSeparators(_zimfile);
        QFileInfo fileInfo(_zimfile);
        mp_session->setValue("zim-import-dir", fileInfo.absolutePath());
    }
    QString zimId;
    const auto &validZimFile = zimfile.isEmpty() ? _zimfile : zimfile;
    try {
        zimId = m_library.openBookFromPath(validZimFile);
    } catch (const std::exception& e) {
        auto text = gt("zim-open-fail-text");
        text = text.replace("{{ZIM}}", validZimFile);
        showMessage(text, gt("zim-open-fail-title"), QMessageBox::Warning);
        return;
    }
    openUrl(QUrl("zim://"+zimId+".zim/"));
}

void KiwixApp::printPage()
{
    if(!getTabWidget()->currentZimView())
        return;

    QPrinter* printer = new QPrinter();
    QPrintDialog printDialog(printer, mp_mainWindow);
    printDialog.setStyle(nullptr);
    printDialog.setStyleSheet("");
    if (printDialog.exec() == QDialog::Accepted) {
        auto webview = getTabWidget()->currentWebView();
        if(!webview)
            return;

    const auto onPrintFinished = [=](bool success) {
        if (!success) {
            showMessage(gt("print-page-error"), gt("error-title"), QMessageBox::Critical);
        }
        delete printer;
    };
        webview->print(printer);
        connect(webview, &QWebEngineView::printFinished, this, onPrintFinished);
    }
}

void KiwixApp::openUrl(const QString &url, bool newTab) {
    openUrl(QUrl(url), newTab);
}

void KiwixApp::openUrl(const QUrl &url, bool newTab) {
    getTabWidget()->openUrl(url, newTab);
}

void KiwixApp::openRandomUrl(bool newTab)
{
    auto zimId = getTabWidget()->currentZimId();
    if (zimId.isEmpty()) {
        return;
    }

    try {
        auto archive = m_library.getArchive(zimId);
        auto entry = archive->getRandomEntry();

        QUrl url;
        url.setScheme("zim");
        url.setHost(zimId + ".zim");
        url.setPath("/" + QString::fromStdString(entry.getPath()));
        openUrl(url, newTab);
    } catch (const zim::EntryNotFound& e) {
        showMessage(gt("random-article-error"), gt("error-title"), QMessageBox::Information);
    } catch (std::out_of_range& e) {
        showMessage(gt("error-archive"), gt("error-title"), QMessageBox::Information);
    }
}

void KiwixApp::showMessage(const QString &message, const QString &title, const enum QMessageBox::Icon &icon)
{
    QMessageBox msgBox(
        icon, //Icon
        title, //Title
        message, //Text
        QMessageBox::Ok //Buttons
    );
    msgBox.exec();
}

QAction *KiwixApp::getAction(KiwixApp::Actions action)
{
    return mpa_actions[action];
}

kiwix::Server* KiwixApp::getLocalServer()
{
    if (!mp_server) {
        mp_server = std::make_unique<kiwix::Server>(m_library.getKiwixLibrary(), mp_nameMapper);
    }
    return mp_server.get();
}

bool KiwixApp::isCurrentArticleBookmarked()
{
    auto zimId = getTabWidget()->currentZimId().toStdString();
    if (zimId.empty()) {
        return false;
    }
    auto url = getTabWidget()->currentArticleUrl().toStdString();

    for (auto& bookmark: getLibrary()->getBookmarks()) {
        if (bookmark.getBookId() == zimId && bookmark.getUrl() == url) {
            return true;
        }
    }
    return false;
}

void KiwixApp::setMonitorDir(const QString &dir) {
    m_settingsManager.setMonitorDir(dir);
    setupDirectoryMonitoring();
}

#define CREATE_ACTION(ID, TEXT) \
    mpa_actions[ID] = new QAction(TEXT)
#define CREATE_ACTION_ICON(ID, ICON, TEXT) \
    mpa_actions[ID] = new QAction(TEXT); \
    m_actionIcons[ID] = QStringList{ICON};
#define SET_SHORTCUT(ID, TEXT, SHORTCUT) \
    mpa_actions[ID]->setShortcut(SHORTCUT); \
    mpa_actions[ID]->setToolTip(TEXT + " (" + QKeySequence(SHORTCUT).toString() + ")" )
#define CREATE_ACTION_SHORTCUT(ID, TEXT, SHORTCUT) \
    CREATE_ACTION(ID, TEXT); \
    SET_SHORTCUT(ID, TEXT, SHORTCUT)
#define CREATE_ACTION_ICON_SHORTCUT(ID, ICON, TEXT, SHORTCUT) \
    CREATE_ACTION_ICON(ID, ICON, TEXT) \
    SET_SHORTCUT(ID, TEXT, SHORTCUT)
#define CREATE_ACTION_ONOFF_ICON_SHORTCUT(ID, ON_ICON, OFF_ICON, TEXT, SHORTCUT) \
    CREATE_ACTION(ID, TEXT); \
    SET_SHORTCUT(ID, TEXT, SHORTCUT); \
    mpa_actions[ID]->setCheckable(true); \
    m_actionIcons[ID] = QStringList{ON_ICON, OFF_ICON}
#define SET_SHORTCUTS(ID, TEXT, SHORTCUTS) \
    mpa_actions[ID]->setShortcuts(SHORTCUTS); \
    mpa_actions[ID]->setToolTip(TEXT + " (" + SHORTCUTS.first().toString() + ")" )
#define CREATE_ACTION_SHORTCUTS(ID, TEXT, SHORTCUTS) \
    CREATE_ACTION(ID, TEXT); \
    SET_SHORTCUTS(ID, TEXT, SHORTCUTS)
#define CREATE_ACTION_ICON_SHORTCUTS(ID, ICON, TEXT, SHORTCUTS) \
    CREATE_ACTION_ICON(ID, ICON, TEXT) \
    SET_SHORTCUTS(ID, TEXT, SHORTCUTS)
#define HIDE_ACTION(ID) mpa_actions[ID]->setVisible(false)
#define DISABLE_ACTION(ID) mpa_actions[ID]->setDisabled(true)

void KiwixApp::createActions()
{
    CREATE_ACTION_ICON_SHORTCUT(KiwixServeAction, "share", gt("local-kiwix-server"), QKeySequence(Qt::CTRL | Qt::Key_I));

    CREATE_ACTION_ICON_SHORTCUT(RandomArticleAction, "random", gt("random-article"), QKeySequence(Qt::CTRL | Qt::Key_R));
    connect(mpa_actions[RandomArticleAction], &QAction::triggered,
            this, [=]() { this->openRandomUrl(false); });

    CREATE_ACTION_ICON_SHORTCUT(OpenHomePageAction, "home-button", gt("home-page"), QKeySequence(Qt::ALT | Qt::Key_Home));

    if (QGuiApplication::isLeftToRight()) {
      CREATE_ACTION_ICON_SHORTCUT(HistoryBackAction, "history-left", gt("back"), QKeySequence(Qt::ALT | Qt::Key_Left));
      CREATE_ACTION_ICON_SHORTCUT(HistoryForwardAction, "history-right", gt("forward"), QKeySequence(Qt::ALT | Qt::Key_Right));
      CREATE_ACTION_ICON(ScrollNextTabAction, "caret-right-solid", gt("scroll-next-tab"));
      CREATE_ACTION_ICON(ScrollPreviousTabAction, "caret-left-solid", gt("scroll-previous-tab"));
      CREATE_ACTION_SHORTCUT(NextTabAction, gt("next-tab"), QKeySequence(Qt::CTRL | Qt::Key_Tab));
      CREATE_ACTION_SHORTCUT(NextTabAction, gt("next-tab"), QKeySequence(Qt::CTRL | Qt::Key_PageDown ));
      CREATE_ACTION_SHORTCUT(PreviousTabAction, gt("previous-tab"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab));
      CREATE_ACTION_SHORTCUT(PreviousTabAction, gt("previous-tab"), QKeySequence(Qt::CTRL | Qt::Key_PageUp ));
    } else {
      CREATE_ACTION_ICON_SHORTCUT(HistoryBackAction, "history-right", gt("back"), QKeySequence(Qt::ALT | Qt::Key_Right));
      CREATE_ACTION_ICON_SHORTCUT(HistoryForwardAction, "history-left", gt("forward"), QKeySequence(Qt::ALT | Qt::Key_Left));
      CREATE_ACTION_ICON(ScrollNextTabAction, "caret-left-solid", gt("scroll-next-tab"));
      CREATE_ACTION_ICON(ScrollPreviousTabAction, "caret-right-solid", gt("scroll-previous-tab"));
      CREATE_ACTION_SHORTCUT(NextTabAction, gt("next-tab"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab));
      CREATE_ACTION_SHORTCUT(NextTabAction, gt("next-tab"), QKeySequence(Qt::CTRL | Qt::Key_PageUp));
      CREATE_ACTION_SHORTCUT(PreviousTabAction, gt("previous-tab"), QKeySequence(Qt::CTRL | Qt::Key_Tab));
      CREATE_ACTION_SHORTCUT(PreviousTabAction, gt("previous-tab"), QKeySequence(Qt::CTRL | Qt::Key_PageDown ));
    }
    DISABLE_ACTION(HistoryBackAction);
    DISABLE_ACTION(HistoryForwardAction);

    CREATE_ACTION_SHORTCUT(ReadArticleAction, gt("read-article"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_A));
    CREATE_ACTION_SHORTCUT(ReadTextAction, gt("read-text"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_S));
    CREATE_ACTION_SHORTCUT(ReadStopAction, gt("read-stop"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_X));
    CREATE_ACTION_SHORTCUT(ToggleTTSLanguageAction, gt("select-read-language"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_L));
    CREATE_ACTION_SHORTCUT(ToggleTTSVoiceAction, gt("select-read-voice"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_V));
    CREATE_ACTION_SHORTCUT(IncreaseTTSSpeedAction, gt("increase-tts-speed"), QKeySequence(Qt::Key_Greater));
    CREATE_ACTION_SHORTCUT(DecreaseTTSSpeedAction, gt("decrease-tts-speed"), QKeySequence(Qt::Key_Less));
    mpa_actions[ToggleTTSLanguageAction]->setCheckable(true);
    mpa_actions[ToggleTTSVoiceAction]->setCheckable(true);

    CREATE_ACTION_ICON_SHORTCUT(PrintAction, "print", gt("print"), QKeySequence::Print);
    connect(mpa_actions[PrintAction], &QAction::triggered,
            this, &KiwixApp::printPage);

    CREATE_ACTION_ICON_SHORTCUT(NewTabAction,"new-tab-icon", gt("new-tab"), QKeySequence::AddTab);

    CREATE_ACTION_SHORTCUTS(CloseCurrentTabAction, gt("close-tab"), QList<QKeySequence>({QKeySequence(Qt::CTRL | Qt::Key_F4), QKeySequence(Qt::CTRL | Qt::Key_W)}));

    CREATE_ACTION_SHORTCUT(ReopenClosedTabAction, gt("reopen-closed-tab"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T));
    HIDE_ACTION(ReopenClosedTabAction);

    CREATE_ACTION_SHORTCUT(BrowseLibraryAction, gt("browse-library"), QKeySequence(Qt::CTRL | Qt::Key_E));
    HIDE_ACTION(BrowseLibraryAction);

    CREATE_ACTION_ICON_SHORTCUT(OpenFileAction, "open-file", gt("open-file"), QKeySequence::Open);
    connect(mpa_actions[OpenFileAction], &QAction::triggered,
            this, [=]() { openZimFile(); });

    CREATE_ACTION(OpenRecentAction, gt("open-recent"));
    HIDE_ACTION(OpenRecentAction);

    CREATE_ACTION_SHORTCUT(SavePageAsAction, gt("save-page-as"), QKeySequence::Save);

    CREATE_ACTION_SHORTCUTS(SearchArticleAction, gt("search-article"), QList<QKeySequence>({QKeySequence(Qt::Key_F6), QKeySequence(Qt::CTRL | Qt::Key_L), QKeySequence(Qt::ALT | Qt::Key_D)}));

    CREATE_ACTION_SHORTCUT(SearchLibraryAction, gt("search-in-library"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R));
    HIDE_ACTION(SearchLibraryAction);

    CREATE_ACTION(FindInPageAction, gt("find-in-page"));
    mpa_actions[FindInPageAction]->setShortcuts({QKeySequence::Find, Qt::Key_F3});
    connect(mpa_actions[FindInPageAction], &QAction::triggered,
            this, [=]() { getTabWidget()->openFindInPageBar(); });

    const auto fullScreenKeySeq = QKeySequence(QKeySequence::FullScreen).isEmpty()
                                ? QKeySequence(Qt::Key_F11)
                                : QKeySequence(QKeySequence::FullScreen);
    CREATE_ACTION_ICON_SHORTCUT(ToggleFullscreenAction, "full-screen-enter", gt("set-fullscreen"), fullScreenKeySeq);
    connect(mpa_actions[ToggleFullscreenAction], &QAction::toggled,
            this, [=](bool checked) {
        auto action = mpa_actions[ToggleFullscreenAction];
        m_actionIcons[ToggleFullscreenAction] =
            QStringList{checked ? "full-screen-exit" : "full-screen-enter"};
        action->setIcon(themeAwareIcon(m_actionIcons[ToggleFullscreenAction].first()));
        action->setText(checked ? gt("quit-fullscreen") : gt("set-fullscreen"));
    });
    mpa_actions[ToggleFullscreenAction]->setCheckable(true);

    CREATE_ACTION_ICON_SHORTCUT(ToggleTOCAction, "toc", gt("table-of-content"), QKeySequence(Qt::CTRL | Qt::Key_M));
    mpa_actions[ToggleTOCAction]->setCheckable(true);

    CREATE_ACTION_ICON_SHORTCUT(OpenMultiZimAction, "filter", gt("search-options"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L));

    CREATE_ACTION_ONOFF_ICON_SHORTCUT(ToggleReadingListAction, "reading-list-active", "reading-list", gt("reading-list"), QKeySequence(Qt::CTRL | Qt::Key_B));

    CREATE_ACTION(ExportReadingListAction, gt("export-reading-list"));

    CREATE_ACTION(ImportReadingListAction, gt("import-reading-list"));

    CREATE_ACTION_ONOFF_ICON_SHORTCUT(ToggleAddBookmarkAction, "star-active", "star", gt("add-bookmark"), QKeySequence(Qt::CTRL | Qt::Key_D));

    CREATE_ACTION_SHORTCUTS(ZoomInAction, gt("zoom-in"), QList<QKeySequence>({QKeySequence::ZoomIn, QKeySequence(Qt::CTRL | Qt::Key_Equal)}));

    CREATE_ACTION_SHORTCUT(ZoomOutAction, gt("zoom-out"), QKeySequence::ZoomOut);

    CREATE_ACTION_SHORTCUT(ZoomResetAction, gt("zoom-reset"), QKeySequence(Qt::CTRL | Qt::Key_0));

    CREATE_ACTION_SHORTCUT(HelpAction, gt("help"), QKeySequence::HelpContents);
    HIDE_ACTION(HelpAction);

    CREATE_ACTION(FeedbackAction, gt("feedback"));
    HIDE_ACTION(FeedbackAction);

    CREATE_ACTION(ReportBugAction, gt("report-a-bug"));
    HIDE_ACTION(ReportBugAction);

    CREATE_ACTION(RequestFeatureAction, gt("request-a-feature"));
    HIDE_ACTION(RequestFeatureAction);

    CREATE_ACTION(AboutAction, gt("about-kiwix"));

    CREATE_ACTION_ICON_SHORTCUT(SettingAction, "settings", gt("settings"),  QKeySequence(Qt::Key_F12));

    CREATE_ACTION_ICON_SHORTCUT(DonateAction, "donate", gt("donate-to-support-kiwix"),  QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D));

    CREATE_ACTION_ICON_SHORTCUT(ExitAction, "exit", gt("exit"), QKeySequence::Quit);

    updateActionIcons();
}

void KiwixApp::updateActionIcons()
{
    for (auto it = m_actionIcons.cbegin(); it != m_actionIcons.cend(); ++it) {
        const QStringList& names = it.value();
        if (names.size() == 1) {
            mpa_actions[it.key()]->setIcon(themeAwareIcon(names[0]));
        } else {
            QIcon icon;
            icon.addPixmap(QPixmap(themeAwareIconPath(names[0])), QIcon::Normal, QIcon::On);
            icon.addPixmap(QPixmap(themeAwareIconPath(names[1])), QIcon::Normal, QIcon::Off);
            mpa_actions[it.key()]->setIcon(icon);
        }
    }
}

void KiwixApp::postInit() {
    connect(getTabWidget(), &TabBar::tabDisplayed,
            this, &KiwixApp::handleItemsState);
    emit(m_library.booksChanged());
    connect(&m_library, &Library::booksChanged, this, &KiwixApp::updateNameMapper);
    handleItemsState(TabType::LibraryTab);

    // Connect theme changes to re-apply the global stylesheet and update Qt's
    // color scheme hint so that native controls and QtWebEngine follow the
    // user's choice. applyTheme() handles both setColorScheme (Qt >= 6.8) and
    // setStyleSheet, so no separate lambda is needed.
    connect(&m_settingsManager, &SettingsManager::themeChanged,
            this, &KiwixApp::applyTheme);

    // Reload all open WebViews whenever the theme changes so that injected
    // CSS (dark-mode overrides, etc.) is re-applied to already-loaded pages.
    connect(&m_settingsManager, &SettingsManager::themeChanged,
            getTabWidget(), &TabBar::reloadAllWebViews);

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    // When following the System theme, dynamically react to OS theme changes.
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged,
            this, [this](Qt::ColorScheme) {
        if (m_settingsManager.getTheme() == SettingsManager::Theme::System) {
            applyTheme(SettingsManager::Theme::System);
            emit m_settingsManager.themeChanged(SettingsManager::Theme::System);
        }
    });
#endif
}

void KiwixApp::handleItemsState(TabType tabType)
{
    auto libraryOrSettingsTab = (tabType == TabType::LibraryTab || tabType == TabType::SettingsTab);
    auto notBookmarkableTab = libraryOrSettingsTab || getTabWidget()->currentArticleUrl().isEmpty();
    auto hasZimFile = !getTabWidget()->currentZimId().isEmpty();
    auto app = KiwixApp::instance();

    // Navigation actions
    app->getAction(KiwixApp::ToggleTOCAction)->setDisabled(libraryOrSettingsTab);
    app->getAction(KiwixApp::OpenHomePageAction)->setDisabled(!hasZimFile);
    app->getAction(KiwixApp::RandomArticleAction)->setDisabled(!hasZimFile);

    // Reading & bookmarks
    app->getAction(KiwixApp::ToggleReadingListAction)->setDisabled(libraryOrSettingsTab);
    app->getAction(KiwixApp::ToggleAddBookmarkAction)->setDisabled(notBookmarkableTab);
    app->getAction(KiwixApp::ReadArticleAction)->setDisabled(libraryOrSettingsTab);
    app->getAction(KiwixApp::ReadTextAction)->setDisabled(libraryOrSettingsTab);
    app->getAction(KiwixApp::ReadStopAction)->setDisabled(libraryOrSettingsTab);
    app->getAction(KiwixApp::ToggleTTSLanguageAction)->setDisabled(libraryOrSettingsTab);
    app->getAction(KiwixApp::ToggleTTSVoiceAction)->setDisabled(libraryOrSettingsTab);
    app->getAction(KiwixApp::IncreaseTTSSpeedAction)->setDisabled(libraryOrSettingsTab);
    app->getAction(KiwixApp::DecreaseTTSSpeedAction)->setDisabled(libraryOrSettingsTab);

    // Search & zoom
    app->getAction(KiwixApp::FindInPageAction)->setDisabled(libraryOrSettingsTab);
    app->getAction(KiwixApp::ZoomInAction)->setDisabled(libraryOrSettingsTab);
    app->getAction(KiwixApp::ZoomOutAction)->setDisabled(libraryOrSettingsTab);
    app->getAction(KiwixApp::ZoomResetAction)->setDisabled(libraryOrSettingsTab);

    // File operations
    app->getAction(KiwixApp::PrintAction)->setDisabled(!hasZimFile);
    app->getAction(KiwixApp::SavePageAsAction)->setDisabled(!hasZimFile);


    /* Non-Zim tabs are not bookmarkable therefore never in reading list. */
    if (notBookmarkableTab)
        app->getAction(KiwixApp::ToggleAddBookmarkAction)->setChecked(false);
}

void KiwixApp::updateNameMapper()
{
  if (mp_nameMapper) {
    mp_nameMapper->update();
  }
}

void KiwixApp::printVersions(std::ostream& out) {
  out << version.toStdString() << std::endl;
  out << "+ libqt (compile time) " << QT_VERSION_STR << std::endl;
  out << "+ libqt (run time) " << qVersion() << std::endl << std::endl;
  kiwix::printVersions(out);
  out << std::endl;
  zim::printVersions(out);
}

bool KiwixApp::isDarkTheme() const
{
    auto theme = m_settingsManager.getTheme();
    if (theme == SettingsManager::Theme::Dark)
        return true;
    if (theme == SettingsManager::Theme::Light)
        return false;

    // System: ask Qt what the platform colour scheme is (Qt >= 6.5).
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
#else
    return false;
#endif
}

void KiwixApp::applyTheme(SettingsManager::Theme theme)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    // Update Qt's built-in color scheme hint so that native controls
    // and QtWebEngine follow the user's choice.
    if (theme == SettingsManager::Theme::Light) {
        QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);
    } else if (theme == SettingsManager::Theme::Dark) {
        QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
    } else {
        QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Unknown);
    }
#else
    Q_UNUSED(theme);
#endif

    setStyleSheet(themeAwareCss(":/css/style.css"));
    updateActionIcons();
}

QString getFileContent(QString filePath)
{
    QFile file(filePath);
    if (!(file.open(QFile::ReadOnly))) {
      qWarning("Error opening %s", qPrintable(filePath));
      return QString();
    }
    QString content= QString(file.readAll());
    file.close();
    return content;
}

namespace
{

// Sizes from css_constants.h, used by the style sheets as {{NAME}}px.
QJsonObject cssConstantValues()
{
    const auto px = [](int value) { return QString::number(value); };
    return {
        {"TAB_PADDING", px(CSS::QTabBar::tab::padding)},
        {"TAB_BORDER", px(CSS::QTabBar::tab::border)},
        {"SEARCH_BAR_MARGIN", px(CSS::SearchBar::margin)},
        {"SEARCH_BAR_BORDER", px(CSS::SearchBar::border)},
        {"MULTI_ZIM_LIST_PADDING_VERTICAL", px(CSS::MultiZimButton::QListWidget::paddingVertical)},
        {"MULTI_ZIM_ITEM_PADDING_HORIZONTAL", px(CSS::MultiZimButton::QListWidget::item::paddingHorizontal)},
        {"MULTI_ZIM_ITEM_BORDER", px(CSS::MultiZimButton::QListWidget::item::border)},
        {"MULTI_ZIM_SCROLL_BAR_WIDTH", px(CSS::MultiZimButton::QScrollBar::width)},
        {"ZIM_ITEM_LINE_HEIGHT", px(CSS::ZimItemWidget::QLabel::lineHeight)},
        {"BACK_BUTTON_MARGIN_LEFT", px(CSS::TopWidget::QToolButton::backButton::marginLeft)},
        {"BOOK_LIST_PADDING", px(CSS::ContentManagerCSS::QTreeView::padding)},
        {"SUGGESTION_HEADER_MARGIN_TOP", px(CSS::PopupCSS::QHeaderView::section::marginTop)},
        {"SUGGESTION_HEADER_PADDING_VERTICAL", px(CSS::PopupCSS::QHeaderView::section::paddingVertical)},
        {"SUGGESTION_HEADER_PADDING_LEFT", px(CSS::PopupCSS::QHeaderView::section::paddingLeft)},
        {"SUGGESTION_HEADER_LINE_HEIGHT", px(CSS::PopupCSS::QHeaderView::section::lineHeight)},
    };
}

QJsonObject loadThemeValues(const QString &path)
{
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(getFileContent(path).toUtf8(), &error);
    if (!doc.isObject())
        qWarning() << "Invalid theme file" << path << error.errorString();
    QJsonObject values = doc.object();
    const QJsonObject sizes = cssConstantValues();
    for (auto it = sizes.begin(); it != sizes.end(); ++it)
        values.insert(it.key(), it.value());
    return values;
}

bool isDarkThemeInUse()
{
    return KiwixApp::instance() && KiwixApp::instance()->isDarkTheme();
}

// The directory of the icons for a theme: the resources themselves, or their
// copies recoloured with the theme's ICON_COLORS. Style sheets can only load
// images from files, so the copies are written to a temporary directory,
// deleted when Kiwix quits.
QString iconDirectory(const QString &themeName, const QJsonObject &colors)
{
    const QString resourceDir = ":/icons";
    if (colors.isEmpty())
        return resourceDir;
    static QTemporaryDir tempDir;
    const QString dir = tempDir.path() + "/" + themeName;
    if (!tempDir.isValid() || !QDir().mkpath(dir)) {
        qWarning() << "Cannot write the icons of the theme" << themeName;
        return resourceDir;
    }
    const QStringList names = QDir(resourceDir).entryList({"*.svg"}, QDir::Files);
    for (const QString &name : names) {
        const QString svg = recolorIcon(getFileContent(resourceDir + "/" + name), colors);
        QFile file(dir + "/" + name);
        if (!file.open(QIODevice::WriteOnly) || file.write(svg.toUtf8()) < 0)
            qWarning() << "Cannot write" << file.fileName();
    }
    return dir;
}

QJsonObject loadThemeValuesWithIcons(const QString &themeName)
{
    QJsonObject values = loadThemeValues(":/themes/" + themeName + ".json");
    values.insert("ICON_DIR", iconDirectory(themeName, values.value("ICON_COLORS").toObject()));
    return values;
}

const QJsonObject &currentThemeValues()
{
    // Each theme is loaded when it's first used.
    if (isDarkThemeInUse()) {
        static const QJsonObject darkValues = loadThemeValuesWithIcons("dark");
        return darkValues;
    }
    static const QJsonObject lightValues = loadThemeValuesWithIcons("light");
    return lightValues;
}

}

QString themeAwareStyleSheet(const QString &styleSheetTemplate)
{
    return renderStyleSheetTemplate(styleSheetTemplate,
                                    isDarkThemeInUse() ? "dark" : "light",
                                    currentThemeValues());
}

QString themeAwareCss(const QString &cssPath)
{
    return themeAwareStyleSheet(getFileContent(cssPath));
}

QColor themeColor(const QString &name)
{
    // Parsed once per theme: this is called while painting.
    static const auto parseColors = [](const QJsonObject &values) {
        QHash<QString, QColor> colors;
        for (auto it = values.begin(); it != values.end(); ++it) {
            const QColor color(it.value().toString());
            if (color.isValid())
                colors.insert(it.key(), color);
        }
        return colors;
    };
    static const QHash<QString, QColor> lightColors = parseColors(loadThemeValues(":/themes/light.json"));
    static const QHash<QString, QColor> darkColors = parseColors(loadThemeValues(":/themes/dark.json"));
    const auto &colors = isDarkThemeInUse() ? darkColors : lightColors;
    const auto it = colors.constFind(name);
    if (it != colors.cend())
        return *it;
    static QSet<QString> reported; // GUI thread only
    if (!reported.contains(name)) {
        reported.insert(name);
        qWarning() << "No colour" << name << "in the theme";
    }
    return QColor();
}

QString themeAwareIconPath(const QString &name)
{
    return currentThemeValues().value("ICON_DIR").toString() + "/" + name + ".svg";
}

QIcon themeAwareIcon(const QString &name)
{
    return QIcon(themeAwareIconPath(name));
}

void KiwixApp::saveListOfOpenTabs()
{
  return mp_session->setValue("reopenTabList", getTabWidget()->getTabUrls());
}

void KiwixApp::saveWindowState()
{
  mp_session->setValue("geometry", getMainWindow()->saveGeometry());
  mp_session->setValue("windowState", getMainWindow()->saveState());
}

void KiwixApp::saveVoiceName(const QString& langName, const QString& voiceName)
{
  mp_session->setValue("voice/" + langName, voiceName);
}

void KiwixApp::saveTtsSpeed(const QString& langName, double speed)
{
    mp_session->setValue("speed/" + langName, speed);
}

void KiwixApp::restoreWindowState()
{
  getMainWindow()->restoreGeometry(mp_session->value("geometry").toByteArray());
  getMainWindow()->restoreState(mp_session->value("windowState").toByteArray());
}

void KiwixApp::saveCurrentTabIndex()
{
  return mp_session->setValue("currentTabIndex", getTabWidget()->currentIndex());
}

void KiwixApp::savePrevSaveDir(const QString &prevSaveDir)
{
  mp_session->setValue("prevSaveDir", prevSaveDir);
}

QString KiwixApp::getSavedVoiceName(const QString& langName) const
{
  return mp_session->value("voice/" + langName, "").toString();
}

double KiwixApp::getSavedTtsSpeed(const QString& langName) const
{
    return mp_session->value("speed/" + langName, 1.0).toDouble(); // Default: 1.0 (normal speed)
}

QString KiwixApp::getPrevSaveDir() const
{
  QString prevSaveDir = mp_session->value("prevSaveDir", DEFAULT_SAVE_DIR).toString();
  QDir dir(prevSaveDir);
  return dir.exists() ? prevSaveDir : DEFAULT_SAVE_DIR;
}
