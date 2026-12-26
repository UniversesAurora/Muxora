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

namespace {

struct Plain {
    QString text;
    QList<qsizetype> keys; // Where the access keys are.
};

// Without the marks of access keys. Qt counts them when it elides a text of
// several scripts, and would cut a title that fits.
Plain plain(const QString& source, TextLine::Keys keys)
{
    if (keys == TextLine::Keys::Literal) return {oneLine(source), {}};
    Plain result;
    const QString line = oneLine(source);
    for (qsizetype index = 0; index < line.size(); ++index) {
        if (line[index] == QLatin1Char('&')) {
            if (++index == line.size()) break;
            if (line[index] != QLatin1Char('&')) result.keys.append(result.text.size());
        }
        result.text.append(line[index]);
    }
    return result;
}

} // namespace

TextItem::TextItem(QQuickItem* parent) : QQuickItem(parent) { setFlag(ItemHasContents); }

int TextItem::width(const QString& text, const QFont& font, TextLine::Keys keys)
{
    return int(std::ceil(QFontMetricsF(font).size(Qt::TextSingleLine, plain(text, keys).text).width()));
}

void TextItem::show(const TextLine& line)
{
    if (line_ == line) return;
    line_ = line;
    setSize(line.room);
    const Plain whole = plain(line.text, line.keys);
    const QString text = QFontMetricsF(line.font).elidedText(whole.text, Qt::ElideRight, line.room.width());
    QList<QTextLayout::FormatRange> underlines;
    if (line.keys == TextLine::Keys::Underlined && text == whole.text) {
        for (const auto key : whole.keys) {
            QTextLayout::FormatRange underline{int(key), 1, {}};
            underline.format.setFontUnderline(true);
            underlines.append(underline);
        }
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
