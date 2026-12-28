#include "contentmanagertreeview.h"
#include "contentmanagermodel.h"
#include "kiwixapp.h"

#include <QCursor>
#include <QEvent>
#include <QMouseEvent>
#include <QPainter>

ContentManagerTreeView::ContentManagerTreeView(QWidget *parent)
    : QTreeView(parent)
{
    viewport()->setMouseTracking(true);
}

QRect ContentManagerTreeView::bookRect(const QModelIndex &book) const
{
    if (!book.isValid())
        return QRect();
    QRect rect = visualRect(book);
    const QModelIndex description = model()->index(0, 0, book);
    if (description.isValid() && isExpanded(book))
        rect |= visualRect(description);
    // The whole width, so that the branch area is repainted too.
    return QRect(0, rect.top(), viewport()->width(), rect.height());
}

void ContentManagerTreeView::updateHoveredBook(const QPoint &pos)
{
    // The view only repaints the row under the mouse: repaint both rows of
    // the books the mouse left and entered.
    const QModelIndex book = viewport()->rect().contains(pos)
        ? bookIndex(indexAt(pos))
        : QModelIndex();
    if (m_hoveredBook != book) {
        viewport()->update(bookRect(m_hoveredBook));
        m_hoveredBook = book;
        viewport()->update(bookRect(m_hoveredBook));
    }
}

bool ContentManagerTreeView::viewportEvent(QEvent *event)
{
    switch (event->type()) {
    case QEvent::MouseMove:
    case QEvent::HoverMove:
        updateHoveredBook(static_cast<QSinglePointEvent *>(event)->position().toPoint());
        break;
    case QEvent::Leave:
    case QEvent::HoverLeave:
        updateHoveredBook(QPoint(-1, -1));
        break;
    default:
        break;
    }
    return QTreeView::viewportEvent(event);
}

void ContentManagerTreeView::verticalScrollbarValueChanged(int value)
{
    QTreeView::verticalScrollbarValueChanged(value);
    // Scrolling moves the books under a still mouse without a hover event.
    updateHoveredBook(viewport()->mapFromGlobal(QCursor::pos()));
}

void ContentManagerTreeView::mousePressEvent(QMouseEvent *event)
{
    QTreeView::mousePressEvent(event);
    // The delegate handles the clicks, so the view doesn't select the clicked
    // book itself: select it here, like the arrow keys do. (Without scrolling
    // to it, as the view doesn't on clicks.)
    if (event->button() == Qt::LeftButton) {
        const QModelIndex book = bookIndex(indexAt(event->position().toPoint()));
        if (book.isValid() && selectionModel()) {
            const bool autoScroll = hasAutoScroll();
            setAutoScroll(false);
            selectionModel()->setCurrentIndex(book, QItemSelectionModel::ClearAndSelect
                                                    | QItemSelectionModel::Rows);
            setAutoScroll(autoScroll);
        }
    }
}

void ContentManagerTreeView::focusInEvent(QFocusEvent *event)
{
    QTreeView::focusInEvent(event);
    // There's no focus frame: when the keys bring the focus and no book is
    // selected, select the current one (Qt makes the first one current), so
    // that the list shows where the keys start from.
    const auto reason = event->reason();
    const bool byKeys = reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason
                     || reason == Qt::ShortcutFocusReason;
    if (byKeys && selectionModel()
     && !selectionModel()->hasSelection() && currentIndex().isValid()) {
        selectionModel()->select(bookIndex(currentIndex()),
                                 QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
}

QModelIndex ContentManagerTreeView::moveCursor(CursorAction cursorAction, Qt::KeyboardModifiers modifiers)
{
    // The keys move from book to book: a book's other columns and its
    // description (which can't be selected) are part of it.
    QModelIndex index = QTreeView::moveCursor(cursorAction, modifiers);
    if (cursorAction == MoveDown && isDescriptionIndex(index)) {
        const QModelIndex below = indexBelow(index);
        index = below.isValid() ? below : currentIndex();
    }
    return bookIndex(index);
}

void ContentManagerTreeView::drawBranches(QPainter *painter, const QRect &rect, const QModelIndex &index) const
{
    // The branch area (left of the first column) isn't painted by the
    // delegate: highlight it like the rest of the item.
    const auto book = bookIndex(index);
    const bool selected = selectionModel() && selectionModel()->isSelected(book);
    if (selected || book == m_hoveredBook)
        painter->fillRect(rect, themeColor(selected ? "ACCENT_BACKGROUND" : "HOVER_BACKGROUND"));
    QTreeView::drawBranches(painter, rect, index);
}

void ContentManagerTreeView::selectionChanged(const QItemSelection &selected, const QItemSelection &deselected)
{
    QTreeView::selectionChanged(selected, deselected);
    // A book's description is drawn selected with it.
    viewport()->update();
}
