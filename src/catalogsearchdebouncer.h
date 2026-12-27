#ifndef CATALOGSEARCHDEBOUNCER_H
#define CATALOGSEARCHDEBOUNCER_H

#include <QObject>
#include <QTimer>

class CatalogSearchDebouncer : public QObject
{
    Q_OBJECT

public:
    explicit CatalogSearchDebouncer(QObject* parent = nullptr);

    void setLocal(bool local);
    void setSearch(const QString& search);
    void cancel();
    void flush();
    bool isActive() const;

signals:
    void localSearchReady(const QString& search);
    void onlineSearchChanged(const QString& search);
    void onlineSearchReady(const QString& search);

private:
    QTimer m_timer;
    QString m_search;
    bool m_local = true;
};

#endif // CATALOGSEARCHDEBOUNCER_H
