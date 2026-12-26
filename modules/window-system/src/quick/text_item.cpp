// SPDX-License-Identifier: MIT
#include "text_item.hpp"

#include <QFontMetricsF>
#include <QQuickWindow>
#include <QSGTextNode>
#include <algorithm>
#include <cmath>

namespace window_system::quick {

QString oneLine(const QString& text)
{
    constexpr qsizetype longest = 4096;
    QString line = text.left(longest);
    for (const auto separator : {u'\r', u'\n', u'\t', char16_t(QChar::LineSeparator), char16_t(QChar::ParagraphSeparator)})
        line.replace(QChar(separator), QLatin1Char(' '));
    return line;
}

TextItem::TextItem(QQuickItem* parent) : QQuickItem(parent) { setFlag(ItemHasContents); }

int TextItem::width(const QString& text, const QFont& font, TextLine::Keys keys)
{
    const int flags = Qt::TextSingleLine | (keys == TextLine::Keys::Literal ? 0 : Qt::TextShowMnemonic);
    return int(std::ceil(QFontMetricsF(font).size(flags, oneLine(text)).width()));
}

void TextItem::show(const TextLine& line)
{
    if (line_ == line) return;
    line_ = line;
    setSize(line.room);
    const QFontMetricsF metrics(line.font);
    const bool literal = line.keys == TextLine::Keys::Literal;
    const QString source = metrics.elidedText(oneLine(line.text), Qt::ElideRight, line.room.width(), literal ? 0 : Qt::TextShowMnemonic);
    QString text;
    QList<QTextLayout::FormatRange> underlines;
    for (qsizetype index = 0; index < source.size(); ++index) {
        if (!literal && source[index] == QLatin1Char('&')) {
            if (++index == source.size()) break;
            if (source[index] != QLatin1Char('&') && line.keys == TextLine::Keys::Underlined) {
                QTextLayout::FormatRange underline{int(text.size()), 1, {}};
                underline.format.setFontUnderline(true);
                underlines.append(underline);
            }
        }
        text.append(source[index]);
    }
    QTextOption option(line.direction == Qt::RightToLeft ? Qt::AlignRight | Qt::AlignAbsolute : Qt::AlignLeft);
    option.setWrapMode(QTextOption::NoWrap);
    option.setTextDirection(line.direction);
    layout_.setText(text);
    layout_.setFont(line.font);
    layout_.setFormats(underlines);
    layout_.setTextOption(option);
    layout_.beginLayout();
    if (auto shaped = layout_.createLine(); shaped.isValid()) {
        shaped.setLineWidth(line.room.width());
        shaped.setPosition({0, std::floor((line.room.height() - shaped.height()) / 2)});
    }
    layout_.endLayout();
    update();
}

void TextItem::itemChange(ItemChange change, const ItemChangeData& data)
{
    QQuickItem::itemChange(change, data);
    if (change == ItemDevicePixelRatioHasChanged) update();
}

QSGNode* TextItem::updatePaintNode(QSGNode* previous, UpdatePaintNodeData*)
{
    if (layout_.text().isEmpty()) {
        delete previous;
        return nullptr;
    }
    auto* node = previous ? static_cast<QSGTextNode*>(previous) : window()->createTextNode();
    node->clear();
    node->setRenderType(QSGTextNode::NativeRendering);
    node->setColor(line_.color);
    node->addTextLayout({}, &layout_);
    return node;
}

} // namespace window_system::quick
