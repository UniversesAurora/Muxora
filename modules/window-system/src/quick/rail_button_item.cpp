// SPDX-License-Identifier: MIT
#include "rail_button_item.hpp"
#include "accessibility.hpp"
#include "path_item.hpp"
#include "tab_icon_item.hpp"
#include "tab_label_text_item.hpp"
#include "style/edge_tab_label.hpp"

#include <QFontMetrics>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QFocusEvent>
#include <QPointer>
#include <QPainterPath>
#include <QStyleHints>
#include <algorithm>

namespace window_system::quick {

RailButtonItem::RailButtonItem(const Theme& theme, TabId tab, QString title, bool vertical, int thickness, QQuickItem* parent)
    : QQuickItem(parent), theme_(theme), tab_(tab), title_(std::move(title)), vertical_(vertical), thickness_(thickness),
      fill_(new PathItem(this)), line_(new PathItem(this)), content_(new QQuickItem(this)),
      numberText_(new TabLabelTextItem(content_)), iconItem_(new TabIconItem(content_)), titleText_(new TabLabelTextItem(content_))
{
    setFocusPolicy(Qt::StrongFocus);
    accessibility_ = attachAccessibility(this, QAccessible::Button, title_);
    accessibility_->setProperty("checkable", true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::MiddleButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    line_->setZ(1); content_->setZ(2);
    // Vertical rails read top to bottom: the label turns a quarter clockwise.
    content_->setTransformOrigin(QQuickItem::TopLeft);
    if (vertical_) content_->setRotation(90);
    refresh();
}

void RailButtonItem::setTheme(const Theme& theme) { theme_ = theme; refresh(); }
void RailButtonItem::setThickness(int thickness) { if (thickness_ != thickness) { thickness_ = thickness; refresh(); } }
void RailButtonItem::setPreset(std::optional<TabColorPreset> preset)
{
    if (preset_ == preset) return;
    preset_ = std::move(preset); refresh();
}
void RailButtonItem::setPresentation(QIcon icon, int number)
{
    icon_ = std::move(icon); number_ = std::max(0, number); refresh();
}
void RailButtonItem::setTitleClipping(bool enabled, int maximumWidth)
{
    if (clipTitles_ == enabled && maximumTitleWidth_ == maximumWidth) return;
    clipTitles_ = enabled; maximumTitleWidth_ = maximumWidth; refresh();
}
void RailButtonItem::setChecked(bool checked)
{
    if (checked_ == checked) return;
    checked_ = checked;
    accessibility_->setProperty("checked", checked);
    refresh();
}

namespace {
QSize buttonSize(QSize title, const QFont& font, bool icon, int number, int thickness, bool clip, int maximumTitleWidth)
{
    const int across = std::max(thickness, title.height() + uiPixels(4));
    return {edgeTabExtent(QFontMetrics(font), title.width(), icon, number, across, clip, maximumTitleWidth), across};
}
} // namespace

QSize RailButtonItem::titleSize() const
{
    const auto font = QGuiApplication::font();
    const auto direction = QGuiApplication::layoutDirection();
    if (!titleSize_ || titleSize_->font != font || titleSize_->direction != direction)
        titleSize_ = TitleSize{font, direction, edgeTabTitleSize(title_, font, direction)};
    return titleSize_->size;
}

QSize RailButtonItem::preferredSize() const
{
    const auto size = buttonSize(titleSize(), QGuiApplication::font(), !icon_.isNull(), number_, thickness_, clipTitles_, maximumTitleWidth_);
    return vertical_ ? size.transposed() : size;
}

int RailButtonItem::extent(const QString& title, bool icon, int number, int thickness, bool clip, int maximumTitleWidth)
{
    const auto font = QGuiApplication::font();
    return buttonSize(edgeTabTitleSize(title, font, QGuiApplication::layoutDirection()), font, icon, number, thickness, clip, maximumTitleWidth).width();
}

void RailButtonItem::geometryChange(const QRectF& now, const QRectF& previous)
{
    QQuickItem::geometryChange(now, previous);
    if (now.size() != previous.size()) refresh();
}

void RailButtonItem::refresh()
{
    const QRectF area(QPointF(), size());
    const auto colors = preset_ ? std::optional(checked_ ? preset_->autoHideActive : preset_->autoHideInactive) : std::nullopt;
    QPainterPath body; body.addRect(area);
    fill_->setSize(size());
    fill_->setFill(colors ? colors->background : (hovered_ || hasActiveFocus()) ? theme_.edgeTabHover : theme_.edgeTabBackground);
    fill_->setPath(body);
    line_->setVisible(bool(colors) && !area.isEmpty());
    if (colors && !area.isEmpty()) {
        QPainterPath line;
        line.addRect(vertical_ ? QRectF(area.width() - 2, 0, 2, area.height()) : QRectF(0, area.height() - 2, area.width(), 2));
        line_->setSize(size()); line_->setFill(colors->line); line_->setPath(line);
    }
    const QColor ink = colors ? colors->text : theme_.edgeTabText;
    // In the label's own frame: along the rail is x.
    const QSize frame = vertical_ ? QSize(int(area.height()), int(area.width())) : area.size().toSize();
    content_->setPosition(vertical_ ? QPointF(area.width(), 0) : QPointF());
    content_->setSize(frame);
    const auto font = QGuiApplication::font();
    const auto direction = QGuiApplication::layoutDirection();
    const QFontMetrics metrics(font);
    const auto parts = edgeTabParts(metrics, titleSize().width(), !icon_.isNull(), number_,
                                    clipTitles_, maximumTitleWidth_);
    // The extent matches the label exactly; a longer button centers it and
    // a shorter one cuts the title.
    const int span = int(std::min<qint64>(std::max(0, frame.width() - 2 * uiPixels(edgeTabPadding)), tabLabelWidth(parts)));
    const QRect label(std::max(uiPixels(edgeTabPadding), (frame.width() - span) / 2), 0, span, frame.height());
    const auto rects = layoutTabLabel(label, parts, direction);
    const auto text = [&](TabLabelTextItem* item, const QRect& rect, const QString& value) {
        if (rect.isEmpty() || value.isEmpty()) { item->clearLabel(); item->setVisible(false); return; }
        TabLabelPresentation presentation;
        presentation.parts.tab = rect; presentation.parts.title = rect;
        presentation.state.shape = TabShape::Row; presentation.state.selected = true; presentation.state.title = value;
        presentation.font = font; presentation.direction = direction;
        presentation.naturalWidth = metrics.horizontalAdvance(value);
        TabStripLabelStyle style; style.palette.text = ink;
        item->setLabel(presentation, style, TabTextRole::Literal);
        item->setPosition(rect.topLeft()); item->setVisible(true);
    };
    text(numberText_, rects.number, number_ > 0 ? QString::number(number_) : QString());
    text(titleText_, rects.title, title_);
    const bool iconShown = !rects.icon.isEmpty() && !icon_.isNull();
    iconItem_->setVisible(iconShown);
    if (iconShown) {
        iconItem_->setPosition(rects.icon.topLeft());
        iconItem_->setIcon(icon_, rects.icon.size(), colors ? colors->icon : theme_.edgeTabText, true, checked_);
    }
}

void RailButtonItem::mousePressEvent(QMouseEvent* event)
{
    event->accept();
    if (event->button() == Qt::MiddleButton) { middlePressed_ = true; return; }
    if (event->button() == Qt::RightButton) { if (const auto callback = menu) callback(event->globalPosition().toPoint()); return; }
    pressed_ = true;
    start_ = DragStart::capture(event->globalPosition().toPoint(), event->position().toPoint(), QRect(QPoint(), size().toSize()));
}

void RailButtonItem::mouseMoveEvent(QMouseEvent* event)
{
    if (!pressed_ || !(event->buttons() & Qt::LeftButton)) return;
    const auto global = event->globalPosition().toPoint();
    if (!start_.crossedThreshold(global, QGuiApplication::styleHints()->startDragDistance())) return;
    pressed_ = false;
    // A drag that tears the tab out rebuilds the rail and deletes this
    // button; Qt then must not give it the grab.
    const QPointer<RailButtonItem> alive(this);
    if (const auto callback = drag) callback(start_.movedTo(global));
    if (!alive) event->ignore();
}

void RailButtonItem::mouseReleaseEvent(QMouseEvent* event)
{
    const bool inside = contains(event->position());
    if (event->button() == Qt::MiddleButton) {
        const bool pressed = std::exchange(middlePressed_, false);
        if (pressed && inside) if (const auto callback = close) callback();
        return;
    }
    if (event->button() != Qt::LeftButton || !std::exchange(pressed_, false)) return;
    if (inside) if (const auto callback = clicked) callback();
}

// Hover passes on to the rail, which shows its scroll bar while hovered.
void RailButtonItem::hoverEnterEvent(QHoverEvent* event) { event->ignore(); hovered_ = true; refresh(); }
void RailButtonItem::hoverLeaveEvent(QHoverEvent* event) { event->ignore(); hovered_ = false; refresh(); }

void RailButtonItem::accessiblePressAction()
{
    if (isEnabled() && isVisible()) if (const auto callback = clicked) callback();
}

void RailButtonItem::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Space || event->key() == Qt::Key_Select) {
        event->accept();
        if (!event->isAutoRepeat()) keyboardPressed_ = true;
        return;
    }
    if (event->key() == Qt::Key_Escape && keyboardPressed_) { keyboardPressed_ = false; event->accept(); return; }
    if (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down || event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) {
        const bool reverse = QGuiApplication::layoutDirection() == Qt::RightToLeft;
        const bool forward = event->key() == Qt::Key_Down || event->key() == (reverse ? Qt::Key_Left : Qt::Key_Right);
        auto* target = nextItemInFocusChain(forward);
        event->accept();
        if (target) target->forceActiveFocus(forward ? Qt::TabFocusReason : Qt::BacktabFocusReason);
        return;
    }
    QQuickItem::keyPressEvent(event);
}

void RailButtonItem::keyReleaseEvent(QKeyEvent* event)
{
    if (!keyboardPressed_ || (event->key() != Qt::Key_Space && event->key() != Qt::Key_Select))
        return QQuickItem::keyReleaseEvent(event);
    event->accept();
    if (event->isAutoRepeat()) return;
    keyboardPressed_ = false;
    accessiblePressAction();
}

void RailButtonItem::focusInEvent(QFocusEvent* event) { QQuickItem::focusInEvent(event); refresh(); }
void RailButtonItem::focusOutEvent(QFocusEvent* event)
{
    keyboardPressed_ = false;
    QQuickItem::focusOutEvent(event);
    refresh();
}

} // namespace window_system::quick
