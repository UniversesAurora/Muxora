// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/command_registry.hpp>
#include "menu_definition.hpp"
#include <QColor>

namespace window_system {
class WindowManager;

struct CommandActionDescription {
    QString title;
    QString shortcut;
    bool visible = true;
    bool enabled = true;
    bool checkable = false;
    std::optional<bool> checked;
    bool operator==(const CommandActionDescription&) const = default;
};

[[nodiscard]] std::optional<CommandActionDescription> describeCommandAction(
    WindowManager* manager, const QString& id, const CommandContext& context);

struct MenuRowActionDescription {
    QString id;
    QString iconName;
    QString tooltip;
    bool hoverOnly = false;
};

struct MenuItemDescription {
    // Tiles are up to three commands, its children, beside each other; only in
    // menus that come out of glass.
    enum class Kind { Command, Submenu, Separator, TabColor, Window, Tab, TextEdit, Tiles };
    Kind kind = Kind::Command;
    QString id;
    QString commandId;
    QString menuId;
    QString menuTitle;
    CommandActionDescription action;
    // See Command::alternate; empty without one.
    QString alternateId;
    CommandActionDescription alternateAction;
    QVector<MenuItemDescription> children;
    QVariantMap arguments;
    QStringList path;
    QString sortTitle;
    QString tooltip;
    QString iconName;
    QString label; // See Command::label.
    QColor marker;
    QVector<MenuRowActionDescription> rowActions;
    int order = 0;
    int depth = 0;
    bool contribution = false;
};

[[nodiscard]] QVector<MenuItemDescription> describeContextMenu(
    CommandMenuSurface surface, WindowManager* manager, const CommandContext& context);
[[nodiscard]] QVector<MenuItemDescription> describeApplicationMenu(
    CommandMenuSurface surface, WindowManager* manager, WindowId window);
[[nodiscard]] QVector<MenuItemDescription> describeTabCreationMenu(
    WindowManager* manager, WindowId window, GroupId group);
[[nodiscard]] QVector<MenuItemDescription> describeTabPresentationMenu(
    WindowManager* manager, const CommandContext& context, bool autoHide = false);
[[nodiscard]] QVector<MenuItemDescription> describeTabListMenu(WindowManager* manager, GroupId group);

} // namespace window_system
