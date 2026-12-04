// SPDX-License-Identifier: MIT
#include "window_manager_p.hpp"
#include "commands/popup_menu.hpp"
#include <QCoreApplication>
#include <QAction>
#include <QCursor>
#include <QMenu>
#include <cmath>

namespace window_system {
namespace {
std::optional<Placement> direction(const QVariantMap &args) {
    if (!args.contains("placement"))
        return Placement::Right;
    const auto value = args.value("placement");
    bool ok = false;
    const auto number = value.toDouble(&ok);
    if (!ok || value.metaType().id() == QMetaType::Bool || value.metaType().id() == QMetaType::QString ||
        !std::isfinite(number) || std::trunc(number) != number || number < int(Placement::Left) ||
        number > int(Placement::Bottom))
        return {};
    return Placement(int(number));
}
} // namespace
void WindowManager::registerHierarchyCommands() {
    const auto add = [this](QString id, const char *title, std::function<bool(const CommandContext &)> run,
                            std::function<bool(const CommandContext &)> enabled) {
        d->commands.add({std::move(id),
                         QCoreApplication::translate("WindowSystem", title),
                         QStringLiteral("layout"),
                         {},
                         std::move(enabled),
                         std::move(run),
                         {QStringLiteral("layout"), QStringLiteral("hierarchy")}});
    };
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
                            const auto title = d->descriptors.value(panes[paneIndex]).title;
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
        if (d->presentation == Presentation::External) {
            offerChoices(context, command, choices);
            return true;
        }
        auto *menu = new DismissOnlyMenu(windowWidget(context.window));
        menu->setObjectName("HierarchyTargetPicker");
        menu->setAttribute(Qt::WA_DeleteOnClose);
        applyTheme(menu, interfaceTheme());
        const QPointer<WindowManager> self(this);
        for (const auto &[path, arguments] : std::as_const(choices)) {
            QMenu *level = menu;
            for (int depth = 0; depth + 1 < path.size(); ++depth) {
                QMenu *found = nullptr;
                for (auto *action : level->actions())
                    if (action->menu() && action->text() == path.at(depth)) found = action->menu();
                level = found ? found : level->addMenu(path.at(depth));
            }
            auto *action = level->addAction(path.constLast());
            for (auto it = arguments.cbegin(); it != arguments.cend(); ++it) action->setProperty(qPrintable(it.key()), it.value());
            QObject::connect(action, &QAction::triggered, this, [self, context, command, arguments] {
                if (!self)
                    return;
                auto chosen = context;
                chosen.args = arguments;
                self->executeInContext(command, chosen);
            });
        }
        menu->popup(QCursor::pos());
        return true;
    };
    add(
        "group.convertToTab", QT_TRANSLATE_NOOP("WindowSystem", "Convert current tab group to a multi-pane tab"),
        [this](const CommandContext &c) {
            const auto place = direction(c.args);
            return place && !convertGroupToTab(c.group, *place).isNull();
        },
        [this, visibleGroup](const CommandContext &c) {
            return visibleGroup(c.group) && d->model.group(c.group)->tabs.size() > 1;
        });
    add(
        "group.moveIntoTab", QT_TRANSLATE_NOOP("WindowSystem", "Merge current tab group into a selected tab's panes…"),
        [transfer](const CommandContext &c) { return transfer(c, true); },
        [this, visibleGroup](const CommandContext &c) {
            if (!visibleGroup(c.group))
                return false;
            for (const auto &tab : d->model.tabs())
                if (d->model.groupForTab(tab.id) != c.group)
                    return true;
            return false;
        });
    add(
        "tab.moveIntoTab", QT_TRANSLATE_NOOP("WindowSystem", "Merge current tab into another tab's panes…"),
        [transfer](const CommandContext &c) { return transfer(c, false); },
        [this](const CommandContext &c) { return d->model.tab(c.tab) && d->model.tabs().size() > 1; });
    add(
        "tab.convertToGroup", QT_TRANSLATE_NOOP("WindowSystem", "Convert current tab's panes to a separate tab group"),
        [this](const CommandContext &c) {
            const auto place = direction(c.args);
            return place && !convertTabToGroup(c.tab, *place).isNull();
        },
        [this, visibleGroup](const CommandContext &c) {
            return visibleGroup(c.group) && d->model.panes(c.tab).size() > 1;
        });
    add(
        "pane.extractToTab", QT_TRANSLATE_NOOP("WindowSystem", "Extract current pane as a separate tab in this group"),
        [this](const CommandContext &c) { return !extractPaneToTab(c.tab, c.pane).isNull(); },
        [this](const CommandContext &c) {
            return d->model.panes(c.tab).contains(c.pane) && d->model.panes(c.tab).size() > 1;
        });
}
} // namespace window_system
