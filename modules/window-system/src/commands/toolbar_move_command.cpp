// SPDX-License-Identifier: MIT
#include <QCoreApplication>
#include "toolbar_move_command.hpp"
#include "chrome/toolbar_editor.hpp"
#include <window_system/window_manager.hpp>
#include <QMetaType>
#include <QPointer>

namespace window_system {
// The same command is offered again with the strip, then with the strip and
// its destination.
bool offerToolbarMoveChoices(WindowManager* manager, const CommandContext& context)
{
    const auto* editor = manager->toolbarEditor(context.window);
    if (!editor) return false;
    const auto strip = context.args.value("strip").toString();
    WindowManager::CommandChoices choices;
    if (!context.args.contains("strip")) {
        for (const auto& id : editor->toolbarIds()) choices.append({{editor->toolbarTitle(id)}, {{"strip", id}}});
    } else {
        if (!editor->toolbarIds().contains(strip)) return false;
        for (const auto area : {ToolbarArea::Top, ToolbarArea::Bottom}) {
            const auto title = area == ToolbarArea::Top ? QCoreApplication::translate("WindowSystem", "Top")
                                                        : QCoreApplication::translate("WindowSystem", "Bottom");
            const auto rows = editor->toolbarRows(area);
            for (int row = 0; row <= rows.size(); ++row) {
                if (row < rows.size() && rows.at(row).isEmpty()) continue;
                choices.append({{title, row == rows.size() ? QCoreApplication::translate("WindowSystem", "New row")
                                                          : QCoreApplication::translate("WindowSystem", "Row %1").arg(row + 1)},
                    {{"strip", strip}, {"area", area == ToolbarArea::Top ? "top" : "bottom"}, {"row", row}}});
            }
        }
    }
    manager->offerChoices(context, QStringLiteral("window.toolbar.move"), choices);
    return true;
}

namespace {

const QStringList& toolbarAreaNames()
{
    static const QStringList names{QStringLiteral("top"), QStringLiteral("bottom")};
    return names;
}

bool moveToolbar(WindowManager* manager, const CommandContext& context)
{
    const int row = context.args.value("row", 0).toInt(), index = context.args.value("index", -1).toInt();
    if (row < 0 || index < -1) return false;
    if (!context.args.contains("strip") || !context.args.contains("area")) return offerToolbarMoveChoices(manager, context);
    const auto area = context.args.value("area").toString();
    return manager->moveToolbar(context.window, context.args.value("strip").toString(),
                                area == toolbarAreaNames().first() ? ToolbarArea::Top : ToolbarArea::Bottom, row, index);
}

} // namespace

void registerToolbarMoveCommand(WindowManager* manager)
{
    manager->commands().add({.id = QStringLiteral("window.toolbar.move"),
                             .title = QCoreApplication::translate("WindowSystem", "Move toolbar…"),
                             .category = QStringLiteral("view"),
                             .enabled = [manager](const CommandContext& context) { return manager->model().window(context.window) != nullptr; },
                             .execute = [manager](const CommandContext& context) { return moveToolbar(manager, context); },
                             .arguments = {{QStringLiteral("strip"), CommandArgument::Type::Id,
                                            QCoreApplication::translate("WindowSystem", "Toolbar strip ID to move; asks when omitted.")},
                                           {QStringLiteral("area"), CommandArgument::Type::Text,
                                            QCoreApplication::translate("WindowSystem", "Toolbar area to move to; asks when omitted."),
                                            toolbarAreaNames()},
                                           {QStringLiteral("row"), CommandArgument::Type::Integer,
                                            QCoreApplication::translate("WindowSystem", "Zero-based target row index; defaults to 0.")},
                                           {QStringLiteral("index"), CommandArgument::Type::Integer,
                                            QCoreApplication::translate("WindowSystem", "Position within the row; -1 appends to the end.")}}});
}

} // namespace window_system
