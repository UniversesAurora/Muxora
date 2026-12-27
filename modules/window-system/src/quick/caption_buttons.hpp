// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/theme.hpp>
#include <window_system/window_manager.hpp>

#include <QQuickItem>

namespace window_system::quick {

// The buttons that minimize, maximize and close a window, at an end of its
// title bar. The native frame handles the pointer over the maximize button,
// which offers the Snap flyout of Windows 11, and passes it on.
class CaptionButtons : public QQuickItem {
    Q_OBJECT
public:
    [[nodiscard]] static CaptionButtons* create(WindowButtonStyle style, const Theme& theme, QQuickItem* parent);

    // At the left end of the title bar instead of the right one.
    [[nodiscard]] virtual bool leading() const = 0;
    virtual void setTheme(const Theme& theme) = 0;
    // Maximized or full screen: the button brings the window back.
    virtual void setExpanded(bool expanded) = 0;
    // Of the title bar, which they are as high as, with the width they need.
    virtual void setLineHeight(int height) = 0;

    [[nodiscard]] virtual QQuickItem* maximizeButton() const = 0;
    virtual void hoverMaximize(bool hovered) = 0;
    // With the pointer in the scene, while it is held down on the button.
    virtual void holdMaximize(QPointF position) = 0;
    virtual void releaseMaximize() = 0;
    virtual void clickMaximize() = 0;

signals:
    void minimizeRequested();
    void maximizeRequested();
    void closeRequested();

protected:
    explicit CaptionButtons(QQuickItem* parent);
};

} // namespace window_system::quick
