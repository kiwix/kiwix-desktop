#ifndef SUGGESTIONLISTWORKER_H
#define SUGGESTIONLISTWORKER_H

#include <QStringList>
#include <QThread>
#include "suggestionlistmodel.h"

class SuggestionListWorker : public QThread
{
    Q_OBJECT
public:
    static int getFetchSize() { return 15; };

    SuggestionListWorker(const QStringList& zimIds, const QString& text, int token, int start, QObject *parent = nullptr);
    void run() override;

signals:
    void searchFinished(const QList<SuggestionData>& suggestionList, int token);

private:
    const QStringList m_zimIds;
    QString m_text;
    int m_token = 0;
    int m_start;
};

#endif // SUGGESTIONLISTWORKER_H
