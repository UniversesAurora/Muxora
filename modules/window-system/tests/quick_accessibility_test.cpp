// SPDX-License-Identifier: MIT
// Phase 10.4j: the accessibility tree, names, states, native accessible
// actions and ownership. No rendering or static appearance assertions.
#include "quick/button_item.hpp"
#include "quick/caption_buttons.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/qml_scene_component.hpp"
#include "quick_menu_test_support.hpp"
#include "quick_tabs.hpp"
#include "support/test_main.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/theme.hpp>
#include <window_system/window_manager.hpp>

#include <QAccessible>
#include <QPointer>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTest>
#include <memory>

using namespace window_system;
using namespace quick_menu_test;

namespace {

QQuickItem* groupBar(QQuickWindow* view, const quick::GroupItem* group)
{
    if (view) quick::arrangeItems(view->contentItem());
    for (auto* root : {static_cast<QQuickItem*>(const_cast<quick::GroupItem*>(group)), group->titlePlace()}) {
        if (!root) continue;
        for (const auto* holderName : {"TabStrip", "TabSheet"}) {
            if (auto* holder = namedItem(root, QString::fromLatin1(holderName)))
                if (auto* bar = holder->property("bar").value<QQuickItem*>()) return bar;
        }
    }
    return nullptr;
}

} // namespace

class QuickAccessibilityTest final : public QObject {
    Q_OBJECT
private slots:
    void init()
    {
        QTest::failOnWarning(QRegularExpression(".*(Unable to assign|TypeError|ReferenceError|Binding loop).*"));
    }

    void buttonActionsFollowStateAndReleaseWithTheirOwner()
    {
        QQuickWindow window;
        window.resize(500, 300);
        auto* button = new quick::ButtonItem(defaultTheme(), window.contentItem());
        button->setSize(QSizeF(80, 30));
        button->setToolTip(QStringLiteral("Toggle view\nCtrl+Alt+V"));
        button->setCheckable(true);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* accessible = QAccessible::queryAccessibleInterface(button);
        QVERIFY(accessible);
        QCOMPARE(accessible->role(), QAccessible::Button);
        QCOMPARE(accessible->text(QAccessible::Name), QStringLiteral("Toggle view"));
        QCOMPARE(accessible->text(QAccessible::Description), button->toolTip());
        QVERIFY(accessible->state().checkable);
        QVERIFY(!accessible->state().checked);
        QVERIFY(accessible->state().focusable);
        button->setFocusPolicy(Qt::NoFocus);
        QVERIFY(!accessible->state().focusable);
        button->setActiveFocusOnTab(true);
        QVERIFY(accessible->state().focusable);
        // The native Quick tree must discover the C++ item, not just a
        // direct query by a test that already has its pointer.
        auto* parent = QAccessible::queryAccessibleInterface(&window);
        QVERIFY(parent && parent->indexOfChild(accessible) >= 0);
        auto* actions = accessible->actionInterface();
        QVERIFY(actions && actions->actionNames().contains(QAccessibleActionInterface::pressAction()));
        QSignalSpy clicked(button, &quick::ButtonItem::clicked);
        actions->doAction(QAccessibleActionInterface::pressAction());
        QCOMPARE(clicked.size(), 1);
        QVERIFY(button->isChecked() && accessible->state().checked);
        button->setEnabled(false);
        QVERIFY(accessible->state().disabled);
        actions->doAction(QAccessibleActionInterface::pressAction());
        QCOMPARE(clicked.size(), 1);
        button->setEnabled(true);
        button->setChecked(false);
        QVERIFY(!accessible->state().checked);
        button->setToolTip(QStringLiteral("Updated title"));
        QCOMPARE(accessible->text(QAccessible::Name), QStringLiteral("Updated title"));
        const auto id = QAccessible::uniqueId(accessible);
        delete button;
        QVERIFY(!QAccessible::accessibleInterface(id));
    }

