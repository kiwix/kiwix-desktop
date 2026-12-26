#ifndef CONTENTMANAGERFILTER_H
#define CONTENTMANAGERFILTER_H

#include <QStringList>
#include <kiwix/manager.h>

#include <string>
#include <vector>

namespace ContentManagerFilters
{

inline kiwix::Filter makeLocalBookFilter(const QStringList& contentTypeFilters,
                                         const QString& search,
                                         const QString& currentLanguage,
                                         const QString& categoryFilter)
{
    kiwix::Filter filter;
    std::vector<std::string> acceptTags;

    for (const auto& contentTypeFilter : contentTypeFilters) {
        acceptTags.push_back(contentTypeFilter.toStdString());
    }

    filter.acceptTags(acceptTags);
    filter.rejectTags({});
    filter.query(search.toStdString());
    if (!currentLanguage.isEmpty()) {
        filter.lang(currentLanguage.toStdString());
    }
    if (!categoryFilter.isEmpty()) {
        filter.category(categoryFilter.toStdString());
    }
    filter.local(true);
    filter.valid(true);

    return filter;
}

} // namespace ContentManagerFilters

#endif // CONTENTMANAGERFILTER_H
