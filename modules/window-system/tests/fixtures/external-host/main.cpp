// SPDX-License-Identifier: MIT
#include <window_system/window_manager.hpp>
#include <window_system/localization.hpp>
#include <window_system/toolbar_layout.hpp>
#include <window_system/quick_workspace.hpp>
#include <QElapsedTimer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QGuiApplication>
#include <QEvent>
#include <QJsonArray>

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    window_system::TranslationManager translations;
    if (!translations.installLanguage(window_system::UiLanguage::English)) return 120;
    if (QCoreApplication::translate("WindowSystem", "Settings") != QStringLiteral("Settings")) return 121;
    if (!translations.installLanguage(window_system::UiLanguage::SimplifiedChinese)) return 122;
    if (QCoreApplication::translate("WindowSystem", "Settings") != QStringLiteral("设置")) return 123;
    if (!translations.installLanguage(window_system::UiLanguage::English)) return 124;
    // The Qt Quick presentation from the package: a window with host content,
    // and the settings page from the library's compiled QML.
    {
        window_system::WindowManager shown;
        window_system::QuickWorkspace workspace(shown);
        workspace.setContentFactory([](const window_system::TabOptions&, window_system::PaneId) { return new QQuickItem; });
        const auto window = shown.createWindow();
        const auto tab = shown.addTab(window, {"Shown", "contract.text", {}});
        if (tab.isNull()) return 180;
        shown.showWindow(window);
        shown.showSettings(window);
        const auto settings = shown.model().tab(shown.context(window).tab);
        if (!settings || shown.context(window).tab == tab) return 181;
        QElapsedTimer clock; clock.start();
        const auto ready = [&] {
            return workspace.window(window) && workspace.window(window)->isVisible()
                && workspace.content(shown.model().tab(tab)->activePane) && workspace.content(settings->activePane);
        };
        while (!ready() && clock.elapsed() < 10000) QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        if (!ready()) return 182;
        if (workspace.canEditFocusedText(window, QStringLiteral("copy")).has_value()) return 184;
        if (!shown.requestCloseWindow(window)) return 183;
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    // Without a presentation the manager runs the model, commands and
    // notifications for a host that draws the windows itself.
    window_system::WindowManager windows;
    const auto root = windows.createWindow();
    if (!windows.setStatusItemVisible(root, "workspace", false)
        || windows.statusItemVisible(root, "workspace")
        || !windows.setStatusItemVisible(root, "workspace", true)) return 103;
    if (!windows.commands().add({"external.new", "External new content", "Host", {}, {},
        [&windows](const window_system::CommandContext& context) {
            return !windows.addTab(context.window, {"New", "contract.text", {}}, context.group).isNull();
        }}) || !windows.setTabCreationCommands("external.new", {"external.new"})) return 104;
    auto behavior = windows.behavior(); behavior.newTabPosition = window_system::NewTabPosition::Beginning;
    const auto scope = window_system::inputMethodScopeFromKey(QStringLiteral("tab"));
    if (!scope || window_system::inputMethodScopeKey(*scope) != QStringLiteral("tab")) return 125;
    behavior.inputMethodScope = *scope;
    windows.setBehavior(behavior);
    windows.addCommandsToSkipContent({"external.new"});
    if (!windows.settings().setValue("keyboard.commandsToSkipContent", QJsonArray{"external.extra", "-window.new"})
        || !windows.commandsToSkipContent().contains("external.new")
        || !windows.commandsToSkipContent().contains("external.extra")
        || windows.commandsToSkipContent().contains("window.new")
        || !windows.settings().setValue("keyboard.commandsToSkipContent", QJsonArray{})) return 126;
    if (!windows.requestNewTab(root)) return 105;
    QCoreApplication::processEvents();
    const auto firstCreated = windows.context(root).tab;
    if (!windows.requestNewTab(root)) return 106;
    const auto nextCreated = windows.context(root).tab;
    if (windows.model().group(windows.context(root).group)->tabs != QVector<window_system::TabId>{nextCreated, firstCreated}
        || !windows.closeTabs({firstCreated, nextCreated})) return 107;
    behavior.newTabPosition = window_system::NewTabPosition::AfterActive; windows.setBehavior(behavior);
    if (!windows.setTabCreationCommands({}, {})) return 108;
    int menuExecutions = 0;
    if (!windows.commands().add({"external.menu", "External menu action", "Host", {}, {},
        [&menuExecutions](const window_system::CommandContext&) { ++menuExecutions; return true; }, {"tools", "外部宿主"}, 20})) return 80;
    const auto* menuCommand = windows.commands().find("external.menu");
    if (!menuCommand || menuCommand->menuPath != QStringList{"tools", "外部宿主"} || !menuCommand->shortcut.isEmpty()) return 83;
    if (!windows.execute("external.menu", {}, root) || menuExecutions != 1) return 84;
    if (!windows.registerToolbar({"external.tools", "External tools", {"external.menu"}})) return 160;
    if (!windows.updateToolbar({"external.tools", "Updated tools", {"external.menu"}})
        || windows.toolbars().constLast().title != "Updated tools") return 161;
    if (!windows.registerStatusItem({"external.status", "Ready", "External provider"}) ||
        !windows.setStatusItemText("external.status", "Updated") ||
        !windows.statusItemIds().contains("external.status") ||
        !windows.setStatusItemVisible(root, "external.status", false))
        return 162;
    window_system::Command extension{
        "external.context", "Context action", "Host", {}, {}, [](const window_system::CommandContext &) {
            return true;
        }};
    extension.contextMenus = {{window_system::ContextMenuTarget::Pane, {"External"}, "contract.text", 10}};
    if (!windows.commands().add(extension) ||
        windows.commands().find("external.context")->contextMenus.size() != 1 ||
        !windows.commands().remove("external.context") || !windows.removeToolbar("external.tools") ||
        !windows.removeStatusItem("external.status"))
        return 163;
    const auto tab = windows.addTab(root, {"External content", "contract.text", {}});
    if (tab.isNull()) return 1;
    const auto pane = windows.model().tab(tab)->activePane;
    if (!windows.setTabColor(tab, "red") || windows.setTabColor(tab, "missing")) return 110;
    const auto alpha = windows.addTab(root, {"Alpha", "contract.text", {}});
    const auto omega = windows.addTab(root, {"Omega", "contract.text", {}});
    const auto originalGroup = windows.model().groupForTab(tab);
    if (alpha.isNull() || omega.isNull() || !windows.sortTabs(originalGroup, window_system::TabSortOrder::AlphabeticalAscending)
        || windows.model().group(originalGroup)->tabs != QVector<window_system::TabId>{alpha, tab, omega}) return 111;
    if (!windows.setTabSticky(omega, true) || !windows.isTabSticky(omega)
        || windows.model().group(originalGroup)->tabs.first() != omega || windows.model().group(originalGroup)->stickyTabs != 1
        || !windows.setTabSticky(omega, false) || windows.isTabSticky(omega)) return 195;
    const auto staging = windows.createWindow();
    if (!windows.moveGroupToWindow(originalGroup, staging) || windows.model().tab(tab)->activePane != pane
        || windows.model().group(originalGroup)->windowId != staging
        || !windows.moveGroupToWindow(originalGroup, root) || windows.model().groupForTab(tab) != originalGroup
        || !windows.requestCloseWindow(staging) || !windows.closeTabs({alpha, omega})) return 112;
    if (windows.model().tab(tab)->colorId != "red" || !windows.setTabColor(tab, {})) return 113;
    const auto splitTab = windows.addTabToNewGroup(root,
        {"Atomic group", "contract.text", {}}, originalGroup, window_system::Placement::Right);
    if (splitTab.isNull() || windows.model().group(originalGroup)->activeTab != tab) return 150;
    const auto splitGroup = windows.model().groupForTab(splitTab);
    if (!windows.moveGroupToEdge(splitGroup, root, window_system::Edge::Left, true)
        || !windows.swapGroups(splitGroup, originalGroup)
        || windows.model().group(originalGroup)->location != window_system::GroupLocation::Pinned
        || windows.model().tab(tab)->activePane != pane) return 151;
    if (!windows.swapGroups(splitGroup, originalGroup) || !windows.mergeGroups(splitGroup, originalGroup)
        || windows.model().group(splitGroup) || windows.model().groupForTab(splitTab) != originalGroup
        || !windows.closeTab(splitTab) || windows.model().tab(tab)->activePane != pane) return 152;
    if (windows.tabAppearance().showSidebarIcons || windows.tabAppearance().showSidebarNumbers) return 153;
    const auto originalAppearance = windows.tabAppearance();
    if (originalAppearance.minimumTabWidth != window_system::defaultMinimumTabWidth
        || originalAppearance.maximumStickyTabWidth != window_system::defaultMaximumStickyTabWidth
        || originalAppearance.clipSidebarTitles
        || originalAppearance.maximumSidebarTitleWidth != window_system::defaultTabTitleWidth) return 192;
    auto sizedAppearance = originalAppearance;
    sizedAppearance.minimumTabWidth = 140; sizedAppearance.maximumStickyTabWidth = 220;
    if (!windows.setTabAppearance(sizedAppearance) || windows.tabAppearance().minimumTabWidth != 140
        || windows.tabAppearance().maximumStickyTabWidth != 220 || windows.tabAppearance().clipSidebarTitles
        || windows.tabAppearance().maximumSidebarTitleWidth != window_system::defaultTabTitleWidth) return 190;
    auto invalidAppearance = sizedAppearance;
    invalidAppearance.minimumTabWidth = window_system::maximumTabWidthLimit + 1;
    if (windows.setTabAppearance(invalidAppearance) || windows.tabAppearance() != sizedAppearance
        || !windows.setTabAppearance(originalAppearance)) return 191;
    sizedAppearance.clipSidebarTitles = true; sizedAppearance.maximumSidebarTitleWidth = 109;
    if (!windows.setTabAppearance(sizedAppearance) || !windows.tabAppearance().clipSidebarTitles
        || windows.tabAppearance().maximumSidebarTitleWidth != 109
        || windows.tabAppearance().minimumTabWidth != 140
        || windows.tabAppearance().maximumStickyTabWidth != 220) return 193;
    invalidAppearance = sizedAppearance;
    invalidAppearance.maximumSidebarTitleWidth = window_system::minimumTabTitleWidth - 1;
    if (windows.setTabAppearance(invalidAppearance) || windows.tabAppearance() != sizedAppearance
        || !windows.setTabAppearance(originalAppearance)) return 194;
    if (!windows.setTabTopBarSharing(tab, window_system::PaneBarSharing::PerPane)
        || !windows.setTabBottomBarSharing(tab, window_system::PaneBarSharing::Shared)
        || !windows.setTabBarsVisible(root, false) || windows.tabBarsVisible(root)
        || !windows.execute("window.tabBars.toggle", {}, root) || !windows.tabBarsVisible(root)) return 13;
    if (!windows.setSideBarsVisible(root, false) || windows.sideBarsVisible(root)
        || !windows.execute("window.sideBars.toggle", {}, root) || !windows.sideBarsVisible(root)) return 14;
    const auto floating = windows.detachTab(tab);
    if (floating.isNull() || !windows.promoteWindow(floating)) return 2;
    if (!windows.demoteWindow(floating, root)) return 3;
    if (!windows.moveTabToEdgeBar(tab, root, window_system::Edge::Right, 0)) return 7;
    if (windows.model().tabForPane(pane) != tab || windows.model().autoHiddenTabs(root, window_system::Edge::Right)
        != QVector<window_system::TabId>{tab}) return 8;
    if (windows.peekSize(tab, window_system::Edge::Right) != QSize(270, 380)
        || !windows.setPeekSize(tab, window_system::Edge::Right, QSize(360, 210))
        || !windows.execute("tab.peek.setSize", {{"tab", tab}, {"width", 420}, {"height", 240}}, root)
        || windows.peekSize(tab, window_system::Edge::Right) != QSize(420, 240)
        || windows.setPeekSize(tab, window_system::Edge::Right, QSize(0, 0))) return 95;
    if (!windows.setPeekSize(tab, window_system::Edge::Left, QSize(430, 260))
        || windows.peekSize(tab, window_system::Edge::Right) != QSize(430, 260)
        || !windows.setPeekSizePolicy(tab, window_system::Edge::Top, {510, std::nullopt})
        || windows.peekSizePolicy(tab, window_system::Edge::Bottom).width != std::optional<int>(510)
        || windows.peekSizePolicy(tab, window_system::Edge::Bottom).height.has_value()) return 109;
    const auto secondFloating = windows.createWindow(window_system::WindowKind::Floating, {}, root);
    const auto secondTab = windows.addTab(secondFloating, {"Second", "contract.text", {}});
    if (secondTab.isNull()) return 9;
    if (!windows.moveAllTabsToEdgeBar(secondFloating, root, window_system::Edge::Right, 0)) return 10;
    if (windows.model().autoHiddenTabs(root, window_system::Edge::Right) != QVector<window_system::TabId>{secondTab, tab}
        || windows.model().tabForPane(pane) != tab) return 11;
    const auto secondPane = windows.model().tab(secondTab)->activePane;
    if (!windows.movePane(secondTab, secondPane, tab)
        || windows.model().tab(secondTab) || windows.model().tabForPane(secondPane) != tab
        || !windows.swapPanes(tab, pane, secondPane)) return 15;
    const auto movementTarget = windows.createWindow();
    if (!windows.movePaneToWindow(tab, secondPane, movementTarget)
        || windows.model().tabForPane(secondPane) == tab
        || !windows.execute("workspace.moveTabToWindow", {{"targetWindow", root}}, movementTarget)) return 16;
    if (!windows.requestCloseWindow(movementTarget)) return 17;
    if (!windows.model().validate()) return 4;
    const auto saved = windows.saveLayout();
    const auto stateBeforeRestore = windows.model().stateId();
    if (!windows.restoreLayout(saved) || windows.model().tabForPane(pane).isNull()
        || windows.model().tabForPane(secondPane).isNull()
        || windows.paneOptions(pane).contentType != "contract.text") return 92;
    // Restoring installs new records even when the content is identical.
    if (windows.model().stateId() == 0 || windows.model().stateId() == stateBeforeRestore) return 97;
    // Split nodes resolve to the layout tree that holds them.
    if (windows.model().ownerOfNode(QUuid::createUuid())) return 98;
    using NodeOwner = window_system::LayoutModel::NodeOwner;
    for (const auto& record : windows.model().windows())
        if (record.central && !record.central->isLeaf()) {
            const auto owner = windows.model().ownerOfNode(record.central->id);
            if (!owner || owner->kind != NodeOwner::Kind::Central || owner->owner != record.id) return 99;
        }
    for (const auto& record : windows.model().tabs())
        if (record.panes && !record.panes->isLeaf()) {
            const auto owner = windows.model().ownerOfNode(record.panes->id);
            if (!owner || owner->kind != NodeOwner::Kind::Tab || owner->owner != record.id) return 99;
        }
    auto toolbarLayout = [](const QJsonObject& snapshot, window_system::WindowId id) {
        for (const auto& entry : snapshot.value("windows").toArray()) {
            const auto object = entry.toObject();
            if (object.value("id").toString() == id.toString(QUuid::WithoutBraces)) return object.value("strips").toObject();
        }
        return QJsonObject{};
    };
    if (toolbarLayout(windows.saveLayout(), root) != toolbarLayout(saved, root)) return 94;
    if (windows.peekSize(tab, window_system::Edge::Right) != QSize(430, 260)
        || windows.peekSizePolicy(tab, window_system::Edge::Bottom).width != std::optional<int>(510)
        || !windows.resetPeekSize(tab, window_system::Edge::Right)
        || windows.peekSize(tab, window_system::Edge::Right) != QSize(270, 380)
        || windows.peekSizePolicy(tab, window_system::Edge::Top).width != std::optional<int>(510)) return 96;
    {
        const auto conversionWindow = windows.createWindow();
        const auto firstTab = windows.addTab(conversionWindow, {"First", "contract.text", {}});
        const auto secondTab = windows.addTab(conversionWindow, {"Second", "contract.text", {}});
        const auto firstPane = windows.model().tab(firstTab)->activePane;
        const auto secondPane = windows.model().tab(secondTab)->activePane;
        const auto collapsed = windows.convertGroupToTab(windows.model().groupForTab(firstTab));
        if (collapsed.isNull() || windows.model().panes(collapsed) != QVector<window_system::PaneId>{firstPane, secondPane}) return 170;
        const auto expanded = windows.convertTabToGroup(collapsed);
        if (expanded.isNull() || windows.model().group(expanded)->tabs.size() != 2) return 171;
        const auto target = windows.model().tabForPane(secondPane);
        if (!windows.moveTabIntoTab(windows.model().tabForPane(firstPane), target, secondPane)
            || windows.model().tabForPane(firstPane) != target
            || windows.extractPaneToTab(target, firstPane).isNull()) return 172;
        const auto thirdTab = windows.addTabToNewGroup(conversionWindow,
            {"Third", "contract.text", {}}, expanded, window_system::Placement::Right);
        if (thirdTab.isNull()) return 173;
        const auto thirdPane = windows.model().tab(thirdTab)->activePane;
        if (!windows.moveGroupIntoTab(windows.model().groupForTab(thirdTab), target, secondPane)
            || windows.model().tabForPane(thirdPane) != target
            || !windows.model().validate() || !windows.requestCloseWindow(conversionWindow)) return 173;
    }
    if (!windows.requestCloseWindow(root)) return 5;
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    return windows.model().windows().isEmpty() ? 0 : 6;
}
