// SPDX-License-Identifier: MIT
#include "button_item.hpp"
#include "style/rounded_path.hpp"
#include "accessibility.hpp"
#include "tool_tip.hpp"
#include "path_item.hpp"
#include "tab_icon_item.hpp"
#include "tab_label_text_item.hpp"
#include <window_system/ui_scale.hpp>

#include <QFontMetrics>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QFocusEvent>
#include <QPainterPath>
#include <algorithm>

namespace window_system::quick {
namespace {
constexpr qreal splitRadius = 6;

QPainterPath outline(QRectF area, ButtonItem::Shape shape, qreal radius)
{
    QPainterPath path;
    if (shape == ButtonItem::Shape::Tool || shape == ButtonItem::Shape::Caption || radius <= 0) { path.addRect(area); return path; }
    // Rounded only on the outer side; the side facing the other part is square.
    const bool start = shape == ButtonItem::Shape::SplitStart;
    radius = std::min({radius, area.width() / 2, area.height() / 2});
    const qreal reach = cornerReach(radius, std::min(area.width(), area.height()) / 2);
    const QPointF along(reach, 0), down(0, reach);
    path.moveTo(start ? area.right() : area.left(), area.top());
    if (start) {
        path.lineTo(area.topLeft() + along);
        cornerTo(path, area.topLeft(), area.topLeft() + down, radius, reach);
        path.lineTo(area.bottomLeft() - down);
        cornerTo(path, area.bottomLeft(), area.bottomLeft() + along, radius, reach);
        path.lineTo(area.right(), area.bottom());
    } else {
        path.lineTo(area.topRight() - along);
        cornerTo(path, area.topRight(), area.topRight() + down, radius, reach);
        path.lineTo(area.bottomRight() - down);
        cornerTo(path, area.bottomRight(), area.bottomRight() - along, radius, reach);
        path.lineTo(area.left(), area.bottom());
    }
    path.closeSubpath();
    return path;
}
} // namespace

ButtonItem::ButtonItem(const Theme& theme, QQuickItem* parent)
    : QQuickItem(parent), theme_(theme), fill_(new PathItem(this)), border_(new PathItem(this)),
      icon_(new TabIconItem(this)), text_(new TabLabelTextItem(this))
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
    if (hovered) showToolTip(this, theme_, toolTip_); else hideToolTip(this);
    emit hoveredChanged(hovered);
}
void ButtonItem::setPressed(bool pressed) { if (pressed_ != pressed) { pressed_ = pressed; refresh(); } }
void ButtonItem::setText(const QString& text, const QFont& font)
{
    if (label_ == text && font_ == font) return;
    label_ = text; font_ = font; refresh();
    updateAccessibleName();
}
void ButtonItem::setIconRail(std::optional<int> inset, Qt::Edge edge)
{
    if (iconRail_ == inset && iconEdge_ == edge) return;
    iconRail_ = inset; iconEdge_ = edge; refresh();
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
void ButtonItem::setDown(bool down) { if (down_ != down) { down_ = down; refresh(); } }
void ButtonItem::setEmphasized(bool emphasized) { if (emphasized_ != emphasized) { emphasized_ = emphasized; refresh(); } }

void ButtonItem::geometryChange(const QRectF& now, const QRectF& previous)
{
    QQuickItem::geometryChange(now, previous);
    if (now.size() != previous.size()) refresh();
}

void ButtonItem::refresh()
{
    const QRectF area(QPointF(), size());
    const bool pressed = (pressed_ && (hovered_ || keyboardPressed_)) || down_ || checked_;
    const bool caption = shape_ == Shape::Caption;
    const bool split = shape_ == Shape::SplitStart || shape_ == Shape::SplitEnd;
    QColor fill;
    if (caption) { if (pressed || hovered_) fill = destructive_ ? theme_.danger : theme_.buttonHover; }
    else if (split) fill = pressed ? theme_.selection : emphasized_ || hovered_ ? theme_.buttonHover : theme_.raisedSurface;
    else if (pressed) fill = theme_.selection;
    else if (hovered_) fill = theme_.buttonHover;
    const bool filled = fill.isValid() && !area.isEmpty();
    fill_->setVisible(filled);
    if (filled) {
        fill_->setSize(size()); fill_->setFill(fill);
        fill_->setPath(outline(area, shape_, uiPixelsF(splitRadius)));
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
    if (iconRail_) {
        const int center = iconEdge_ == Qt::RightEdge ? int(area.width()) - *iconRail_ : *iconRail_;
        glyph = QRect(center - extent / 2, (int(area.height()) - extent) / 2, extent, extent);
    } else if (label_.isEmpty()) {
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
    if (label_.isEmpty() || area.isEmpty()) { text_->clearLabel(); return; }
    const bool right = iconRail_ && iconEdge_ == Qt::RightEdge;
    const int natural = QFontMetrics(font_).horizontalAdvance(label_);
    // Text alone is centred; next to an icon it starts after the glyph.
    const QRect textArea = icon.isNull()
        ? QRect(std::max(0, (int(area.width()) - natural) / 2), 0, std::min(natural, int(area.width())), int(area.height()))
        : right ? QRect(2, 0, std::max(0, glyph.left() - 8), int(area.height()))
        : QRect(glyph.right() + 7, 0, std::max(0, int(area.width()) - glyph.right() - 9), int(area.height()));
    TabLabelPresentation label;
    label.parts.tab = textArea; label.parts.title = textArea;
    label.state.shape = TabShape::Row; label.state.selected = true; label.state.title = label_;
    label.font = font_; label.direction = right ? Qt::RightToLeft : Qt::LeftToRight;
    label.naturalWidth = natural;
    TabStripLabelStyle style;
    style.palette.text = isEnabled() ? theme_.text : theme_.mutedText;
    text_->setLabel(label, style, TabTextRole::Literal);
    text_->setPosition(textArea.topLeft());
}

void ButtonItem::mousePressEvent(QMouseEvent* event)
{
    hideToolTip(this);
    if (event->button() == Qt::RightButton) {
        event->accept();
        emit contextMenuRequested(event->globalPosition().toPoint());
        return;
    }
    pressed_ = true; event->accept(); refresh();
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
    if (hovered_) showToolTip(this, theme_, toolTip_);
}

void ButtonItem::updateAccessibleName()
{
    accessibility_->setProperty("name", label_.isEmpty() ? toolTip_.section(QLatin1Char('\n'), 0, 0) : label_);
    accessibility_->setProperty("description", toolTip_);
}

} // namespace window_system::quick
