// SPDX-License-Identifier: MIT
#include "edge_tab_label.hpp"

#include <QHash>
#include <QTextLayout>
#include <QTextOption>
#include <cmath>

namespace window_system {

QSize edgeTabTitleSize(QString title, const QFont& font, Qt::LayoutDirection direction)
{
    // A single-line title shows these separators as spaces. Of the length
    // variants, whichever is shown later has room.
    for (const auto separator : {u'\r', u'\n', u'\t'}) title.replace(QChar(separator), QLatin1Char(' '));
    qreal advance = 0, lineHeight = 0;
    QRectF ink;
    for (const auto& variant : title.split(QChar(0x009c))) {
        QTextLayout layout(variant, font);
        QTextOption option; option.setWrapMode(QTextOption::NoWrap);
        option.setTextDirection(direction); option.setAlignment(Qt::AlignLeft);
        option.setFlags(QTextOption::IncludeTrailingSpaces); layout.setTextOption(option);
        layout.beginLayout(); auto line = layout.createLine();
        if (!line.isValid()) { layout.endLayout(); continue; }
        line.setLineWidth(0x01000000); line.setPosition({}); layout.endLayout();
        advance = std::max(advance, line.horizontalAdvance());
        lineHeight = std::max(lineHeight, line.ascent() + line.descent());
        for (const auto& run : line.glyphRuns()) {
            const auto raw = run.rawFont(); const auto glyphs = run.glyphIndexes(); const auto positions = run.positions();
            QHash<quint32, QRectF> bounds;
            for (qsizetype i = 0; i < glyphs.size(); ++i) {
                const auto glyph = glyphs[i];
                if (!bounds.contains(glyph)) bounds.insert(glyph, raw.boundingRect(glyph));
                ink |= bounds.value(glyph).translated(positions[i]);
            }
        }
    }
    const auto bounds = QRectF(0, 0, advance, lineHeight).united(ink);
    return QSize(int(std::ceil(bounds.right()) - std::floor(bounds.left())),
                 int(std::ceil(bounds.bottom()) - std::floor(bounds.top())));
}

} // namespace window_system
