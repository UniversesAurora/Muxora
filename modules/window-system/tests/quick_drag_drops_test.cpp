// SPDX-License-Identifier: MIT
// Phase 10.6, where a tab or window dragged across Quick windows lands
// (window interaction design, floating window design). Escape restores a
// maximized source with its normal place and an emptied window with its
// bars.
//
// State dimensions:
//   source   strip tab, floating window by its title
//   end      Escape
#include "quick_pointer.hpp"
#include "docking/drop_target.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/rail_button_item.hpp"
#include "quick/rail_item.hpp"
#include "quick/tab_bar_item.hpp"
#include "quick/window_chrome_item.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/toolbar_layout.hpp>
#include <window_system/window_manager.hpp>

#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QProcess>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>
#include <functional>

using namespace window_system;
using namespace window_system::quick;

namespace {

TabOptions named(const QString& title) { return {title, QStringLiteral("test"), {}}; }

// The test windows, laid out from the screen's top left.
struct Desk {
    Desk()
    {
        // A window coming forward would look again at the pointer's place.
        auto behavior = manager.behavior(); behavior.revealDuringDrag = false; manager.setBehavior(behavior);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    }
    [[nodiscard]] QQuickWindow* view(WindowId id) const { return workspace.window(id); }
    [[nodiscard]] DockSurfaceItem* dock(WindowId id) const
    {
        auto* window = view(id);
        return window ? window->contentItem()->findChild<DockSurfaceItem*>() : nullptr;
    }
    // Side by side in this order, 40 pixels apart.
    bool show(const QVector<WindowId>& windows)
    {
        if (!QTest::qWaitFor([&] { return std::all_of(windows.cbegin(), windows.cend(), [&](WindowId id) { return view(id); }); }))
            return false;
        auto origin = QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(16, 40);
        for (const auto id : windows) {
            view(id)->setPosition(origin);
            if (!QTest::qWaitForWindowExposed(view(id))) return false;
            origin.rx() += view(id)->frameGeometry().width() + 40;
        }
        return QTest::qWaitFor([&] {
            return std::all_of(windows.cbegin(), windows.cend(), [&](WindowId id) { return dock(id) && !dock(id)->groupRects().isEmpty(); });
        });
    }
    [[nodiscard]] WindowId windowOf(TabId tab) const { return manager.model().group(manager.model().groupForTab(tab))->windowId; }
    [[nodiscard]] QQuickItem* content(TabId tab) const { return workspace.content(manager.model().tab(tab)->activePane); }
    // A tab's label center, global.
    [[nodiscard]] QPoint tab(TabId id) const
    {
        auto* group = dock(windowOf(id))->group(manager.model().groupForTab(id));
        auto* bar = group->tabBar();
        const auto& strip = bar->controller();
        const auto label = strip.tabLayout().tabs.at(strip.indexOf(id)).translated(strip.tabOrigin());
        return bar->mapToGlobal(QPointF(label.center())).toPoint();
    }
    [[nodiscard]] RailButtonItem* button(WindowId window, Edge edge, TabId tab) const
    {
        if (auto* rail = dock(window)->rail(edge))
            for (auto* found : rail->buttons()) if (found->tab() == tab && found->isVisible()) return found;
        return nullptr;
    }
    // The guides a carried tab sees over a group's content.
    [[nodiscard]] QVector<DockGuide> guides(WindowId window, GroupId group) const
    {
        DropQuery query;
        query.global = dock(window)->groupContentRect(group).center();
        return dropTargetAt(*dock(window), manager.model(), query).guides;
    }
    [[nodiscard]] QPoint guide(WindowId window, GroupId group, const std::function<bool(const DockGuide&)>& match) const
    {
        for (const auto& found : guides(window, group)) if (match(found)) return found.rect.center();
        return {};
    }

    WindowManager manager{WindowManager::Presentation::External};
    QuickWorkspace workspace{manager};
};

// Past the zone in which a lifted tab stays in its strip.
QPoint tornOut(QPoint start) { return start + QPoint(20, 120); }

} // namespace

class QuickDragDropsTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }

    // Escape after a drag from a maximized window, by a tab or by a floating
    // window's title, leaves it maximized with the model and page as before;
    // restored, it takes its normal place.
    void escapeKeepsAMaximizedSourceAndItsNormalPlace_data()
    {
        QTest::addColumn<bool>("whole");
        QTest::newRow("workbench-tab") << false;
        QTest::newRow("floating-title") << true;
    }
    void escapeKeepsAMaximizedSourceAndItsNormalPlace()
    {
        QFETCH(bool, whole);
        Desk desk;
        auto& manager = desk.manager;
        const auto root = manager.createWindow();
        const auto source = whole ? manager.createWindow(WindowKind::Floating, {}, root) : root;
        const auto kept = manager.addTab(source, named(QStringLiteral("Kept")));
        const auto tab = manager.addTab(source, named(QStringLiteral("Live")));
        QTRY_VERIFY(desk.view(source));
        auto* view = desk.view(source);
        const auto available = QGuiApplication::primaryScreen()->availableGeometry();
        const QRect normal(available.topLeft() + QPoint(150, 140), QSize(700, 480));
        view->setGeometry(normal);
        QVERIFY(QTest::qWaitForWindowExposed(view));
        QTRY_COMPARE(view->geometry(), normal);
        view->showMaximized();
        QTRY_VERIFY(manager.isWindowMaximized(source));
        QTRY_VERIFY(desk.content(tab));
        const QPointer<QQuickItem> page = desk.content(tab);
        QTRY_VERIFY(desk.dock(source)->group(manager.model().groupForTab(tab)));
        const auto model = manager.model().toJson();
        test::QuickPointer pointer(view);
        if (whole) {
            pointer.press(view->mapToGlobal(QPoint(view->width() / 2, WindowChromeItem::rowHeight() / 2)));
            pointer.move(pointer.last + QPoint(32, 20));
        } else {
            pointer.press(desk.tab(tab));
            pointer.move(tornOut(desk.tab(tab)));
            QVERIFY(desk.windowOf(tab) != source);
        }
        pointer.escape();
        QCOMPARE(manager.model().toJson(), model);
        QVERIFY(manager.model().tab(kept));
        QCOMPARE(desk.content(tab), page.data());
        QTRY_VERIFY(view->windowStates().testFlag(Qt::WindowMaximized));
        QVERIFY(manager.isWindowMaximized(source));
        view->showNormal();
        QTRY_COMPARE(view->geometry(), normal);
    }

    // A tab torn out of a floating window it was alone in takes the window
    // away; Escape brings the window back where it was, with its own toolbar
    // layout, the bars it hid, and the workbench layout it keeps for when it
    // is promoted again.
    void escapeBringsBackAnEmptiedWindowWithItsBars()
    {
        Desk desk;
        auto& manager = desk.manager;
        // The strip stays visible over a single tab, to drag it from.
        auto behavior = manager.behavior(); behavior.hideSingleTabFloating = false; manager.setBehavior(behavior);
        const auto owner = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Owner"), QSize(480, 360)});
        manager.addTab(owner, named(QStringLiteral("Owner tab")));
        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Customized"), QSize(620, 440)});
        const auto tab = manager.addTab(source, named(QStringLiteral("Live")));
        // The window's saved toolbar layouts and bars, by kind.
        const auto saved = [&] {
            for (const auto& item : manager.saveLayout().value("windows").toArray()) {
                const auto record = item.toObject();
                if (record.value("id").toString() != source.toString(QUuid::WithoutBraces)) continue;
                QJsonObject bars;
                for (const char* key : {"strips", "stripLayouts", "barLayouts"}) bars.insert(QLatin1String(key), record.value(QLatin1String(key)));
                return bars;
            }
            return QJsonObject{};
        };
        QTRY_VERIFY(desk.view(source));
        QVERIFY(manager.setToolbarsLocked(source, false));
        QVERIFY(manager.moveToolbar(source, QStringLiteral("title"), ToolbarArea::Top, 1, 0));
        QVERIFY(manager.setToolbarVisible(source, QStringLiteral("workspace"), false));
        const auto workbench = saved().value("strips");
        QVERIFY(manager.setSideBarsVisible(source, false));
        QVERIFY(manager.demoteWindow(source, owner));
        QVERIFY(manager.setStatusBarVisible(source, false));
        const auto bars = saved();
        QCOMPARE(bars.value("barLayouts").toObject().size(), 2);
        QCOMPARE(bars.value("stripLayouts").toObject().size(), 1);
        QVERIFY(desk.show({owner, source}));
        QTRY_VERIFY(desk.content(tab));
        const QPointer<QQuickItem> page = desk.content(tab);
        QTRY_VERIFY(desk.dock(source)->group(manager.model().groupForTab(tab)));
        const auto place = desk.view(source)->geometry();
        // One move tears the tab out and the emptied window closes; Escape
        // goes to the window that carries the tab, which closes in turn, and
        // the release to the source once it is back.
        test::QuickPointer pointer(desk.view(source));
        pointer.press(desk.tab(tab));
        pointer.jump(tornOut(desk.tab(tab)));
        QVERIFY(!manager.model().window(source));
        QTest::keyClick(desk.view(desk.windowOf(tab)), Qt::Key_Escape);
        QVERIFY(manager.model().window(source));
        QTRY_VERIFY(desk.view(source) && desk.view(source)->isVisible());
        QTest::mouseRelease(desk.view(source), Qt::LeftButton, {}, QPoint(desk.view(source)->width() / 2, desk.view(source)->height() / 2));
        QTRY_COMPARE(desk.view(source)->geometry(), place);
        QCOMPARE(saved(), bars);
        QCOMPARE(desk.content(tab), page.data());
        QVERIFY(manager.promoteWindow(source));
        QCOMPARE(saved().value("strips"), workbench);
        QVERIFY(manager.model().validate().ok);
    }
};

QTEST_MAIN(QuickDragDropsTest)
#include "quick_drag_drops_test.moc"
