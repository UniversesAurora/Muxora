// SPDX-License-Identifier: MIT
#include "window_chrome_item.hpp"
#include "accessibility.hpp"
#include "text_item.hpp"
#include <window_system/ui_scale.hpp>

#include <QFontMetrics>
#include <QGuiApplication>
#include <QtMath>
#include <algorithm>

namespace window_system::quick {
namespace {
constexpr int titleMargin = 7;
constexpr int tabMargin = 6;
constexpr int tabRowHeight = 28;
constexpr int dragRoom = 40; // Beside the tabs, to move the window.
constexpr int leastTabRoom = 240;
} // namespace

WindowChromeItem::WindowChromeItem(const Theme& theme, QQuickItem* parent)
    : WindowDragAreaItem(parent), theme_(theme), title_(new TextItem(this)), tabPlace_(new QQuickItem(this))
{
    accessibility_ = attachAccessibility(this, QAccessible::TitleBar);
    connect(tabPlace_, &QQuickItem::childrenRectChanged, this, &WindowChromeItem::relayout);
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

bool WindowChromeItem::event(QEvent* event)
{
    if (event->type() == QEvent::ApplicationFontChange || event->type() == QEvent::DevicePixelRatioChange) {
        measureTitle(); title_->clear(); polish();
    }
    return WindowDragAreaItem::event(event);
}

} // namespace window_system::quick
