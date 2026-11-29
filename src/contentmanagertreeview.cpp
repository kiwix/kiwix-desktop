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

bool ContentManagerTreeView::viewportEvent(QEvent *event)
{
    // The view only repaints the row under the mouse: repaint all when the
    // hovered book changes, so that its other row follows.
    const auto type = event->type();
    if (type == QEvent::MouseMove || type == QEvent::HoverMove
     || type == QEvent::Leave || type == QEvent::HoverLeave) {
        const bool inside = type == QEvent::MouseMove || type == QEvent::HoverMove;
        const QModelIndex book = inside
            ? bookIndex(indexAt(viewport()->mapFromGlobal(QCursor::pos())))
            : QModelIndex();
        if (m_hoveredBook != book) {
            m_hoveredBook = book;
            viewport()->update();
        }
    }
    return QTreeView::viewportEvent(event);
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
