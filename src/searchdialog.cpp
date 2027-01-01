#include "searchdialog.h"
#include "kiwixapp.h"
#include "webview.h"
#include "zimview.h"
#include "tabbar.h"
#include "library.h"
#include "contentmanagerview.h"
#include "settingsview.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QListWidgetItem>
#include <QApplication>

SearchDialog::SearchDialog(QWidget *parent)
    : QDialog(parent),
      m_searchInput(new QLineEdit(this)),
      m_resultsList(new QListWidget(this)),
      m_noResultsLabel(new QLabel(this))
{
    qRegisterMetaType<SearchDialog::SearchResult>("SearchDialog::SearchResult");

    setWindowTitle(gt("search-tabs-history-bookmarks"));
    setWindowModality(Qt::WindowModal);
    setMinimumSize(600, 400);
    resize(700, 500);

    // Search input
    m_searchInput->setPlaceholderText(gt("search"));
    m_searchInput->setClearButtonEnabled(true);

    // No results label
    m_noResultsLabel->setText(gt("no-results-found"));
    m_noResultsLabel->setAlignment(Qt::AlignCenter);
    m_noResultsLabel->hide();

    // Results list
    m_resultsList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_resultsList->setAlternatingRowColors(true);
    m_resultsList->setUniformItemSizes(true);

    // Layout
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);
    layout->addWidget(m_searchInput);
    layout->addWidget(m_resultsList);
    layout->addWidget(m_noResultsLabel);

    // Connections
    connect(m_searchInput, &QLineEdit::textChanged,
            this, &SearchDialog::onSearchTextChanged);
    connect(m_resultsList, &QListWidget::itemActivated,
            this, &SearchDialog::onResultActivated);
}

SearchDialog::~SearchDialog()
{
}

void SearchDialog::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        reject();
        return;
    }

    // If Enter/Return is pressed and there's a current result, activate it
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
        && m_resultsList->currentItem()) {
        onResultActivated(m_resultsList->currentItem());
        return;
    }

    QDialog::keyPressEvent(event);
}

void SearchDialog::onSearchTextChanged(const QString &text)
{
    m_resultsList->clear();
    m_noResultsLabel->hide();

    if (text.trimmed().isEmpty()) {
        return;
    }

    populateResults(text);
}

void SearchDialog::populateResults(const QString &query)
{
    auto *app = KiwixApp::instance();
    auto *tabBar = app->getTabWidget();
    auto *library = app->getLibrary();

    QList<SearchResult> results;

    // --- Search in open tabs ---
    for (int i = 0; i < tabBar->realTabCount(); ++i) {
        QWidget *widget = tabBar->widgetAtStackedIndex(i);
        if (!widget)
            continue;

        if (auto *zimView = qobject_cast<ZimView*>(widget)) {
            WebView *webView = zimView->getWebView();
            QString title = webView->title();
            QString url = webView->url().url();
            QString zimId = webView->zimId();

            if (matchesQuery(title, query) || matchesQuery(url, query) || matchesQuery(zimId, query)) {
                results.append({ResultType::Tab, title, url, i, QUrl(url)});
            }
        }
        else if (auto *settingsView = qobject_cast<SettingsView*>(widget)) {
            QString title = gt("settings");
            if (matchesQuery(title, query)) {
                results.append({ResultType::Tab, title, gt("settings"), i, QUrl()});
            }
        }
        else if (qobject_cast<ContentManagerView*>(widget)) {
            QString title = gt("library");
            if (matchesQuery(title, query)) {
                results.append({ResultType::Tab, title, gt("library"), i, QUrl()});
            }
        }
    }

    // --- Search in browsing history (current web view) ---
    if (auto *currentWebView = tabBar->currentWebView()) {
        QWebEngineHistory *history = currentWebView->history();
        for (int i = 0; i < history->count(); ++i) {
            QWebEngineHistoryItem item = history->itemAt(i);
            QString title = item.title();
            QString url = item.url().url();

            if (matchesQuery(title, query) || matchesQuery(url, query)) {
                results.append({ResultType::History, title, url, -1, item.url()});
            }
        }
    }

    // --- Search in bookmarks ---
    auto bookmarks = library->getBookmarks();
    for (const auto &bookmark : bookmarks) {
        QString title = QString::fromStdString(bookmark.getTitle());
        QString zimId = QString::fromStdString(bookmark.getBookId());
        QString urlStr = QString::fromStdString(bookmark.getUrl());

        if (matchesQuery(title, query) || matchesQuery(zimId, query) || matchesQuery(urlStr, query)) {
            QUrl url;
            if (!zimId.isEmpty() && !urlStr.isEmpty()) {
                url = QUrl("zim://" + zimId + ".zim" + urlStr);
            }
            results.append({ResultType::Bookmark, title, urlStr, -1, url});
        }
    }

    // Populate the list widget
    for (const auto &result : results) {
        m_resultsList->addItem(createResultItem(result));
    }

    m_noResultsLabel->setVisible(m_resultsList->count() == 0);
}

QListWidgetItem *SearchDialog::createResultItem(const SearchResult &result)
{
    QString iconName;
    QString categoryText;

    switch (result.type) {
    case ResultType::Tab:
        iconName = "tab";
        categoryText = gt("tab");
        break;
    case ResultType::History:
        iconName = "history";
        categoryText = gt("history");
        break;
    case ResultType::Bookmark:
        iconName = "star";
        categoryText = gt("bookmark");
        break;
    }

    QString displayText = QString("%1 — %2").arg(result.title, result.subtitle);
    QString tooltipText = QString("%1: %2\n%3: %4")
                              .arg(categoryText, result.title)
                              .arg(gt("target"), result.subtitle);

    auto *item = new QListWidgetItem(themeAwareIcon(iconName), displayText);
    item->setData(Qt::UserRole, QVariant::fromValue(result));
    item->setToolTip(tooltipText);

    return item;
}

bool SearchDialog::matchesQuery(const QString &text, const QString &query) const
{
    if (text.isEmpty() || query.isEmpty())
        return false;
    return text.contains(query, Qt::CaseInsensitive);
}

void SearchDialog::onResultActivated(QListWidgetItem *item)
{
    if (!item)
        return;

    SearchResult result = item->data(Qt::UserRole).value<SearchResult>();
    navigateToResult(result);
    accept();
}

void SearchDialog::navigateToResult(const SearchResult &result)
{
    auto *app = KiwixApp::instance();
    auto *tabBar = app->getTabWidget();

    switch (result.type) {
    case ResultType::Tab: {
        if (result.tabIndex >= 0 && result.tabIndex < tabBar->realTabCount()) {
            tabBar->setCurrentIndex(result.tabIndex);
        }
        break;
    }

    case ResultType::History: {
        if (auto *webView = tabBar->currentWebView()) {
            if (result.url.isValid()) {
                webView->setUrl(result.url);
            }
        }
        break;
    }

    case ResultType::Bookmark: {
        if (result.url.isValid()) {
            app->openUrl(result.url);
        }
        break;
    }
    }
}
