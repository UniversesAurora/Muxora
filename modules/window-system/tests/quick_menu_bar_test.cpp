// SPDX-License-Identifier: MIT
// Phase 10.4d/k: menu bar commands, input and lifetime. Dimensions: window
// kind, visible/folded roots, Alt gestures, focus return, registry changes
// and owner destruction. Popup command trees are in quick_popup_menu_test.
#include "quick/popup_menu.hpp"
#include "quick/menu_bar_overflow.hpp"
#include "localization/display_names.hpp"
#include "platform/keyboard_cues.hpp"
#include "native_input.hpp"
#include "quick_menu_test_support.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <window_system/interface_appearance.hpp>
#include <window_system/localization.hpp>
#include <QContextMenuEvent>
#include <QCursor>
#include <QScreen>
#include <QQuickWindow>
#include <QTest>
#include <QRegularExpression>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

using namespace window_system;
using namespace quick_menu_test;

class QuickMenuBarTest final : public QObject {
    Q_OBJECT
private slots:
    void init()
    {
        QTest::failOnWarning(QRegularExpression(".*(Unable to assign|TypeError|ReferenceError|Binding loop).*"));
        // An open menu follows the root under the real cursor, which native
        // input leaves on the next test's menu bar. Keep it off the windows.
        QCursor::setPos(QGuiApplication::primaryScreen()->availableGeometry().bottomRight() - QPoint(16, 16));
    }

