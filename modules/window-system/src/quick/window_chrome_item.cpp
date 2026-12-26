// SPDX-License-Identifier: MIT
#include "window_chrome_item.hpp"
#include "accessibility.hpp"
#include "button_item.hpp"
#include "text_item.hpp"
#include <window_system/ui_scale.hpp>

#include <QCoreApplication>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QtMath>
#include <algorithm>
#include <array>

namespace window_system::quick {
namespace {
constexpr int captionButtonWidth = 42;
constexpr int titleMargin = 7;
constexpr int tabMargin = 6;
constexpr int tabRowHeight = 28;
constexpr int dragRoom = 40; // Beside the tabs, to move the window.
constexpr int leastTabRoom = 240;
} // namespace

WindowChromeItem::WindowChromeItem(const Theme& theme, QQuickItem* parent)
    : WindowDragAreaItem(parent), theme_(theme), caption_(new QQuickItem(this)), minimize_(new ButtonItem(theme, caption_)),
      maximize_(new ButtonItem(theme, caption_)), close_(new ButtonItem(theme, caption_)), title_(new TextItem(this)),
      tabPlace_(new QQuickItem(this))
{
    accessibility_ = attachAccessibility(this, QAccessible::TitleBar);
    attachAccessibility(caption_, QAccessible::ToolBar, QCoreApplication::translate("WindowSystem", "Window controls"));
    caption_->setObjectName(QStringLiteral("CaptionControls"));
    minimize_->setProperty("role", QStringLiteral("minimize"));
    maximize_->setProperty("role", QStringLiteral("maximize"));
    close_->setProperty("role", QStringLiteral("close"));
    connect(tabPlace_, &QQuickItem::childrenRectChanged, this, &WindowChromeItem::relayout);
    connect(caption_, &QQuickItem::widthChanged, this, &WindowChromeItem::layoutCaption);
    connect(caption_, &QQuickItem::heightChanged, this, &WindowChromeItem::layoutCaption);
    for (auto* button : {minimize_, maximize_, close_}) button->setShape(ButtonItem::Shape::Caption);
    minimize_->setToolTip(QCoreApplication::translate("WindowSystem", "Minimize"));
    close_->setDestructive(true);
    close_->setToolTip(QCoreApplication::translate("WindowSystem", "Close window"));
    connect(minimize_, &ButtonItem::clicked, this, [this] { if (minimizeRequested) minimizeRequested(); });
    connect(maximize_, &ButtonItem::clicked, this, [this] { if (maximizeRequested) maximizeRequested(); });
    connect(close_, &ButtonItem::clicked, this, [this] { if (closeRequested) closeRequested(); });
    connect(qGuiApp, &QGuiApplication::fontDatabaseChanged, this, [this] {
        measureTitle(); title_->clear(); polish();
    });
    setTheme(theme);
}

int WindowChromeItem::rowHeight() { return uiPixels(32); }

void WindowChromeItem::setTheme(const Theme& theme)
{
    if (titleFont_ != QGuiApplication::font()) measureTitle();
    theme_ = theme;
    for (auto* button : {minimize_, maximize_, close_}) button->setTheme(theme);
    minimize_->setIcon(iconFor(QStringLiteral("minimize"), theme));
    close_->setIcon(iconFor(QStringLiteral("close"), theme));
    auto onDanger = theme;
    onDanger.text = onDanger.headerText = Qt::white;
    close_->setActiveIcon(iconFor(QStringLiteral("close"), onDanger));
    setExpanded(expanded_);
    relayout();
}

void WindowChromeItem::setTitle(const QString& title)
{
    if (titleText_ == title) return;
    titleText_ = title;
    accessibility_->setProperty("name", title);
    measureTitle();
    relayout();
}

void WindowChromeItem::setTabsShown(bool shown)
{
    if (tabsShown_ == shown) return;
    tabsShown_ = shown;
    relayout();
}

void WindowChromeItem::measureTitle()
{
    titleFont_ = QGuiApplication::font();
    const QFontMetrics metrics(titleFont_);
    titleWidth_ = titleText_.isEmpty() ? 0 : TextItem::width(titleText_, titleFont_);
    titleHeight_ = metrics.height();
}

void WindowChromeItem::setButtonOrder(CaptionButtonOrder order)
{
    if (order_ == order) return;
    order_ = order;
    layoutCaption();
}

void WindowChromeItem::setExpanded(bool expanded)
{
    expanded_ = expanded;
    const auto role = expanded ? QStringLiteral("restore") : QStringLiteral("maximize");
    maximize_->setIcon(iconFor(role, theme_));
    maximize_->setToolTip(expanded ? QCoreApplication::translate("WindowSystem", "Restore")
                                   : QCoreApplication::translate("WindowSystem", "Maximize"));
}

ButtonItem* WindowChromeItem::captionButtonAt(QPointF position) const
{
    return maximize_->isVisible() && maximize_->isEnabled() && maximize_->contains(maximize_->mapFromScene(position))
        ? maximize_ : nullptr;
}

void WindowChromeItem::geometryChange(const QRectF& now, const QRectF& previous)
{
    QQuickItem::geometryChange(now, previous);
    if (now.size() == previous.size()) return;
    layoutTitle();
    if (std::exchange(roomForTabs_, hasRoomForTabs()) != roomForTabs_ && roomForTabsChanged) roomForTabsChanged();
}

bool WindowChromeItem::hasRoomForTabs() const { return width() <= 0 || width() - uiPixels(tabMargin) - uiPixels(dragRoom) >= uiPixels(leastTabRoom); }

void WindowChromeItem::relayout()
{
    setImplicitWidth(titleWidth_ + 2 * uiPixels(titleMargin));
    const auto withTabs = [](qreal height) { return qCeil(height) + 2 * uiPixels(tabMargin); };
    const int line = std::max({rowHeight(), titleHeight_, tabsShown_ ? withTabs(uiPixels(tabRowHeight)) : 0});
    setImplicitHeight(std::max(line, tabsShown_ ? withTabs(tabPlace_->childrenRect().height()) : 0));
    if (std::exchange(lineHeight_, line) != line && lineHeightChanged) lineHeightChanged();
    caption_->setImplicitWidth(3 * uiPixels(captionButtonWidth));
    caption_->setImplicitHeight(rowHeight());
    layoutCaption();
    layoutTitle();
}

void WindowChromeItem::layoutTitle()
{
    tabPlace_->setPosition(QPointF(uiPixels(tabMargin), uiPixels(tabMargin)));
    tabPlace_->setSize(QSizeF(std::max(0.0, width() - uiPixels(tabMargin) - uiPixels(dragRoom)), std::max(0.0, height() - 2 * uiPixels(tabMargin))));
    title_->setVisible(!tabsShown_);
    const int textWidth = std::min(titleWidth_, std::max(0, int(width()) - 2 * uiPixels(titleMargin)));
    if (titleText_.isEmpty() || textWidth <= 0) { title_->clear(); return; }
    const QRect text(0, 0, textWidth, int(height()));
    title_->show({.text = titleText_, .font = titleFont_, .color = theme_.headerText, .room = text.size()});
    title_->setPosition(QPointF((width() - textWidth) / 2, 0));
}

void WindowChromeItem::layoutCaption()
{
    const int button = uiPixels(captionButtonWidth);
    const bool leading = order_ != CaptionButtonOrder::Windows;
    const std::array buttons = order_ == CaptionButtonOrder::Reversed ? std::array{close_, maximize_, minimize_}
        : order_ == CaptionButtonOrder::MacOS ? std::array{close_, minimize_, maximize_}
        : std::array{minimize_, maximize_, close_};
    const int controls = int(buttons.size()) * button;
    int x = leading ? 0 : int(caption_->width()) - controls;
    for (auto* item : buttons) {
        item->setPosition(QPointF(x, 0));
        item->setSize(QSizeF(button, caption_->height()));
        x += button;
    }
}

bool WindowChromeItem::event(QEvent* event)
{
    if (event->type() == QEvent::ApplicationFontChange || event->type() == QEvent::DevicePixelRatioChange) {
        measureTitle(); title_->clear(); polish();
    }
    return WindowDragAreaItem::event(event);
}

} // namespace window_system::quick
