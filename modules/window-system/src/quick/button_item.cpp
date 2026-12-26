// SPDX-License-Identifier: MIT
#include "button_item.hpp"
#include "accessibility.hpp"
#include "tool_tip.hpp"
#include "path_item.hpp"
#include "tab_icon_item.hpp"
#include "text_item.hpp"
#include <window_system/ui_scale.hpp>

#include <QFontMetrics>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QFocusEvent>
#include <QPainterPath>
#include <algorithm>

namespace window_system::quick {
ButtonItem::ButtonItem(const Theme& theme, QQuickItem* parent)
    : QQuickItem(parent), theme_(theme), fill_(new PathItem(this)), border_(new PathItem(this)),
      icon_(new TabIconItem(this)), text_(new TextItem(this))
{
    setFocusPolicy(Qt::TabFocus);
    accessibility_ = attachAccessibility(this, QAccessible::Button);
    accessibility_->setProperty("focusable", focusPolicy() != Qt::NoFocus);
    connect(this, &QQuickItem::focusPolicyChanged, this, [this](Qt::FocusPolicy policy) {
        accessibility_->setProperty("focusable", policy != Qt::NoFocus);
    });
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    border_->setZ(1); icon_->setZ(2); text_->setZ(2);
    refresh();
}

void ButtonItem::setTheme(const Theme& theme) { theme_ = theme; refresh(); }
void ButtonItem::setShape(Shape shape) { if (shape_ != shape) { shape_ = shape; refresh(); } }
void ButtonItem::setIcon(const QIcon& icon) { iconSource_ = icon; refresh(); }
void ButtonItem::setIconExtent(int extent) { if (iconExtent_ != extent) { iconExtent_ = extent; refresh(); } }
void ButtonItem::setActiveIcon(const QIcon& icon) { activeIcon_ = icon; refresh(); }
void ButtonItem::setDestructive(bool destructive) { if (destructive_ != destructive) { destructive_ = destructive; refresh(); } }
// Pointer hover and the native caption's hit testing both arrive here.
void ButtonItem::setHovered(bool hovered)
{
    if (hovered_ == hovered) return;
    hovered_ = hovered; refresh();
    if (hovered) showToolTip(this, toolTip_); else leaveToolTip(this);
    emit hoveredChanged(hovered);
}
void ButtonItem::setPressed(bool pressed) { if (pressed_ != pressed) { pressed_ = pressed; refresh(); } }
void ButtonItem::setText(const QString& text, const QFont& font)
{
    if (label_ == text && font_ == font) return;
    label_ = text; font_ = font; refresh();
    updateAccessibleName();
}
void ButtonItem::setCheckable(bool checkable)
{
    if (checkable_ == checkable) return;
    checkable_ = checkable;
    accessibility_->setProperty("checkable", checkable);
}
void ButtonItem::setChecked(bool checked)
{
    if (checked_ == checked) return;
    checked_ = checked;
    accessibility_->setProperty("checked", checked);
    refresh();
}

void ButtonItem::geometryChange(const QRectF& now, const QRectF& previous)
{
    QQuickItem::geometryChange(now, previous);
    if (now.size() != previous.size()) refresh();
}

void ButtonItem::refresh()
{
    const QRectF area(QPointF(), size());
    const bool pressed = (pressed_ && (hovered_ || keyboardPressed_)) || checked_;
    const bool caption = shape_ == Shape::Caption;
    QColor fill;
    if (caption) { if (pressed || hovered_) fill = destructive_ ? theme_.danger : theme_.buttonHover; }
    else if (pressed) fill = theme_.selection;
    else if (hovered_) fill = theme_.buttonHover;
    const bool filled = fill.isValid() && !area.isEmpty();
    fill_->setVisible(filled);
    if (filled) {
        QPainterPath path;
        path.addRect(area);
        fill_->setSize(size()); fill_->setFill(fill); fill_->setPath(path);
    }
    // Tool buttons show a one-pixel accent frame while hovered or pressed.
    const bool focused = hasActiveFocus() && activeFocusOnTab();
    const bool framed = shape_ == Shape::Tool && (pressed || hovered_ || focused) && area.width() > 2 && area.height() > 2;
    border_->setVisible(framed);
    if (framed) {
        QPainterPath frame;
        frame.addRect(QRectF(0, 0, area.width(), 1));
        frame.addRect(QRectF(0, area.height() - 1, area.width(), 1));
        frame.addRect(QRectF(0, 1, 1, area.height() - 2));
        frame.addRect(QRectF(area.width() - 1, 1, 1, area.height() - 2));
        border_->setSize(size()); border_->setFill(focused ? theme_.focus : theme_.accent); border_->setPath(frame);
    }
    const int extent = std::max(1, std::min({uiPixels(caption ? 16 : iconExtent_), int(area.width()) - uiPixels(2), int(area.height()) - uiPixels(2)}));
    const QSize iconSize(extent, extent);
    QRect glyph;
    if (label_.isEmpty()) {
        glyph = QRect((int(area.width()) - extent) / 2, (int(area.height()) - extent) / 2, extent, extent);
    } else {
        glyph = QRect(uiPixels(4), (int(area.height()) - extent) / 2, extent, extent);
    }
    const auto& icon = (pressed || hovered_) && !activeIcon_.isNull() ? activeIcon_ : iconSource_;
    icon_->setVisible(!icon.isNull());
    if (!icon.isNull()) {
        icon_->setPosition(glyph.topLeft());
        icon_->setIcon(icon, iconSize, {}, isEnabled(), checked_);
    }
    if (label_.isEmpty() || area.isEmpty()) { text_->clear(); return; }
    const int natural = TextItem::width(label_, font_);
    // Text alone is centred; next to an icon it starts after the glyph.
    const QRect textArea = icon.isNull()
        ? QRect(std::max(0, (int(area.width()) - natural) / 2), 0, std::min(natural, int(area.width())), int(area.height()))
        : QRect(glyph.right() + 7, 0, std::max(0, int(area.width()) - glyph.right() - 9), int(area.height()));
    text_->show({.text = label_, .font = font_, .color = isEnabled() ? theme_.text : theme_.mutedText, .room = textArea.size()});
    text_->setPosition(textArea.topLeft());
}

void ButtonItem::mousePressEvent(QMouseEvent* event)
{
    hideToolTip(this);
    event->accept();
    if (event->button() == Qt::LeftButton) { pressed_ = true; refresh(); }
}

void ButtonItem::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || !pressed_) return;
    pressed_ = false; event->accept();
    const bool inside = contains(event->position());
    if (inside) activate(); else refresh();
}

