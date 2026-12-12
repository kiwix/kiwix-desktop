#include "settingsmanager.h"
#include "kiwixapp.h"
#include "opdsrequestmanager.h"
#include <QDir>
#include <QFileDialog>
#include <QMessageBox>
#include <kiwix/tools.h>
#include <QLocale>
#include <QList>
#include <QUrl>

QString getDataDirectory()
{
    if (isPortableMode()) {
        auto currentDataDir = QString::fromStdString(kiwix::removeLastPathElement(kiwix::getExecutablePath()));
        return currentDataDir + QDir::separator() + "data";
    }

    QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    
    if (!dataDir.isEmpty() && QDir().mkpath(dataDir))
        return dataDir;
    
    return QString::fromStdString(kiwix::getCurrentDirectory());
}

bool isPortableMode() 
{
    auto currentDataDir = QString::fromStdString(kiwix::removeLastPathElement(kiwix::getExecutablePath()));
    auto portableFile = QFileInfo(currentDataDir, ".portable");
    
    return portableFile.exists();
}

namespace {

QString getSettingsConfPath() 
{
    QString confDirectory = isPortableMode() ? 
                            getDataDirectory() :
                            QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation); 

    return confDirectory + QDir::separator() + "Kiwix-desktop.conf";
}

}

QStringList SettingsManager::defaultCatalogFeeds()
{
    QStringList feeds;
    feeds << OpdsRequestManager::getDefaultCatalogUrl();
    return feeds;
}

QString SettingsManager::normalizeCatalogFeedUrl(const QString& feedUrl)
{
    const QString trimmedUrl = feedUrl.trimmed();
    if (trimmedUrl.isEmpty()) {
        return QString();
    }

    const QUrl url(trimmedUrl);
    const QString scheme = url.scheme().toLower();
    if (!url.isValid()
        || (scheme != QStringLiteral("http") && scheme != QStringLiteral("https"))
        || url.host().isEmpty()
        || !url.userName().isEmpty()
        || !url.password().isEmpty()
        || !url.query().isEmpty()
        || !url.fragment().isEmpty()) {
        return QString();
    }

    QString path = url.path();
    while (path.endsWith(QLatin1Char('/'))) {
        path.chop(1);
    }

    // Accept both a catalog site root and a /catalog/<version> API root by
    // storing the site root from which /catalog/v3 endpoints are derived.
    const int catalogPathIndex = path.indexOf(QStringLiteral("/catalog/"));
    if (catalogPathIndex >= 0) {
        path = path.left(catalogPathIndex);
    } else if (path == QStringLiteral("/catalog")) {
        path.clear();
    } else if (path.endsWith(QStringLiteral("/catalog"))) {
        path.chop(QStringLiteral("/catalog").size());
    }

    QUrl normalizedUrl(url);
    normalizedUrl.setPath(path);
    normalizedUrl.setQuery(QString());
    normalizedUrl.setFragment(QString());

    const int port = normalizedUrl.port();
    if ((scheme == QStringLiteral("https") && port == 443)
        || (scheme == QStringLiteral("http") && port == 80)) {
        normalizedUrl.setPort(-1);
    }

    return normalizedUrl.toString();
}

QStringList SettingsManager::getCatalogFeeds() const
{
    return m_catalogFeeds;
}

SettingsManager::SettingsManager(QObject *parent)
    : QObject(parent),
    m_settings(getSettingsConfPath(), QSettings::IniFormat),
    m_view(nullptr)
{
    initSettings();
}

SettingsView* SettingsManager::getView()
{
    if (m_view == nullptr) {
        auto view = new SettingsView();
        view->init(m_zoomFactor * 100, m_downloadDir, m_monitorDir,
                   m_moveToTrash, m_reopenTab, m_theme, m_catalogFeeds);
        connect(view, &QObject::destroyed, this, [=]() { m_view = nullptr; });
        m_view = view;
    }
    return m_view;
}

void SettingsManager::setSettings(const QString &key, const QVariant &value)
{
    m_settings.setValue(key, value);
}

void SettingsManager::deleteSettings(const QString &key)
{
    m_settings.remove(key);
}

bool SettingsManager::settingsExists(const QString &key)
{
    return m_settings.contains(key);
}

QVariant SettingsManager::getSettings(const QString &key)
{
    return m_settings.value(key);
}

qreal SettingsManager::getZoomFactorByZimId(const QString &id)
{
    auto zoomFactor = m_zoomFactor;
    QString key = id + "/zoomFactor";
    if (settingsExists(key)) {
        zoomFactor = getSettings(key).toDouble();
    }
    return zoomFactor;
}

void SettingsManager::setKiwixServerPort(int port)
{
    m_kiwixServerPort = port;
    m_settings.setValue("localKiwixServer/port", port);
    emit(portChanged(port));
}

void SettingsManager::setKiwixServerIpAddress(QString ipAddress)
{
    m_kiwixServerIpAddress = ipAddress;
    m_settings.setValue("localKiwixServer/ipAddress", ipAddress);
}

void SettingsManager::setZoomFactor(qreal zoomFactor)
{
    m_zoomFactor = zoomFactor;
    m_settings.setValue("view/zoomFactor", zoomFactor);
    emit(zoomChanged(zoomFactor));
}

void SettingsManager::setDownloadDir(QString downloadDir)
{
    downloadDir = QDir::toNativeSeparators(downloadDir);
    m_downloadDir = downloadDir;
    m_settings.setValue("download/dir", downloadDir);
    emit(downloadDirChanged(downloadDir));
}

