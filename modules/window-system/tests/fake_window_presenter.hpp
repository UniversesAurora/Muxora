// SPDX-License-Identifier: MIT
// A presenter without windows: a suite gives the rectangles its manager
// sees, and counts the restores that got as far as making content.
#pragma once
#include <window_system/window_manager.hpp>

struct FakeWindowPresenter final : window_system::WindowPresenter {
    QHash<window_system::GroupId, QRect> groups;
    QHash<window_system::PaneId, QRect> panes;
    QRect normal;
    int restores = 0;

    void showWindow(window_system::WindowId) override {}
    bool isWindowMinimized(window_system::WindowId) const override { return false; }
    QRect normalGeometry(window_system::WindowId) const override { return normal; }
    bool isWindowMaximized(window_system::WindowId) const override { return false; }
    void restorePlacement(window_system::WindowId, QRect, bool) override {}
    bool moveWindow(window_system::WindowId, QPoint) override { return false; }
    bool resizeWindow(window_system::WindowId, QSize) override { return false; }
    bool setWindowState(window_system::WindowId, Qt::WindowState) override { return false; }
    QVariantMap focusContextKeys(window_system::WindowId) const override { return {}; }
    QHash<window_system::GroupId, QRect> groupRects(window_system::WindowId) const override { return groups; }
    QHash<window_system::PaneId, QRect> paneRects(window_system::TabId) const override { return panes; }
    void revealTab(window_system::TabId) override {}
    bool prepareRestoredContent(const QHash<window_system::PaneId, window_system::TabOptions>&) override { ++restores; return true; }
    void commitRestoredContent() override {}
};
