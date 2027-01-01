#include <QCoreApplication>
#include "window_manager_p.hpp"
#include "style/tab_appearance_p.hpp"
#include "tab_presentation_commands.hpp"
#include "interface_appearance_commands.hpp"
#include <window_system/window_manager.hpp>
#include "chrome/toolbar_editor.hpp"
#include "commands/command_dialogs.hpp"
#include "commands/menu_definition.hpp"
#include "commands/peek_size_command.hpp"
#include "commands/toolbar_move_command.hpp"
#include <QPointer>
#include <algorithm>
#include <limits>

namespace window_system {
bool keepStickyTabOnKeyboardClose(WindowManager& manager, TabId tab)
{
    const auto& model = manager.model();
    if (!model.isTabSticky(tab) || !guardsShortcut(manager.tabAppearance().preventStickyClose)) return false;
    const auto groupId = model.groupForTab(tab);
    const auto* group = model.group(groupId);
    QVector<TabId> candidates = group ? group->tabs.mid(group->stickyTabs) : QVector<TabId>{};
    if (group)
        for (const auto other : model.orderedTabs(group->windowId)) {
            const auto* owner = model.group(model.groupForTab(other));
            if (owner && owner->id != groupId && owner->location != GroupLocation::AutoHide && !model.isTabSticky(other))
                candidates << other;
        }
    if (!candidates.isEmpty()) manager.activateTab(candidates.first());
    return true;
}

void WindowManager::registerWindowCommands()
{
    registerTabPresentationCommands(this);
    registerInterfaceAppearanceCommands(this);
    struct Button { QString icon, label; };
    const QHash<QString, Button> buttons{
        {"workbench.showCommandPalette", {"search", QCoreApplication::translate("WindowSystem", "Commands")}},
        {"window.settings", {"settings", {}}},
        {"pane.split.right", {"splitRight", QCoreApplication::translate("WindowSystem", "Split right")}},
        {"pane.split.down", {"splitDown", QCoreApplication::translate("WindowSystem", "Split down")}}};
    auto add = [this, &buttons](QString id, QString title, QString category, const QKeySequence& shortcut,
                      std::function<bool(const CommandContext&)> handler,
                      std::function<bool(const CommandContext&)> enabled = {}, QString alternate = {},
                      QVector<CommandArgument> arguments = {}) {
        const auto button = buttons.value(id);
        d->commands.add({.id = std::move(id), .title = std::move(title), .category = std::move(category), .shortcut = shortcut,
                         .enabled = std::move(enabled), .execute = std::move(handler), .alternate = std::move(alternate),
                         .icon = button.icon, .label = button.label, .arguments = std::move(arguments)});
    };
    using ArgType = CommandArgument::Type;
    const CommandArgument argTab{QStringLiteral("tab"), ArgType::Id,
        QCoreApplication::translate("WindowSystem", "Tab ID; defaults to the current tab.")};
    const CommandArgument argPane{QStringLiteral("pane"), ArgType::Id,
        QCoreApplication::translate("WindowSystem", "Pane ID; defaults to the current pane.")};
    const CommandArgument argSource{QStringLiteral("source"), ArgType::Id,
        QCoreApplication::translate("WindowSystem", "Source window ID; defaults to the current window.")};
    const CommandArgument argTargetWindowAsk{QStringLiteral("targetWindow"), ArgType::Id,
        QCoreApplication::translate("WindowSystem", "Target window ID; asks when omitted.")};
    const CommandArgument argTargetWindowRequired{QStringLiteral("targetWindow"), ArgType::Id,
        QCoreApplication::translate("WindowSystem", "Target window ID."), {}, true};
    const CommandArgument argPlacement{QStringLiteral("placement"), ArgType::Integer,
        QCoreApplication::translate("WindowSystem", "Placement relative to the target: 0 center, 1 left, 2 right, 3 top, 4 bottom.")};
    const CommandArgument argEdge{QStringLiteral("edge"), ArgType::Integer,
        QCoreApplication::translate("WindowSystem", "Sidebar edge: 0 left, 1 right, 2 top, 3 bottom.")};
    const CommandArgument argPinned{QStringLiteral("pinned"), ArgType::Boolean,
        QCoreApplication::translate("WindowSystem", "Pin the sidebar instead of auto-hiding.")};
    const CommandArgument argIndex{QStringLiteral("index"), ArgType::Integer,
        QCoreApplication::translate("WindowSystem", "Insertion index; -1 appends to the end.")};
    auto hasTab = [this](const CommandContext& c) { return d->model.tab(c.tab) != nullptr; };
    auto hasWindow = [this](const CommandContext& c) { return d->model.window(c.window) != nullptr; };
    auto hasPane = [this](const CommandContext& c) {
        return d->model.panes(c.args.value("tab", c.tab).toUuid()).contains(c.args.value("pane", c.pane).toUuid());
    };
    // Offers the windows; each runs the command again with its targetWindow.
    const auto offerWindows = [this](const CommandContext& c, const QString& command, const std::function<bool(WindowId)>& eligible) {
        CommandChoices choices;
        for (const auto id : d->model.windowOrder()) if (eligible(id)) choices.append({{windowCaption(id)}, {{"targetWindow", id}}});
        offerChoices(c, command, choices);
        return !choices.isEmpty();
    };
    add("window.tabBars.toggle", QCoreApplication::translate("WindowSystem", "Show tab bars"), "view", QKeySequence("Ctrl+Alt+T"),
        [this](const CommandContext& c) {
            return setTabBarsVisible(c.window, !tabBarsVisible(c.window));
        }, hasWindow);
    add("window.sideBars.toggle", QCoreApplication::translate("WindowSystem", "Show sidebars"), "view", QKeySequence("Ctrl+Alt+B"),
        [this](const CommandContext& c) {
            return setSideBarsVisible(c.window, !sideBarsVisible(c.window));
        }, hasWindow);
    add("window.toolbars.toggle", QCoreApplication::translate("WindowSystem", "Show toolbars"), "view", QKeySequence("Ctrl+Alt+H"),
        [this](const CommandContext& c) { return setToolbarsVisible(c.window, !toolbarsVisible(c.window)); }, hasWindow);
    add("window.statusBar.toggle", QCoreApplication::translate("WindowSystem", "Show status bar"), "view", QKeySequence("Ctrl+Alt+S"),
        [this](const CommandContext& c) { return setStatusBarVisible(c.window, !statusBarVisible(c.window)); }, hasWindow);
    add("window.statusItem.setVisible", QCoreApplication::translate("WindowSystem", "Toggle status bar item"), "view", {},
        [this](const CommandContext& c) {
            const auto id = c.args.value("item").toString();
            if (!statusItemIds().contains(id)) return false;
            return setStatusItemVisible(c.window, id,
                c.args.value("visible", !statusItemVisible(c.window, id)).toBool());
        }, hasWindow, {},
        {{QStringLiteral("item"), ArgType::Id, QCoreApplication::translate("WindowSystem", "Status bar item ID."), {}, true},
         {QStringLiteral("visible"), ArgType::Boolean, QCoreApplication::translate("WindowSystem", "Whether the status bar item is visible; toggles when omitted.")}});
    for (const auto mode : {ViewMode::WindowFullscreen, ViewMode::GroupFullscreen, ViewMode::PaneFullscreen}) {
        const bool group = mode == ViewMode::GroupFullscreen;
        const bool pane = mode == ViewMode::PaneFullscreen;
        const auto id = group ? "window.fullscreen.group" : pane ? "window.fullscreen.pane" : "window.fullscreen.toggle";
        const auto title = group ? QCoreApplication::translate("WindowSystem", "Fullscreen tab group") : pane ? QCoreApplication::translate("WindowSystem", "Fullscreen pane") : QCoreApplication::translate("WindowSystem", "Fullscreen");
        const auto key = group ? "Ctrl+Shift+F11" : pane ? "Shift+F11" : "F11";
        std::function<bool(const CommandContext&)> enabled = hasWindow;
        if (group || pane) enabled = hasTab;
        add(id, title, "view", QKeySequence(key), [this, mode](const CommandContext& c) {
            return setViewMode(c.window, viewMode(c.window) == mode ? ViewMode::Normal : mode);
        }, std::move(enabled));
    }
    add("window.fullscreen.exit", QCoreApplication::translate("WindowSystem", "Exit fullscreen"), "view", QKeySequence(Qt::Key_Escape),
        [this](const CommandContext& c) { return setViewMode(c.window, ViewMode::Normal); },
        [this](const CommandContext& c) { return viewMode(c.window) != ViewMode::Normal; });
    add("window.zen.toggle", QCoreApplication::translate("WindowSystem", "Zen mode"), "view", QKeySequence("Ctrl+K, Z"),
        [this](const CommandContext& c) { return setZenMode(c.window, !zenMode(c.window)); },
        [this, hasWindow, hasTab](const CommandContext& c) {
            return hasWindow(c) && (viewMode(c.window) != ViewMode::Normal
                || behavior().zenFullscreenMode == ViewMode::WindowFullscreen || hasTab(c));
        });
    const QStringList barSharingValues{QStringLiteral("shared"), QStringLiteral("perPane")};
    for (const bool top : {true, false}) {
        add(top ? "tab.topBar.setSharing" : "tab.bottomBar.setSharing",
            top ? QCoreApplication::translate("WindowSystem", "Share top bar across panes") : QCoreApplication::translate("WindowSystem", "Share bottom bar across panes"), "layout", {},
            [this, top, barSharingValues](const CommandContext& c) {
                const auto options = tabOptions(c.tab);
                auto sharing = top ? options.topBarSharing : options.bottomBarSharing;
                if (c.args.contains("sharing")) {
                    sharing = c.args.value("sharing").toString() == barSharingValues.first() ? PaneBarSharing::Shared : PaneBarSharing::PerPane;
                } else sharing = sharing == PaneBarSharing::Shared ? PaneBarSharing::PerPane : PaneBarSharing::Shared;
                return top ? setTabTopBarSharing(c.tab, sharing) : setTabBottomBarSharing(c.tab, sharing);
            }, hasTab, {},
            {{QStringLiteral("sharing"), ArgType::Text,
              QCoreApplication::translate("WindowSystem", "Whether panes share one bar or each keep their own; toggles when omitted."),
              barSharingValues}});
    }
    add("workbench.showCommandPalette", QCoreApplication::translate("WindowSystem", "Command palette"), "view", QKeySequence("Ctrl+Shift+P"),
        [this](const CommandContext& c) { showCommandPalette(c.window); return true; });
    add("window.select", QCoreApplication::translate("WindowSystem", "Switch window…"), "window", QKeySequence("Ctrl+Alt+W"),
        [this](const CommandContext& c) { showWindowSelector(c.window); return true; });
    add("window.activate", QCoreApplication::translate("WindowSystem", "Activate window"), "window", {},
        [this](const CommandContext& c) { return activateWindow(c.args.value("targetWindow").toUuid()); },
        [this](const CommandContext& c) { return d->model.window(c.args.value("targetWindow").toUuid()) != nullptr; }, {},
        {{QStringLiteral("targetWindow"), ArgType::Id, QCoreApplication::translate("WindowSystem", "Window ID to activate."), {}, true}});
    add("window.settings", QCoreApplication::translate("WindowSystem", "Settings"), "tools", QKeySequence("Ctrl+,"),
        [this](const CommandContext& c) { showSettings(c.window); return true; });
    add("preferences.openKeyboardShortcuts", QCoreApplication::translate("WindowSystem", "Keyboard shortcuts"), "tools", QKeySequence("Ctrl+K, Ctrl+S"),
        [this](const CommandContext& c) { openShortcutEditor(this, c.window); return true; });
    registerToolbarMoveCommand(this);
    registerPeekSizeCommands(this);
    registerTabGroupCommands();
    registerTabFolderCommands();
    registerHierarchyCommands();
    registerCustomChromeCommands();
    add("window.toolbar.resetSize", QCoreApplication::translate("WindowSystem", "Reset toolbar size…"), "layout", {},
        [this](const CommandContext& c) {
            if (c.args.contains("strip")) return resetToolbarWidth(c.window, c.args.value("strip").toString());
            const auto* editor = toolbarEditor(c.window);
            if (!editor) return false;
            CommandChoices choices;
            for (const auto& id : editor->toolbarIds()) choices.append({{editor->toolbarTitle(id)}, {{"strip", id}}});
            offerChoices(c, "window.toolbar.resetSize", choices);
            return true;
        }, [this](const CommandContext& c) { return toolbarEditor(c.window) != nullptr; }, {},
        {{QStringLiteral("strip"), ArgType::Id, QCoreApplication::translate("WindowSystem", "Toolbar strip ID to reset; asks when omitted.")}});
    // VS Code's preventPinnedEditorClose: the close shortcut leaves a sticky
    // tab open and shows the first tab that is not sticky instead, in its
    // group first. Menus, the palette and the tab's own controls still close.
    const auto shortcutKeepsSticky = [this](TabId tab) {
        return d->dispatchingShortcut && keepStickyTabOnKeyboardClose(*this, tab);
    };
    add("workspace.closeTab", QCoreApplication::translate("WindowSystem", "Close tab"), "file", QKeySequence("Ctrl+W"),
        [this, shortcutKeepsSticky](const CommandContext& c) { return shortcutKeepsSticky(c.tab) || closeTab(c.tab); }, hasTab, "workspace.closeTabs.others");
    add("window.close", QCoreApplication::translate("WindowSystem", "Close window"), "window", QKeySequence("Alt+F4"),
        [this](const CommandContext& c) { return requestCloseWindow(c.window); }, hasWindow);
    const auto setDisplayState = [this](const CommandContext& c, Qt::WindowState state) {
        const QPointer<WindowManager> owner(this);
        if (!d->presenter || !d->model.window(c.window)) return false;
        if (state != Qt::WindowMinimized && viewMode(c.window) != ViewMode::Normal) {
            if (!setViewMode(c.window, ViewMode::Normal)) return false;
            if (!owner || !owner->model().window(c.window)) return false;
        }
        return d->presenter && d->presenter->setWindowState(c.window, state);
    };
    add("window.minimize", QCoreApplication::translate("WindowSystem", "Minimize"), "window", {},
        [setDisplayState](const CommandContext& c) { return setDisplayState(c, Qt::WindowMinimized); }, hasWindow);
    add("window.maximize", QCoreApplication::translate("WindowSystem", "Maximize"), "window", {},
        [setDisplayState](const CommandContext& c) { return setDisplayState(c, Qt::WindowMaximized); }, hasWindow);
    add("window.restore", QCoreApplication::translate("WindowSystem", "Restore"), "window", {},
        [setDisplayState](const CommandContext& c) { return setDisplayState(c, Qt::WindowNoState); }, hasWindow);
    add("window.new", QCoreApplication::translate("WindowSystem", "New window"), "file", QKeySequence("Ctrl+Shift+N"),
        [this](const CommandContext& c) {
            auto options = d->options.value(c.window);
            // Keep the caption/size, but use the latest kind defaults rather
            // than a restored source window's older visibility overrides.
            options.toolbarsVisible = options.statusBarVisible = options.tabBarsVisible = options.sideBarsVisible = true;
            options.inheritVisibilityProfile = true;
            const QPointer<WindowManager> self(this);
            const auto id = createWindow(WindowKind::Workbench, options);
            if (!self || id.isNull()) return false;
            // An explicitly opened window starts with the host's usual tab.
            // Otherwise close-empty policy can delete it on the next turn.
            if (!d->defaultTabCommand.isEmpty() && !requestNewTab(id)) {
                if (self) requestCloseWindow(id);
                return false;
            }
            if (!self || !d->model.window(id)) return false;
            showWindow(id);
            return self && activateWindow(id);
        });
    add("workspace.detachFloating", QCoreApplication::translate("WindowSystem", "Move to floating window"), "window", QKeySequence("Ctrl+Shift+D"),
        [this](const CommandContext& c) { return !detachTab(c.tab, WindowKind::Floating).isNull(); }, hasTab);
    add("workspace.detachWorkbench", QCoreApplication::translate("WindowSystem", "Move to new window"), "window", {},
        [this](const CommandContext& c) { return !detachTab(c.tab, WindowKind::Workbench).isNull(); }, hasTab);
    const auto hasOwner = [this](const CommandContext& c) {
        const auto* w = d->model.window(c.window);
        return w && w->kind == WindowKind::Floating && !d->model.isIndependent(c.window)
            && !d->model.familyRoot(w->familyId).isNull();
    };
    add("window.promote", QCoreApplication::translate("WindowSystem", "Convert to workbench window"), "window", {},
        [this](const CommandContext& c) { return promoteWindow(c.window); },
        hasOwner);
    const auto demoteTargets = [this](const CommandContext& c) {
        return [this, source = c.window](WindowId id) {
            const auto* record = d->model.window(id);
            return id != source && record && record->kind == WindowKind::Workbench;
        };
    };
    const auto reassignTargets = [this](const CommandContext& c) {
        const auto* w = d->model.window(c.window);
        const WindowId owner = w ? d->model.familyRoot(w->familyId) : WindowId{};
        return [this, source = c.window, owner](WindowId id) {
            const auto* record = d->model.window(id);
            return id != source && id != owner && record && record->kind == WindowKind::Workbench;
        };
    };
    const auto hasTarget = [this](const auto& eligible) {
        return std::ranges::any_of(d->model.windowOrder(), eligible);
    };
    add("window.demote", QCoreApplication::translate("WindowSystem", "Convert to floating window…"), "window", {},
        [this, offerWindows, demoteTargets](const CommandContext& c) {
            const auto target = c.args.value("targetWindow").toUuid();
            if (target.isNull()) return offerWindows(c, "window.demote", demoteTargets(c));
            return demoteWindow(c.window, target);
        },
        [this, demoteTargets, hasTarget](const CommandContext& c) {
            const auto* w = d->model.window(c.window);
            return w && w->kind == WindowKind::Workbench && hasTarget(demoteTargets(c));
        }, {},
        {{QStringLiteral("targetWindow"), ArgType::Id, QCoreApplication::translate("WindowSystem", "Owner workbench window ID; asks when omitted.")}});
    add("window.reassignFamily", QCoreApplication::translate("WindowSystem", "Attach to another window…"), "window", {},
        [this, offerWindows, reassignTargets](const CommandContext& c) {
            const auto target = c.args.value("targetWindow").toUuid();
            if (target.isNull()) return offerWindows(c, "window.reassignFamily", reassignTargets(c));
            return reassignFamily(c.window, target);
        },
        [hasOwner, reassignTargets, hasTarget](const CommandContext& c) {
            return hasOwner(c) && hasTarget(reassignTargets(c));
        }, {},
        {{QStringLiteral("targetWindow"), ArgType::Id, QCoreApplication::translate("WindowSystem", "New owner workbench window ID; asks when omitted.")}});
    add("window.focusOwner", QCoreApplication::translate("WindowSystem", "Focus main window"), "window", QKeySequence("Ctrl+Alt+Home"),
        [this, hasOwner](const CommandContext& c) {
            if (!hasOwner(c)) return false;
            const auto root = d->model.familyRoot(d->model.window(c.window)->familyId);
            showWindow(root);
            activateTab(context(root).tab);
            return true;
        }, hasOwner);
    struct CycleScope { QString id; const char* next; const char* previous; };
    const CycleScope scopes[] = {
        {"family", QT_TRANSLATE_NOOP("WindowSystem", "Next window in family"), QT_TRANSLATE_NOOP("WindowSystem", "Previous window in family")},
        {"all", QT_TRANSLATE_NOOP("WindowSystem", "Next window"), QT_TRANSLATE_NOOP("WindowSystem", "Previous window")},
        {"workbenches", QT_TRANSLATE_NOOP("WindowSystem", "Next workbench window"), QT_TRANSLATE_NOOP("WindowSystem", "Previous workbench window")}};
    for (const auto& scope : scopes) for (const bool forward : {true, false}) {
        QString key;
        if (scope.id == "family") key = forward ? "Ctrl+Alt+PgDown" : "Ctrl+Alt+PgUp";
        if (scope.id == "all") key = forward ? "Ctrl+Alt+Shift+PgDown" : "Ctrl+Alt+Shift+PgUp";
        const auto id = QStringLiteral("window.focus%1.%2").arg(forward ? "Next" : "Previous", scope.id);
        add(id, QCoreApplication::translate("WindowSystem", forward ? scope.next : scope.previous), "window", QKeySequence(key),
            [this, forward, scope](const CommandContext&) { focusWindowCycle(forward, scope.id); return true; });
    }
    add("window.redock", QCoreApplication::translate("WindowSystem", "Dock back to main window"), "window", {},
        [this](const CommandContext& c) {
            const auto* w = d->model.window(c.window); if (!w) return false;
            const auto root = d->model.familyRoot(w->familyId);
            const auto result = d->model.moveAllTabsToWindow(c.window, root, Placement::Right);
            if (!applyResult(result)) return false;
            showWindow(root);
            return true;
        }, hasOwner);
    add("window.moveAllTabs", QCoreApplication::translate("WindowSystem", "Move all tabs to another window…"), "window", {},
        [this, offerWindows](const CommandContext& c) {
            const auto source = c.args.value("source", c.window).toUuid();
            const auto target = c.args.value("targetWindow").toUuid();
            if (target.isNull())
                return offerWindows(c, "window.moveAllTabs", [source](WindowId id) { return id != source; });
            const auto group = c.args.value("group").toUuid();
            const auto place = static_cast<Placement>(c.args.value("placement", int(Placement::Center)).toInt());
            // A drop passes whether the tabs land among the sticky tabs.
            const auto sticky = c.args.contains("sticky") ? std::optional<bool>(c.args.value("sticky").toBool()) : std::nullopt;
            // "asFolder" gathers the tabs into a new tab folder of the group.
            const auto asFolder = c.args.value("asFolder").toBool() && !group.isNull() ? QUuid::createUuid() : QUuid{};
            const auto result = group.isNull() ? d->model.moveAllTabsToWindow(source, target, place)
                : d->model.moveAllTabs(source, group, place, c.args.value("index", -1).toInt(), sticky, asFolder);
            if (!applyResult(result)) return false;
            showWindow(target);
            return true;
        }, hasWindow, {},
        {argSource, argTargetWindowAsk,
         {QStringLiteral("group"), ArgType::Id, QCoreApplication::translate("WindowSystem", "Target tab group ID in the destination window.")},
         argPlacement, argIndex,
         {QStringLiteral("sticky"), ArgType::Boolean, QCoreApplication::translate("WindowSystem", "Whether moved tabs join the sticky section.")},
         {QStringLiteral("asFolder"), ArgType::Boolean, QCoreApplication::translate("WindowSystem", "Gather the moved tabs into a new tab folder in the target group.")}});
    add("workspace.moveTabToWindow", QCoreApplication::translate("WindowSystem", "Move to another window…"), "window", {},
        [this, offerWindows](const CommandContext& c) {
            const auto tab = c.args.value("tab", c.tab).toUuid();
            const auto* source = d->model.group(d->model.groupForTab(tab));
            if (!source) return false;
            if (!c.args.contains("targetWindow"))
                return offerWindows(c, "workspace.moveTabToWindow", [from = source->windowId](WindowId id) { return id != from; });
            const auto target = c.args.value("targetWindow").toUuid();
            if (target.isNull()) return false;
            const auto place = static_cast<Placement>(c.args.value("placement", int(Placement::Center)).toInt());
            return moveTabToWindow(tab, target, place);
        }, hasTab, {}, {argTab, argTargetWindowAsk, argPlacement});
    add("pane.moveToWindow", QCoreApplication::translate("WindowSystem", "Move pane to another window…"), "window", {},
        [this, offerWindows](const CommandContext& c) {
            const auto tab = c.args.value("tab", c.tab).toUuid();
            const auto pane = c.args.value("pane", c.pane).toUuid();
            const auto* source = d->model.group(d->model.groupForTab(tab));
            if (!source) return false;
            if (!c.args.contains("targetWindow"))
                return offerWindows(c, "pane.moveToWindow", [from = source->windowId](WindowId id) { return id != from; });
            const auto target = c.args.value("targetWindow").toUuid();
            return !target.isNull() && movePaneToWindow(tab, pane, target,
                static_cast<Placement>(c.args.value("placement", int(Placement::Right)).toInt()));
        }, hasPane, {}, {argTab, argPane, argTargetWindowAsk, argPlacement});
    add("pane.moveToTab", QCoreApplication::translate("WindowSystem", "Move pane into another tab…"), "layout", {},
        [this](const CommandContext& c) {
            const auto sourceTab = c.args.value("tab", c.tab).toUuid();
            const auto sourcePane = c.args.value("pane", c.pane).toUuid();
            if (!c.args.contains("targetTab")) {
                CommandChoices choices;
                for (const auto window : d->model.windowOrder())
                    for (const auto tab : d->model.orderedTabs(window)) if (tab != sourceTab)
                        choices.append({{QStringLiteral("%1 — %2").arg(d->model.tab(tab)->title, windowCaption(window))}, {{"targetTab", tab}}});
                offerChoices(c, "pane.moveToTab", choices);
                return !choices.isEmpty();
            }
            const auto target = c.args.value("targetTab").toUuid();
            return !target.isNull() && movePane(sourceTab, sourcePane, target, c.args.value("targetPane").toUuid(),
                static_cast<Placement>(c.args.value("placement", int(Placement::Right)).toInt()));
        }, hasPane, {},
        {argTab, argPane,
         {QStringLiteral("targetTab"), ArgType::Id, QCoreApplication::translate("WindowSystem", "Target tab ID; asks when omitted.")},
         {QStringLiteral("targetPane"), ArgType::Id, QCoreApplication::translate("WindowSystem", "Target pane ID; defaults to the target tab's active pane.")},
         argPlacement});
    for (const bool forward : {false, true}) {
        const auto suffix = forward ? QStringLiteral("next") : QStringLiteral("previous");
        add("workspace.moveTabToWindow." + suffix, forward ? QCoreApplication::translate("WindowSystem", "Move tab to next window") : QCoreApplication::translate("WindowSystem", "Move tab to previous window"), "window", {},
            [this, forward](const CommandContext& c) { return moveTabToWindowCycle(c.tab, forward); },
            [this](const CommandContext& c) { return d->model.tab(c.tab) && d->model.windowOrder().size() > 1; });
        add("pane.moveToWindow." + suffix, forward ? QCoreApplication::translate("WindowSystem", "Move pane to next window") : QCoreApplication::translate("WindowSystem", "Move pane to previous window"), "window", {},
            [this, forward](const CommandContext& c) { return movePaneToWindowCycle(c.tab, c.pane, forward); },
            [this, hasPane](const CommandContext& c) { return hasPane(c) && d->model.windowOrder().size() > 1; });
        add("pane.moveToTab." + suffix, forward ? QCoreApplication::translate("WindowSystem", "Move pane to next tab") : QCoreApplication::translate("WindowSystem", "Move pane to previous tab"), "layout",
            QKeySequence(forward ? "Alt+PgDown" : "Alt+PgUp"),
            [this, forward](const CommandContext& c) { return movePaneToAdjacentTab(c.tab, c.pane, forward); },
            [this, hasPane](const CommandContext& c) { const auto* group = d->model.group(c.group); return hasPane(c) && group && group->tabs.size() > 1; });
    }
    add("workspace.moveTabToEdge", QCoreApplication::translate("WindowSystem", "Auto-hide tab in sidebar"), "layout", {},
        [this](const CommandContext& c) {
            const auto tab = c.args.value("tab", c.tab).toUuid();
            const auto target = c.args.value("targetWindow").toUuid();
            auto candidate = d->model;
            const auto* sourceGroup = candidate.group(candidate.groupForTab(tab));
            if (!candidate.tab(tab) || !sourceGroup) return false;
            const auto sourceWindow = sourceGroup->windowId;
            if (!target.isNull() && sourceWindow != target)
                if (!candidate.moveTabToWindow(tab, target)) return false;
            if (!candidate.moveTabToEdge(tab, static_cast<Edge>(c.args.value("edge", int(Edge::Left)).toInt()), c.args.value("pinned").toBool())) return false;
            d->model = std::move(candidate); refresh(); return true;
        }, hasTab, {},
        {argTab,
         {QStringLiteral("targetWindow"), ArgType::Id, QCoreApplication::translate("WindowSystem", "Target window ID; defaults to the tab's window.")},
         argEdge, argPinned});
    add("workspace.moveTabToEdgeBar", QCoreApplication::translate("WindowSystem", "Insert tab into sidebar"), "layout", {},
        [this](const CommandContext& c) {
            const auto* group = d->model.group(d->model.groupForTab(c.args.value("tab", c.tab).toUuid()));
            const auto target = c.args.value("targetWindow", c.window).toUuid();
            const auto edge = static_cast<Edge>(c.args.value("edge", group ? int(group->edge) : int(Edge::Left)).toInt());
            return moveTabToEdgeBar(c.args.value("tab", c.tab).toUuid(), target, edge, c.args.value("index", -1).toInt());
        }, hasTab, {},
        {argTab,
         {QStringLiteral("targetWindow"), ArgType::Id, QCoreApplication::translate("WindowSystem", "Target window ID; defaults to the current window.")},
         argEdge, argIndex});
    add("window.moveAllToEdgeBar", QCoreApplication::translate("WindowSystem", "Insert all tabs into sidebar"), "layout", {},
        [this](const CommandContext& c) {
            return moveAllTabsToEdgeBar(c.args.value("source", c.window).toUuid(), c.args.value("targetWindow").toUuid(),
                static_cast<Edge>(c.args.value("edge", int(Edge::Left)).toInt()), c.args.value("index", -1).toInt());
        }, hasWindow, {}, {argSource, argTargetWindowRequired, argEdge, argIndex});
    for (const bool next : {false, true}) {
        auto canReorder = [this](const CommandContext& c) {
            const auto* group = d->model.group(d->model.groupForTab(c.tab));
            if (!group) return false;
            const auto tabs = group->location == GroupLocation::AutoHide
                ? d->model.autoHiddenTabs(group->windowId, group->edge) : group->tabs;
            return tabs.contains(c.tab) && tabs.size() > 1;
        };
        add(next ? "workspace.reorderTab.next" : "workspace.reorderTab.previous",
            next ? QCoreApplication::translate("WindowSystem", "Move tab right") : QCoreApplication::translate("WindowSystem", "Move tab left"), "layout",
            QKeySequence(next ? "Ctrl+Shift+PgDown" : "Ctrl+Shift+PgUp"),
            [this, next](const CommandContext& c) { return reorderTab(c.tab, next); }, canReorder);
    }
    add("window.moveAllToEdge", QCoreApplication::translate("WindowSystem", "Auto-hide all tabs in sidebar"), "layout", {},
        [this](const CommandContext& c) {
            const auto source = c.args.value("source", c.window).toUuid();
            const auto target = c.args.value("targetWindow").toUuid(); if (target.isNull()) return false;
            return moveAllTabsToEdge(source, target, static_cast<Edge>(c.args.value("edge", 0).toInt()), c.args.value("pinned").toBool());
        }, hasWindow, {}, {argSource, argTargetWindowRequired, argEdge, argPinned});
    const QVector<QPair<QString, Placement>> directions = {{"left", Placement::Left}, {"right", Placement::Right}, {"up", Placement::Top}, {"down", Placement::Bottom}};
    // Whole titles per direction, ordered left, right, up, down; joining
    // translated fragments would fix one language's word order.
    struct DirectionTitles { const char* focusGroup[4]; const char* focusPane[4]; const char* moveTab[4]; const char* movePane[4]; const char* swapPane[4]; const char* resizeGroup[4]; const char* resizePane[4]; const char* createGroup[4]; const char* splitPane[4]; const char* hideTab[4]; };
    static constexpr DirectionTitles directionTitles{
        {QT_TRANSLATE_NOOP("WindowSystem", "Focus left tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Focus right tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Focus upper tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Focus lower tab group")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Focus left pane"), QT_TRANSLATE_NOOP("WindowSystem", "Focus right pane"), QT_TRANSLATE_NOOP("WindowSystem", "Focus upper pane"), QT_TRANSLATE_NOOP("WindowSystem", "Focus lower pane")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Move to left tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Move to right tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Move to upper tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Move to lower tab group")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Move pane to left tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Move pane to right tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Move pane to upper tab group"), QT_TRANSLATE_NOOP("WindowSystem", "Move pane to lower tab group")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Swap with left pane"), QT_TRANSLATE_NOOP("WindowSystem", "Swap with right pane"), QT_TRANSLATE_NOOP("WindowSystem", "Swap with upper pane"), QT_TRANSLATE_NOOP("WindowSystem", "Swap with lower pane")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Resize tab group left"), QT_TRANSLATE_NOOP("WindowSystem", "Resize tab group right"), QT_TRANSLATE_NOOP("WindowSystem", "Resize tab group up"), QT_TRANSLATE_NOOP("WindowSystem", "Resize tab group down")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Resize pane left"), QT_TRANSLATE_NOOP("WindowSystem", "Resize pane right"), QT_TRANSLATE_NOOP("WindowSystem", "Resize pane up"), QT_TRANSLATE_NOOP("WindowSystem", "Resize pane down")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Split tab group left"), QT_TRANSLATE_NOOP("WindowSystem", "Split tab group right"), QT_TRANSLATE_NOOP("WindowSystem", "Split tab group up"), QT_TRANSLATE_NOOP("WindowSystem", "Split tab group down")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Split pane left"), QT_TRANSLATE_NOOP("WindowSystem", "Split pane right"), QT_TRANSLATE_NOOP("WindowSystem", "Split pane up"), QT_TRANSLATE_NOOP("WindowSystem", "Split pane down")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Auto-hide on left sidebar"), QT_TRANSLATE_NOOP("WindowSystem", "Auto-hide on right sidebar"), QT_TRANSLATE_NOOP("WindowSystem", "Auto-hide on top sidebar"), QT_TRANSLATE_NOOP("WindowSystem", "Auto-hide on bottom sidebar")}};
    for (int index = 0; index < directions.size(); ++index) {
        const auto& direction = directions[index];
        const auto title = [index](const char* const (&titles)[4]) { return QCoreApplication::translate("WindowSystem", titles[index]); };
        const auto keyName = direction.first == "up" ? "Up" : direction.first == "down" ? "Down" : direction.first == "left" ? "Left" : "Right";
        add("workspace.focusGroup." + direction.first, title(directionTitles.focusGroup), "layout", QKeySequence("Ctrl+Alt+" + QString(keyName)),
            [this, direction](const CommandContext& c) { return navigate(direction.second, false, c); });
        add("pane.focus." + direction.first, title(directionTitles.focusPane), "layout", QKeySequence("Alt+" + QString(keyName)),
            [this, direction](const CommandContext& c) { return navigate(direction.second, true, c); },
            [this](const CommandContext& c) { return d->model.panes(c.tab).size() > 1; });
        add("workspace.moveTabToGroup." + direction.first, title(directionTitles.moveTab), "layout", {},
            [this, direction](const CommandContext& c) { return moveTabToAdjacentGroup(c.tab, direction.second); },
            [this, direction](const CommandContext& c) { return !adjacentGroup(c.tab, direction.second).isNull(); });
        add("pane.moveToGroup." + direction.first, title(directionTitles.movePane), "layout", {},
            [this, direction](const CommandContext& c) { return movePaneToAdjacentGroup(c.tab, c.pane, direction.second); },
            [this, direction, hasPane](const CommandContext& c) { return hasPane(c) && !adjacentGroup(c.tab, direction.second).isNull(); });
        add("pane.swap." + direction.first, title(directionTitles.swapPane), "layout", {},
            [this, direction](const CommandContext& c) { return swapPaneDirection(c.tab, c.pane, direction.second); },
            [this, direction](const CommandContext& c) { return !adjacentPane(c.tab, c.pane, direction.second).isNull(); });
        add("workspace.resizeGroup." + direction.first, title(directionTitles.resizeGroup), "layout", QKeySequence("Ctrl+Alt+Shift+" + QString(keyName)),
            [this, direction](const CommandContext& c) { resizeActive(direction.second, false, c); return true; });
        add("pane.resize." + direction.first, title(directionTitles.resizePane), "layout", QKeySequence("Alt+Shift+" + QString(keyName)),
            [this, direction](const CommandContext& c) { resizeActive(direction.second, true, c); return true; });
        add("workspace.splitGroup." + direction.first, title(directionTitles.createGroup), "layout", {},
            [this, direction](const CommandContext& c) {
                if (!d->model.tab(c.tab)) return false;
                const auto* target = d->model.group(c.group);
                if (!target || target->location == GroupLocation::AutoHide) return false;
                auto options = d->descriptors.value(c.pane); (options.name.isEmpty() ? options.title : options.name) += QCoreApplication::translate("WindowSystem", " · New group");
                return !addTabToNewGroup(c.window, options, c.group, direction.second).isNull();
            }, [this](const CommandContext& c) { const auto* group = d->model.group(c.group); return d->model.tab(c.tab) && group && group->location != GroupLocation::AutoHide; });
        add("pane.split." + direction.first, title(directionTitles.splitPane), "layout",
            direction.second == Placement::Right ? QKeySequence("Ctrl+Shift+E") : direction.second == Placement::Bottom ? QKeySequence("Ctrl+Shift+O") : QKeySequence{},
            [this, direction](const CommandContext& c) {
                return !splitPane(c.tab, c.pane, direction.second).isNull();
            }, hasTab);
        const auto edge = direction.second == Placement::Left ? Edge::Left : direction.second == Placement::Right ? Edge::Right : direction.second == Placement::Top ? Edge::Top : Edge::Bottom;
        add("workspace.hideToEdge." + direction.first, title(directionTitles.hideTab), "layout", {},
            [this, edge](const CommandContext& c) { return moveTabToEdge(c.tab, edge); }, hasTab);
    }
    for (const bool next : {true, false}) add(next ? "workspace.nextTab" : "workspace.previousTab",
        next ? QCoreApplication::translate("WindowSystem", "Next tab") : QCoreApplication::translate("WindowSystem", "Previous tab"), "view",
        QKeySequence(next ? "Ctrl+PgDown" : "Ctrl+PgUp"), [this, next](const CommandContext& c) {
            const auto* group = d->model.group(c.group); if (!group || group->tabs.isEmpty()) return false;
            const auto index = (group->tabs.indexOf(c.tab) + (next ? 1 : group->tabs.size() - 1)) % group->tabs.size();
            return activateTab(group->tabs[index]);
        }, hasTab);
    add("workspace.nextAttention", QCoreApplication::translate("WindowSystem", "Next attention tab"), "view", {},
        [this](const CommandContext&) {
            const auto panes = panesNeedingUser();
            return !panes.isEmpty() && goToPane(panes.first());
        }, [this](const CommandContext&) { return !panesNeedingUser().isEmpty(); });
    add("workspace.pinGroup", QCoreApplication::translate("WindowSystem", "Pin tab group"), "layout", {},
        [this](const CommandContext& c) { return pinGroup(c.group, true); },
        [this](const CommandContext& c) { const auto* g = d->model.group(c.group); return g && g->location == GroupLocation::AutoHide; });
    add("workspace.unpinGroup", QCoreApplication::translate("WindowSystem", "Unpin to sidebar"), "layout", {},
        [this](const CommandContext& c) { return pinGroup(c.group, false); },
        [this](const CommandContext& c) { const auto* g = d->model.group(c.group); return g && g->location == GroupLocation::Pinned; });
    add("workspace.pinTab", QCoreApplication::translate("WindowSystem", "Pin tab"), "layout", {},
        [this](const CommandContext& c) { return pinTab(c.tab, true); },
        [this](const CommandContext& c) { const auto* g = d->model.group(d->model.groupForTab(c.tab)); return g && g->location == GroupLocation::AutoHide; });
    add("workspace.unpinTab", QCoreApplication::translate("WindowSystem", "Unpin tab"), "layout", {},
        [this](const CommandContext& c) { return pinTab(c.tab, false); },
        [this](const CommandContext& c) { const auto* g = d->model.group(d->model.groupForTab(c.tab)); return g && g->location == GroupLocation::Pinned; });
    for (const bool pinned : {true, false}) add(pinned ? "workspace.pinEdge" : "workspace.unpinEdge",
        pinned ? QCoreApplication::translate("WindowSystem", "Pin all tabs on this side") : QCoreApplication::translate("WindowSystem", "Unpin all tabs on this side"), "layout", {},
        [this, pinned](const CommandContext& c) {
            const auto* group = d->model.group(c.group);
            const auto edge = static_cast<Edge>(c.args.value("edge", group ? int(group->edge) : int(Edge::Left)).toInt());
            return pinEdge(c.window, edge, pinned);
        }, hasWindow, {}, {argEdge});
    const auto canStick = [this](const CommandContext& c) {
        const auto* g = d->model.group(d->model.groupForTab(c.tab));
        return g && g->location != GroupLocation::AutoHide && !d->model.isTabSticky(c.tab);
    };
    const auto isSticky = [this](const CommandContext& c) { return d->model.isTabSticky(c.tab); };
    add("tab.stick", QCoreApplication::translate("WindowSystem", "Stick tab"), "layout", {},
        [this](const CommandContext& c) { return setTabSticky(c.tab, true); }, canStick);
    add("tab.unstick", QCoreApplication::translate("WindowSystem", "Unstick tab"), "layout", {},
        [this](const CommandContext& c) { return setTabSticky(c.tab, false); }, isSticky);
    add("tab.toggleSticky", QCoreApplication::translate("WindowSystem", "Stick or unstick tab"), "layout", {},
        [this](const CommandContext& c) { return setTabSticky(c.tab, !d->model.isTabSticky(c.tab)); },
        [canStick, isSticky](const CommandContext& c) { return canStick(c) || isSticky(c); });
    for (const auto& scope : {QStringLiteral("left"), QStringLiteral("right"), QStringLiteral("others"), QStringLiteral("all")}) {
        const auto title = scope == "left" ? QCoreApplication::translate("WindowSystem", "Close tabs to the left") : scope == "right" ? QCoreApplication::translate("WindowSystem", "Close tabs to the right")
            : scope == "others" ? QCoreApplication::translate("WindowSystem", "Close other tabs") : QCoreApplication::translate("WindowSystem", "Close all tabs");
        auto selected = [this, scope](const CommandContext& c) {
            QVector<TabId> tabs;
            const auto* group = d->model.group(d->model.groupForTab(c.tab)); if (!group) return tabs;
            const auto current = group->tabs.indexOf(c.tab);
            // Closing a range never takes sticky tabs; closing one directly does.
            for (int i = group->stickyTabs; i < group->tabs.size(); ++i)
                if (scope == "all" || (scope == "others" && i != current) || (scope == "left" && i < current) || (scope == "right" && i > current)) tabs << group->tabs[i];
            return tabs;
        };
        add("workspace.closeTabs." + scope, title, "file", {},
            [this, selected](const CommandContext& c) { return closeTabs(selected(c)); },
            [selected](const CommandContext& c) { return !selected(c).isEmpty(); });
    }
    add("workspace.restoreGroupToCenter", QCoreApplication::translate("WindowSystem", "Move tab group back to center"), "layout", {},
        [this](const CommandContext& c) { return moveGroupToCenter(c.group); }, hasTab);
    add("pane.extractFloating", QCoreApplication::translate("WindowSystem", "Move pane to floating window"), "window", {},
        [this](const CommandContext& c) { return !extractPane(c.tab, c.pane, WindowKind::Floating).isNull(); }, hasTab);
    add("pane.extractWorkbench", QCoreApplication::translate("WindowSystem", "Move pane to new window"), "window", {},
        [this](const CommandContext& c) { return !extractPane(c.tab, c.pane, WindowKind::Workbench).isNull(); }, hasTab);
    // Closing a tab's last pane closes the tab, so the same protection applies.
    add("pane.close", QCoreApplication::translate("WindowSystem", "Close pane"), "layout", QKeySequence("Ctrl+Shift+W"),
        [this, shortcutKeepsSticky](const CommandContext& c) {
            return (d->model.panes(c.tab).size() == 1 && shortcutKeepsSticky(c.tab)) || closePane(c.tab, c.pane);
        }, hasTab);
    add("window.toggleStripsLock", QCoreApplication::translate("WindowSystem", "Lock toolbars"), "tools", {},
        [this](const CommandContext& c) {
            if (!toolbarEditor(c.window)) return false;
            return setToolbarsLocked(c.window, c.args.value("locked", !toolbarsLocked(c.window)).toBool());
        },
        [this](const CommandContext& c) { return toolbarEditor(c.window) != nullptr; }, {},
        {{QStringLiteral("locked"), ArgType::Boolean, QCoreApplication::translate("WindowSystem", "Whether toolbars are locked; toggles when omitted.")}});
    add("window.drag.selectTarget", QCoreApplication::translate("WindowSystem", "Select target window while dragging"), "window", {},
        [this](const CommandContext&) { d->drag->selectTarget(); return true; }, [this](const CommandContext&) { return d->drag->isActive(); });
    add("window.drag.cancel", QCoreApplication::translate("WindowSystem", "Cancel current drag"), "window", {},
        [this](const CommandContext&) { d->drag->cancel(); return true; }, [this](const CommandContext&) { return d->drag->isActive(); });
    add("layout.setRatio", QCoreApplication::translate("WindowSystem", "Set split ratio"), "layout", {},
        [this](const CommandContext& c) {
            const auto node = c.args.value("node").toUuid();
            const auto ratio = c.args.value("ratio").toDouble();
            if (!d->model.setSplitRatio(node, ratio)) return false;
            d->drag->releaseForMutation();
            d->navigationAnchor.reset();
            emit layoutChanged();
            return true;
        }, {}, {},
        {{QStringLiteral("node"), ArgType::Id, QCoreApplication::translate("WindowSystem", "Split node ID."), {}, true},
         {QStringLiteral("ratio"), ArgType::Number, QCoreApplication::translate("WindowSystem", "Split ratio between 0 and 1."), {}, true}});
    add("layout.setEdgeExtent", QCoreApplication::translate("WindowSystem", "Set pinned sidebar region size"), "layout", {},
        [this](const CommandContext& c) { const auto result = d->model.setEdgeGroupExtent(c.args.value("group").toUuid(), c.args.value("extent").toInt()); if (result) { d->drag->releaseForMutation(); emit layoutChanged(); } return result.ok; },
        {}, {},
        {{QStringLiteral("group"), ArgType::Id, QCoreApplication::translate("WindowSystem", "Pinned sidebar group ID."), {}, true},
         {QStringLiteral("extent"), ArgType::Integer, QCoreApplication::translate("WindowSystem", "Sidebar region size in logical pixels."), {}, true}});
    // What stays within reach from a terminal: moving between places, and
    // the keys programs in a terminal have no use for.
    QStringList skipping{"workbench.showCommandPalette", "window.select", "window.settings", "window.new", "window.close",
        "window.focusOwner", "window.fullscreen.toggle", "window.fullscreen.group", "window.fullscreen.pane",
        "workspace.nextTab", "workspace.previousTab", "pane.close", "pane.split.right", "pane.split.down"};
    for (const auto& command : d->commands.commands())
        for (const auto* prefix : {"window.focusNext.", "window.focusPrevious.", "workspace.focusGroup.", "pane.focus."})
            if (command.id.startsWith(QLatin1String(prefix))) skipping << command.id;
    setCommandsToSkipContent(skipping);
}
void WindowManager::showPaneMenu(TabId tab, PaneId pane, QPoint global, QObject* content, QRect anchor)
{
    if (!d->model.panes(tab).contains(pane)) return;
    const QPointer<QObject> source(content);
    activateTab(tab); focusPane(tab, pane);
    const auto group = d->model.groupForTab(tab); const auto window = d->model.group(group)->windowId;
    const auto captured = context(window);
    emit contextMenuRequested(CommandMenuSurface::Pane, captured, global, source, anchor);
}
} // namespace window_system
