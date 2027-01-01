// SPDX-License-Identifier: MIT
#include <QCoreApplication>
#include "tab_presentation_commands.hpp"
#include "menu_description.hpp"
#include "style/tab_appearance_p.hpp"
#include <window_system/window_manager.hpp>
#include <QPointer>

namespace window_system {
void registerTabPresentationCommands(WindowManager* manager)
{
    const QPointer<WindowManager> retained(manager);
    const CommandArgument argVisible{QStringLiteral("visible"), CommandArgument::Type::Boolean,
        QCoreApplication::translate("WindowSystem", "Whether this option is enabled; toggles when omitted.")};
    const auto registerFlag = [manager, retained, argVisible](const char* id, const QString& title, bool TabAppearance::*field) {
        manager->commands().add({.id = QString::fromLatin1(id), .title = title, .category = QStringLiteral("view"),
            .enabled = [retained, field](const CommandContext&) {
                if (!retained) return false;
                const auto appearance = retained->tabAppearance();
                if (field == &TabAppearance::showAllRows) return appearance.multiline;
                if (field == &TabAppearance::wheelExpandRows) return appearance.multiline && !appearance.showAllRows;
                return true;
            },
            .execute = [retained, field](const CommandContext& context) {
                if (!retained) return false;
                auto next = retained->tabAppearance();
                // Wheel expansion only applies to several rows but keeps its
                // value while they are off, so turning them on restores it.
                next.*field = context.args.contains("visible") ? context.args.value("visible").toBool() : !(next.*field);
                return retained->setTabAppearance(next);
            },
            .arguments = {argVisible}});
    };
    registerFlag("presentation.toggleIcons", QCoreApplication::translate("WindowSystem", "Show tab icons"), &TabAppearance::showIcons);
    registerFlag("presentation.toggleNewTabButton", QCoreApplication::translate("WindowSystem", "Show new tab button"), &TabAppearance::showNewTabButton);
    registerFlag("presentation.toggleNumbers", QCoreApplication::translate("WindowSystem", "Show tab numbers"), &TabAppearance::showNumbers);
    registerFlag("presentation.toggleSidebarIcons", QCoreApplication::translate("WindowSystem", "Show sidebar tab icons"), &TabAppearance::showSidebarIcons);
    registerFlag("presentation.toggleSidebarNumbers", QCoreApplication::translate("WindowSystem", "Show sidebar tab numbers"), &TabAppearance::showSidebarNumbers);
    registerFlag("presentation.toggleSidebarTitleClipping", QCoreApplication::translate("WindowSystem", "Clip long sidebar titles"), &TabAppearance::clipSidebarTitles);
    registerFlag("presentation.toggleMultiline", QCoreApplication::translate("WindowSystem", "Show tabs in multiple rows"), &TabAppearance::multiline);
    registerFlag("presentation.toggleAllRows", QCoreApplication::translate("WindowSystem", "Always show all tab rows"), &TabAppearance::showAllRows);
    registerFlag("presentation.toggleWheelExpandRows", QCoreApplication::translate("WindowSystem", "Expand tab rows with mouse wheel"), &TabAppearance::wheelExpandRows);
    for (const bool pinned : {false, true}) manager->commands().add({
        .id = pinned ? QStringLiteral("presentation.setPinnedPlacement") : QStringLiteral("presentation.setCentralPlacement"),
        .title = pinned ? QCoreApplication::translate("WindowSystem", "Pinned sidebar tab position") : QCoreApplication::translate("WindowSystem", "Central tab bar position"),
        .category = QStringLiteral("view"),
        .execute = [retained, pinned](const CommandContext& context) {
            if (!retained) return false;
            const auto position = tabBarPlacementNames().indexOf(context.args.value("position").toString());
            auto next = retained->tabAppearance();
            (pinned ? next.pinnedPlacement : next.centralPlacement) = TabBarPlacement(position);
            return retained->setTabAppearance(next);
        },
        .arguments = {{QStringLiteral("position"), CommandArgument::Type::Text,
                       QCoreApplication::translate("WindowSystem", "Side where the tab bar is placed."),
                       tabBarPlacementNames(), true}}});
    manager->commands().add({.id = QStringLiteral("presentation.setRowExpansion"),
        .title = QCoreApplication::translate("WindowSystem", "Expanded tab rows"),
        .category = QStringLiteral("view"),
        .enabled = [retained](const CommandContext&) {
            if (!retained) return false;
            const auto appearance = retained->tabAppearance();
            const auto horizontal = [](TabBarPlacement place) { return place == TabBarPlacement::Top || place == TabBarPlacement::Bottom; };
            return (horizontal(appearance.centralPlacement) || horizontal(appearance.pinnedPlacement))
                && appearance.multiline;
        },
        .execute = [retained](const CommandContext& context) {
            if (!retained) return false;
            const auto mode = tabRowExpansionNames().indexOf(context.args.value("mode").toString());
            auto next = retained->tabAppearance(); next.rowExpansion = TabRowExpansion(mode);
            return retained->setTabAppearance(next);
        },
        .arguments = {{QStringLiteral("mode"), CommandArgument::Type::Text,
                       QCoreApplication::translate("WindowSystem", "How collapsed tab rows expand."),
                       tabRowExpansionNames(), true}}});
}

} // namespace window_system
