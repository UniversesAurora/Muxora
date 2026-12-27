// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/toolbar_layout.hpp>
#include <QString>
#include <QStringList>

namespace window_system {

// Manager-owned definitions are recreated for every window kind. Per-window
// visibility, width and position remain part of the ordinary layout snapshot.
// Buttons invoke registered commands; definitions never retain view pointers.
struct CommandToolbar {
    QString id;
    QString title;
    QStringList commands;
    ToolbarArea area = ToolbarArea::Top;
    int row = 0;
    QStringList hidden = {}; // Of the commands, until the user shows them.
    bool operator==(const CommandToolbar &) const = default;
};

struct ToolbarState {
    ToolbarArea area = ToolbarArea::Top;
    int row = 0;
    int index = 0;
    int width = -1; // Requested logical width; -1 means the natural width.
    int shownWidth = 0; // The width that there was room for, 0 while hidden.
    bool visible = true;
    bool locked = false;
    QStringList hiddenItems;
};

struct StatusItem {
    QString id;
    QString text;
    QString tooltip;
    // Optional command invoked in the status item's own window. Empty items
    // remain ordinary text labels; content and command ownership stay external.
    QString command;
    bool operator==(const StatusItem &) const = default;
};

} // namespace window_system