void SettingsManager::setMonitorDir(QString monitorDir)
{
    monitorDir = QDir::toNativeSeparators(monitorDir);
    m_monitorDir = monitorDir;
    m_settings.setValue("monitor/dir", monitorDir);
    emit(monitorDirChanged(monitorDir));
}

void SettingsManager::setMoveToTrash(bool moveToTrash)
{
    m_moveToTrash = moveToTrash;
    setSettings("moveToTrash", m_moveToTrash);
    emit(moveToTrashChanged(m_moveToTrash));
}

void SettingsManager::setReopenTab(bool reopenTab)
{
    m_reopenTab = reopenTab;
    setSettings("reopenTab", m_reopenTab);
    emit(reopenTabChanged(reopenTab));
}

void SettingsManager::setTheme(Theme theme)
{
    m_theme = theme;
    setSettings("theme", static_cast<int>(m_theme));
    emit(themeChanged(m_theme));
}

QList<QVariant> SettingsManager::flattenPair(FilterList pairList)
{
    QList<QVariant> res;
    for (auto &pair : pairList) {
        res.push_back(pair.first+"|"+pair.second);
    }
    return res;
}

SettingsManager::FilterList SettingsManager::deducePair(QList<QVariant> variantList)
{
    FilterList pairList;
    for (auto &variant : variantList) {
        QString str = variant.toString();
        auto pairs = str.split('|');
        pairList.push_back({pairs[0], pairs[1]});
    }
    return pairList;
}

void SettingsManager::setLanguage(FilterList langList)
{
    m_langList = flattenPair(langList);
    setSettings("language", m_langList);
    emit(languageChanged(m_langList));
}

void SettingsManager::setCategory(QStringList categoryList)
{
    m_categoryList = categoryList;
    setSettings("category", m_categoryList);
    emit(categoryChanged(m_categoryList));
}

void SettingsManager::setContentType(FilterList contentTypeList)
{
    m_contentTypeList = flattenPair(contentTypeList);
    setSettings("contentType", m_contentTypeList);
    emit(contentTypeChanged(m_contentTypeList));
}

void SettingsManager::setCatalogFeeds(QStringList catalogFeeds)
{
    QStringList normalizedFeeds;
    for (const QString& feed : catalogFeeds) {
        const QString normalizedFeed = normalizeCatalogFeedUrl(feed);
        if (!normalizedFeed.isEmpty()
            && !normalizedFeeds.contains(normalizedFeed, Qt::CaseInsensitive)) {
            normalizedFeeds << normalizedFeed;
        }
    }

    if (normalizedFeeds == m_catalogFeeds) {
        return;
    }

    m_catalogFeeds = normalizedFeeds;
    m_settings.setValue("catalog/feeds", m_catalogFeeds);
    emit(catalogFeedsChanged(m_catalogFeeds));
}

void SettingsManager::initSettings()
{
    if(isPortableMode()) {
        m_downloadDir = m_monitorDir = getDataDirectory();
    } else {
        m_downloadDir = m_settings.value("download/dir", getDataDirectory()).toString();
        m_monitorDir = m_settings.value("monitor/dir", QString("")).toString();
    }
    m_kiwixServerPort = m_settings.value("localKiwixServer/port", 8080).toInt();
    m_zoomFactor = m_settings.value("view/zoomFactor", 1).toDouble();
    m_kiwixServerIpAddress = m_settings.value("localKiwixServer/ipAddress", QString("0.0.0.0")).toString();
    m_moveToTrash = m_settings.value("moveToTrash", true).toBool();
    m_reopenTab = m_settings.value("reopenTab", false).toBool();
    m_theme = static_cast<Theme>(m_settings.value("theme", static_cast<int>(Theme::System)).toInt());
    QString defaultLang = QLocale::languageToString(QLocale().language()) + '|' + QLocale().name().split("_").at(0);

    /*
     * Qt5 & Qt6 have slightly different behaviors with regards to initializing QVariant.
     * The below approach is specifically chosen to work with both versions.
     * m_langList initialized with defaultLang should be of the form:
     *
     * (QVariant(QString, "English|en"))
     *
     * and not
     *
     * QList(QVariant(QChar, 'E'), QVariant(QChar, 'n'), QVariant(QChar, 'g'), ...
     */
    QList<QString> defaultLangList; // Qt5 QList doesn't support supplying a constructor list
    defaultLangList.append(defaultLang);
    QVariant defaultLangVariant(defaultLangList);
    m_langList = m_settings.value("language", defaultLangVariant).toList();

    m_categoryList = m_settings.value("category", {}).toStringList();

    /* Older versions used to save both the category identifier/code and its
     * name as shown to the user (separated by the | symbol). Now we store only
     * the category identifier from which the name is generated after loading.
     * In order to avoid user confusion we drop entries stored in the old format
     */
    setCategory(m_categoryList.filter(QRegularExpression(R"(^[^|]*$)")));

    m_contentTypeList = m_settings.value("contentType", {}).toList();

    if (m_settings.contains(QStringLiteral("catalog/feeds"))) {
        const QStringList storedFeeds = m_settings.value(QStringLiteral("catalog/feeds")).toStringList();
        for (const QString& feed : storedFeeds) {
            const QString normalizedFeed = normalizeCatalogFeedUrl(feed);
            if (!normalizedFeed.isEmpty()
                && !m_catalogFeeds.contains(normalizedFeed, Qt::CaseInsensitive)) {
                m_catalogFeeds << normalizedFeed;
            }
        }
    } else {
        m_catalogFeeds = defaultCatalogFeeds();
    }
}
