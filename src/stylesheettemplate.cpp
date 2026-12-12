#include "stylesheettemplate.h"
#include "log.h"

#include <QRegularExpression>
#include <QDebug>

namespace
{

QString keepThemeBlocks(const QString &styleSheet, const QString &themeName)
{
    static const QRegularExpression blockStart("@theme\\s+([\\w-]+)\\s*\\{");
    QString result;
    qsizetype pos = 0;
    QRegularExpressionMatch match;
    while ((match = blockStart.match(styleSheet, pos)).hasMatch()) {
        result += styleSheet.mid(pos, match.capturedStart() - pos);
        qsizetype end = match.capturedEnd();
        int depth = 1;
        for (; depth > 0 && end < styleSheet.size(); ++end) {
            if (styleSheet[end] == '{')
                ++depth;
            else if (styleSheet[end] == '}')
                --depth;
        }
        if (depth > 0)
            logger->warn("Unterminated @theme block: %s", qPrintable(match.captured(1)));
        if (match.captured(1) == themeName) {
            const qsizetype contentEnd = depth == 0 ? end - 1 : end;
            result += styleSheet.mid(match.capturedEnd(), contentEnd - match.capturedEnd());
        }
        pos = end;
    }
    return result + styleSheet.mid(pos);
}

}

QString renderStyleSheetTemplate(QString styleSheet, const QString &themeName,
                                 const QJsonObject &values)
{
    // Comments may contain braces, semicolons or placeholders: drop them first.
    static const QRegularExpression comment("/\\*.*?\\*/",
                                            QRegularExpression::DotMatchesEverythingOption);
    styleSheet.remove(comment);
    styleSheet = keepThemeBlocks(styleSheet, themeName);

    for (auto it = values.begin(); it != values.end(); ++it) {
        if (it.value().isNull()) {
            const QRegularExpression declaration(
                "[^;{}]*\\{\\{" + QRegularExpression::escape(it.key()) + "\\}\\}[^;{}]*;?");
            styleSheet.remove(declaration);
        }
    }
    static const QRegularExpression emptyRule("[^{}]*\\{\\s*\\}");
    styleSheet.remove(emptyRule);

    for (auto it = values.begin(); it != values.end(); ++it) {
        if (it.value().isString())
            styleSheet.replace("{{" + it.key() + "}}", it.value().toString());
    }

    static const QRegularExpression unknownName("\\{\\{\\w+\\}\\}");
    if (styleSheet.contains(unknownName))
        logger->warn("Unknown theme value in style sheet: %s", qPrintable(unknownName.match(styleSheet).captured()));
    return styleSheet;
}

QString recolorIcon(QString svg, const QJsonObject &colors)
{
    for (auto it = colors.begin(); it != colors.end(); ++it) {
        const QRegularExpression color("(?<![\\w#])" + QRegularExpression::escape(it.key()) + "(?!\\w)",
                                       QRegularExpression::CaseInsensitiveOption);
        svg.replace(color, it.value().toString());
    }
    return svg;
}
