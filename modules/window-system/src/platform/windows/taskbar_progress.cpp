// SPDX-License-Identifier: MIT
#include "platform/taskbar_progress.hpp"

#include <QCoreApplication>
#include <QHash>
#include <QWindow>

#include <algorithm>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <qt_windows.h>
#include <shobjidl.h>

namespace window_system {
namespace {

// Matches Windows Terminal's TaskbarMinProgress so a 0% error or paused state
// still paints a visible red/yellow indicator on the taskbar button.
constexpr int minimumAlertPercent = 10;

struct WindowProgressState {
    TaskbarProgress desired;
    TaskbarProgress appliedProgress;
    HWND appliedHandle = nullptr;
    bool applied = false;
    bool everApplied = false; // Keeps failed clears retriable while avoiding COM startup on brand-new idle windows.
};

QHash<const QWindow*, WindowProgressState>& windowStates()
{
    static QHash<const QWindow*, WindowProgressState> states;
    return states;
}

ITaskbarList3* taskbarInstance = nullptr;
bool taskbarInitialized = false;
bool cleanupRegistered = false;

void releaseTaskbarList()
{
    if (taskbarInstance) {
        taskbarInstance->Release();
        taskbarInstance = nullptr;
    }
    taskbarInitialized = false;
}

ITaskbarList3* taskbarList(bool retry)
{
    if (taskbarInstance)
        return taskbarInstance;
    if (taskbarInitialized && !retry)
        return nullptr;
    taskbarInitialized = true;
    ITaskbarList3* created = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&created)))) {
        if (SUCCEEDED(created->HrInit())) {
            taskbarInstance = created;
            if (!cleanupRegistered) {
                cleanupRegistered = true;
                qAddPostRoutine(releaseTaskbarList);
            }
        } else {
            created->Release();
        }
    }
    return taskbarInstance;
}

void applyProgress(QWindow* window, const TaskbarProgress& progress, bool force)
{
    if (!window)
        return;
    auto& states = windowStates();
    auto it = states.find(window);
    if (it == states.end()) {
        it = states.insert(window, {});
        QObject::connect(window, &QObject::destroyed, window, [key = static_cast<const QWindow*>(window)] {
            windowStates().remove(key);
        });
    }
    WindowProgressState& state = it.value();
    state.desired = progress;
    if (!force && !state.applied && !state.everApplied && progress.state == PaneActivity::Progress::None)
        return;
    if (!window->handle())
        return;
    const auto hwnd = reinterpret_cast<HWND>(window->winId());
    if (!hwnd || !IsWindow(hwnd))
        return;
    if (!force && state.applied && state.appliedHandle == hwnd && state.appliedProgress == progress)
        return;
    ITaskbarList3* taskbar = taskbarList(force);
    if (!taskbar) {
        state.applied = false;
        return;
    }
    bool ok = false;
    switch (progress.state) {
    case PaneActivity::Progress::None:
        ok = SUCCEEDED(taskbar->SetProgressState(hwnd, TBPF_NOPROGRESS));
        break;
    case PaneActivity::Progress::Known: {
        const ULONGLONG value = ULONGLONG(std::clamp(progress.percent, 0, 100));
        ok = SUCCEEDED(taskbar->SetProgressState(hwnd, TBPF_NORMAL))
            && SUCCEEDED(taskbar->SetProgressValue(hwnd, value, 100));
        break;
    }
    case PaneActivity::Progress::Unknown:
        // Clear any prior determinate bar first so Windows starts the spinner
        // when transitioning from Normal, Paused, or Error.
        ok = SUCCEEDED(taskbar->SetProgressState(hwnd, TBPF_NOPROGRESS))
            && SUCCEEDED(taskbar->SetProgressState(hwnd, TBPF_INDETERMINATE));
        break;
    case PaneActivity::Progress::Paused: {
        const ULONGLONG value = progress.percent < 0
            ? 100
            : ULONGLONG(std::clamp(progress.percent, minimumAlertPercent, 100));
        ok = SUCCEEDED(taskbar->SetProgressState(hwnd, TBPF_PAUSED))
            && SUCCEEDED(taskbar->SetProgressValue(hwnd, value, 100));
        break;
    }
    case PaneActivity::Progress::Failed: {
        const ULONGLONG value = progress.percent < 0
            ? 100
            : ULONGLONG(std::clamp(progress.percent, minimumAlertPercent, 100));
        ok = SUCCEEDED(taskbar->SetProgressState(hwnd, TBPF_ERROR))
            && SUCCEEDED(taskbar->SetProgressValue(hwnd, value, 100));
        break;
    }
    }
    if (ok) {
        state.applied = true;
        state.appliedHandle = hwnd;
        state.appliedProgress = progress;
        state.everApplied = progress.state != PaneActivity::Progress::None;
    } else {
        state.applied = false;
        if (progress.state != PaneActivity::Progress::None)
            state.everApplied = true;
    }
}

} // namespace

void setWindowTaskbarProgress(QWindow* window, const TaskbarProgress& progress)
{
    applyProgress(window, progress, false);
}

void reapplyWindowTaskbarProgress(QWindow* window)
{
    if (!window)
        return;
    const auto it = windowStates().constFind(window);
    if (it == windowStates().constEnd() || it.value().desired.state == PaneActivity::Progress::None)
        return;
    applyProgress(window, it.value().desired, true);
}

std::optional<TaskbarProgress> windowTaskbarProgress(const QWindow* window)
{
    if (!window)
        return std::nullopt;
    const auto it = windowStates().constFind(window);
    return it == windowStates().cend() ? std::nullopt : std::optional(it.value().desired);
}

} // namespace window_system
