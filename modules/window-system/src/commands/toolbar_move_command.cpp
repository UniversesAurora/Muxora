// SPDX-License-Identifier: MIT
#include <QCoreApplication>
#include "toolbar_move_command.hpp"
#include "chrome/toolbar_editor.hpp"
#include <window_system/window_manager.hpp>
#include <QMetaType>
#include <QPointer>

namespace window_system {
namespace {

bool integerArgument(const QVariantMap& args, const char* key, int minimum, int& result)
{
    if (!args.contains(key)) return true;
    const auto value = args.value(key);
    bool valid = false;
    const auto candidate = value.toInt(&valid);
    if (!valid || value.metaType().id() == QMetaType::Bool || candidate < minimum
        || value.toDouble() != candidate) return false;
    result = candidate;
    return true;
}

} // namespace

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

bool moveToolbar(WindowManager* manager, const CommandContext& context)
{
    int row = 0, index = -1;
    if (!integerArgument(context.args, "row", 0, row) || !integerArgument(context.args, "index", -1, index)) return false;
    if (!context.args.contains("strip") || !context.args.contains("area")) return offerToolbarMoveChoices(manager, context);
    const auto area = context.args.value("area").toString();
    if (area != "top" && area != "bottom") return false;
    return manager->moveToolbar(context.window, context.args.value("strip").toString(),
                                area == "top" ? ToolbarArea::Top : ToolbarArea::Bottom, row, index);
}

} // namespace

void registerToolbarMoveCommand(WindowManager* manager)
{
    manager->commands().add({"window.toolbar.move", QCoreApplication::translate("WindowSystem", "Move toolbar…"), "view", {},
        [manager](const CommandContext& context) { return manager->model().window(context.window) != nullptr; },
        [manager](const CommandContext& context) { return moveToolbar(manager, context); }});
}

} // namespace window_system
