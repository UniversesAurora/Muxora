// SPDX-License-Identifier: MIT
#include "command_dialogs.hpp"

#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QPointer>

namespace window_system {
namespace {

void openSettingsTab(WindowManager* manager, const QString& type, const QString& title, WindowId window)
{
    if (!manager) return;
    const QPointer<WindowManager> alive(manager);
    // The presentation creates the content from its type.
    for (const auto& record : manager->model().tabs())
        for (const auto pane : manager->model().panes(record.id)) {
            if (manager->paneOptions(pane).contentType != type) continue;
            const auto* group = manager->model().group(manager->model().groupForTab(record.id));
            if (!group) continue;
            const auto tab = record.id;
            manager->showWindow(group->windowId);
            if (alive) alive->activateTab(tab);
            if (alive) alive->focusPane(tab, pane);
            return;
        }
    const auto context = manager->context(window);
    if (manager->model().window(context.window)) manager->addTab(context.window, TabOptions{title, type, {}}, context.group);
}

} // namespace

bool isInternalSettingsContentType(const QString& type)
{
    return type == QStringLiteral("window_system.settings") ||
           type == QStringLiteral("window_system.shortcuts");
}

void openBehaviorSettings(WindowManager* manager, WindowId window)
{
    openSettingsTab(manager, QStringLiteral("window_system.settings"), QCoreApplication::translate("WindowSystem", "Settings"), window);
}

void openShortcutEditor(WindowManager* manager, WindowId window)
{
    openSettingsTab(manager, QStringLiteral("window_system.shortcuts"), QCoreApplication::translate("WindowSystem", "Keyboard shortcuts"), window);
}

} // namespace window_system
