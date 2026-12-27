// SPDX-License-Identifier: MIT
#pragma once

#include "commands/menu_description.hpp"
#include "toolbar_editor.hpp"
#include <window_system/custom_chrome.hpp>

namespace window_system {

struct CommandToolbarDescription {
    CommandToolbar toolbar;
    QVector<MenuItemDescription> actions;
    bool shown = true; // as long as the user has not chosen
};

[[nodiscard]] QVector<CommandToolbarDescription> describeCommandToolbars(WindowManager* manager, WindowId window);

// What can be arranged beside the strips: which of them are there, and whether
// they stay where they are.
[[nodiscard]] QVector<MenuItemDescription> describeToolbarAreaMenu(const ToolbarEditor& editor);
// The menu of a strip. `buttons` are all of its buttons or menus, also hidden
// ones; as `tiles` they can be used right there.
[[nodiscard]] QVector<MenuItemDescription> describeToolbarMenu(
    const ToolbarEditor& editor, const QString& strip, const QVector<MenuItemDescription>& buttons, bool tiles);
[[nodiscard]] MenuItemDescription menuSeparator();

} // namespace window_system
