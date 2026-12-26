#include "catalogsearchdebouncer.h"

namespace
{
constexpr int SEARCH_DEBOUNCE_MILLISECONDS = 300;
}

CatalogSearchDebouncer::CatalogSearchDebouncer(QObject* parent)
    : QObject(parent)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this]() {
        emit onlineSearchReady(m_search);
    });
    m_timer.setInterval(SEARCH_DEBOUNCE_MILLISECONDS);
}

void CatalogSearchDebouncer::setLocal(bool local)
{
    m_local = local;
    if (m_local) {
        cancel();
    }
}

void CatalogSearchDebouncer::setSearch(const QString& search)
{
    m_search = search;
    if (m_local) {
        cancel();
        emit localSearchReady(m_search);
        return;
    }

    emit onlineSearchChanged(m_search);
    m_timer.start();
}

void CatalogSearchDebouncer::cancel()
{
    m_timer.stop();
}

void CatalogSearchDebouncer::flush()
{
    if (!m_timer.isActive()) {
        return;
    }

    cancel();
    emit onlineSearchReady(m_search);
}

bool CatalogSearchDebouncer::isActive() const
{
    return m_timer.isActive();
}
