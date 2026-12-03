#include <QCoreApplication>
#include "window_manager_p.hpp"
#include "style/tab_appearance_p.hpp"
#include "tab_presentation_commands.hpp"
#include "interface_appearance_commands.hpp"
#include <window_system/window_manager.hpp>
#include "chrome/workspace_window.hpp"
#include "chrome/command_strip.hpp"
#include "commands/command_dialogs.hpp"
#include "commands/command_menus.hpp"
#include "commands/popup_menu.hpp"
#include "commands/peek_size_command.hpp"
#include "commands/toolbar_move_command.hpp"
#include "docking/dock_surface.hpp"
#include "docking/drag_controller.hpp"
#include "panes/tab_content.hpp"
#include <QApplication>
#include <QEvent>
#include <QCursor>
#include <QGuiApplication>
#include <QJsonArray>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QScreen>
#include <QSet>
#include <QStyle>
#include <QTimer>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QSplitter>
#include <algorithm>
#include <limits>

namespace window_system {
using StripSizing = CommandStripHost::StripSizing;
void WindowManager::registerWindowCommands()
{
    registerTabPresentationCommands(this);
    registerInterfaceAppearanceCommands(this);
    auto add = [this](QString id, QString title, QString category, QKeySequence shortcut,
                      std::function<bool(const CommandContext&)> handler,
                      std::function<bool(const CommandContext&)> enabled = {}) {
        d->commands.add({std::move(id), std::move(title), std::move(category), std::move(shortcut), std::move(enabled), std::move(handler)});
    };
    auto hasTab = [this](const CommandContext& c) { return d->model.tab(c.tab) != nullptr; };
    auto hasWindow = [this](const CommandContext& c) { return d->model.window(c.window) != nullptr; };
    auto hasPane = [this](const CommandContext& c) {
        return d->model.panes(c.args.value("tab", c.tab).toUuid()).contains(c.args.value("pane", c.pane).toUuid());
    };
    // Other presentations list the windows in their own menu; each runs the
    // command again with its targetWindow.
    const auto offerWindows = [this](const CommandContext& c, const QString& command, const std::function<bool(WindowId)>& eligible) {
        CommandChoices choices;
        for (const auto id : d->model.windowOrder()) if (eligible(id)) choices.append({{windowCaption(id)}, {{"targetWindow", id}}});
        offerChoices(c, command, choices);
        return !choices.isEmpty();
    };
    auto chooseWindow = [this](WindowId source, const CommandContext& c) -> WindowId {
        if (c.args.contains("targetWindow")) return c.args.value("targetWindow").toUuid();
        QPointer<QWidget> owner(windowWidget(c.window));
        DismissOnlyMenu picker;
        picker.setObjectName(QStringLiteral("ContentWindowPicker"));
        applyTheme(&picker, interfaceTheme());
        for (const auto id : d->model.windowOrder()) if (id != source) {
            auto* action = picker.addAction(windowCaption(id));
            action->setData(id);
        }
        if (picker.actions().isEmpty()) return {};
        if (owner) connect(owner, &QObject::destroyed, &picker, &QMenu::close);
        if (const auto* selected = picker.exec(QCursor::pos()); owner && selected) return selected->data().toUuid();
        return {};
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
            if (c.args.contains("visible") && c.args.value("visible").metaType().id() != QMetaType::Bool) return false;
            return setStatusItemVisible(c.window, id,
                c.args.value("visible", !statusItemVisible(c.window, id)).toBool());
        }, hasWindow);
    for (const auto mode : {ViewMode::WindowFullscreen, ViewMode::GroupFullscreen, ViewMode::PaneFullscreen}) {
        const bool group = mode == ViewMode::GroupFullscreen;
        const bool pane = mode == ViewMode::PaneFullscreen;
        const auto id = group ? "window.fullscreen.group" : pane ? "window.fullscreen.pane" : "window.fullscreen.toggle";
        const auto title = group ? QCoreApplication::translate("WindowSystem", "Tab group fullscreen") : pane ? QCoreApplication::translate("WindowSystem", "Pane fullscreen") : QCoreApplication::translate("WindowSystem", "Window fullscreen");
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
    for (const bool top : {true, false}) {
        add(top ? "tab.topBar.setSharing" : "tab.bottomBar.setSharing",
            top ? QCoreApplication::translate("WindowSystem", "Toggle shared top pane bar") : QCoreApplication::translate("WindowSystem", "Toggle shared bottom pane bar"), "layout", {},
            [this, top](const CommandContext& c) {
                const auto options = tabOptions(c.tab);
                auto sharing = top ? options.topBarSharing : options.bottomBarSharing;
                if (c.args.contains("sharing")) {
                    const auto value = c.args.value("sharing").toString();
                    if (value != "shared" && value != "perPane") return false;
                    sharing = value == "shared" ? PaneBarSharing::Shared : PaneBarSharing::PerPane;
                } else sharing = sharing == PaneBarSharing::Shared ? PaneBarSharing::PerPane : PaneBarSharing::Shared;
                return top ? setTabTopBarSharing(c.tab, sharing) : setTabBottomBarSharing(c.tab, sharing);
            }, hasTab);
    }
    add("workbench.showCommandPalette", QCoreApplication::translate("WindowSystem", "Show command palette"), "view", QKeySequence("Ctrl+Shift+P"),
        [this](const CommandContext& c) { showCommandPalette(c.window); return true; });
    add("window.select", QCoreApplication::translate("WindowSystem", "Select window…"), "window", QKeySequence("Ctrl+Alt+W"),
        [this](const CommandContext& c) { showWindowSelector(c.window); return true; });
    add("window.activate", QCoreApplication::translate("WindowSystem", "Activate window"), "window", {},
        [this](const CommandContext& c) { return activateWindow(c.args.value("targetWindow").toUuid()); },
        [this](const CommandContext& c) { return d->model.window(c.args.value("targetWindow").toUuid()) != nullptr; });
    add("window.settings", QCoreApplication::translate("WindowSystem", "Settings"), "tools", QKeySequence("Ctrl+,"),
        [this](const CommandContext& c) { showSettings(c.window); return true; });
    add("preferences.openKeyboardShortcuts", QCoreApplication::translate("WindowSystem", "Keyboard shortcut settings"), "tools", QKeySequence("Ctrl+K, Ctrl+S"),
        [this](const CommandContext& c) { openShortcutEditor(this, windowWidget(c.window), c.window); return true; });
    registerToolbarMoveCommand(this);
    registerPeekSizeCommands(this);
    registerTabGroupCommands();
    registerTabFolderCommands();
    registerHierarchyCommands();
    registerCustomChromeCommands();
    add("window.toolbar.setSizing", QCoreApplication::translate("WindowSystem", "Change toolbar flexible space…"), "layout", {},
        [this](const CommandContext& c) {
            const auto value = c.args.value("sizing").toString();
            if (!value.isEmpty() && value != "elastic" && value != "content") return false;
            if (d->presentation == Presentation::External) {
                auto* editor = toolbarEditor(c.window);
                if (!editor) return false;
                const auto id = c.args.value("strip").toString();
                if (!c.args.contains("strip")) {
                    CommandChoices choices;
                    for (const auto& strip : editor->toolbarIds()) if (editor->isToolbarSizingEditable(strip)) {
                        QVariantMap args{{"strip", strip}};
                        if (!value.isEmpty()) args.insert("sizing", value);
                        choices.append({{editor->toolbarTitle(strip)}, args});
                    }
                    if (choices.isEmpty()) return false;
                    offerChoices(c, "window.toolbar.setSizing", choices);
                    return true;
                }
                const auto state = editor->toolbarState(id);
                return state && editor->setToolbarElastic(id, value.isEmpty() ? !state->elastic : value == "elastic");
            }
            auto* window = static_cast<WorkspaceWindow*>(windowWidget(c.window));
            auto* strips = window ? window->strips() : nullptr;
            if (!strips) return false;
            QString id = c.args.value("strip").toString();
            if (!c.args.contains("strip")) {
                QPointer<WorkspaceWindow> observed(window);
                DismissOnlyMenu picker;
                picker.setObjectName(QStringLiteral("ToolbarSizingPicker"));
                applyTheme(&picker, interfaceTheme());
                for (const auto& stripId : strips->stripIds()) if (strips->isStripSizingEditable(stripId)) {
                    auto* action = picker.addAction(strips->stripTitle(stripId));
                    action->setData(stripId);
                }
                if (picker.actions().isEmpty()) return false;
                connect(window, &QObject::destroyed, &picker, &QMenu::close);
                const auto* chosen = picker.exec(QCursor::pos());
                if (!observed) return false;
                if (!chosen) return true;
                id = chosen->data().toString();
                strips = observed->strips();
            }
            if (!strips || !strips->stripIds().contains(id)) return false;
            const auto sizing = value.isEmpty()
                ? (strips->stripSizing(id) == StripSizing::Elastic ? StripSizing::Content : StripSizing::Elastic)
                : (value == "elastic" ? StripSizing::Elastic : StripSizing::Content);
            return strips->setStripSizing(id, sizing);
        }, [this](const CommandContext& c) {
            const auto* editor = toolbarEditor(c.window);
            if (!editor) return false;
            if (c.args.contains("strip")) return true;
            for (const auto& id : editor->toolbarIds())
                if (editor->isToolbarSizingEditable(id)) return true;
            return false;
        });
    add("window.toolbar.resetSize", QCoreApplication::translate("WindowSystem", "Reset toolbar size…"), "layout", {},
        [this](const CommandContext& c) {
            if (c.args.contains("strip")) return resetToolbarWidth(c.window, c.args.value("strip").toString());
            if (d->presentation == Presentation::External) {
                const auto* editor = toolbarEditor(c.window);
                if (!editor) return false;
                CommandChoices choices;
                for (const auto& id : editor->toolbarIds()) choices.append({{editor->toolbarTitle(id)}, {{"strip", id}}});
                offerChoices(c, "window.toolbar.resetSize", choices);
                return true;
            }
            QPointer<WorkspaceWindow> window = d->windows.value(c.window);
            if (!window || !window->strips()) return false;
            // Keep the picker independent of QWidget parent ownership: its
            // window may close while the menu's event loop is running.
            DismissOnlyMenu picker;
            picker.setObjectName(QStringLiteral("ToolbarResetPicker"));
            applyTheme(&picker, interfaceTheme());
            for (const auto& id : window->strips()->stripIds()) {
                auto* action = picker.addAction(window->strips()->stripTitle(id));
                action->setData(id);
            }
            connect(window, &QObject::destroyed, &picker, &QMenu::close);
            const auto* chosen = picker.exec(QCursor::pos());
            // Closing the window can dismiss the picker before the widget is
            // deleted from the event loop; the model already knows it closed.
            if (!window || !d->model.window(c.window)) return false;
            return !chosen || resetToolbarWidth(c.window, chosen->data().toString());
        }, [this](const CommandContext& c) { return toolbarEditor(c.window) != nullptr; });
    // VS Code's preventPinnedEditorClose: the close shortcut leaves a sticky
    // tab open and shows the first tab that is not sticky instead, in its
    // group first. Menus, the palette and the tab's own controls still close.
    const auto shortcutKeepsSticky = [this](TabId tab) {
        if (!d->dispatchingShortcut || !d->model.isTabSticky(tab) || !guardsShortcut(d->appearance.preventStickyClose)) return false;
        const auto groupId = d->model.groupForTab(tab);
        const auto* group = d->model.group(groupId);
        QVector<TabId> candidates = group ? group->tabs.mid(group->stickyTabs) : QVector<TabId>{};
        if (group)
            for (const auto other : d->model.orderedTabs(group->windowId)) {
                const auto* owner = d->model.group(d->model.groupForTab(other));
                if (owner && owner->id != groupId && owner->location != GroupLocation::AutoHide && !d->model.isTabSticky(other))
                    candidates << other;
            }
        if (!candidates.isEmpty()) activateTab(candidates.first());
        return true;
    };
    add("workspace.closeTab", QCoreApplication::translate("WindowSystem", "Close current tab"), "file", QKeySequence("Ctrl+W"),
        [this, shortcutKeepsSticky](const CommandContext& c) { return shortcutKeepsSticky(c.tab) || closeTab(c.tab); }, hasTab);
    add("window.close", QCoreApplication::translate("WindowSystem", "Close current window"), "window", QKeySequence("Alt+F4"),
        [this](const CommandContext& c) { return requestCloseWindow(c.window); }, hasWindow);
    const auto setDisplayState = [this](const CommandContext& c, Qt::WindowState state) {
        const QPointer<WindowManager> owner(this);
        const bool external = d->presentation == Presentation::External;
        const QPointer<WorkspaceWindow> window(d->windows.value(c.window));
        if (external ? !d->presenter || !d->model.window(c.window) : !window) return false;
        if (state != Qt::WindowMinimized && viewMode(c.window) != ViewMode::Normal) {
            if (!setViewMode(c.window, ViewMode::Normal)) return false;
            if (!owner || !(external || window) || !owner->model().window(c.window)) return false;
        }
        if (external) return d->presenter && d->presenter->setWindowState(c.window, state);
        if (state == Qt::WindowMinimized) window->showMinimized();
        else if (state == Qt::WindowMaximized) window->showMaximized();
        else window->showNormal();
        return owner && window && owner->model().window(c.window);
    };
    add("window.minimize", QCoreApplication::translate("WindowSystem", "Minimize window"), "window", {},
        [setDisplayState](const CommandContext& c) { return setDisplayState(c, Qt::WindowMinimized); }, hasWindow);
    add("window.maximize", QCoreApplication::translate("WindowSystem", "Maximize window"), "window", {},
        [setDisplayState](const CommandContext& c) { return setDisplayState(c, Qt::WindowMaximized); }, hasWindow);
    add("window.restore", QCoreApplication::translate("WindowSystem", "Restore window"), "window", {},
        [setDisplayState](const CommandContext& c) { return setDisplayState(c, Qt::WindowNoState); }, hasWindow);
    add("window.new", QCoreApplication::translate("WindowSystem", "New workbench window"), "file", QKeySequence("Ctrl+Shift+N"),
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
    add("workspace.detachFloating", QCoreApplication::translate("WindowSystem", "Move current tab to a floating window"), "window", QKeySequence("Ctrl+Shift+D"),
        [this](const CommandContext& c) { return !detachTab(c.tab, WindowKind::Floating).isNull(); }, hasTab);
    add("workspace.detachWorkbench", QCoreApplication::translate("WindowSystem", "Move current tab to a workbench window"), "window", {},
        [this](const CommandContext& c) { return !detachTab(c.tab, WindowKind::Workbench).isNull(); }, hasTab);
    add("window.promote", QCoreApplication::translate("WindowSystem", "Convert floating window to workbench window"), "window", {},
        [this](const CommandContext& c) { return promoteWindow(c.window); },
        [this](const CommandContext& c) { const auto* w = d->model.window(c.window); return w && w->kind == WindowKind::Floating; });
    auto chooseWorkbench = [this](const CommandContext& c) -> WindowId {
        if (const auto target = c.args.value("targetWindow").toUuid(); !target.isNull()) return target;
        DismissOnlyMenu menu(windowWidget(c.window)); applyTheme(&menu, interfaceTheme());
        for (const auto id : d->model.windowOrder()) {
            if (id == c.window || d->model.window(id)->kind != WindowKind::Workbench) continue;
            auto* action = menu.addAction(windowCaption(id)); action->setData(id);
        }
        if (auto* action = menu.exec(QCursor::pos())) return action->data().toUuid();
        return {};
    };
    const auto otherWorkbench = [this](const CommandContext& c) {
        return [this, c](WindowId id) { return id != c.window && d->model.window(id)->kind == WindowKind::Workbench; };
    };
    add("window.demote", QCoreApplication::translate("WindowSystem", "Convert to another window's floating window…"), "window", {},
        [this, chooseWorkbench, offerWindows, otherWorkbench](const CommandContext& c) {
            if (d->presentation == Presentation::External && c.args.value("targetWindow").toUuid().isNull())
                return offerWindows(c, "window.demote", otherWorkbench(c));
            const auto target = chooseWorkbench(c); return !target.isNull() && demoteWindow(c.window, target);
        },
        [this](const CommandContext& c) { const auto* w = d->model.window(c.window); return w && w->kind == WindowKind::Workbench && d->model.windowOrder().size() > 1; });
    add("window.reassignFamily", QCoreApplication::translate("WindowSystem", "Change the floating window's owner…"), "window", {},
        [this, chooseWorkbench, offerWindows, otherWorkbench](const CommandContext& c) {
            if (d->presentation == Presentation::External && c.args.value("targetWindow").toUuid().isNull())
                return offerWindows(c, "window.reassignFamily", otherWorkbench(c));
            const auto target = chooseWorkbench(c); return !target.isNull() && reassignFamily(c.window, target);
        },
        [this](const CommandContext& c) { const auto* w = d->model.window(c.window); return w && w->kind == WindowKind::Floating; });
    add("window.focusOwner", QCoreApplication::translate("WindowSystem", "Return to owner workbench"), "window", QKeySequence("Ctrl+Alt+Home"),
        [this](const CommandContext& c) { const auto* w = d->model.window(c.window); if (!w) return false; const auto root = d->model.familyRoot(w->familyId); showWindow(root); activateTab(context(root).tab); return true; }, hasWindow);
    struct CycleScope { QString id; const char* next; const char* previous; };
    const CycleScope scopes[] = {
        {"family", QT_TRANSLATE_NOOP("WindowSystem", "Switch to next window in family"), QT_TRANSLATE_NOOP("WindowSystem", "Switch to previous window in family")},
        {"all", QT_TRANSLATE_NOOP("WindowSystem", "Switch to next window"), QT_TRANSLATE_NOOP("WindowSystem", "Switch to previous window")},
        {"workbenches", QT_TRANSLATE_NOOP("WindowSystem", "Switch to next workbench window"), QT_TRANSLATE_NOOP("WindowSystem", "Switch to previous workbench window")}};
    for (const auto& scope : scopes) for (const bool forward : {true, false}) {
        QString key;
        if (scope.id == "family") key = forward ? "Ctrl+Alt+PgDown" : "Ctrl+Alt+PgUp";
        if (scope.id == "all") key = forward ? "Ctrl+Alt+Shift+PgDown" : "Ctrl+Alt+Shift+PgUp";
        const auto id = QStringLiteral("window.focus%1.%2").arg(forward ? "Next" : "Previous", scope.id);
        add(id, QCoreApplication::translate("WindowSystem", forward ? scope.next : scope.previous), "window", QKeySequence(key),
            [this, forward, scope](const CommandContext&) { focusWindowCycle(forward, scope.id); return true; });
    }
    add("window.redock", QCoreApplication::translate("WindowSystem", "Dock the floating window back into its owner"), "window", {},
        [this](const CommandContext& c) {
            const auto* w = d->model.window(c.window); if (!w) return false;
            const auto root = d->model.familyRoot(w->familyId);
            const auto result = d->model.moveAllTabsToWindow(c.window, root, Placement::Right);
            if (!applyResult(result)) return false;
            showWindow(root);
            return true;
        }, [this](const CommandContext& c) { const auto* w = d->model.window(c.window); return w && w->kind == WindowKind::Floating; });
    add("window.moveAllTabs", QCoreApplication::translate("WindowSystem", "Move all tabs in this window…"), "window", {},
        [this, offerWindows](const CommandContext& c) {
            const auto source = c.args.value("source", c.window).toUuid();
            auto target = c.args.value("targetWindow").toUuid();
            if (target.isNull() && d->presentation == Presentation::External)
                return offerWindows(c, "window.moveAllTabs", [source](WindowId id) { return id != source; });
            if (target.isNull()) {
                DismissOnlyMenu menu(windowWidget(c.window)); applyTheme(&menu, interfaceTheme());
                for (const auto id : d->model.windowOrder()) if (id != source) { auto* action = menu.addAction(windowCaption(id)); action->setData(id); }
                if (auto* action = menu.exec(QCursor::pos())) target = action->data().toUuid();
            }
            if (target.isNull()) return false;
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
        }, hasWindow);
    add("workspace.moveTabToWindow", QCoreApplication::translate("WindowSystem", "Move current tab to another window…"), "window", {},
        [this, chooseWindow, offerWindows](const CommandContext& c) {
            const auto tab = c.args.value("tab", c.tab).toUuid();
            const auto* source = d->model.group(d->model.groupForTab(tab));
            if (!source) return false;
            if (d->presentation == Presentation::External && !c.args.contains("targetWindow"))
                return offerWindows(c, "workspace.moveTabToWindow", [from = source->windowId](WindowId id) { return id != from; });
            const auto target = chooseWindow(source->windowId, c);
            if (target.isNull()) return false;
            const auto place = static_cast<Placement>(c.args.value("placement", int(Placement::Center)).toInt());
            return moveTabToWindow(tab, target, place);
        }, hasTab);
    add("pane.moveToWindow", QCoreApplication::translate("WindowSystem", "Merge current pane into active tab of a selected window…"), "window", {},
        [this, chooseWindow, offerWindows](const CommandContext& c) {
            const auto tab = c.args.value("tab", c.tab).toUuid();
            const auto pane = c.args.value("pane", c.pane).toUuid();
            const auto* source = d->model.group(d->model.groupForTab(tab));
            if (!source) return false;
            if (d->presentation == Presentation::External && !c.args.contains("targetWindow"))
                return offerWindows(c, "pane.moveToWindow", [from = source->windowId](WindowId id) { return id != from; });
            const auto target = chooseWindow(source->windowId, c);
            return !target.isNull() && movePaneToWindow(tab, pane, target,
                static_cast<Placement>(c.args.value("placement", int(Placement::Right)).toInt()));
        }, hasPane);
    add("pane.moveToTab", QCoreApplication::translate("WindowSystem", "Merge current pane into a selected tab…"), "layout", {},
        [this](const CommandContext& c) {
            const auto sourceTab = c.args.value("tab", c.tab).toUuid();
            const auto sourcePane = c.args.value("pane", c.pane).toUuid();
            auto target = c.args.value("targetTab").toUuid();
            if (!c.args.contains("targetTab") && d->presentation == Presentation::External) {
                CommandChoices choices;
                for (const auto window : d->model.windowOrder())
                    for (const auto tab : d->model.orderedTabs(window)) if (tab != sourceTab)
                        choices.append({{QStringLiteral("%1 — %2").arg(d->model.tab(tab)->title, windowCaption(window))}, {{"targetTab", tab}}});
                offerChoices(c, "pane.moveToTab", choices);
                return !choices.isEmpty();
            }
            if (!c.args.contains("targetTab")) {
                QPointer<QWidget> owner(windowWidget(c.window));
                DismissOnlyMenu picker;
                picker.setObjectName(QStringLiteral("PaneTabPicker"));
                applyTheme(&picker, interfaceTheme());
                for (const auto window : d->model.windowOrder())
                    for (const auto tab : d->model.orderedTabs(window)) if (tab != sourceTab) {
                        auto* action = picker.addAction(QStringLiteral("%1 — %2").arg(d->model.tab(tab)->title, windowCaption(window)));
                        action->setData(tab);
                    }
                if (picker.actions().isEmpty()) return false;
                if (owner) connect(owner, &QObject::destroyed, &picker, &QMenu::close);
                if (const auto* selected = picker.exec(QCursor::pos()); owner && selected) target = selected->data().toUuid();
            }
            return !target.isNull() && movePane(sourceTab, sourcePane, target, c.args.value("targetPane").toUuid(),
                static_cast<Placement>(c.args.value("placement", int(Placement::Right)).toInt()));
        }, hasPane);
    for (const bool forward : {false, true}) {
        const auto suffix = forward ? QStringLiteral("next") : QStringLiteral("previous");
        add("workspace.moveTabToWindow." + suffix, forward ? QCoreApplication::translate("WindowSystem", "Move current tab to the next window") : QCoreApplication::translate("WindowSystem", "Move current tab to the previous window"), "window", {},
            [this, forward](const CommandContext& c) { return moveTabToWindowCycle(c.tab, forward); },
            [this](const CommandContext& c) { return d->model.tab(c.tab) && d->model.windowOrder().size() > 1; });
        add("pane.moveToWindow." + suffix, forward ? QCoreApplication::translate("WindowSystem", "Merge current pane into the active tab of the next window") : QCoreApplication::translate("WindowSystem", "Merge current pane into the active tab of the previous window"), "window", {},
            [this, forward](const CommandContext& c) { return movePaneToWindowCycle(c.tab, c.pane, forward); },
            [this, hasPane](const CommandContext& c) { return hasPane(c) && d->model.windowOrder().size() > 1; });
        add("pane.moveToTab." + suffix, forward ? QCoreApplication::translate("WindowSystem", "Merge current pane into the next tab in this group") : QCoreApplication::translate("WindowSystem", "Merge current pane into the previous tab in this group"), "layout",
            QKeySequence(forward ? "Alt+PgDown" : "Alt+PgUp"),
            [this, forward](const CommandContext& c) { return movePaneToAdjacentTab(c.tab, c.pane, forward); },
            [this, hasPane](const CommandContext& c) { const auto* group = d->model.group(c.group); return hasPane(c) && group && group->tabs.size() > 1; });
    }
    add("workspace.moveTabToEdge", QCoreApplication::translate("WindowSystem", "Auto-hide current tab in sidebar"), "layout", {},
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
        }, hasTab);
    add("workspace.moveTabToEdgeBar", QCoreApplication::translate("WindowSystem", "Insert current tab into sidebar"), "layout", {},
        [this](const CommandContext& c) {
            const auto* group = d->model.group(d->model.groupForTab(c.args.value("tab", c.tab).toUuid()));
            const auto target = c.args.value("targetWindow", c.window).toUuid();
            const auto edge = static_cast<Edge>(c.args.value("edge", group ? int(group->edge) : int(Edge::Left)).toInt());
            return moveTabToEdgeBar(c.args.value("tab", c.tab).toUuid(), target, edge, c.args.value("index", -1).toInt());
        }, hasTab);
    add("window.moveAllToEdgeBar", QCoreApplication::translate("WindowSystem", "Insert all window tabs into sidebar"), "layout", {},
        [this](const CommandContext& c) {
            return moveAllTabsToEdgeBar(c.args.value("source", c.window).toUuid(), c.args.value("targetWindow").toUuid(),
                static_cast<Edge>(c.args.value("edge", int(Edge::Left)).toInt()), c.args.value("index", -1).toInt());
        }, hasWindow);
    for (const bool next : {false, true}) {
        auto canReorder = [this](const CommandContext& c) {
            const auto* group = d->model.group(d->model.groupForTab(c.tab));
            if (!group) return false;
            const auto tabs = group->location == GroupLocation::AutoHide
                ? d->model.autoHiddenTabs(group->windowId, group->edge) : group->tabs;
            return tabs.contains(c.tab) && tabs.size() > 1;
        };
        add(next ? "workspace.reorderTab.next" : "workspace.reorderTab.previous",
            next ? QCoreApplication::translate("WindowSystem", "Move current tab one position right") : QCoreApplication::translate("WindowSystem", "Move current tab one position left"), "layout",
            QKeySequence(next ? "Ctrl+Shift+PgDown" : "Ctrl+Shift+PgUp"),
            [this, next](const CommandContext& c) { return reorderTab(c.tab, next); }, canReorder);
    }
    add("window.moveAllToEdge", QCoreApplication::translate("WindowSystem", "Auto-hide all window tabs in target sidebar"), "layout", {},
        [this](const CommandContext& c) {
            const auto source = c.args.value("source", c.window).toUuid();
            const auto target = c.args.value("targetWindow").toUuid(); if (target.isNull()) return false;
            return moveAllTabsToEdge(source, target, static_cast<Edge>(c.args.value("edge", 0).toInt()), c.args.value("pinned").toBool());
        }, hasWindow);
    const QVector<QPair<QString, Placement>> directions = {{"left", Placement::Left}, {"right", Placement::Right}, {"up", Placement::Top}, {"down", Placement::Bottom}};
    // Whole titles per direction, ordered left, right, up, down; joining
    // translated fragments would fix one language's word order.
    struct DirectionTitles { const char* focusGroup[4]; const char* focusPane[4]; const char* moveTab[4]; const char* movePane[4]; const char* swapPane[4]; const char* resizeGroup[4]; const char* resizePane[4]; const char* createGroup[4]; const char* splitPane[4]; const char* hideTab[4]; };
    static constexpr DirectionTitles directionTitles{
        {QT_TRANSLATE_NOOP("WindowSystem", "Focus tab group to the left"), QT_TRANSLATE_NOOP("WindowSystem", "Focus tab group to the right"), QT_TRANSLATE_NOOP("WindowSystem", "Focus tab group above"), QT_TRANSLATE_NOOP("WindowSystem", "Focus tab group below")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Focus pane to the left"), QT_TRANSLATE_NOOP("WindowSystem", "Focus pane to the right"), QT_TRANSLATE_NOOP("WindowSystem", "Focus pane above"), QT_TRANSLATE_NOOP("WindowSystem", "Focus pane below")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Move current tab to the tab group to the left"), QT_TRANSLATE_NOOP("WindowSystem", "Move current tab to the tab group to the right"), QT_TRANSLATE_NOOP("WindowSystem", "Move current tab to the tab group above"), QT_TRANSLATE_NOOP("WindowSystem", "Move current tab to the tab group below")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Merge current pane into the active tab of the group to the left"), QT_TRANSLATE_NOOP("WindowSystem", "Merge current pane into the active tab of the group to the right"), QT_TRANSLATE_NOOP("WindowSystem", "Merge current pane into the active tab of the group above"), QT_TRANSLATE_NOOP("WindowSystem", "Merge current pane into the active tab of the group below")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Swap with the pane to the left"), QT_TRANSLATE_NOOP("WindowSystem", "Swap with the pane to the right"), QT_TRANSLATE_NOOP("WindowSystem", "Swap with the pane above"), QT_TRANSLATE_NOOP("WindowSystem", "Swap with the pane below")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Resize tab group left"), QT_TRANSLATE_NOOP("WindowSystem", "Resize tab group right"), QT_TRANSLATE_NOOP("WindowSystem", "Resize tab group up"), QT_TRANSLATE_NOOP("WindowSystem", "Resize tab group down")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Resize pane left"), QT_TRANSLATE_NOOP("WindowSystem", "Resize pane right"), QT_TRANSLATE_NOOP("WindowSystem", "Resize pane up"), QT_TRANSLATE_NOOP("WindowSystem", "Resize pane down")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Create tab group to the left"), QT_TRANSLATE_NOOP("WindowSystem", "Create tab group to the right"), QT_TRANSLATE_NOOP("WindowSystem", "Create tab group above"), QT_TRANSLATE_NOOP("WindowSystem", "Create tab group below")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Split pane left"), QT_TRANSLATE_NOOP("WindowSystem", "Split pane right"), QT_TRANSLATE_NOOP("WindowSystem", "Split pane up"), QT_TRANSLATE_NOOP("WindowSystem", "Split pane down")},
        {QT_TRANSLATE_NOOP("WindowSystem", "Auto-hide current tab on the left sidebar"), QT_TRANSLATE_NOOP("WindowSystem", "Auto-hide current tab on the right sidebar"), QT_TRANSLATE_NOOP("WindowSystem", "Auto-hide current tab on the top sidebar"), QT_TRANSLATE_NOOP("WindowSystem", "Auto-hide current tab on the bottom sidebar")}};
    for (int index = 0; index < directions.size(); ++index) {
        const auto& direction = directions[index];
        const auto title = [index](const char* const (&titles)[4]) { return QCoreApplication::translate("WindowSystem", titles[index]); };
        const auto keyName = direction.first == "up" ? "Up" : direction.first == "down" ? "Down" : direction.first == "left" ? "Left" : "Right";
        add("workspace.focusGroup." + direction.first, title(directionTitles.focusGroup), "layout", QKeySequence("Ctrl+Alt+" + QString(keyName)),
            [this, direction](const CommandContext& c) { return navigate(direction.second, false, c); });
        add("pane.focus." + direction.first, title(directionTitles.focusPane), "layout", QKeySequence("Alt+" + QString(keyName)),
            [this, direction](const CommandContext& c) { return navigate(direction.second, true, c); });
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
                auto options = d->descriptors.value(c.pane); options.title += QCoreApplication::translate("WindowSystem", " · New group");
                if (d->presentation == Presentation::External) return !addTabToNewGroup(c.window, options, c.group, direction.second).isNull();
                const QPointer<WindowManager> self(this);
                auto* created = createContent(options, {});
                // A factory that destroys its manager may return a child that
                // was already deleted with it. Do not inspect that raw result.
                if (!self) return false;
                const QPointer<QWidget> content(created); if (!content) return false;
                const auto tab = addTabToNewGroup(c.window, content.data(), options, c.group, direction.second);
                if (tab.isNull()) { delete content.data(); return false; }
                return !self.isNull();
            }, [this](const CommandContext& c) { const auto* group = d->model.group(c.group); return d->model.tab(c.tab) && group && group->location != GroupLocation::AutoHide; });
        add("pane.split." + direction.first, title(directionTitles.splitPane), "layout",
            direction.second == Placement::Right ? QKeySequence("Ctrl+Shift+E") : direction.second == Placement::Bottom ? QKeySequence("Ctrl+Shift+O") : QKeySequence{},
            [this, direction](const CommandContext& c) {
                if (d->presentation == Presentation::External) return !splitPane(c.tab, c.pane, direction.second).isNull();
                const QPointer<WindowManager> self(this);
                auto* created = createContent(d->descriptors.value(c.pane), {});
                if (!self) return false;
                const QPointer<QWidget> content(created); if (!content) return false;
                const auto pane = splitPane(c.tab, c.pane, content.data(), direction.second);
                if (pane.isNull()) { delete content.data(); return false; } return !self.isNull();
            }, hasTab);
        const auto edge = direction.second == Placement::Left ? Edge::Left : direction.second == Placement::Right ? Edge::Right : direction.second == Placement::Top ? Edge::Top : Edge::Bottom;
        add("workspace.hideToEdge." + direction.first, title(directionTitles.hideTab), "layout", {},
            [this, edge](const CommandContext& c) { return moveTabToEdge(c.tab, edge); }, hasTab);
    }
    for (const bool next : {true, false}) add(next ? "workspace.nextTab" : "workspace.previousTab",
        next ? QCoreApplication::translate("WindowSystem", "Next tab in current group") : QCoreApplication::translate("WindowSystem", "Previous tab in current group"), "view",
        QKeySequence(next ? "Ctrl+PgDown" : "Ctrl+PgUp"), [this, next](const CommandContext& c) {
            const auto* group = d->model.group(c.group); if (!group || group->tabs.isEmpty()) return false;
            const auto index = (group->tabs.indexOf(c.tab) + (next ? 1 : group->tabs.size() - 1)) % group->tabs.size();
            return activateTab(group->tabs[index]);
        }, hasTab);
    add("workspace.pinGroup", QCoreApplication::translate("WindowSystem", "Pin sidebar tab group"), "layout", {},
        [this](const CommandContext& c) { return pinGroup(c.group, true); },
        [this](const CommandContext& c) { const auto* g = d->model.group(c.group); return g && g->location == GroupLocation::AutoHide; });
    add("workspace.unpinGroup", QCoreApplication::translate("WindowSystem", "Unpin to sidebar"), "layout", {},
        [this](const CommandContext& c) { return pinGroup(c.group, false); },
        [this](const CommandContext& c) { const auto* g = d->model.group(c.group); return g && g->location == GroupLocation::Pinned; });
    add("workspace.pinTab", QCoreApplication::translate("WindowSystem", "Pin current sidebar tab"), "layout", {},
        [this](const CommandContext& c) { return pinTab(c.tab, true); },
        [this](const CommandContext& c) { const auto* g = d->model.group(d->model.groupForTab(c.tab)); return g && g->location == GroupLocation::AutoHide; });
    add("workspace.unpinTab", QCoreApplication::translate("WindowSystem", "Unpin current tab"), "layout", {},
        [this](const CommandContext& c) { return pinTab(c.tab, false); },
        [this](const CommandContext& c) { const auto* g = d->model.group(d->model.groupForTab(c.tab)); return g && g->location == GroupLocation::Pinned; });
    for (const bool pinned : {true, false}) add(pinned ? "workspace.pinEdge" : "workspace.unpinEdge",
        pinned ? QCoreApplication::translate("WindowSystem", "Pin all tabs on this side") : QCoreApplication::translate("WindowSystem", "Unpin all tabs on this side"), "layout", {},
        [this, pinned](const CommandContext& c) {
            const auto* group = d->model.group(c.group);
            const auto edge = static_cast<Edge>(c.args.value("edge", group ? int(group->edge) : int(Edge::Left)).toInt());
            return pinEdge(c.window, edge, pinned);
        }, hasWindow);
    const auto canStick = [this](const CommandContext& c) {
        const auto* g = d->model.group(d->model.groupForTab(c.tab));
        return g && g->location != GroupLocation::AutoHide && !d->model.isTabSticky(c.tab);
    };
    const auto isSticky = [this](const CommandContext& c) { return d->model.isTabSticky(c.tab); };
    add("tab.stick", QCoreApplication::translate("WindowSystem", "Stick tab to front"), "layout", {},
        [this](const CommandContext& c) { return setTabSticky(c.tab, true); }, canStick);
    add("tab.unstick", QCoreApplication::translate("WindowSystem", "Unstick tab"), "layout", {},
        [this](const CommandContext& c) { return setTabSticky(c.tab, false); }, isSticky);
    add("tab.toggleSticky", QCoreApplication::translate("WindowSystem", "Stick or unstick tab"), "layout", {},
        [this](const CommandContext& c) { return setTabSticky(c.tab, !d->model.isTabSticky(c.tab)); },
        [canStick, isSticky](const CommandContext& c) { return canStick(c) || isSticky(c); });
    for (const auto& scope : {QStringLiteral("left"), QStringLiteral("right"), QStringLiteral("others"), QStringLiteral("all")}) {
        const auto title = scope == "left" ? QCoreApplication::translate("WindowSystem", "Close tabs to the left") : scope == "right" ? QCoreApplication::translate("WindowSystem", "Close tabs to the right")
            : scope == "others" ? QCoreApplication::translate("WindowSystem", "Close other tabs") : QCoreApplication::translate("WindowSystem", "Close all tabs in this group");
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
    add("workspace.restoreGroupToCenter", QCoreApplication::translate("WindowSystem", "Move sidebar tab group back to center"), "layout", {},
        [this](const CommandContext& c) { return moveGroupToCenter(c.group); }, hasTab);
    add("pane.extractFloating", QCoreApplication::translate("WindowSystem", "Move current pane to a floating window"), "window", {},
        [this](const CommandContext& c) { return !extractPane(c.tab, c.pane, WindowKind::Floating).isNull(); }, hasTab);
    add("pane.extractWorkbench", QCoreApplication::translate("WindowSystem", "Move current pane to a workbench window"), "window", {},
        [this](const CommandContext& c) { return !extractPane(c.tab, c.pane, WindowKind::Workbench).isNull(); }, hasTab);
    // Closing a tab's last pane closes the tab, so the same protection applies.
    add("pane.close", QCoreApplication::translate("WindowSystem", "Close current pane"), "layout", QKeySequence("Ctrl+Shift+W"),
        [this, shortcutKeepsSticky](const CommandContext& c) {
            return (d->model.panes(c.tab).size() == 1 && shortcutKeepsSticky(c.tab)) || closePane(c.tab, c.pane);
        }, hasTab);
    add("window.toggleStripsLock", QCoreApplication::translate("WindowSystem", "Lock or unlock menus and toolbars"), "tools", {},
        [this](const CommandContext& c) {
            if (!toolbarEditor(c.window)) return false;
            if (c.args.contains("locked") && c.args.value("locked").metaType().id() != QMetaType::Bool) return false;
            return setToolbarsLocked(c.window, c.args.value("locked", !toolbarsLocked(c.window)).toBool());
        },
        [this](const CommandContext& c) { return toolbarEditor(c.window) != nullptr; });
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
            // The model names the tree that holds the node; only that tab view
            // or window surface can have built its splitter.
            QWidget* owner = nullptr;
            QSplitter* splitter = nullptr;
            if (const auto tree = d->model.ownerOfNode(node)) {
                if (tree->kind == LayoutModel::NodeOwner::Kind::Tab) {
                    if (auto* view = d->tabs.value(tree->owner).data()) { owner = view; splitter = view->splitterFor(node); }
                } else if (auto* window = d->windows.value(tree->owner).data()) {
                    owner = window->surface(); splitter = window->surface()->splitterFor(node);
                }
            }
            if (splitter && splitter->isVisibleTo(owner)) {
                const auto sizes = splitter->sizes();
                const int available = qMax(1000, sizes.value(0) + sizes.value(1));
                const QSignalBlocker suppressFeedback(splitter);
                const SplitterLayoutPass pass;
                splitter->setSizes({qRound(available * ratio), qRound(available * (1. - ratio))});
            }
            emit layoutChanged();
            return true;
        });
    add("layout.setEdgeExtent", QCoreApplication::translate("WindowSystem", "Set pinned sidebar region size"), "layout", {},
        [this](const CommandContext& c) { const auto result = d->model.setEdgeGroupExtent(c.args.value("group").toUuid(), c.args.value("extent").toInt()); if (result) { d->drag->releaseForMutation(); emit layoutChanged(); } return result.ok; });
}
void WindowManager::showTabMenu(TabId tab, QPoint global)
{
    if (!d->model.tab(tab)) return;
    const auto group = d->model.groupForTab(tab); const auto window = d->model.group(group)->windowId;
    auto captured = context(window);
    // A context menu targets the clicked label without navigating away from
    // the content the user is currently reading (including an open peek).
    captured.group = group; captured.tab = tab; captured.pane = d->model.tab(tab)->activePane;
    if (d->presentation == Presentation::External) { emit contextMenuRequested(CommandMenuSurface::Tab, captured, global); return; }
    const QPointer<WindowManager> self(this);
    DismissOnlyMenu menu(windowWidget(window)); applyTheme(&menu, interfaceTheme());
    appendTabPresentationActions(&menu, this, captured);
    populateContextMenu(&menu, CommandMenuSurface::Tab, this, captured);
    menu.exec(global);
}
void WindowManager::showWindowMenu(WindowId window, QPoint global)
{
    const auto* record = d->model.window(window); if (!record) return;
    const auto captured = context(window);
    if (d->presentation == Presentation::External) { emit contextMenuRequested(CommandMenuSurface::Window, captured, global); return; }
    DismissOnlyMenu menu(windowWidget(window)); applyTheme(&menu, interfaceTheme());
    populateContextMenu(&menu, CommandMenuSurface::Window, this, captured);
    menu.exec(global);
}
void WindowManager::showPaneMenu(TabId tab, PaneId pane, QPoint global, QObject* content)
{
    if (!d->model.panes(tab).contains(pane)) return;
    const QPointer<QObject> source(content);
    activateTab(tab); focusPane(tab, pane);
    const auto group = d->model.groupForTab(tab); const auto window = d->model.group(group)->windowId;
    const auto captured = context(window);
    if (d->presentation == Presentation::External) { emit contextMenuRequested(CommandMenuSurface::Pane, captured, global, source); return; }
    QMenu* menu = nullptr;
    for (auto* editor = qobject_cast<QWidget*>(source.data()); editor; editor = editor->parentWidget()) {
        if (auto* plain = qobject_cast<QPlainTextEdit*>(editor)) { menu = plain->createStandardContextMenu(); break; }
        if (auto* rich = qobject_cast<QTextEdit*>(editor)) { menu = rich->createStandardContextMenu(); break; }
        if (auto* input = qobject_cast<QLineEdit*>(editor)) { menu = input->createStandardContextMenu(); break; }
        if (editor->property("paneId").toUuid() == pane) break;
    }
    if (!menu) menu = new DismissOnlyMenu(windowWidget(window));
    QPointer<QMenu> retained(menu); applyTheme(menu, interfaceTheme());
    populateContextMenu(menu, CommandMenuSurface::Pane, this, captured);
    menu->exec(global);
    delete retained.data();
}
} // namespace window_system
