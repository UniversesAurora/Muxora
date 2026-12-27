// SPDX-License-Identifier: MIT
#pragma once

#include "window_drag_area_item.hpp"
#include <window_system/theme.hpp>

#include <QQuickItem>
#include <QFont>
#include <functional>

namespace window_system::quick {

class TextItem;

// The title content of a window strip.
// Pressing the title moves the window; a floating title carries its tabs
// after the drag distance. A double click maximizes or restores the window.
class WindowChromeItem final : public WindowDragAreaItem {
    Q_OBJECT
public:
    WindowChromeItem(const Theme& theme, QQuickItem* parent = nullptr);
    [[nodiscard]] static int rowHeight();
    void setTitle(const QString& title);
    void setTheme(const Theme& theme);
    // Where the tabs of the window lie instead of its title, as long as they do.
    [[nodiscard]] QQuickItem* tabPlace() const { return tabPlace_; }
    // With several rows of tabs that of the first.
    [[nodiscard]] int lineHeight() const { return lineHeight_; }
    void setTabsShown(bool shown);
    // Not in a narrow window, whether they are here or not. Assumed until
    // the window has its size, so that they do not start in another place.
    [[nodiscard]] bool hasRoomForTabs() const;
    std::function<void()> roomForTabsChanged;
    std::function<void()> lineHeightChanged;

protected:
    bool event(QEvent* event) override;
    void geometryChange(const QRectF& now, const QRectF& previous) override;
    // In the frame of the change, with everything that depends on it.
    void updatePolish() override { relayout(); }

private:
    void relayout();
    void layoutTitle();
    void measureTitle();
    Theme theme_;
    TextItem* title_;
    QQuickItem* tabPlace_;
    bool tabsShown_ = false;
    bool roomForTabs_ = true;
    QString titleText_;
    QFont titleFont_;
    int titleWidth_ = 0;
    int titleHeight_ = 0;
    int lineHeight_ = 0;
    QObject* accessibility_;
};

} // namespace window_system::quick