    // As Windows menus: access keys are underlined only while Alt is held,
    // and in a menu opened with it until it closes, unless the system asks
    // for them always.
    void menuAccessKeysShowWithTheKeyboard()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(1000, 600)});
        manager.addTab(window, {QStringLiteral("Content")});
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* bar = namedItem(view->contentItem(), QStringLiteral("MenuStrip"));
        QVERIFY(bar);
        auto* session = qobject_cast<quick::PopupMenu*>(bar->property("session").value<QObject*>());
        QVERIFY(session);
        const bool always = keyboardCuesAlwaysShown();
        QCOMPARE(session->mnemonicsShown(), always);
        QTest::keyPress(view, Qt::Key_Alt, Qt::AltModifier);
        QVERIFY(session->mnemonicsShown());
        QTest::keyRelease(view, Qt::Key_Alt, Qt::NoModifier);
        QVERIFY(session->mnemonicsShown());
        QTest::keyClick(view, Qt::Key_F);
        QTRY_VERIFY(popup(view));
        QTest::keyClick(popup(view), Qt::Key_Escape);
        QTRY_VERIFY(!popup(view));
        QTRY_VERIFY(!session->overflow()->keyboardItem());
        QCOMPARE(session->mnemonicsShown(), always);
        // Alt+F opens the File menu; it keeps the underlines after Alt goes up.
        QTest::keyPress(view, Qt::Key_Alt, Qt::AltModifier);
        QTest::keyClick(view, Qt::Key_F, Qt::AltModifier);
        QTRY_VERIFY(popup(view));
        QTest::keyRelease(popup(view), Qt::Key_Alt, Qt::NoModifier);
        QVERIFY(session->mnemonicsShown());
        QTest::keyClick(popup(view), Qt::Key_Escape);
        QTRY_VERIFY(!popup(view));
        QTRY_COMPARE(session->mnemonicsShown(), always);
    }

    void menuBarNavigationCanReleaseTheWorkspace()
    {
        WindowManager manager(WindowManager::Presentation::External);
        auto workspace = std::make_unique<QuickWorkspace>(manager);
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(1000, 600)});
        const auto tab = manager.addTab(window, {QStringLiteral("Content")});
        QTRY_VERIFY(workspace->window(window));
        QPointer<QQuickWindow> view(workspace->window(window));
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        workspace->content(manager.model().panes(tab).first())->forceActiveFocus();
        auto* bar = namedItem(view->contentItem(), QStringLiteral("MenuStrip"));
        QVERIFY(bar);
        auto* session = qobject_cast<quick::PopupMenu*>(bar->property("session").value<QObject*>());
        QVERIFY(session);
        auto* navigation = session->overflow();
        QObject::connect(navigation, &quick::MenuBarOverflow::keyboardModeChanged, &manager, [&] {
            if (navigation->keyboardItem()) workspace.reset();
        });
        QTest::keyPress(view, Qt::Key_Alt, Qt::AltModifier);
        QTest::keyRelease(view, Qt::Key_Alt, Qt::NoModifier);
        QTRY_VERIFY(!view);
        QVERIFY(!workspace);
    }

    void menuBarKeyboardNavigation_data()
    {
        QTest::addColumn<int>("width");
        QTest::newRow("wide") << 1000;
        QTest::newRow("folded") << 380;
    }

    void menuBarKeyboardNavigation()
    {
        QFETCH(int, width);
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(width, 600)});
        const auto tab = manager.addTab(window, {QStringLiteral("Content")});
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* content = workspace.content(manager.model().panes(tab).first());
        QVERIFY(content);
        content->forceActiveFocus();
        auto* bar = namedItem(view->contentItem(), QStringLiteral("MenuStrip"));
        QVERIFY(bar);
        auto* session = qobject_cast<quick::PopupMenu*>(bar->property("session").value<QObject*>());
        QVERIFY(session);
        auto* navigation = session->overflow();
        QTest::keyPress(view, Qt::Key_Alt, Qt::AltModifier);
        QTest::keyRelease(view, Qt::Key_Alt, Qt::NoModifier);
        QVERIFY(navigation->keyboardItem());
        QVERIFY(navigation->keyboardItem()->isVisible());
        QVERIFY(session->mnemonicsShown());
        QTest::keyClick(view, Qt::Key_Right);
        QVERIFY(navigation->keyboardItem());
        if (width == 1000) QCOMPARE(navigation->keyboardItem()->objectName(), QStringLiteral("view"));
        else QVERIFY(bar->property("firstHiddenIndex").toInt() < bar->property("count").toInt());
        QTest::keyClick(view, Qt::Key_Down);
        QTRY_VERIFY(popup(view));
        QTest::keyClick(popup(view), Qt::Key_Escape);
        QTRY_VERIFY(!popup(view));
        QTRY_VERIFY(!navigation->keyboardItem());
        QTRY_VERIFY(content->hasActiveFocus());
        QCOMPARE(session->mnemonicsShown(), keyboardCuesAlwaysShown());
        QTest::keyPress(view, Qt::Key_Alt, Qt::AltModifier);
        QTest::keyClick(view, Qt::Key_Escape, Qt::AltModifier);
        QTest::keyRelease(view, Qt::Key_Alt, Qt::NoModifier);
        QVERIFY(!navigation->keyboardItem());
        QTest::keyPress(view, Qt::Key_Alt, Qt::AltModifier);
        QTest::keyRelease(view, Qt::Key_Alt, Qt::NoModifier);
        QVERIFY(navigation->keyboardItem());
        QTest::keyPress(view, Qt::Key_Alt, Qt::AltModifier);
        QTest::keyRelease(view, Qt::Key_Alt, Qt::NoModifier);
        QVERIFY(!navigation->keyboardItem());
        QVERIFY(content->hasActiveFocus());
        QTest::keyPress(view, Qt::Key_Alt, Qt::AltModifier);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, content->mapToScene(content->boundingRect().center()).toPoint());
        QTest::keyRelease(view, Qt::Key_Alt, Qt::NoModifier);
        QVERIFY(!navigation->keyboardItem());
        QTest::keyPress(view, Qt::Key_Alt, Qt::AltModifier);
        QTest::keyRelease(view, Qt::Key_Alt, Qt::NoModifier);
        QVERIFY(navigation->keyboardItem());
        QQuickWindow other;
        other.resize(200, 120); other.show(); other.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&other));
        QTRY_VERIFY(!navigation->keyboardItem());
        QVERIFY(content->hasFocus());
    }

    // Each menu title gets the width it measured: Chinese titles once showed
    // only their first character, the rest faded out.
    void menuBarTitlesHaveTheirWidth()
    {
        TranslationManager translations;
        QVERIFY(translations.installLanguage(UiLanguage::SimplifiedChinese));
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(1200, 600)});
        manager.addTab(window, {QStringLiteral("Content")});
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(view));
        // Titles that do not fit move to the overflow menu; the rest are checked.
        QTRY_VERIFY(namedItem(view->contentItem(), QStringLiteral("file")) && namedItem(view->contentItem(), QStringLiteral("file"))->width() > 0);
        int shown = 0;
        for (const auto* id : {"file", "view", "layout", "window", "tools", "help"}) {
            auto* item = namedItem(view->contentItem(), QString::fromLatin1(id));
            QVERIFY(item);
            if (item->width() <= 0) continue;
            ++shown;
            auto* label = item->property("contentItem").value<QQuickItem*>();
            QVERIFY(label);
            QVERIFY(item->property("text").toString().contains(QStringLiteral("(&")));
            QCOMPARE(label->width(), label->implicitWidth());
        }
        QVERIFY(shown >= 4);
    }

    void menuBarUsesLateCommandsAndItsOwnWindow_data()
    {
        QTest::addColumn<bool>("floating");
        QTest::newRow("workbench") << false;
        QTest::newRow("floating") << true;
    }
    // A late command runs once from the menu and once from its shortcut,
    // in the window, tab and pane of the bar's own window; a floating
    // window's split pane keeps the focus. Unavailable, it does not run.
    void menuBarUsesLateCommandsAndItsOwnWindow()
    {
        QFETCH(bool, floating);
        InterfaceAppearanceController appearance;
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto owner = manager.createWindow();
        manager.addTab(owner, {QStringLiteral("Owner")});
        const auto window = floating ? manager.createWindow(WindowKind::Floating, {}, owner) : owner;
        const auto tab = floating ? manager.addTab(window, {QStringLiteral("Floating")}) : manager.context(owner).tab;
        const auto pane = floating ? manager.splitPane(tab, manager.model().tab(tab)->activePane, Placement::Right)
                                   : manager.model().tab(tab)->activePane;
        QVERIFY(manager.focusPane(tab, pane));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        workspace.content(pane)->forceActiveFocus();
        auto* bar = namedItem(view->contentItem(), QStringLiteral("MenuStrip")); QVERIFY(bar);
        bool enabled = false;
        int runs = 0;
        CommandContext invoked;
        Command command;
        command.id = "test.menuBar"; command.title = "Run late command"; command.menuPath = {"tools"};
        command.enabled = [&](const CommandContext&) { return enabled; };
        command.execute = [&](const CommandContext& context) { invoked = context; ++runs; return true; };
        QVERIFY(manager.commands().add(std::move(command)));
        auto changed = appearance.appearance(); changed.fontSize += 2; changed.zoomLevel = 0.5;
        QVERIFY(appearance.setAppearance(changed));
        QTest::keyClick(view, Qt::Key_T, Qt::AltModifier);
        QTRY_VERIFY(popup(view));
        auto* menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        QTRY_VERIFY(namedItem(menu->contentItem(), QStringLiteral("test.menuBar")));
        QTest::keyClick(menu, Qt::Key_Left);
        QTRY_VERIFY(popup(view) && namedItem(popup(view)->contentItem(), QStringLiteral("window.select")));
        QTest::keyClick(popup(view), Qt::Key_Right);
        QTRY_VERIFY(popup(view) && namedItem(popup(view)->contentItem(), QStringLiteral("test.menuBar")));
        menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto* action = namedItem(menu->contentItem(), QStringLiteral("test.menuBar"));
        QVERIFY(!action->isEnabled());
        enabled = true;
        QVERIFY(manager.commands().setShortcut("test.menuBar", QKeySequence("Ctrl+Alt+M")));
        QTRY_VERIFY(action->isEnabled());
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, action->mapToScene(action->boundingRect().center()).toPoint());
        QTRY_COMPARE(runs, 1);
        QCOMPARE(invoked.window, window); QCOMPARE(invoked.tab, tab); QCOMPARE(invoked.pane, pane);
        QCOMPARE(invoked.group, manager.model().groupForTab(tab));
        QTRY_VERIFY(!popup(view));
        QTRY_VERIFY(workspace.content(pane)->hasActiveFocus());
        QCOMPARE(describeCommandAction(&manager, "test.menuBar", manager.context(window))->shortcut,
                 QKeySequence("Ctrl+Alt+M").toString(QKeySequence::NativeText));
        QTest::keyClick(view, Qt::Key_M, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(runs, 2); QCOMPARE(invoked.pane, pane);
        enabled = false;
        QTest::keyClick(view, Qt::Key_T, Qt::AltModifier);
        QTRY_VERIFY(popup(view));
        menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        QTRY_VERIFY((action = namedItem(menu->contentItem(), QStringLiteral("test.menuBar"))) && !action->isEnabled());
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, action->mapToScene(action->boundingRect().center()).toPoint());
        QTest::keyClick(menu, Qt::Key_Escape);
        QTRY_VERIFY(!popup(view));
        QCOMPARE(runs, 2);
        const auto point = bar->mapToScene(bar->boundingRect().center()).toPoint();
        QContextMenuEvent context(QContextMenuEvent::Mouse, point, view->mapToGlobal(point));
        QCoreApplication::sendEvent(view, &context);
        QTRY_VERIFY(popup(view));
        menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        action = namedItem(menu->contentItem(), QStringLiteral("presentation.toggleNumbers")); QVERIFY(action);
        // The strip's menu acts on the window's group: the global toggles show
        // their values and the group can close; a toggle leaves the group.
        auto* icons = namedItem(menu->contentItem(), QStringLiteral("presentation.toggleIcons"));
        auto* plus = namedItem(menu->contentItem(), QStringLiteral("presentation.toggleNewTabButton"));
        auto* close = namedItem(menu->contentItem(), QStringLiteral("group.close"));
        QVERIFY(icons && plus && close);
        QVERIFY(icons->property("checked").toBool() && plus->property("checked").toBool() && !action->property("checked").toBool());
        QVERIFY(close->isEnabled());
        const auto group = manager.model().groupForTab(tab);
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, action->mapToScene(action->boundingRect().center()).toPoint());
        QTRY_VERIFY(manager.tabAppearance().showNumbers);
        QVERIFY(manager.model().group(group));
        QCOMPARE(manager.model().groupForTab(tab), group);
    }

    // The window list follows windows opened and closed after the bar. The
    // chosen window comes back from minimized with its tab, and the list then
    // checks it; an unknown target is refused.
    void menuBarWindowListTracksWindowsCreatedAfterItsBar()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto first = manager.createWindow(); manager.addTab(first, {QStringLiteral("First")});
        QTRY_VERIFY(workspace.window(first));
        const auto retired = manager.createWindow(); manager.addTab(retired, {QStringLiteral("Retired")});
        const auto target = manager.createWindow(); manager.addTab(target, {QStringLiteral("Target")});
        const auto targetTab = manager.addTab(target, {QStringLiteral("Kept")});
        QTRY_VERIFY(workspace.window(target));
        QVERIFY(QTest::qWaitForWindowExposed(workspace.window(target)));
        workspace.window(target)->showMinimized();
        QTRY_VERIFY(workspace.window(target)->windowStates() & Qt::WindowMinimized);
        auto* view = workspace.window(first);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* bar = namedItem(view->contentItem(), QStringLiteral("MenuStrip")); QVERIFY(bar);
        auto* button = namedItem(bar, QStringLiteral("window")); QVERIFY(button);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, button->mapToScene(button->boundingRect().center()).toPoint());
        QTRY_VERIFY(popup(view));
        auto* menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        QTRY_VERIFY(namedItem(menu->contentItem(), retired.toString(QUuid::WithoutBraces)));
        const QPointer<QQuickItem> removed(namedItem(menu->contentItem(), retired.toString(QUuid::WithoutBraces)));
        QVERIFY(manager.requestCloseWindow(retired));
        QTRY_VERIFY(!removed);
        QVERIFY(menu->isVisible());
        auto* activate = namedItem(menu->contentItem(), target.toString(QUuid::WithoutBraces)); QVERIFY(activate);
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, activate->mapToScene(activate->boundingRect().center()).toPoint());
        QTRY_COMPARE(manager.context().window, target);
        QTRY_VERIFY(workspace.window(target)->isActive());
        QVERIFY(!(workspace.window(target)->windowStates() & Qt::WindowMinimized));
        QCOMPARE(manager.context(target).tab, targetTab);
        view = workspace.window(target);
        bar = namedItem(view->contentItem(), QStringLiteral("MenuStrip")); QVERIFY(bar);
        button = namedItem(bar, QStringLiteral("window")); QVERIFY(button);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, button->mapToScene(button->boundingRect().center()).toPoint());
        QTRY_VERIFY(popup(view));
        menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        QQuickItem* chosen = nullptr;
        QTRY_VERIFY((chosen = namedItem(menu->contentItem(), target.toString(QUuid::WithoutBraces))));
        QVERIFY(chosen->property("checked").toBool());
        QVERIFY(!namedItem(menu->contentItem(), first.toString(QUuid::WithoutBraces))->property("checked").toBool());
        QTest::keyClick(menu, Qt::Key_Escape);
        QTRY_VERIFY(!popup(view));
        QVERIFY(!manager.execute("window.activate", {{"targetWindow", QUuid::createUuid()}}, first));
        QCOMPARE(manager.context().window, target);
    }

    void menuBarReleasesRemovedRootContributions_data()
    {
        QTest::addColumn<bool>("selfUnloading");
        QTest::newRow("register-remove") << false;
        QTest::newRow("unload-from-enabled-query") << true;
    }

    void menuBarReleasesRemovedRootContributions()
    {
        QFETCH(bool, selfUnloading);
        bool removeOnCheck = selfUnloading;
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto root = manager.createWindow();
        manager.addTab(root, {QStringLiteral("Owner")});
        const auto floating = manager.createWindow(WindowKind::Floating, {}, root);
        manager.addTab(floating, {QStringLiteral("Floating")});
        Command retained;
        retained.id = "test.retained"; retained.title = "Retained"; retained.menuPath = {"tools", "Shared"};
        retained.execute = [](const CommandContext&) { return true; };
        QVERIFY(manager.commands().add(std::move(retained)));
        struct Owner {
            QQuickWindow* window;
            QQuickItem* bar;
            QPointer<QQuickItem> tools;
            qsizetype objects;
            QPointer<QQuickItem> shared;
            QPointer<QObject> sharedMenu;
        };
        QVector<Owner> owners;
        for (const auto id : {root, floating}) {
            QTRY_VERIFY(workspace.window(id));
            auto* view = workspace.window(id);
            auto* bar = namedItem(view->contentItem(), QStringLiteral("MenuStrip")); QVERIFY(bar);
            auto* tools = namedItem(bar, QStringLiteral("tools")); QVERIFY(tools);
            owners.append({view, bar, tools, view->findChildren<QObject*>().size(), {}, {}});
        }
        const auto containsCommand = [](auto&& self, const QVector<MenuItemDescription>& items, const QString& id) -> bool {
            for (const auto& item : items) if (item.commandId == id || self(self, item.children, id)) return true;
            return false;
        };
        for (int iteration = 0; iteration < (selfUnloading ? 1 : 100); ++iteration) {
            const auto id = QStringLiteral("test.temporary.%1").arg(iteration);
            const auto temporaryRoot = QStringLiteral("temporary%1").arg(iteration);
            Command command;
            command.id = id; command.title = "Temporary action";
            command.menuPath = {temporaryRoot, "Nested", "Commands"};
            const bool newRoot = selfUnloading || iteration % 3 == 0;
            if (!newRoot) command.menuPath = {"tools", iteration % 3 == 1 ? temporaryRoot : QStringLiteral("Shared")};
            command.execute = [](const CommandContext&) { return true; };
            if (selfUnloading) command.enabled = [&, id](const CommandContext&) {
                if (std::exchange(removeOnCheck, false)) manager.commands().remove(id);
                return true;
            };
            QVERIFY(manager.commands().add(std::move(command)));
            QVector<QPointer<QObject>> retired;
            if (selfUnloading) {
                QTRY_VERIFY(!removeOnCheck);
                QVERIFY(!manager.commands().find(id));
            } else {
                for (auto& owner : owners) {
                    const auto rowId = newRoot ? QStringLiteral("extension.") + temporaryRoot : QStringLiteral("tools");
                    QTRY_VERIFY(namedItem(owner.bar, rowId));
                    auto* row = namedItem(owner.bar, rowId);
                    auto* entry = qobject_cast<quick::MenuEntry*>(row->property("entry").value<QObject*>()); QVERIFY(entry);
                    QTRY_VERIFY(containsCommand(containsCommand, entry->childDescriptions(), id));
                    auto* menu = row->property("menu").value<QObject*>(); QVERIFY(menu);
                    if (newRoot) retired << row << menu;
                    if (iteration == 0 || iteration == 1 || iteration == 99) {
                        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
                        QQuickWindow* shown = nullptr;
                        QTRY_VERIFY((shown = popup(owner.window)));
                        QVERIFY(QTest::qWaitForWindowExposed(shown));
                        if (iteration == 1) {
                            owner.shared = namedItem(shown->contentItem(), QStringLiteral("extension.tools.Shared"));
                            QVERIFY(owner.shared);
                            owner.sharedMenu = owner.shared->property("subMenu").value<QObject*>();
                            QVERIFY(owner.sharedMenu);
                        }
                        QTest::keyClick(shown, Qt::Key_Escape);
                        QTRY_VERIFY(!popup(owner.window));
                    }
                }
                QVERIFY(manager.commands().remove(id));
            }
            for (const auto& owner : owners) QTRY_VERIFY(!namedItem(owner.bar, QStringLiteral("extension.") + temporaryRoot));
            for (const auto& object : retired) QTRY_VERIFY(!object);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            for (auto& owner : owners) {
                QCOMPARE(namedItem(owner.bar, QStringLiteral("tools")), owner.tools.data());
                QVERIFY(manager.commands().find(QStringLiteral("test.retained")));
                auto* toolsEntry = qobject_cast<quick::MenuEntry*>(owner.tools->property("entry").value<QObject*>());
                QVERIFY(toolsEntry);
                QTRY_VERIFY(!containsCommand(containsCommand, toolsEntry->childDescriptions(), id));
                QVERIFY(containsCommand(containsCommand, toolsEntry->childDescriptions(), QStringLiteral("test.retained")));
                if (!selfUnloading && iteration >= 1) QVERIFY(owner.shared && owner.sharedMenu);
                const auto objects = owner.window->findChildren<QObject*>().size();
                if (!selfUnloading && iteration == 3) owner.objects = objects;
                else if (selfUnloading || iteration > 3) QCOMPARE(objects, owner.objects);
            }
        }
        QVERIFY(manager.commands().remove(QStringLiteral("test.retained")));
        for (const auto& owner : owners) {
            QTRY_VERIFY(!owner.shared && !owner.sharedMenu);
            QVERIFY(owner.tools);
        }
    }

    void foldedMenusKeepMouseMnemonicAndOwnerLifetime_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("extension") << 0;
        QTest::newRow("hidden-mnemonic") << 1;
        QTest::newRow("owner-closes") << 2;
        QTest::newRow("arrows") << 3;
    }
    void foldedMenusKeepMouseMnemonicAndOwnerLifetime()
    {
        QFETCH(int, mode);
        WindowManager manager(WindowManager::Presentation::External);
        auto workspace = std::make_unique<QuickWorkspace>(manager);
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        TabId invoked;
        Command command;
        command.id = "test.folded"; command.title = "Folded action"; command.menuPath = {"tools"};
        command.execute = [&](const CommandContext& context) { invoked = context.tab; return true; };
        QVERIFY(manager.commands().add(std::move(command)));
        const auto window = manager.createWindow();
        const auto tab = manager.addTab(window, {QStringLiteral("Content")});
        QTRY_VERIFY(workspace->window(window));
        auto* view = workspace->window(window);
        view->resize(300, 420); view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* content = workspace->content(manager.model().tab(tab)->activePane); content->forceActiveFocus();
        auto* bar = namedItem(view->contentItem(), QStringLiteral("MenuStrip")); QVERIFY(bar);
        auto* more = namedItem(bar, QStringLiteral("MenuOverflowButton")); QVERIFY(more);
        auto* tools = namedItem(bar, QStringLiteral("tools")); QVERIFY(tools);
        QTRY_VERIFY(more->isVisible() && !tools->isVisible());
        if (mode == 1 || mode == 3) QTest::keyClick(view, Qt::Key_T, Qt::AltModifier);
        else native_input::mouse(view, more->mapToScene(more->boundingRect().center()).toPoint(), true);
        QTRY_VERIFY(popup(view));
        QPointer<QQuickWindow> menu(popup(view)); QVERIFY(QTest::qWaitForWindowExposed(menu));
        if (mode == 2) { workspace.reset(); QTRY_VERIFY(!menu); return; }
        if (mode == 0) {
            auto* branch = namedItem(menu->contentItem(), QStringLiteral("tools")); QVERIFY(branch);
            native_input::mouse(menu.data(), branch->mapToScene(branch->boundingRect().center()).toPoint());
            QTRY_VERIFY(branch->property("highlighted").toBool());
            QTest::keyClick(menu, Qt::Key_Right);
            QTRY_VERIFY(popup(menu));
            menu = popup(menu); QVERIFY(QTest::qWaitForWindowExposed(menu));
        }
        if (mode == 3) {
            QTest::keyClick(menu, Qt::Key_Left);
            QTRY_VERIFY(popup(view) && namedItem(popup(view)->contentItem(), QStringLiteral("window.select")));
            QTest::keyClick(popup(view), Qt::Key_Right);
            QTRY_VERIFY(popup(view) && namedItem(popup(view)->contentItem(), QStringLiteral("test.folded")));
            menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        }
        auto* action = namedItem(menu->contentItem(), QStringLiteral("test.folded")); QVERIFY(action);
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, action->mapToScene(action->boundingRect().center()).toPoint());
        QTRY_COMPARE(invoked, tab);
        QTRY_VERIFY(!popup(view));
        QTRY_VERIFY(content->hasActiveFocus());
        view->resize(1200, 700);
        QTRY_VERIFY(!more->isVisible() && tools->isVisible());
        QCOMPARE(namedItem(bar, QStringLiteral("tools")), tools);
        invoked = {};
        QTest::keyClick(view, Qt::Key_T, Qt::AltModifier);
        QTRY_VERIFY(popup(view));
        menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        action = namedItem(menu->contentItem(), QStringLiteral("test.folded")); QVERIFY(action);
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, action->mapToScene(action->boundingRect().center()).toPoint());
        QTRY_COMPARE(invoked, tab);
    }

    void menusUseTheInterfaceFont_data()
    {
        QTest::addColumn<bool>("startup");
        QTest::newRow("startup") << true;
        QTest::newRow("live") << false;
    }
    // The bar and its menus use the interface font, set before the window
    // opens or while it is open; a menu opened afterwards uses it too, and
    // the titles grow with it.
    void menusUseTheInterfaceFont()
    {
        QFETCH(bool, startup);
        InterfaceAppearanceController controller;
        auto value = controller.appearance(); value.fontFamily = "serif"; value.fontSize = 26;
        if (startup) QVERIFY(controller.setAppearance(value));
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(1400, 600)});
        manager.addTab(window, {QStringLiteral("Content")});
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* bar = namedItem(view->contentItem(), QStringLiteral("MenuStrip")); QVERIFY(bar);
        auto* file = namedItem(bar, QStringLiteral("file")); QVERIFY(file);
        const auto width = file->width();
        if (!startup) {
            QVERIFY(controller.setAppearance(value));
            QTRY_VERIFY(file->width() > width);
        }
        const auto matches = [&](const QFont& font) {
            return font.families() == controller.font().families() && font.pointSizeF() == controller.font().pointSizeF();
        };
        QTRY_VERIFY(matches(bar->property("font").value<QFont>()));
        QTest::keyClick(view, Qt::Key_F, Qt::AltModifier);
        QTRY_VERIFY(popup(view));
        auto* menu = popup(view); QVERIFY(QTest::qWaitForWindowExposed(menu));
        QQuickItem* row = nullptr;
        QTRY_VERIFY((row = namedItem(menu->contentItem(), QStringLiteral("window.new"))));
        QVERIFY(matches(row->property("font").value<QFont>()));
        QTest::keyClick(menu, Qt::Key_Escape);
        QTRY_VERIFY(!popup(view));
    }

    void menuTitlesFollowTheInstalledCatalog_data()
    {
        QTest::addColumn<bool>("chinese");
        QTest::newRow("english") << false;
        QTest::newRow("chinese") << true;
    }
    // The bar's titles come from the installed catalog: the built-in roots,
    // a host submenu under a known key, and command titles; a host's own
    // menu names and titles stay as it wrote them. English titles carry no
    // Chinese, and categories keep their source keys.
    void menuTitlesFollowTheInstalledCatalog()
    {
        QFETCH(bool, chinese);
        TranslationManager translations;
        QVERIFY(translations.installLanguage(chinese ? UiLanguage::SimplifiedChinese : UiLanguage::English));
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Host title"), QSize(1000, 600)});
        manager.addTab(window, {QStringLiteral("Content")});
        QTRY_VERIFY(workspace.window(window));
        auto* bar = namedItem(workspace.window(window)->contentItem(), QStringLiteral("MenuStrip")); QVERIFY(bar);
        auto* session = qobject_cast<quick::PopupMenu*>(bar->property("session").value<QObject*>()); QVERIFY(session);
        QVERIFY(manager.commands().add({"host.dynamic", "User command", "tools", {}, {},
            [](const CommandContext&) { return true; }, {"tools", "newTab"}}));
        QVERIFY(manager.commands().add({"host.custom", "自定义 command", "Settings", {}, {},
            [](const CommandContext&) { return true; }, {"用户菜单", "Settings"}}));
        const auto submenu = [&](const QStringList& path) -> std::optional<MenuItemDescription> {
            std::function<std::optional<MenuItemDescription>(const QVector<MenuItemDescription>&)> find;
            find = [&](const QVector<MenuItemDescription>& items) -> std::optional<MenuItemDescription> {
                for (const auto& item : items) {
                    if (item.kind == MenuItemDescription::Kind::Submenu && item.path == path) return item;
                    if (auto found = find(item.children)) return found;
                }
                return std::nullopt;
            };
            return find(session->menuBarItems());
        };
        QTRY_VERIFY(submenu({QStringLiteral("tools"), QStringLiteral("newTab")}));
        QCOMPARE(submenu({QStringLiteral("tools"), QStringLiteral("newTab")})->action.title,
            chinese ? QStringLiteral("新建标签") : QStringLiteral("New tab"));
        QTRY_VERIFY(submenu({QStringLiteral("用户菜单")}));
        QCOMPARE(submenu({QStringLiteral("用户菜单")})->action.title, QStringLiteral("用户菜单"));
        QCOMPARE(submenu({QStringLiteral("用户菜单"), QStringLiteral("Settings")})->action.title, QStringLiteral("Settings"));
        QVERIFY(!session->menuBarItems().isEmpty());
        QCOMPARE(session->menuBarItems().first().action.title, chinese ? QStringLiteral("文件(&F)") : QStringLiteral("&File"));
        QCOMPARE(commandCategoryDisplayName(QStringLiteral("tools")), chinese ? QStringLiteral("工具") : QStringLiteral("Tools"));
        QCOMPARE(commandCategoryDisplayName(QStringLiteral("Settings")), QStringLiteral("Settings"));
        const auto* settings = manager.commands().find(QStringLiteral("window.settings")); QVERIFY(settings);
        QCOMPARE(settings->title, chinese ? QStringLiteral("设置") : QStringLiteral("Settings"));
        QCOMPARE(settings->category, QStringLiteral("tools"));
        QCOMPARE(manager.commands().find(QStringLiteral("host.dynamic"))->menuPath,
            QStringList({QStringLiteral("tools"), QStringLiteral("newTab")}));
        QCOMPARE(manager.commands().find(QStringLiteral("host.custom"))->title, QStringLiteral("自定义 command"));
        if (!chinese)
            for (const auto& definition : manager.commands().commands())
                if (definition.id != QStringLiteral("host.custom"))
                    QVERIFY2(!definition.title.contains(QRegularExpression(QStringLiteral("[\\x{4E00}-\\x{9FFF}]"))),
                        qPrintable(definition.id + QStringLiteral(": ") + definition.title));
        // Keeping a tab at the front is distinct from docking it in a sidebar.
        QCOMPARE(manager.commands().find(QStringLiteral("tab.stick"))->title,
            chinese ? QStringLiteral("置顶标签") : QStringLiteral("Stick tab to front"));
        QCOMPARE(manager.commands().find(QStringLiteral("tab.unstick"))->title,
            chinese ? QStringLiteral("取消置顶") : QStringLiteral("Unstick tab"));
        QCOMPARE(manager.commands().find(QStringLiteral("tab.toggleSticky"))->title,
            chinese ? QStringLiteral("置顶或取消置顶标签") : QStringLiteral("Stick or unstick tab"));
        QCOMPARE(QCoreApplication::translate("WindowSystem", "Sticky tabs"),
            chinese ? QStringLiteral("置顶标签") : QStringLiteral("Sticky tabs"));
    }
};

QTEST_MAIN(QuickMenuBarTest)
#include "quick_menu_bar_test.moc"