    void groupFocusMovesFromTabBarToContentAndTitlesFollowState()
    {
        QQuickWindow window;
        window.resize(700, 400);
        auto page = std::make_unique<QQuickItem>();
        page->setFocusPolicy(Qt::TabFocus);
        auto* group = new quick::GroupItem(window.contentItem());
        group->setSize(window.size());
        const QUuid tab = QUuid::createUuid();
        group->tabs()->show({{.id = tab, .title = QStringLiteral("Content")}});
        group->setCurrent(tab);
        group->setPage(page.get());

        quick::GroupLook look;
        look.ground = defaultTheme().headerBackground;
        look.surface = defaultTheme().surface;
        group->setLook(look);
        auto* accessible = QAccessible::queryAccessibleInterface(group);
        QVERIFY(accessible);
        QCOMPARE(accessible->role(), QAccessible::Grouping);
        QCOMPARE(accessible->text(QAccessible::Name), QStringLiteral("Tab group"));
        look.name = QStringLiteral("Work");
        group->setLook(look);
        QCOMPARE(accessible->text(QAccessible::Name), QStringLiteral("Work"));

        window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto* bar = groupBar(&window, group);
        QVERIFY(bar);

        bar->forceActiveFocus();
        QTRY_VERIFY(bar->hasActiveFocus());
        QTest::keyClick(&window, Qt::Key_Tab);
        QTRY_VERIFY(page->hasActiveFocus());

        for (const auto style : {WindowButtonStyle::Windows, WindowButtonStyle::MacOS}) {
            auto* buttons = quick::CaptionButtons::create(style, defaultTheme(), window.contentItem());
            const auto name = [buttons](const char* button) {
                return QAccessible::queryAccessibleInterface(buttons->findChild<QQuickItem*>(button))->text(QAccessible::Name);
            };
            QCOMPARE(name("close"), QStringLiteral("Close window"));
            QCOMPARE(name("minimize"), QStringLiteral("Minimize"));
            QCOMPARE(name("maximize"), QStringLiteral("Maximize"));
            buttons->setExpanded(true);
            QCOMPARE(name("maximize"), QStringLiteral("Restore"));
        }
    }

    void tabAndFolderActionsFollowStableIdentities()
    {
        QAccessible::Id listId = 0, folderNodeId = 0;
        {
            WindowManager manager;
            QuickWorkspace workspace(manager);
            workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
            const auto window = manager.createWindow();
            const auto first = manager.addTab(window, {QStringLiteral("First")});
            const auto second = manager.addTab(window, {QStringLiteral("Second")});
            const auto target = manager.addTab(window, {QStringLiteral("Full target title & text")});
            const auto folder = manager.createTabFolder({first, second}, QStringLiteral("Work"));
            QVERIFY(!folder.isNull());
            QVERIFY(manager.activateTab(first));
            QTRY_VERIFY(workspace.window(window));
            auto* view = workspace.window(window);
            QVERIFY(QTest::qWaitForWindowExposed(view));
            auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>();
            QVERIFY(dock);
            const auto groupId = manager.model().groupForTab(first);
            quick::GroupItem* group = nullptr;
            QTRY_VERIFY((group = dock->group(groupId)));
            QQuickItem* bar = nullptr;
            QTRY_VERIFY((bar = groupBar(view, group))
                        && test::tabItem(group, first)
                        && test::tabItem(group, second)
                        && test::tabItem(group, target)
                        && test::tabItem(group, folder));

            auto* list = QAccessible::queryAccessibleInterface(bar);
            QVERIFY(list);
            QCOMPARE(list->role(), QAccessible::PageTabList);

            for (const auto id : {first, second, target}) {
                auto* child = QAccessible::queryAccessibleInterface(test::tabItem(group, id));
                QVERIFY(child && list->indexOfChild(child) >= 0);
                QCOMPARE(child->role(), QAccessible::PageTab);
                QCOMPARE(child->text(QAccessible::Name), manager.model().tab(id)->title);
                QCOMPARE(child->state().selected, id == first);
                QVERIFY(child->state().focusable);
            }

            auto* tab = QAccessible::queryAccessibleInterface(test::tabItem(group, target));
            auto* header = QAccessible::queryAccessibleInterface(test::tabItem(group, folder));
            QVERIFY(tab && tab->actionInterface());
            QVERIFY(header && header->actionInterface() && list->indexOfChild(header) >= 0);
            const auto targetId = QAccessible::uniqueId(tab);
            listId = QAccessible::uniqueId(list);
            folderNodeId = QAccessible::uniqueId(header);

            QCOMPARE(tab->text(QAccessible::Name), QStringLiteral("Full target title & text"));
            tab->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
            QCOMPARE(manager.model().group(groupId)->activeTab, target);
            QTRY_VERIFY(tab->state().selected);

            // Reordering moves the row without recreating its TabItem or accessible identity.
            QVERIFY(manager.reorderTab(target, true));
            QCOMPARE(manager.model().group(groupId)->tabs.first(), target);
            QTRY_COMPARE(group->tabs()->rows().first().id, target);
            QCOMPARE(QAccessible::uniqueId(QAccessible::queryAccessibleInterface(test::tabItem(group, target))), targetId);

            QVERIFY(manager.renameTab(target, QStringLiteral("Renamed target")));
            QTRY_COMPARE(tab->text(QAccessible::Name), QStringLiteral("Renamed target"));

            QCOMPARE(header->role(), QAccessible::Button);
            QCOMPARE(header->text(QAccessible::Name), QStringLiteral("Work"));
            QVERIFY(header->state().checkable && header->state().checked);
            header->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
            QVERIFY(manager.model().folder(folder)->collapsed);
            QTRY_VERIFY(!header->state().checked);
            header->actionInterface()->doAction(QAccessibleActionInterface::toggleAction());
            QVERIFY(!manager.model().folder(folder)->collapsed);
            QTRY_VERIFY(header->state().checked);

            QVERIFY(manager.closeTab(target));
            QTRY_VERIFY(!QAccessible::accessibleInterface(targetId));
            QCOMPARE(QAccessible::uniqueId(QAccessible::queryAccessibleInterface(test::tabItem(group, folder))), folderNodeId);
        }
        QVERIFY(!QAccessible::accessibleInterface(listId));
        QVERIFY(!QAccessible::accessibleInterface(folderNodeId));
    }

