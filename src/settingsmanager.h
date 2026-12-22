#ifndef SETTINGSMANAGER_H
#define SETTINGSMANAGER_H

#include <QObject>
#include <QSettings>
#include "settingsview.h"

class SettingsManager : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int kiwixServerPort READ getKiwixServerPort NOTIFY portChanged)
    Q_PROPERTY(qreal zoomFactor MEMBER m_zoomFactor WRITE setZoomFactor NOTIFY zoomChanged)
    Q_PROPERTY(QString downloadDir MEMBER m_downloadDir WRITE setDownloadDir NOTIFY downloadDirChanged)

public:
    typedef QList<QPair<QString, QString>> FilterList;
    enum Theme {
        System = 0,
        Light = 1,
        Dark = 2
    };
    Q_ENUM(Theme)
    explicit SettingsManager(QObject *parent = nullptr);
    virtual ~SettingsManager() {};

    SettingsView* getView();
    void setSettings(const QString &key, const QVariant &value);
    void deleteSettings(const QString &key);
    bool settingsExists(const QString &key);
    QVariant getSettings(const QString &key);
    qreal getZoomFactorByZimId(const QString &id);
    int getKiwixServerPort() const { return m_kiwixServerPort; }
    QString getKiwixServerIpAddress() const { return m_kiwixServerIpAddress; }
    qreal getZoomFactor() const { return m_zoomFactor; }
    QString getDownloadDir() const { return m_downloadDir; }
    QString getMonitorDir() const { return m_monitorDir; }
    bool getMoveToTrash() const { return m_moveToTrash; }
    bool getReopenTab() const { return m_reopenTab; }
    Theme getTheme() const { return m_theme; }
    FilterList getLanguageList() { return deducePair(m_langList); }
    QStringList getCategoryList() { return m_categoryList; }
    FilterList getContentType() { return deducePair(m_contentTypeList); }
    QStringList getCatalogFeeds() const;
    static QStringList defaultCatalogFeeds();
    static QString normalizeCatalogFeedUrl(const QString& feedUrl);

public slots:
    void setKiwixServerPort(int port);
    void setKiwixServerIpAddress(QString ipAddress);
    void setZoomFactor(qreal zoomFactor);
    void setDownloadDir(QString downloadDir);
    void setMonitorDir(QString monitorDir);
    void setMoveToTrash(bool moveToTrash);
    void setReopenTab(bool reopenTab);
    void setTheme(Theme theme);
    void setLanguage(FilterList langList);
    void setCategory(QStringList categoryList);
    void setContentType(FilterList contentTypeList);
    void setCatalogFeeds(QStringList catalogFeeds);

private:
    void initSettings();
    QList<QVariant> flattenPair(FilterList pairList);
    FilterList deducePair(QList<QVariant>);

signals:
    void portChanged(int port);
    void zoomChanged(qreal zoomFactor);
    void downloadDirChanged(QString downloadDir);
    void monitorDirChanged(QString monitorDir);
    void moveToTrashChanged(bool moveToTrash);
    void reopenTabChanged(bool reopenTab);
    void themeChanged(Theme theme);
    void languageChanged(QList<QVariant> langList);
    void categoryChanged(QStringList categoryList);
    void contentTypeChanged(QList<QVariant> contentTypeList);
    void catalogFeedsChanged(QStringList catalogFeeds);

private:
    QSettings m_settings;
    SettingsView *m_view;
    int m_kiwixServerPort;
    QString m_kiwixServerIpAddress;
    qreal m_zoomFactor;
    QString m_downloadDir;
    QString m_monitorDir;
    bool m_moveToTrash;
    bool m_reopenTab;
    Theme m_theme;
    QList<QVariant> m_langList;
    QStringList m_categoryList;
    QList<QVariant> m_contentTypeList;
    QStringList m_catalogFeeds;
};

QString getDataDirectory();
bool isPortableMode();

#endif // SETTINGSMANAGER_H
