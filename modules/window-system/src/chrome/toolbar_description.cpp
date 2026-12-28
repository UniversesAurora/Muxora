// SPDX-License-Identifier: MIT
#include "toolbar_description.hpp"
#include "strip_layout.hpp"
#include "strip_layout_state.hpp"
#include <window_system/window_manager.hpp>
#include <QCoreApplication>
#include <QPointer>
#include <algorithm>

namespace window_system {

QVector<CommandToolbarDescription> describeCommandToolbars(WindowManager* manager, WindowId window)
{
    const auto* record = manager->model().window(window);
    if (!record) return {};
    const bool shown = record->kind != WindowKind::Floating;
    const auto context = manager->context(window);
    const QPointer<WindowManager> owner(manager);
    QVector<CommandToolbarDescription> result;
    for (auto& definition : manager->toolbars()) {
        CommandToolbarDescription strip{std::move(definition), {}, shown};
        for (const auto& id : std::as_const(strip.toolbar.commands)) {
            const auto state = describeCommandAction(manager, id, context);
            if (!owner) return {};
            if (!state) continue;
            MenuItemDescription item;
            item.id = item.commandId = id;
            item.action = *state;
            const auto* command = manager->commands().find(id);
            if (!command) continue; // Asked for its state, it may have gone.
            item.iconName = command->icon;
            item.label = command->label.isEmpty() ? state->title : command->label;
            item.tooltip = item.action.title + (item.action.shortcut.isEmpty() ? QString() : QStringLiteral("  ") + item.action.shortcut);
            strip.actions.append(std::move(item));
        }
        result.append(std::move(strip));
    }
    return result;
}

MenuItemDescription menuSeparator()
{
    MenuItemDescription item;
    item.kind = MenuItemDescription::Kind::Separator;
    return item;
}

namespace {

// Each choice runs a toolbar command with its arguments.
MenuItemDescription toolbarCommand(QString id, QString title, QString command, QVariantMap arguments,
                                   std::optional<bool> checked = std::nullopt)
{
    MenuItemDescription item;
    item.id = std::move(id);
    item.commandId = std::move(command);
    item.action.title = std::move(title);
    item.action.checkable = checked.has_value();
    item.action.checked = checked;
    item.arguments = std::move(arguments);
    return item;
}

MenuItemDescription submenu(QString id, QString title, QVector<MenuItemDescription> items)
{
    MenuItemDescription item;
    item.kind = MenuItemDescription::Kind::Submenu;
    item.id = std::move(id);
    item.action.title = std::move(title);
    item.children = std::move(items);
    return item;
}

QString text(const char* source) { return QCoreApplication::translate("WindowSystem", source); }

MenuItemDescription lockItem(const ToolbarEditor& editor)
{
    const bool locked = editor.toolbarsLocked();
    return toolbarCommand(QStringLiteral("LockStripsAction"), text(QT_TRANSLATE_NOOP("WindowSystem", "Lock toolbars")),
        QStringLiteral("window.toggleStripsLock"), {{"locked", !locked}}, locked);
}

// Tabs and panels are there whenever they have no other place.
bool canHide(const QString& strip) { return strip != QStringLiteral("tabs") && !isBlankStrip(strip) && !isPanelStrip(strip); }

QVector<MenuItemDescription> visibilityItems(const ToolbarEditor& editor)
{
    QVector<MenuItemDescription> result;
    for (const auto& id : editor.toolbarIds()) {
        if (!canHide(id)) continue;
        const bool visible = editor.toolbarState(id)->visible;
        result.append(toolbarCommand(QStringLiteral("StripVisibility/") + id, editor.toolbarTitle(id),
            QStringLiteral("window.toolbar.setVisible"), {{"strip", id}, {"visible", !visible}}, visible));
    }
    return result;
}

// Those that are hidden come first: the others are in reach anyway. In rows of
// three, without one that has a single tile where that can be.
QVector<MenuItemDescription> tileRows(const QVector<MenuItemDescription>& buttons, const QStringList& hidden)
{
    auto tiles = buttons;
    std::ranges::stable_partition(tiles, [&](const auto& button) { return hidden.contains(button.id); });
    QVector<MenuItemDescription> rows;
    for (qsizetype at = 0; at < tiles.size();) {
        const auto left = tiles.size() - at, count = left == 4 ? 2 : std::min<qsizetype>(3, left);
        MenuItemDescription row;
        row.kind = MenuItemDescription::Kind::Tiles;
        row.id = QStringLiteral("StripTiles/%1").arg(rows.size());
        row.children = tiles.mid(at, count);
        rows.append(std::move(row));
        at += count;
    }
    return rows;
}

QVector<MenuItemDescription> moveItems(const ToolbarEditor& editor, const QString& strip)
{
    const auto to = [&](const char* title, ToolbarArea area, bool own) {
        const bool top = area == ToolbarArea::Top;
        const auto rows = editor.toolbarRows(area);
        return toolbarCommand(QStringLiteral("StripMove/%1%2").arg(top ? "top" : "bottom", own ? "Row" : ""), text(title),
            QStringLiteral("window.toolbar.move"),
            {{"strip", strip}, {"area", top ? "top" : "bottom"}, {"row", own ? int(rows.size()) : 0}});
    };
    return {to(QT_TRANSLATE_NOOP("WindowSystem", "First row at the top"), ToolbarArea::Top, false),
            to(QT_TRANSLATE_NOOP("WindowSystem", "New row at the top"), ToolbarArea::Top, true),
            to(QT_TRANSLATE_NOOP("WindowSystem", "Last row at the bottom"), ToolbarArea::Bottom, false),
            to(QT_TRANSLATE_NOOP("WindowSystem", "New row at the bottom"), ToolbarArea::Bottom, true)};
}

} // namespace

QVector<MenuItemDescription> describeToolbarAreaMenu(const ToolbarEditor& editor)
{
    return QVector{lockItem(editor), menuSeparator()} + visibilityItems(editor);
}

QVector<MenuItemDescription> describeToolbarMenu(
    const ToolbarEditor& editor, const QString& strip, const QVector<MenuItemDescription>& buttons, bool tiles)
{
    const auto state = editor.toolbarState(strip);
    if (!state) return {};
    QVector<MenuItemDescription> result;
    if (tiles) result = tileRows(buttons, state->hiddenItems);
    if (!buttons.isEmpty()) {
        QVector<MenuItemDescription> items;
        for (const auto& button : buttons) {
            const bool shown = !state->hiddenItems.contains(button.id);
            items.append(toolbarCommand(button.id, button.label.isEmpty() ? button.action.title : button.label, QStringLiteral("window.toolbar.setItemVisible"),
                {{"strip", strip}, {"item", button.id}, {"visible", !shown}}, shown));
            items.last().iconName = button.iconName;
        }
        result.append(submenu(QStringLiteral("StripCustomizeMenu"), tiles ? text(QT_TRANSLATE_NOOP("WindowSystem", "Buttons shown"))
                                                                          : text(QT_TRANSLATE_NOOP("WindowSystem", "Menus shown")), items));
    }
    const QVariantMap itself{{"strip", strip}};
    const auto resetWidth = [&](const char* title) {
        return toolbarCommand(QStringLiteral("StripResetWidthAction"), text(title), QStringLiteral("window.toolbar.resetSize"), itself);
    };
    if (isBlankStrip(strip)) {
        result.append(state->width >= 0 ? resetWidth(QT_TRANSLATE_NOOP("WindowSystem", "Take the room that is left"))
            : toolbarCommand(QStringLiteral("StripFixWidthAction"), text(QT_TRANSLATE_NOOP("WindowSystem", "Keep this width")),
                QStringLiteral("window.toolbar.setWidth"), {{"strip", strip}, {"width", std::max(leastStripWidth, state->shownWidth)}}));
        result.append(toolbarCommand(QStringLiteral("StripRemoveBlankAction"), text(QT_TRANSLATE_NOOP("WindowSystem", "Remove this blank")),
            QStringLiteral("window.toolbar.removeBlank"), itself));
    } else {
        if (state->width >= 0) result.append(resetWidth(QT_TRANSLATE_NOOP("WindowSystem", "Reset width")));
        result.append(toolbarCommand(QStringLiteral("StripAddBlankAction"), text(QT_TRANSLATE_NOOP("WindowSystem", "Add a blank after it")),
            QStringLiteral("window.toolbar.addBlank"), itself));
    }
    result.append(submenu(QStringLiteral("StripMoveMenu"), text(QT_TRANSLATE_NOOP("WindowSystem", "Move to")), moveItems(editor, strip)));
    result.append(menuSeparator());
    result.append(submenu(QStringLiteral("StripVisibilityMenu"), text(QT_TRANSLATE_NOOP("WindowSystem", "Toolbars")), visibilityItems(editor)));
    result.append(lockItem(editor));
    if (canHide(strip))
        result.append(toolbarCommand(QStringLiteral("StripHideAction"),
            text(QT_TRANSLATE_NOOP("WindowSystem", "Hide “%1”")).arg(editor.toolbarTitle(strip)),
            QStringLiteral("window.toolbar.setVisible"), {{"strip", strip}, {"visible", false}}));
    return result;
}

} // namespace window_system
