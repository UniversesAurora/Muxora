// SPDX-License-Identifier: MIT
// Which tab strips a Quick window shows: hiding them covers the whole
// window's central groups and keeps pinned strips and rails, a window with
// a single tab follows its kind's setting, and neither changes the layout
// or the content.
#include "commands/menu_description.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/peek_item.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QJsonArray>
#include <QPointer>
#include <QQuickWindow>
#include <QTest>
#include <memory>

using namespace window_system;
using namespace window_system::quick;

namespace {
TabOptions named(const QString& title) { return {title, QStringLiteral("label"), {}}; }

struct Workspace {
    Workspace() { workspace.setContentFactory([this](const TabOptions&, PaneId) { ++created; return new QQuickItem; }); }
    DockSurfaceItem* dock(WindowId window) const
    {
        auto* view = workspace.window(window);
        return view ? view->contentItem()->findChild<DockSurfaceItem*>() : nullptr;
    }
    // -1 until the window shows.
    int strips(WindowId window) const { auto* surface = dock(window); return surface ? int(surface->tabBarRects().size()) : -1; }
    int rails(WindowId window) const { auto* surface = dock(window); return surface ? int(surface->edgeBarRects().size()) : -1; }
    QQuickItem* content(TabId tab) const { return workspace.content(manager.model().tab(tab)->activePane); }
    bool shown(TabId tab) const
    {
        auto* item = content(tab);
        if (!item || !item->window() || !item->window()->isVisible()) return false;
        for (auto* level = item; level; level = level->parentItem()) if (!level->isVisible()) return false;
        return true;
    }

    WindowManager manager{WindowManager::Presentation::External};
    QuickWorkspace workspace{manager};
    int created = 0;
};
} // namespace

class QuickTabBarsTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QGuiApplication::setQuitOnLastWindowClosed(false); }

    // Hiding tab bars hides every central strip of the window and keeps the
    // pinned strip and the rail; the layout, the content and the sidebar
    // panel stay. Showing them again brings the strips back.
    void hidingCoversTheWholeWindow_data()
    {
        QTest::addColumn<bool>("floating");
        QTest::newRow("workbench") << false;
        QTest::newRow("floating") << true;
    }
    void hidingCoversTheWholeWindow()
    {
        QFETCH(bool, floating);
        Workspace w;
        const auto root = w.manager.createWindow();
        const auto target = floating ? w.manager.createWindow(WindowKind::Floating, {}, root) : root;
        const auto first = w.manager.addTab(target, named("First"));
        const auto second = w.manager.addTab(target, named("Second"));
        QVERIFY(w.manager.moveTab(second, w.manager.model().groupForTab(first), Placement::Right));
        const auto pinned = w.manager.addTab(target, named("Pinned"));
        QVERIFY(w.manager.moveTabToEdge(pinned, Edge::Left, true));
        const auto hidden = w.manager.addTab(target, named("Hidden"));
        QVERIFY(w.manager.moveTabToEdge(hidden, Edge::Bottom));
        QTRY_COMPARE(w.strips(target), 3); QCOMPARE(w.rails(target), 1);
        const QPointer<QQuickItem> content = w.content(first); QVERIFY(content);
        const auto model = w.manager.model().toJson();
        QVERIFY(w.manager.execute("window.tabBars.toggle", {}, target));
        QVERIFY(!w.manager.tabBarsVisible(target));
        QTRY_COMPARE(w.strips(target), 1); QCOMPARE(w.rails(target), 1);
        auto* dock = w.dock(target);
        for (const auto tab : {first, second, pinned}) {
            const auto id = w.manager.model().groupForTab(tab);
            auto* group = dock->group(id); QVERIFY(group);
            // A pinned strip stays and its content sits beside it.
            if (tab == pinned) { QVERIFY(!group->stripRect().isEmpty()); QVERIFY(!group->stripRect().intersects(group->contentRect())); }
            else QVERIFY(group->stripRect().isEmpty());
        }
        QCOMPARE(w.manager.model().toJson(), model);
        QCOMPARE(w.content(first), content.data()); QVERIFY(w.shown(first));
        QVERIFY(w.manager.activateTab(hidden));
        QTRY_VERIFY(dock->peek() && dock->peek()->isVisible()); QCOMPARE(dock->peekTab(), hidden);
        QVERIFY(w.manager.setTabBarsVisible(target, true));
        QTRY_COMPARE(w.strips(target), 3); QCOMPARE(w.rails(target), 1);
        QVERIFY(dock->peek() && dock->peek()->isVisible());
        if (floating) QVERIFY(w.manager.tabBarsVisible(root));
    }

    // The hidden setting is saved, applies to groups made later, and the
    // View menu shows it.
    void hiddenStripsRestoreAndCoverNewGroups()
    {
        Workspace w;
        const auto root = w.manager.createWindow();
        const auto tab = w.manager.addTab(root, named("one"));
        QVERIFY(w.manager.setTabBarsVisible(root, false));
        const auto other = w.manager.addTab(root, named("two"));
        QVERIFY(w.manager.moveTab(other, w.manager.model().groupForTab(tab), Placement::Right));
        const auto pinned = w.manager.addTab(root, named("pinned"));
        QVERIFY(w.manager.moveTabToEdge(pinned, Edge::Right, true));
        const auto hidden = w.manager.addTab(root, named("hidden"));
        QVERIFY(w.manager.moveTabToEdge(hidden, Edge::Top));
        QTRY_COMPARE(w.strips(root), 1); QCOMPARE(w.rails(root), 1);
        Workspace restored;
        QVERIFY(restored.manager.restoreLayout(w.manager.saveLayout()));
        QVERIFY(!restored.manager.tabBarsVisible(root));
        QTRY_COMPARE(restored.strips(root), 1); QCOMPARE(restored.rails(root), 1);
        QVERIFY(restored.manager.activateTab(hidden));
        QTRY_VERIFY(restored.dock(root)->peek() && restored.dock(root)->peek()->isVisible());
        QVERIFY(restored.manager.setTabBarsVisible(root, true));
        QTRY_COMPARE(restored.strips(root), 3);
        const auto toggle = describeCommandAction(&restored.manager, "window.tabBars.toggle", restored.manager.context(root));
        QVERIFY(toggle); QVERIFY(toggle->checkable); QCOMPARE(toggle->checked, std::optional<bool>(true));
    }

    // By default a workbench shows the strip of its only tab and a floating
    // window does not; a second tab or group shows strips, and the setting
    // still reads as shown. The content stays the same item.
    void singleTabDefaultsFollowKindAndCount_data()
    {
        QTest::addColumn<bool>("floating");
        QTest::newRow("workbench") << false; QTest::newRow("floating") << true;
    }
    void singleTabDefaultsFollowKindAndCount()
    {
        QFETCH(bool, floating);
        Workspace w;
        const auto root = w.manager.createWindow();
        const auto window = floating ? w.manager.createWindow(WindowKind::Floating, {}, root) : root;
        const auto first = w.manager.addTab(window, named("First"));
        QVERIFY(!w.manager.behavior().hideSingleTabWorkbench); QVERIFY(w.manager.behavior().hideSingleTabFloating);
        QTRY_COMPARE(w.strips(window), floating ? 0 : 1);
        QVERIFY(w.manager.tabBarsVisible(window)); QVERIFY(w.manager.preferredBarVisibility(window).tabBars);
        const QPointer<QQuickItem> content = w.content(first); QVERIFY(content);
        const auto second = w.manager.addTab(window, named("Second"));
        QTRY_COMPARE(w.strips(window), 1);
        QVERIFY(w.manager.moveTab(second, w.manager.model().groupForTab(first), Placement::Right));
        QTRY_COMPARE(w.strips(window), 2);
        QVERIFY(w.manager.closeTab(second));
        QTRY_COMPARE(w.strips(window), floating ? 0 : 1);
        QCOMPARE(w.content(first), content.data()); QVERIFY(w.shown(first));
        QCOMPARE(w.manager.model().orderedTabs(window), (QVector<TabId>{first}));
    }

    // The single-tab rule counts every tab of the window, auto-hidden ones
    // too; it never shows strips the user hid, and never hides a pinned
    // group's header or the rail.
    void singleTabPolicyYieldsToHidingAndEdgeHeaders()
    {
        Workspace w;
        const auto root = w.manager.createWindow();
        const auto window = w.manager.createWindow(WindowKind::Floating, {}, root);
        const auto central = w.manager.addTab(window, named("Central"));
        QTRY_COMPARE(w.strips(window), 0);
        const QPointer<QQuickItem> content = w.content(central); QVERIFY(content);
        const auto hidden = w.manager.addTab(window, named("Hidden"));
        QVERIFY(w.manager.moveTabToEdge(hidden, Edge::Left));
        QTRY_COMPARE(w.strips(window), 1); QCOMPARE(w.rails(window), 1);
        QVERIFY(w.manager.setTabBarsVisible(window, false)); QTRY_COMPARE(w.strips(window), 0);
        auto behavior = w.manager.behavior(); behavior.hideSingleTabFloating = false; w.manager.setBehavior(behavior);
        QTest::qWait(20); QCOMPARE(w.strips(window), 0); QCOMPARE(w.rails(window), 1);
        QVERIFY(w.manager.setTabBarsVisible(window, true)); QTRY_COMPARE(w.strips(window), 1);
        QVERIFY(w.manager.closeTab(hidden)); QTest::qWait(20); QCOMPARE(w.strips(window), 1);
        behavior.hideSingleTabFloating = true; w.manager.setBehavior(behavior); QTRY_COMPARE(w.strips(window), 0);
        QVERIFY(w.manager.moveTabToEdge(central, Edge::Right, true));
        QTRY_COMPARE(w.strips(window), 1); QTRY_COMPARE(w.rails(window), 0);
        QVERIFY(w.manager.setTabBarsVisible(window, false)); QTest::qWait(20); QCOMPARE(w.strips(window), 1);
        QVERIFY(w.manager.pinTab(central, false));
        QTRY_COMPARE(w.rails(window), 1); QTRY_COMPARE(w.strips(window), 0);
        QVERIFY(w.manager.activateTab(central));
        auto* dock = w.dock(window);
        QTRY_VERIFY(dock->peek() && dock->peek()->isVisible());
        QCOMPARE(w.content(central), content.data()); QTRY_VERIFY(w.shown(central));
    }

    // Promoting and demoting a window, and restoring the layout, apply the
    // single-tab rule of the window's new kind.
    void singleTabVisibilityFollowsPromotionAndRestore()
    {
        Workspace w;
        const auto root = w.manager.createWindow();
        const auto floating = w.manager.createWindow(WindowKind::Floating, {}, root);
        const auto tab = w.manager.addTab(floating, named("Carried"));
        QTRY_COMPARE(w.strips(floating), 0);
        const QPointer<QQuickItem> content = w.content(tab); QVERIFY(content);
        QVERIFY(w.manager.promoteWindow(floating));
        QTRY_COMPARE(w.strips(floating), 1); QCOMPARE(w.manager.model().window(floating)->kind, WindowKind::Workbench);
        QCOMPARE(w.content(tab), content.data());
        QVERIFY(w.manager.demoteWindow(floating, root));
        QTRY_COMPARE(w.strips(floating), 0); QCOMPARE(w.manager.model().window(floating)->kind, WindowKind::Floating);
        QCOMPARE(w.content(tab), content.data());
        w.manager.addTab(root, named("Root"));
        auto behavior = w.manager.behavior(); behavior.hideSingleTabWorkbench = true; behavior.hideSingleTabFloating = false;
        w.manager.setBehavior(behavior);
        QTRY_COMPARE(w.strips(root), 0); QTRY_COMPARE(w.strips(floating), 1);
        Workspace restored;
        QVERIFY(restored.manager.restoreLayout(w.manager.saveLayout()));
        QVERIFY(restored.manager.behavior().hideSingleTabWorkbench); QVERIFY(!restored.manager.behavior().hideSingleTabFloating);
        QTRY_COMPARE(restored.strips(root), 0); QTRY_COMPARE(restored.strips(floating), 1);
    }

    // Invalid bar settings are refused without creating content or changing
    // the layout; a malformed layout restores nothing.
    void invalidSettingsLeaveTheLayoutAndContentUnchanged()
    {
        Workspace w;
        const auto root = w.manager.createWindow();
        const auto tab = w.manager.addTab(root, named("one"));
        QTRY_VERIFY(w.content(tab));
        const int created = w.created;
        const auto before = w.manager.saveLayout();
        auto invalid = named("invalid"); invalid.topBarSharing = static_cast<PaneBarSharing>(42);
        QVERIFY(w.manager.addTab(root, invalid).isNull());
        QVERIFY(!w.manager.setTabBarsVisible({}, false));
        QVERIFY(!w.manager.execute("tab.topBar.setSharing", {{"sharing", "invalid"}}, root));
        QCoreApplication::processEvents();
        QCOMPARE(w.created, created); QCOMPARE(w.manager.saveLayout(), before);
        auto malformed = before; auto panes = malformed.value("panes").toArray();
        auto descriptor = panes[0].toObject(); descriptor.insert("topBarSharing", 42); panes[0] = descriptor;
        malformed.insert("panes", panes);
        Workspace restored;
        QVERIFY(!restored.manager.restoreLayout(malformed));
        QCoreApplication::processEvents();
        QVERIFY(restored.manager.model().windows().isEmpty()); QVERIFY(!restored.workspace.window(root));
        QCOMPARE(restored.created, 0);
        QVERIFY(w.manager.execute("tab.topBar.setSharing", {{"sharing", "perPane"}}, root));
        QCOMPARE(w.manager.tabOptions(tab).topBarSharing, PaneBarSharing::PerPane);
        QCOMPARE(w.manager.tabOptions(tab).bottomBarSharing, PaneBarSharing::Shared);
    }
};

QTEST_MAIN(QuickTabBarsTest)
#include "quick_tab_bars_test.moc"
