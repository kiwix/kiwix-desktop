#ifndef KIWIXAPP_H
#define KIWIXAPP_H

#include "library.h"
#include "contentmanager.h"
#include "httpclient.h"
#include "tabbar.h"
#include "mainwindow.h"
#include <kiwix/server.h>
#include "kprofile.h"
#include "settingsmanager.h"
#include "translation.h"

#include <QtSingleApplication>
#include <QApplication>
#include <QColor>
#include <QErrorMessage>
#include <QIcon>
#include <QMessageBox>
#include <QTranslator>
#include <kiwix/name_mapper.h>

#include <mutex>
#include <iostream>
#include <memory>
#include <QStack>

typedef TabBar::TabType TabType;

class KiwixApp : public QtSingleApplication
{
    Q_OBJECT

public:
    enum Actions {
        KiwixServeAction,
        RandomArticleAction,
        OpenHomePageAction,
        PrintAction,
        NewTabAction,
        CloseCurrentTabAction,
        ReopenClosedTabAction,
        BrowseLibraryAction,
        OpenFileAction,
        OpenRecentAction,
        OpenMultiZimAction,
        SavePageAsAction,
        SearchArticleAction,
        SearchLibraryAction,
        FindInPageAction,
        ToggleFullscreenAction,
        ToggleTOCAction,
        ToggleReadingListAction,
        ToggleAddBookmarkAction,
        ToggleTTSLanguageAction,
        ToggleTTSVoiceAction,
        IncreaseTTSSpeedAction,
        DecreaseTTSSpeedAction,
        ZoomInAction,
        ZoomOutAction,
        ZoomResetAction,
        NextTabAction,
        PreviousTabAction,
        HistoryBackAction,
        HistoryForwardAction,
        ReadTextAction,
        ReadArticleAction,
        ReadStopAction,
        HelpAction,
        FeedbackAction,
        ReportBugAction,
        RequestFeatureAction,
        AboutAction,
        SettingAction,
        DonateAction,
        ExitAction,
        ExportReadingListAction,
        ImportReadingListAction,
        ScrollPreviousTabAction,
        ScrollNextTabAction,
        MAX_ACTION
    };

    KiwixApp(int& argc, char *argv[]);
    virtual ~KiwixApp();
    static KiwixApp* instance();
    void init();

    void openRandomUrl(bool newTab=true);

    void showMessage(const QString& message, const QString& title, const enum QMessageBox::Icon& icon);

    KProfile* getProfile() { return mp_profile.get(); }
    Library* getLibrary() { return &m_library; }
    MainWindow* getMainWindow() { return mp_mainWindow; }
    ContentManager* getContentManager() { return mp_manager; }
    TabBar* getTabWidget() { return getMainWindow()->getTabBar(); }
    SearchBar& getSearchBar() { return getMainWindow()->getTopWidget()->getSearchBar(); }
    QAction* getAction(Actions action);
    QString getLibraryDirectory() { return m_libraryDirectory; };
    kiwix::Server* getLocalServer();
    SettingsManager* getSettingsManager() { return &m_settingsManager; };
    HttpClient* getHttpClient() { return &m_httpClient; }
    QString getText(const QString &key) { return m_translation.getText(key); };
    void setMonitorDir(const QString &dir);
    bool isCurrentArticleBookmarked();
    void saveListOfOpenTabs();
    void saveWindowState();
    void saveVoiceName(const QString& langName, const QString& voiceName);
    void saveTtsSpeed(const QString& langName, double speed);
    void restoreWindowState();
    void saveCurrentTabIndex();
    void savePrevSaveDir(const QString& prevSaveDir);
    QString getSavedVoiceName(const QString& langName) const;
    double getSavedTtsSpeed(const QString& langName) const;
    QString getPrevSaveDir() const;
    void restoreTabs();
    void openInRunningInstance(const QStringList& zimFiles);
    void setupDirectoryMonitoring();

    /**
     * @brief Returns true when the effective UI theme is dark.
     *
     * "Dark" wins unconditionally when the user selected Dark.
     * "System" delegates to QGuiApplication::styleHints() on Qt >= 6.5;
     * it falls back to false (light) on older versions.
     * "Light" always returns false.
     */
    bool isDarkTheme() const;

public slots:
    void newTab();
    void openZimFile(const QString& zimfile="");
    void openUrl(const QString& url, bool newTab=true);
    void openUrl(const QUrl& url, bool newTab=true);
    void printPage();
    void handleItemsState(TabType);
    void updateNameMapper();
    void printVersions(std::ostream& out = std::cout);
    void applyTheme(SettingsManager::Theme theme);

protected:
    void createActions();
    void postInit();

private:
    void useActivationToken(const QString& token);

private:
    QTranslator m_qtTranslator, m_appTranslator;
    SettingsManager m_settingsManager;
    HttpClient m_httpClient;
    std::unique_ptr<KProfile> mp_profile;
    QString m_libraryDirectory;
    Library m_library;
    ContentManager* mp_manager;
    MainWindow* mp_mainWindow;
    QErrorMessage* mp_errorDialog;
    std::shared_ptr<kiwix::UpdatableNameMapper> mp_nameMapper;
    std::unique_ptr<kiwix::Server> mp_server;
    Translation m_translation;
    QSettings* mp_session;

    QAction*     mpa_actions[MAX_ACTION];
    // Icon names of the actions: one name, or the "on" and "off" names of a
    // checkable action. Kept so that the icons can follow theme changes.
    QMap<Actions, QStringList> m_actionIcons;

    void updateActionIcons();
    void loadAndInstallTranslations(QTranslator& translator, const QString& filename, const QString& directory);

    struct ClosedTabInfo {
        QString url;
        QString title;
    };
    QStack<ClosedTabInfo> m_closedTabs;

public:
    void pushClosedTab(const QString& url, const QString& title);
    bool hasClosedTabs() const { return !m_closedTabs.isEmpty(); }
    void reopenLastClosedTab();
};

QString getFileContent(QString filePath);
QString gt(const QString &key);
/**
 * @brief Returns a style sheet rendered for the effective theme.
 *
 * @param cssPath  Qt resource path of the style sheet template. The theme
 *                 values come from resources/themes/<theme>.json, see
 *                 renderStyleSheetTemplate() for the template syntax.
 */
QString themeAwareCss(const QString &cssPath);
/**
 * @brief Returns a style sheet template, given as a string, rendered for
 *        the effective theme (see themeAwareCss()).
 */
QString themeAwareStyleSheet(const QString &styleSheetTemplate);
/**
 * @brief Returns a colour of the effective theme.
 *
 * @param name  Its name in resources/themes/<theme>.json, e.g. "ACCENT".
 */
QColor themeColor(const QString &name);
/**
 * @brief Returns the path of an icon for the effective theme.
 *
 * Icons are drawn for the light theme. A theme can recolour them with its
 * ICON_COLORS (see resources/themes and recolorIcon()). The dark theme draws
 * #000000 and #444444 in its text colour, makes #ffffff fills transparent
 * and paints "white" fills, which hide parts of an icon, with its window
 * background. Style sheets use the same icons: url("{{ICON_DIR}}/<name>.svg").
 *
 * @param name  Icon name, without directory or extension (e.g. "close").
 * @return ":/icons/<name>.svg", or its recoloured copy.
 */
QString themeAwareIconPath(const QString &name);
QIcon themeAwareIcon(const QString &name);
#define _STR(...) # __VA_ARGS__
#define STR(X) _STR(X)
static QString version = STR(VERSION);
#endif // KIWIXAPP_H
