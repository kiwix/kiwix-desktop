#ifndef STYLESHEETTEMPLATE_H
#define STYLESHEETTEMPLATE_H

#include <QJsonObject>
#include <QString>

/**
 * @brief Renders a style sheet template for one theme.
 *
 * Templates are ordinary Qt style sheets with two additions:
 * - `{{NAME}}` is replaced by the theme's value for NAME (see resources/themes).
 *   A null value means the theme doesn't set it: every declaration using
 *   NAME is dropped. Rules left without declarations are dropped too.
 * - `@theme NAME { ... }` keeps its content only for the theme NAME.
 *
 * @param styleSheet  The template.
 * @param themeName   The theme to render, e.g. "light" or "dark".
 * @param values      The theme's values, by name.
 * @return The style sheet for that theme.
 */
QString renderStyleSheetTemplate(QString styleSheet, const QString &themeName,
                                 const QJsonObject &values);

/**
 * @brief Recolours an SVG icon for one theme.
 *
 * Icons are drawn for the light theme. Each colour value of the icon that
 * is a key of @p colors (compared ignoring case) is replaced by its value.
 * Only whole values are replaced: "#fff" doesn't match "#ffffff".
 *
 * @param svg     The SVG text.
 * @param colors  The theme's ICON_COLORS, e.g. {"#000000": "#f0f2f5"}.
 * @return The recoloured SVG text.
 */
QString recolorIcon(QString svg, const QJsonObject &colors);

#endif // STYLESHEETTEMPLATE_H
