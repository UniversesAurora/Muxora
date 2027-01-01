// SPDX-License-Identifier: MIT
#include <QCoreApplication>
#include "window_manager_p.hpp"
#include "commands/menu_definition.hpp"
#include "commands/tab_presentation_commands.hpp"
#include "style/tab_appearance_p.hpp"
#include "dialogs.hpp"
#include <QPointer>

namespace window_system {
namespace {
}
QVector<QPair<QStringList, QVariantMap>> tabColorChoices(const WindowManager* manager, const QString& reset)
{
    QVector<QPair<QStringList, QVariantMap>> choices{{{reset}, {{"color", QString()}}}};
    for (const auto& preset : manager->tabAppearance().colors) choices.append({{tabColorDisplayName(preset)}, {{"color", preset.id}}});
    return choices;
}
void WindowManager::registerTabGroupCommands()
{
    const auto add = [this](QString id, QString title,
        std::function<bool(const CommandContext&)> run, std::function<bool(const CommandContext&)> enabled = {},
        QVector<CommandArgument> arguments = {}) {
        d->commands.add({.id = std::move(id), .title = std::move(title), .category = QStringLiteral("layout"),
                         .enabled = std::move(enabled), .execute = std::move(run), .arguments = std::move(arguments)});
    };
    const CommandArgument argTargetGroup{QStringLiteral("targetGroup"), CommandArgument::Type::Id,
        QCoreApplication::translate("WindowSystem", "Target tab group ID; asks when omitted.")};
    const auto visible = [this](const CommandContext& c) {
        const auto* group = d->model.group(c.group); return group && group->location != GroupLocation::AutoHide;
    };
    const auto hasTarget = [this, visible](const CommandContext& c) {
        if (!visible(c)) return false;
        for (const auto& group : d->model.groups())
            if (group.id != c.group && group.location != GroupLocation::AutoHide) return true;
        return false;
    };
    const auto hasWindow = [this, visible](const CommandContext& c) {
        return visible(c) && d->model.windowOrder().size() > 1;
    };
    const auto sortable = [this](const CommandContext& c) {
        const auto* group = d->model.group(c.group);
        return group && group->location != GroupLocation::AutoHide;
    };
    add("tab.color.set", QCoreApplication::translate("WindowSystem", "Tab color…"), [this](const CommandContext& c) {
        if (c.args.contains("color")) return setTabColor(c.tab, c.args.value("color").toString());
        offerChoices(c, "tab.color.set", tabColorChoices(this, QCoreApplication::translate("WindowSystem", "Default color")));
        return true;
    }, [this](const CommandContext& c) { return d->model.tab(c.tab); },
        {{QStringLiteral("color"), CommandArgument::Type::Id,
          QCoreApplication::translate("WindowSystem", "Tab color preset ID (empty for default); asks when omitted.")}});
    const char* sortIds[] = {"alphabeticalAscending", "alphabeticalDescending", "openedAscending", "openedDescending", "visitedAscending", "visitedDescending"};
    const char* sortTitles[] = {QT_TRANSLATE_NOOP("WindowSystem", "Name: A to Z"), QT_TRANSLATE_NOOP("WindowSystem", "Name: Z to A"),
        QT_TRANSLATE_NOOP("WindowSystem", "Opened: oldest first"), QT_TRANSLATE_NOOP("WindowSystem", "Opened: newest first"),
        QT_TRANSLATE_NOOP("WindowSystem", "Visited: least recent first"), QT_TRANSLATE_NOOP("WindowSystem", "Visited: most recent first")};
    for (int i = 0; i < 6; ++i)
        add(QStringLiteral("group.sort.") + sortIds[i], QCoreApplication::translate("WindowSystem", sortTitles[i]),
            [this, i](const CommandContext& c) { return sortTabs(c.group, TabSortOrder(i)); }, sortable);
    add("group.rename", QCoreApplication::translate("WindowSystem", "Rename tab group…"), [this](const CommandContext& c) {
        if (!d->model.group(c.group)) return false;
        if (c.args.contains("name")) {
            return renameGroup(c.group, c.args.value("name").toString());
        }
        const QPointer<WindowManager> owner(this);
        const auto group = c.group;
        return askForText(*this, c.window, QStringLiteral("RenameGroupDialog"), QCoreApplication::translate("WindowSystem", "Rename tab group…"),
            QCoreApplication::translate("WindowSystem", "Tab group name (empty for none)"), d->model.group(group)->name,
            [owner, group] { return owner && owner->model().group(group); },
            [owner, group](const QString& name) { if (owner) owner->renameGroup(group, name); });
    }, [this](const CommandContext& c) { return d->model.group(c.group); },
        {{QStringLiteral("name"), CommandArgument::Type::Text,
          QCoreApplication::translate("WindowSystem", "New tab group name (empty for none); asks when omitted.")}});
    add("group.close", QCoreApplication::translate("WindowSystem", "Close tab group"), [this](const CommandContext& c) { return closeGroup(c.group); },
        [this](const CommandContext& c) { return d->model.group(c.group); });
    // A target named in the arguments, with the side to move to; without
    // one the command offers every target instead.
    const auto chosenTarget = [](const CommandContext& c, bool choosePlacement) -> std::optional<QPair<GroupId, Placement>> {
        Placement placement = choosePlacement ? Placement::Right : Placement::Center;
        if (choosePlacement && c.args.contains("placement")) {
            placement = Placement(c.args.value("placement").toInt());
            if (placement < Placement::Left || placement > Placement::Bottom) return std::nullopt;
        }
        return QPair{c.args.value("targetGroup").toUuid(), placement};
    };
    // The target groups by window, with the side to move to when it is
    // chosen too.
    const auto offerTargets = [this](const CommandContext& c, const QString& command, bool choosePlacement) {
        const QStringList sides{QCoreApplication::translate("WindowSystem", "Left"), QCoreApplication::translate("WindowSystem", "Right"),
            QCoreApplication::translate("WindowSystem", "Above"), QCoreApplication::translate("WindowSystem", "Below")};
        CommandChoices choices;
        for (const auto windowId : d->model.windowOrder()) {
            const auto* window = d->model.window(windowId);
            if (!window) continue;
            auto order = d->model.centralGroups(windowId); order += window->edgeGroups;
            for (const auto id : order) {
                const auto* group = d->model.group(id);
                if (!group || id == c.group || group->location == GroupLocation::AutoHide) continue;
                const QStringList path{windowCaption(windowId), groupDisplayName(id)
                    + QCoreApplication::translate("WindowSystem", "(%n tabs)", nullptr, int(group->tabs.size()))};
                if (!choosePlacement) { choices.append({path, {{"targetGroup", id}}}); continue; }
                for (int side = 0; side < 4; ++side)
                    choices.append({path + QStringList{sides.at(side)}, {{"targetGroup", id}, {"placement", side + int(Placement::Left)}}});
            }
        }
        offerChoices(c, command, choices);
        return !choices.isEmpty();
    };
    // Whole titles per direction, ordered left, right, up, down; joining
    // translated fragments would fix one language's word order.
    struct GroupTitles { const char* swap[4]; const char* merge[4]; const char* move[4]; const char* pin[4]; const char* hide[4]; };
    static constexpr GroupTitles groupTitles{
        {QT_TRANSLATE_NOOP("WindowSystem", "Swap tab group left"), QT_TRANSLATE_NOOP("WindowSystem", "Swap tab group right"), QT_TRANSLATE_NOOP("WindowSystem", "Swap tab group up"), QT_TRANSLATE_NOOP("WindowSystem", "Swap tab group down")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Merge into left tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Merge into right tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Merge into upper tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Merge into lower tab group")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Move tab group left"), QT_TRANSLATE_NOOP("WindowSystem", "Move tab group right"), QT_TRANSLATE_NOOP("WindowSystem", "Move tab group up"), QT_TRANSLATE_NOOP("WindowSystem", "Move tab group down")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Pin tab group to left sidebar"), QT_TRANSLATE_NOOP("WindowSystem", "Pin tab group to right sidebar"), QT_TRANSLATE_NOOP("WindowSystem", "Pin tab group to top sidebar"), QT_TRANSLATE_NOOP("WindowSystem", "Pin tab group to bottom sidebar")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Auto-hide tab group on left sidebar"), QT_TRANSLATE_NOOP("WindowSystem", "Auto-hide tab group on right sidebar"), QT_TRANSLATE_NOOP("WindowSystem", "Auto-hide tab group on top sidebar"), QT_TRANSLATE_NOOP("WindowSystem", "Auto-hide tab group on bottom sidebar")}};
    struct Direction { const char* id; Placement direction; };
    const Direction directions[] = {{"left", Placement::Left}, {"right", Placement::Right}, {"up", Placement::Top}, {"down", Placement::Bottom}};
    for (int index = 0; index < 4; ++index) {
        const auto& direction = directions[index];
        const auto title = [index](const char* const (&titles)[4]) { return QCoreApplication::translate("WindowSystem", titles[index]); };
        add(QStringLiteral("group.swap.") + direction.id, title(groupTitles.swap),
            [this, direction](const CommandContext& c) { return swapGroupDirection(c.group, direction.direction); },
            [this, direction](const CommandContext& c) { return !adjacentVisibleGroup(c.group, direction.direction).isNull(); });
        add(QStringLiteral("group.merge.") + direction.id, title(groupTitles.merge),
            [this, direction](const CommandContext& c) { return mergeGroupDirection(c.group, direction.direction); },
            [this, direction](const CommandContext& c) { return !adjacentVisibleGroup(c.group, direction.direction).isNull(); });
        add(QStringLiteral("group.move.") + direction.id, title(groupTitles.move),
            [this, direction](const CommandContext& c) { return moveGroupToAdjacentGroup(c.group, direction.direction); },
            [this, direction](const CommandContext& c) { return !adjacentVisibleGroup(c.group, direction.direction, true).isNull(); });
        const Edge edge = direction.direction == Placement::Left ? Edge::Left : direction.direction == Placement::Right ? Edge::Right
            : direction.direction == Placement::Top ? Edge::Top : Edge::Bottom;
        add(QStringLiteral("group.moveEdge.") + direction.id, title(groupTitles.pin),
            [this, edge](const CommandContext& c) { return moveGroupToEdge(c.group, c.window, edge, true); }, visible);
        add(QStringLiteral("group.hideEdge.") + direction.id, title(groupTitles.hide),
            [this, edge](const CommandContext& c) { return moveGroupToEdge(c.group, c.window, edge, false); }, visible);
    }
    const auto offering = [](const CommandContext& c) { return !c.args.contains("targetGroup"); };
    add("group.swap", QCoreApplication::translate("WindowSystem", "Swap with another tab group…"), [this, chosenTarget, offerTargets, offering](const CommandContext& c) {
        if (offering(c)) return offerTargets(c, "group.swap", false);
        const auto target = chosenTarget(c, false);
        return target && swapGroups(c.group, target->first);
    }, hasTarget, {argTargetGroup});
    add("group.merge", QCoreApplication::translate("WindowSystem", "Merge into another tab group…"), [this, chosenTarget, offerTargets, offering](const CommandContext& c) {
        if (offering(c)) return offerTargets(c, "group.merge", false);
        const int insertionIndex = c.args.value("insertionIndex", -1).toInt();
        const auto target = chosenTarget(c, false);
        return target && insertionIndex >= -1 && mergeGroups(c.group, target->first, insertionIndex);
    }, hasTarget,
        {argTargetGroup,
         {QStringLiteral("insertionIndex"), CommandArgument::Type::Integer,
          QCoreApplication::translate("WindowSystem", "Insertion index in the target group; -1 appends to the end.")}});
    add("group.moveToGroup", QCoreApplication::translate("WindowSystem", "Move beside another tab group…"), [this, chosenTarget, offerTargets, offering](const CommandContext& c) {
        if (offering(c)) return offerTargets(c, "group.moveToGroup", true);
        const auto target = chosenTarget(c, true);
        return target && moveGroup(c.group, target->first, target->second);
    }, hasTarget,
        {argTargetGroup,
         {QStringLiteral("placement"), CommandArgument::Type::Integer,
          QCoreApplication::translate("WindowSystem", "Direction relative to the target: 1 left, 2 right, 3 top, 4 bottom; defaults to 2.")}});
    for (bool forward : {false, true})
        add(forward ? "group.moveWindow.next" : "group.moveWindow.previous", forward ? QCoreApplication::translate("WindowSystem", "Move tab group to next window") : QCoreApplication::translate("WindowSystem", "Move tab group to previous window"),
            [this, forward](const CommandContext& c) { return moveGroupToWindowCycle(c.group, forward); }, hasWindow);
    add("group.moveWindow", QCoreApplication::translate("WindowSystem", "Move tab group to another window…"), [this](const CommandContext& c) {
        if (c.args.contains("targetWindow")) return moveGroupToWindow(c.group, c.args.value("targetWindow").toUuid());
        CommandChoices choices;
        for (const auto id : d->model.windowOrder()) if (id != c.window) choices.append({{windowCaption(id)}, {{"targetWindow", id}}});
        offerChoices(c, "group.moveWindow", choices);
        return !choices.isEmpty();
    }, hasWindow,
        {{QStringLiteral("targetWindow"), CommandArgument::Type::Id,
          QCoreApplication::translate("WindowSystem", "Target window ID; asks when omitted.")}});
    for (const bool floating : {true, false})
        add(floating ? "group.detachFloating" : "group.detachWorkbench", floating ? QCoreApplication::translate("WindowSystem", "Move tab group to floating window") : QCoreApplication::translate("WindowSystem", "Move tab group to new window"),
            [this, floating](const CommandContext& c) {
                return !detachGroup(c.group, floating ? WindowKind::Floating : WindowKind::Workbench).isNull();
            }, visible);
}
} // namespace window_system
