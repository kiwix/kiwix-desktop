#ifndef PORTUTILS_H
#define PORTUTILS_H

#include <QEvent>

namespace portutils {

    inline int getX(const QMouseEvent& e) {
        return e.position().x();
    }

    inline int getY(const QMouseEvent& e) {
        return e.position().y();
    }

    inline QPoint getGlobalPos(const QMouseEvent& e) {
        return e.globalPosition().toPoint();
    }

}

#endif // PORTUTILS_H