void ButtonItem::mouseUngrabEvent() { pressed_ = false; refresh(); }

void ButtonItem::keyPressEvent(QKeyEvent* event)
{
    if (event->key() != Qt::Key_Space && event->key() != Qt::Key_Return && event->key() != Qt::Key_Enter)
        return QQuickItem::keyPressEvent(event);
    event->accept();
    if (event->isAutoRepeat()) return;
    keyboardPressed_ = pressed_ = true; refresh();
}

void ButtonItem::keyReleaseEvent(QKeyEvent* event)
{
    if (!keyboardPressed_ || (event->key() != Qt::Key_Space && event->key() != Qt::Key_Return && event->key() != Qt::Key_Enter))
        return QQuickItem::keyReleaseEvent(event);
    event->accept();
    if (event->isAutoRepeat()) return;
    keyboardPressed_ = pressed_ = false;
    activate();
}

void ButtonItem::activate()
{
    if (checkable_) {
        checked_ = !checked_;
        accessibility_->setProperty("checked", checked_);
    }
    refresh();
    emit clicked();
}

void ButtonItem::accessiblePressAction()
{
    if (isEnabled() && isVisible()) activate();
}

void ButtonItem::focusOutEvent(QFocusEvent* event)
{
    if (keyboardPressed_) keyboardPressed_ = pressed_ = false;
    QQuickItem::focusOutEvent(event);
    refresh();
}

void ButtonItem::focusInEvent(QFocusEvent* event) { QQuickItem::focusInEvent(event); refresh(); }

void ButtonItem::itemChange(ItemChange change, const ItemChangeData& data)
{
    QQuickItem::itemChange(change, data);
    if (change == ItemEnabledHasChanged) {
        if (!isEnabled()) keyboardPressed_ = pressed_ = false;
        refresh();
    }
}

// Hover passes on to the parent, so a child does not end its parent's
// hover: a group's column stays peeked over its footer buttons.
void ButtonItem::hoverEnterEvent(QHoverEvent* event) { event->ignore(); setHovered(true); }

void ButtonItem::hoverLeaveEvent(QHoverEvent* event) { event->ignore(); setHovered(false); }

void ButtonItem::setToolTip(QString tip)
{
    if (toolTip_ == tip) return;
    toolTip_ = std::move(tip);
    updateAccessibleName();
    if (hovered_) showToolTip(this, toolTip_);
}

void ButtonItem::updateAccessibleName()
{
    accessibility_->setProperty("name", label_.isEmpty() ? toolTip_.section(QLatin1Char('\n'), 0, 0) : label_);
    accessibility_->setProperty("description", toolTip_);
}

} // namespace window_system::quick
