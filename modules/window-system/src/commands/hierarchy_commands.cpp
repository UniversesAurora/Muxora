// SPDX-License-Identifier: MIT
#include "window_manager_p.hpp"
#include <QCoreApplication>

namespace window_system {
namespace {
std::optional<Placement> direction(const QVariantMap &args) {
    if (!args.contains("placement"))
        return Placement::Right;
    const int side = args.value("placement").toInt();
    if (side < int(Placement::Left) || side > int(Placement::Bottom))
        return {};
    return Placement(side);
}
} // namespace
void WindowManager::registerHierarchyCommands() {
    const auto add = [this](QString id, const char *title, std::function<bool(const CommandContext &)> run,
                            std::function<bool(const CommandContext &)> enabled,
                            QVector<CommandArgument> arguments = {}) {
        d->commands.add({.id = std::move(id),
                         .title = QCoreApplication::translate("WindowSystem", title),
                         .category = QStringLiteral("layout"),
                         .enabled = std::move(enabled),
                         .execute = std::move(run),
                         .arguments = std::move(arguments)});
    };
    const CommandArgument argPlacement{
        QStringLiteral("placement"), CommandArgument::Type::Integer,
        QCoreApplication::translate("WindowSystem", "Direction relative to the target: 1 left, 2 right, 3 top, 4 bottom; defaults to 2.")};
    const QVector<CommandArgument> transferArgs{
        {QStringLiteral("targetTab"), CommandArgument::Type::Id,
         QCoreApplication::translate("WindowSystem", "Target tab ID; asks when omitted.")},
        {QStringLiteral("targetPane"), CommandArgument::Type::Id,
         QCoreApplication::translate("WindowSystem", "Target pane ID; defaults to the target tab's active pane.")},
        argPlacement};
    const auto visibleGroup = [this](GroupId id) {
        const auto *group = d->model.group(id);
        return group && group->location != GroupLocation::AutoHide;
    };
    const auto transfer = [this](const CommandContext &context, bool wholeGroup) {
        const auto place = direction(context.args);
        if (!place)
            return false;
        if (context.args.contains("targetTab")) {
            const auto target = context.args.value("targetTab").toUuid();
            const auto pane = context.args.value("targetPane").toUuid();
            if (context.args.contains("targetPane") && pane.isNull())
                return false;
            return wholeGroup ? moveGroupIntoTab(context.group, target, pane, *place)
                              : moveTabIntoTab(context.tab, target, pane, *place);
        }
        // Every pane of every other tab, each in four directions, under its
        // window, group and tab.
        const QStringList directions{QCoreApplication::translate("WindowSystem", "Left of target pane"),
                                     QCoreApplication::translate("WindowSystem", "Right of target pane"),
                                     QCoreApplication::translate("WindowSystem", "Above target pane"),
                                     QCoreApplication::translate("WindowSystem", "Below target pane")};
        CommandChoices choices;
        for (const auto window : d->model.windowOrder()) {
            auto groups = d->model.centralGroups(window);
            groups += d->model.window(window)->edgeGroups;
            for (const auto id : groups) {
                const auto *group = d->model.group(id);
                if (!group || (wholeGroup && id == context.group))
                    continue;
                for (const auto tab : group->tabs) {
                    if (tab == context.tab && !wholeGroup)
                        continue;
                    const auto panes = d->model.panes(tab);
                    for (int paneIndex = 0; paneIndex < panes.size(); ++paneIndex) {
                        QStringList path{windowCaption(window), groupDisplayName(id), d->model.tab(tab)->title};
                        if (panes.size() > 1) {
                            const auto title = d->descriptors.value(panes[paneIndex]).shownTitle();
                            path.append(QCoreApplication::translate("WindowSystem", "Pane %1: %2")
                                            .arg(paneIndex + 1)
                                            .arg(title.isEmpty() ? d->model.tab(tab)->title : title));
                        }
                        for (int index = 0; index < 4; ++index)
                            choices.append({path + QStringList{directions[index]},
                                            {{"targetTab", tab}, {"targetPane", panes[paneIndex]},
                                             {"placement", index + int(Placement::Left)}}});
                    }
                }
            }
        }
        if (choices.isEmpty())
            return false;
        const auto command = wholeGroup ? QStringLiteral("group.moveIntoTab") : QStringLiteral("tab.moveIntoTab");
        offerChoices(context, command, choices);
        return true;
    };
    add(
        "group.convertToTab", QT_TRANSLATE_NOOP("WindowSystem", "Merge all tabs into one tab"),
        [this](const CommandContext &c) {
            const auto place = direction(c.args);
            return place && !convertGroupToTab(c.group, *place).isNull();
        },
        [this, visibleGroup](const CommandContext &c) {
            return visibleGroup(c.group) && d->model.group(c.group)->tabs.size() > 1;
        },
        {argPlacement});
    add(
        "group.moveIntoTab", QT_TRANSLATE_NOOP("WindowSystem", "Merge into another tab's panes…"),
        [transfer](const CommandContext &c) { return transfer(c, true); },
        [this, visibleGroup](const CommandContext &c) {
            if (!visibleGroup(c.group))
                return false;
            for (const auto &tab : d->model.tabs())
                if (d->model.groupForTab(tab.id) != c.group)
                    return true;
            return false;
        },
        transferArgs);
    add(
        "tab.moveIntoTab", QT_TRANSLATE_NOOP("WindowSystem", "Merge into another tab's panes…"),
        [transfer](const CommandContext &c) { return transfer(c, false); },
        [this](const CommandContext &c) { return d->model.tab(c.tab) && d->model.tabs().size() > 1; },
        transferArgs);
    add(
        "tab.convertToGroup", QT_TRANSLATE_NOOP("WindowSystem", "Split panes into tab group"),
        [this](const CommandContext &c) {
            const auto place = direction(c.args);
            return place && !convertTabToGroup(c.tab, *place).isNull();
        },
        [this, visibleGroup](const CommandContext &c) {
            return visibleGroup(c.group) && d->model.panes(c.tab).size() > 1;
        },
        {argPlacement});
    add(
        "pane.extractToTab", QT_TRANSLATE_NOOP("WindowSystem", "Move pane to new tab"),
        [this](const CommandContext &c) { return !extractPaneToTab(c.tab, c.pane).isNull(); },
        [this](const CommandContext &c) {
            return d->model.panes(c.tab).contains(c.pane) && d->model.panes(c.tab).size() > 1;
        });
}
} // namespace window_system
