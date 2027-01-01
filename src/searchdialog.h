#ifndef SEARCHDIALOG_H
#define SEARCHDIALOG_H

#include <QDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QIcon>
#include <QKeyEvent>
#include <QUrl>
#include <QWebEngineHistory>
#include <QWebEngineHistoryItem>
#include "kiwixapp.h"
#include "tabbar.h"
#include "library.h"

/**
 * @brief The SearchDialog provides a unified search across open tabs,
 * browsing history (of the current web view), and bookmarks.
 *
 * The user types a query and matching results are shown grouped by category.
 * Selecting a result navigates to it (switches tab, loads a history item,
 * or opens a bookmark) and closes the dialog.
 */
class SearchDialog : public QDialog
{
    Q_OBJECT

public:
    enum class ResultType {
        Tab,
        History,
        Bookmark
    };

    struct SearchResult {
        ResultType type;
        QString title;
        QString subtitle;   // URL for history/bookmark, zimId for tab
        int tabIndex = -1;  // valid when type == Tab
        QUrl url;           // valid when type == History or Bookmark
    };

    explicit SearchDialog(QWidget *parent = nullptr);
    ~SearchDialog() override;

protected:
    void keyPressEvent(QKeyEvent *event) override;

private slots:
    void onSearchTextChanged(const QString &text);
    void onResultActivated(QListWidgetItem *item);
    void navigateToResult(const SearchResult &result);

private:
    void populateResults(const QString &query);
    QListWidgetItem* createResultItem(const SearchResult &result);
    bool matchesQuery(const QString &text, const QString &query) const;

    QLineEdit *m_searchInput;
    QListWidget *m_resultsList;
    QLabel *m_noResultsLabel;
};

Q_DECLARE_METATYPE(SearchDialog::SearchResult)

#endif // SEARCHDIALOG_H
