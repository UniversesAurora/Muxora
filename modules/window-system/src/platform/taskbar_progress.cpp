// SPDX-License-Identifier: MIT
#include "taskbar_progress.hpp"

#include <algorithm>

namespace window_system {
namespace {

int priorityOf(PaneActivity::Progress state) noexcept
{
    // Matches Win32 ITaskbarList3 group priority and Windows Terminal TaskbarState:
    // Error (1) > Paused (2) > Normal (3) > Indeterminate (4) > None (5).
    switch (state) {
    case PaneActivity::Progress::Failed: return 1;
    case PaneActivity::Progress::Paused: return 2;
    case PaneActivity::Progress::Known: return 3;
    case PaneActivity::Progress::Unknown: return 4;
    case PaneActivity::Progress::None: return 5;
    }
    return 5;
}

} // namespace

TaskbarProgress combineTaskbarProgress(std::span<const PaneActivity> activities)
{
    TaskbarProgress best;
    int bestPriority = priorityOf(best.state);
    for (const PaneActivity& activity : activities) {
        const int priority = priorityOf(activity.progress);
        if (priority < bestPriority) {
            bestPriority = priority;
            best.state = activity.progress;
            best.percent = activity.progress == PaneActivity::Progress::Unknown
                ? -1
                : (activity.percent < 0 ? -1 : std::clamp(activity.percent, 0, 100));
        }
    }
    return best;
}

#ifndef Q_OS_WIN
#include <QHash>
#include <QWindow>

namespace {
QHash<const QWindow*, TaskbarProgress>& fallbackStates()
{
    static QHash<const QWindow*, TaskbarProgress> states;
    return states;
}
} // namespace

void setWindowTaskbarProgress(QWindow* window, const TaskbarProgress& progress)
{
    if (!window)
        return;
    auto& states = fallbackStates();
    if (!states.contains(window)) {
        QObject::connect(window, &QObject::destroyed, window, [key = static_cast<const QWindow*>(window)] {
            fallbackStates().remove(key);
        });
    }
    states.insert(window, progress);
}
void reapplyWindowTaskbarProgress(QWindow*) {}
std::optional<TaskbarProgress> windowTaskbarProgress(const QWindow* window)
{
    const auto it = fallbackStates().constFind(window);
    return it == fallbackStates().cend() ? std::nullopt : std::optional(*it);
}
#endif

} // namespace window_system
