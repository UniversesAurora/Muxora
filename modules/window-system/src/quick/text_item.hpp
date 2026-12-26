// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QFont>
#include <QQuickItem>
#include <QTextLayout>

namespace window_system::quick {

struct TextLine {
    // Literal: an & is a character. Otherwise it marks an access key, which
    // is underlined, or not until the keyboard is used.
    enum class Keys { Literal, Underlined, Hidden };
    QString text;
    Keys keys = Keys::Literal;
    QFont font;
    QColor color;
    // The text begins at the edge its direction gives and is in the middle of
    // the height. What does not fit ends in an ellipsis.
    QSize room;
    Qt::LayoutDirection direction = Qt::LeftToRight;

    bool operator==(const TextLine&) const = default;
};

// What of a text one line shows. Texts come from outside too: a shell on a
// server sets a title of any length.
[[nodiscard]] QString oneLine(const QString& text);

// One line of text for the items that are written in C++.
class TextItem final : public QQuickItem {
public:
    explicit TextItem(QQuickItem* parent = nullptr);
    void show(const TextLine& line);
    void clear() { show({}); }
    [[nodiscard]] QString shown() const { return layout_.text(); }
    // As wide as show() needs to leave nothing out.
    [[nodiscard]] static int width(const QString& text, const QFont& font, TextLine::Keys keys = TextLine::Keys::Literal);

protected:
    QSGNode* updatePaintNode(QSGNode* previous, UpdatePaintNodeData*) override;
    void itemChange(ItemChange change, const ItemChangeData& data) override;

private:
    TextLine line_;
    QTextLayout layout_;
};

} // namespace window_system::quick
