// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/pane_activity.hpp>
#include <optional>
#include <span>

class QWindow;

namespace window_system {

struct TaskbarProgress {
    PaneActivity::Progress state = PaneActivity::Progress::None;
    int percent = -1; // -1 when not reported.

    friend bool operator==(const TaskbarProgress&, const TaskbarProgress&) = default;
};

// Combines progress across panes of one window following Windows Terminal /
// Win32 ITaskbarList3 group rules: Failed > Paused > Known > Unknown > None,
// keeping the first pane in window order on equal priority.
[[nodiscard]] TaskbarProgress combineTaskbarProgress(std::span<const PaneActivity> activities);

// Updates the platform taskbar button progress for a top-level window.
void setWindowTaskbarProgress(QWindow* window, const TaskbarProgress& progress);
// Re-applies the window's cached progress after Explorer creates or recreates
// its taskbar button (WM "TaskbarButtonCreated").
void reapplyWindowTaskbarProgress(QWindow* window);
// Last taskbar progress delivered for `window`, or empty before any update.
[[nodiscard]] std::optional<TaskbarProgress> windowTaskbarProgress(const QWindow* window);

} // namespace window_system
