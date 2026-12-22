#ifndef SETTINGSVIEW_H
#define SETTINGSVIEW_H

#include <QWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QStringList>
namespace Ui {
class Settings;
}
class SettingsView : public QScrollArea
{
    Q_OBJECT
public:
    SettingsView(QWidget *parent = nullptr);
    ~SettingsView(){};
    void init(int zoomPercent, const QString &downloadDir,
              const QString &monitorDir, const bool moveToTrash,
              bool reopentab, int theme, const QStringList &catalogFeeds);
  public Q_SLOTS:
    void resetDownloadDir();
    void browseDownloadDir();
    void browseMonitorDir();
    void clearMonitorDir();
    void setZoom(int zoomPercent);
    void setMoveToTrash(bool moveToTrash);
    void setReopenTab(bool reopen);
    void setTheme(int index);
    void onDownloadDirChanged(const QString &dir);
    void copySettingsPathToClipboard(QString pathToCopy, QPushButton* button);
    void onMonitorDirChanged(const QString &dir);
    void onZoomChanged(qreal zoomFactor);
    void onMoveToTrashChanged(bool moveToTrash);
    void onReopenTabChanged(bool reopen);
    void onThemeChanged(int index);
    void addCatalogFeed();
    void removeCatalogFeed();
    void onCatalogFeedsChanged(const QStringList &catalogFeeds);
private:
    bool confirmDialogDownloadDir(const QString& dir);
    bool confirmDialog(QString messageText, QString messageTitle);
    bool confirmDialogMonitorDir(const QString& dir);
    Ui::Settings *ui;
};

#endif // SETTINGSVIEW_H