    void tabActivationMayDestroyTheWorkspace()
    {
        WindowManager manager;
        auto workspace = std::make_unique<QuickWorkspace>(manager);
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto first = manager.addTab(window, {QStringLiteral("First")});
        manager.addTab(window, {QStringLiteral("Second")});
        QTRY_VERIFY(workspace->window(window));
        const QPointer<QQuickWindow> view = workspace->window(window);
        QVERIFY(QTest::qWaitForWindowExposed(view));
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>();
        QTRY_VERIFY(dock && test::tabReady(dock->group(manager.model().groupForTab(first)), first));
        auto* tab = QAccessible::queryAccessibleInterface(test::tabItem(dock->group(manager.model().groupForTab(first)), first));
        QVERIFY(tab && tab->actionInterface());
        connect(&manager, &WindowManager::layoutChanged, this, [&] { workspace.reset(); });
        tab->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        QVERIFY(!workspace);
        QTRY_VERIFY(!view);
    }

    // Command palette rows report disabled state, expose category and shortcut
    // in their accessible description, and support pressAction.
    void commandPaletteRowsReportStateDescriptionAndAction()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        manager.addTab(window, {QStringLiteral("First")});

        int enabledRuns = 0, disabledRuns = 0;
        const QKeySequence enabledKeys(QStringLiteral("Ctrl+Alt+E"));
        const QKeySequence disabledKeys(QStringLiteral("Ctrl+Alt+D"));
        QVERIFY(manager.commands().add({QStringLiteral("host.enabled"), QStringLiteral("Enabled action"), QStringLiteral("tools"),
            enabledKeys, {}, [&](const CommandContext&) { ++enabledRuns; return true; }}));
        QVERIFY(manager.commands().add({QStringLiteral("host.disabled"), QStringLiteral("Disabled action"), QStringLiteral("view"),
            disabledKeys, [](const CommandContext&) { return false; }, [&](const CommandContext&) { ++disabledRuns; return true; }}));

        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(view));

        manager.showCommandPalette(window);
        QPointer<QQuickItem> palette;
        QTRY_VERIFY((palette = commandPanel(QStringLiteral("CommandPalette"))));
        QTRY_VERIFY(namedItem(palette, QStringLiteral("PanelSearch")) && namedItem(palette, QStringLiteral("PanelSearch"))->hasActiveFocus());
        for (const char ch : QByteArrayLiteral("host.")) QTest::keyClick(view, ch);

        QQuickItem* enabledRow = nullptr;
        QQuickItem* disabledRow = nullptr;
        QTRY_VERIFY((enabledRow = namedItem(palette, QStringLiteral("PanelRow/host.enabled")))
                    && (disabledRow = namedItem(palette, QStringLiteral("PanelRow/host.disabled"))));

        auto* enabledAcc = QAccessible::queryAccessibleInterface(enabledRow);
        auto* disabledAcc = QAccessible::queryAccessibleInterface(disabledRow);
        QVERIFY(enabledAcc && disabledAcc);
        QVERIFY(!enabledAcc->state().disabled);
        QVERIFY(disabledAcc->state().disabled);

        const QString enabledDesc = enabledAcc->text(QAccessible::Description);
        const QString disabledDesc = disabledAcc->text(QAccessible::Description);
        const QString enabledKeyText = enabledKeys.toString(QKeySequence::NativeText);
        const QString disabledKeyText = disabledKeys.toString(QKeySequence::NativeText);
        QVERIFY(enabledDesc.contains(enabledKeyText) && enabledDesc.size() > enabledKeyText.size());
        QVERIFY(disabledDesc.contains(disabledKeyText) && disabledDesc.size() > disabledKeyText.size());

        QVERIFY(enabledAcc->actionInterface() && disabledAcc->actionInterface());
        QVERIFY(enabledAcc->actionInterface()->actionNames().contains(QAccessibleActionInterface::pressAction()));
        disabledAcc->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        QCoreApplication::processEvents();
        QCOMPARE(disabledRuns, 0);
        QVERIFY(palette && palette->isVisible());

        enabledAcc->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        QTRY_COMPARE(enabledRuns, 1);
        QTRY_VERIFY(!palette);
    }
};

WINDOW_SYSTEM_TEST_MAIN(QuickAccessibilityTest, "quick-accessibility", Gui)
#include "quick_accessibility_test.moc"
