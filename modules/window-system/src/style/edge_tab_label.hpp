// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/tab_appearance.hpp>
#include <window_system/ui_scale.hpp>

#include <QFont>
#include <QFontMetrics>
#include <QRect>
#include <QSize>
#include <QString>
#include <algorithm>

namespace window_system {

inline constexpr int edgeTabIconSize = 16;
// The space at each end of a tab on a rail, and between its parts.
inline constexpr int edgeTabPadding = 8;
inline constexpr int edgeTabGap = 4;

// How wide the number, icon and title of a tab on a rail are; 0 when it has
// none. They follow each other along the direction of the text.
struct EdgeTabParts {
    int number = 0;
    int icon = 0;
    int title = 0;

    [[nodiscard]] int width() const
    {
        const int shown = (number > 0) + (icon > 0) + (title > 0);
        return number + icon + title + std::max(0, shown - 1) * uiPixels(edgeTabGap);
    }
};

struct EdgeTabRects {
    QRect number;
    QRect icon;
    QRect title;
};

// The room of an unrotated title, all of its visible ink included.
[[nodiscard]] QSize edgeTabTitleSize(QString title, const QFont& font, Qt::LayoutDirection direction);

[[nodiscard]] inline EdgeTabParts edgeTabParts(const QFontMetrics& metrics, int natural, bool icon, int number,
                                               bool clipTitles, int maximumTitleWidth)
{
    return {number > 0 ? metrics.horizontalAdvance(QString::number(number)) : 0, icon ? uiPixels(edgeTabIconSize) : 0,
            clipTitles ? std::min(natural, uiPixels(maximumTitleWidth)) : natural};
}

// The parts in `area`; what does not fit is cut at its end.
[[nodiscard]] EdgeTabRects layoutEdgeTab(const QRect& area, const EdgeTabParts& parts, Qt::LayoutDirection direction);

} // namespace window_system
