// SPDX-License-Identifier: MIT
// Phase 10.6, where a tab or window dragged across Quick windows lands
// (window interaction design, floating window design): a torn-out tab
// carries its page in a floating window of the source's family until it is
// released or Escape puts it back; a guide docks it where it shows, beside
// a narrow or pinned group or on any edge; a strip takes it where it is
// released; a content body off the guides takes nothing; a window of
// another process blocks the drop unless it lets clicks through; a rail
// tab moves among its rail's groups and to another window's rail; closing
// every window ends the drag first; Escape restores a maximized source and
// an emptied window with its bars.
//
// State dimensions:
//   source   strip tab, rail tab, floating window by its title
//   target   guide (center, side, pinned group, edge), strip, rail, body
//   end      release, Escape, closing every window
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
#include <QRegion>
#include <QScreen>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTest>
#include "support/test_main.hpp"
#include <algorithm>
#include <functional>
#include <memory>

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
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    }
    [[nodiscard]] QQuickWindow* view(WindowId id) const { return workspace->window(id); }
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
    [[nodiscard]] QQuickItem* content(TabId tab) const { return workspace->content(manager.model().tab(tab)->activePane); }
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
    // The middle of the largest part of a group's content without a guide.
    [[nodiscard]] QPoint offGuides(WindowId window, GroupId group) const
    {
        QRegion free = dock(window)->groupContentRect(group);
        for (const auto& found : guides(window, group)) free -= found.rect;
        const auto largest = std::max_element(free.begin(), free.end(),
            [](const QRect& a, const QRect& b) { return a.width() * a.height() < b.width() * b.height(); });
        return largest == free.end() ? QPoint{} : largest->center();
    }

    WindowManager manager;
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(manager);
};

// Past the zone in which a lifted tab stays in its strip.
QPoint tornOut(QPoint start) { return start + QPoint(20, 120); }

// A window of another process over a rectangle: opaque, or letting clicks
// through.
class Overlay final {
public:
    ~Overlay()
    {
        if (process.state() == QProcess::NotRunning) return;
        process.kill();
        process.waitForFinished(2000);
    }
    bool start(QRect geometry, bool opaque)
    {
        QString program = QCoreApplication::applicationDirPath() + QStringLiteral("/window-system-overlay-fixture");
#ifdef Q_OS_WIN
        program += QStringLiteral(".exe");
#endif
        if (!QFileInfo::exists(program) || !directory.isValid()) return false;
        ready = directory.filePath(QStringLiteral("ready.json"));
        QStringList arguments{"--x", QString::number(geometry.x()), "--y", QString::number(geometry.y()),
                              "--width", QString::number(geometry.width()), "--height", QString::number(geometry.height()),
                              "--ready", ready};
        if (opaque) arguments.append(QStringLiteral("--opaque"));
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(program, arguments);
        return process.waitForStarted(2000);
    }
    [[nodiscard]] QJsonObject report() const
    {
        QFile file(ready);
        if (!file.open(QIODevice::ReadOnly)) return {};
        return QJsonDocument::fromJson(file.readAll()).object();
    }

    QProcess process;
    QTemporaryDir directory;
    QString ready;
};

} // namespace

class QuickDragDropsTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }

    void escapeCannotUndoCloseDuringTearOut()
    {
        Desk desk;
        auto& manager = desk.manager;
        const auto root = manager.createWindow();
        manager.addTab(root, named("C"));
        const auto closed = manager.addTab(root, named("B"));
        const auto dragged = manager.addTab(root, named("A"));
        QVERIFY(desk.show({root}));
        connect(&manager, &WindowManager::layoutChanged, this, [&] {
            if (manager.model().windows().size() == 2 && manager.model().tab(closed))
                QVERIFY(manager.closeTab(closed));
        });
        test::QuickPointer pointer(desk.view(root));
        pointer.press(desk.tab(dragged));
        pointer.jump(tornOut(pointer.last));
        QVERIFY(!manager.model().tab(closed));
        pointer.escape();
        QVERIFY(!manager.model().tab(closed));
        QVERIFY(manager.model().validate());
    }

    void hidingTornOutContentCanDestroyWorkspace()
    {
        Desk desk;
        auto& manager = desk.manager;
        const auto root = manager.createWindow();
        manager.addTab(root, named("B"));
        const auto tab = manager.addTab(root, named("A"));
        const auto pane = manager.model().tab(tab)->activePane;
        QVERIFY(desk.show({root}));
        bool visible = false;
        manager.setContentVisibilityHandler([&](const QVector<ContentVisibilityChange>& changes) {
            for (const auto& change : changes) if (change.pane == pane) {
                if (change.visible) visible = true;
                else if (visible) desk.workspace.reset();
            }
        });
        QTRY_VERIFY(visible);
        test::QuickPointer pointer(desk.view(root));
        pointer.press(desk.tab(tab));
        pointer.jump(tornOut(pointer.last));
        QVERIFY(!desk.workspace);
        QVERIFY(manager.model().validate());
    }

    // Torn out of a split, the tab moves at once into a floating window of
    // the source's family that holds its page and follows the pointer; its
    // emptied group closes. Released outside it stays there; Escape puts it
    // back in its group and the floating window goes.
    void aTornOutTabCarriesItsPageUntilReleasedOrEscaped_data()
    {
        QTest::addColumn<bool>("escape");
        QTest::newRow("release-outside") << false;
        QTest::newRow("escape") << true;
    }
    void aTornOutTabCarriesItsPageUntilReleasedOrEscaped()
    {
        QFETCH(bool, escape);
        Desk desk;
        auto& manager = desk.manager;
        const auto root = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Tear off"), QSize(760, 480)});
        const auto a = manager.addTab(root, named(QStringLiteral("A")));
        const auto b = manager.addTab(root, named(QStringLiteral("B")));
        QVERIFY(manager.moveTab(b, manager.model().groupForTab(a), Placement::Right));
        const auto sourceGroup = manager.model().groupForTab(b);
        QVERIFY(desk.show({root}));
        QTRY_VERIFY(desk.content(b));
        const QPointer<QQuickItem> page = desk.content(b);
        auto* from = desk.view(root);
        test::QuickPointer pointer(from);

        // Lifted within its strip, the group's only tab keeps the group.
        const auto start = desk.tab(b);
        pointer.press(start);
        pointer.move(start + QPoint(QGuiApplication::styleHints()->startDragDistance() + 2, 0));
        QVERIFY(!desk.dock(root)->group(sourceGroup)->insertionPreviewRectGlobal().isEmpty());
        QCOMPARE(manager.model().windows().size(), 1);
        QVERIFY(manager.model().group(sourceGroup));

        pointer.move(tornOut(start));
        QCOMPARE(manager.model().windows().size(), 2);
        QVERIFY(!manager.model().group(sourceGroup));
        QCOMPARE(manager.model().centralGroups(root).size(), 1);
        const auto carrier = desk.windowOf(b);
        QCOMPARE(manager.model().window(carrier)->kind, WindowKind::Floating);
        QCOMPARE(manager.model().window(carrier)->familyId, manager.model().window(root)->familyId);
        const QPointer<QQuickWindow> carried = desk.view(carrier);
        QVERIFY(carried && carried->isVisible());
        QCOMPARE(page->window(), carried.data());
        QCOMPARE(desk.content(b), page.data());
        const auto before = carried->position();
        pointer.move(pointer.last + QPoint(91, 43));
        QCOMPARE(carried->position(), before + QPoint(91, 43));

        if (escape) {
            pointer.escape();
            QCOMPARE(manager.model().windows().size(), 1);
            QCOMPARE(manager.model().groupForTab(b), sourceGroup);
            QTRY_VERIFY(!carried);
            QTRY_COMPARE(page->window(), from);
        } else {
            pointer.release(pointer.last);
            QTest::qWait(50);
            QCOMPARE(desk.windowOf(b), carrier);
            QVERIFY(carried && carried->isVisible());
            QCOMPARE(page->window(), carried.data());
        }
        QCOMPARE(desk.content(b), page.data());
        QVERIFY(!from->mouseGrabberItem());
        QVERIFY(manager.model().validate().ok);
    }

    // What is under the pointer in another window takes the drop: the
    // center guide over its group merges a torn-out tab or a whole floating
    // window there, also under a window of another process that lets clicks
    // through. An opaque window of another process over it, or a point of
    // the content off the guides, takes nothing: the tab stays in its
    // floating window with its page.
    void aDropLandsOnlyWhereTheTargetShows_data()
    {
        QTest::addColumn<QString>("place");
        QTest::addColumn<bool>("whole");
        QTest::addColumn<bool>("merges");
        QTest::newRow("destroy-workspace-on-drop") << QStringLiteral("destroy") << false << true;
        QTest::newRow("center-guide") << QStringLiteral("guide") << false << true;
        QTest::newRow("floating-window-on-center-guide") << QStringLiteral("guide") << true << true;
        QTest::newRow("click-through-overlay") << QStringLiteral("click-through") << false << true;
        QTest::newRow("opaque-overlay") << QStringLiteral("opaque") << false << false;
        QTest::newRow("content-off-the-guides") << QStringLiteral("body") << false << false;
    }
    void aDropLandsOnlyWhereTheTargetShows()
    {
        QFETCH(QString, place);
        QFETCH(bool, whole);
        QFETCH(bool, merges);
        Desk desk;
        auto& manager = desk.manager;
        const auto root = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(480, 400)});
        const auto a = manager.addTab(root, named(QStringLiteral("A")));
        manager.addTab(root, named(QStringLiteral("Kept")));
        auto source = root;
        TabId b;
        if (whole) {
            source = manager.detachTab(a);
            b = manager.addTab(source, named(QStringLiteral("B")));
        }
        const auto target = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(560, 420)});
        const auto c = manager.addTab(target, named(QStringLiteral("C")));
        const auto targetGroup = manager.model().groupForTab(c);
        QVERIFY(desk.show(whole ? QVector<WindowId>{root, source, target} : QVector<WindowId>{source, target}));
        QTRY_VERIFY(desk.content(a));
        const QPointer<QQuickItem> page = desk.content(a);
        const auto targetView = desk.view(target);
        Overlay overlay;
        if (place == QLatin1String("click-through") || place == QLatin1String("opaque")) {
            const bool opaque = place == QLatin1String("opaque");
            QVERIFY(overlay.start(QRect(targetView->mapToGlobal(QPoint()), targetView->size()), opaque));
            QTRY_VERIFY(QFileInfo::exists(overlay.ready));
            QCOMPARE(overlay.process.state(), QProcess::Running);
            const auto report = overlay.report();
            QVERIFY(report.value("pid").toVariant().toLongLong() != QCoreApplication::applicationPid());
            QCOMPARE(report.value("opaque").toBool(), opaque);
#ifdef Q_OS_WIN
            QCOMPARE(report.value("transparentForInput").toBool(), !opaque);
            QVERIFY(report.value("topmost").toBool());
#endif
        }
        const auto drop = place == QLatin1String("body")
            ? desk.offGuides(target, targetGroup)
            : desk.guide(target, targetGroup, [](const DockGuide& guide) { return !guide.toEdge && guide.placement == Placement::Center; });
        QVERIFY(!drop.isNull());

        auto* from = desk.view(source);
        test::QuickPointer pointer(from);
        if (whole) {
            const QPoint title(from->width() / 2, WindowChromeItem::rowHeight() / 2);
            pointer.press(from->mapToGlobal(title));
            pointer.move(pointer.last + QPoint(25, 0));
        } else {
            pointer.press(desk.tab(a));
            pointer.move(tornOut(desk.tab(a)));
        }
        const auto carrier = desk.windowOf(a);
        QVERIFY(carrier != target);
        pointer.move(drop);
        if (place == QLatin1String("destroy")) {
            connect(&manager, &WindowManager::layoutChanged, this, [&] {
                if (manager.model().groupForTab(a) == targetGroup) desk.workspace.reset();
            });
            pointer.release(drop);
            QVERIFY(!desk.workspace);
            QCOMPARE(manager.model().groupForTab(a), targetGroup);
            return;
        }
        pointer.release(drop);
        if (merges) {
            QTRY_COMPARE(manager.model().groupForTab(a), targetGroup);
            QCOMPARE(manager.model().group(targetGroup)->tabs, whole ? (QVector<TabId>{c, a, b}) : (QVector<TabId>{c, a}));
            QTRY_VERIFY(!manager.model().window(carrier));
            QVERIFY(manager.activateTab(a));
            QTRY_COMPARE(page->window(), targetView);
        } else {
            QTest::qWait(50);
            QCOMPARE(desk.windowOf(a), carrier);
            QCOMPARE(manager.model().group(targetGroup)->tabs, QVector<TabId>{c});
            QCOMPARE(manager.model().windows().size(), 3);
        }
        QVERIFY(page);
        QCOMPARE(desk.content(a), page.data());
        QVERIFY(manager.model().validate().ok);
    }

    // A guide docks the tab where it shows: a side arm of a narrow group
    // splits it; an arm of a narrow pinned group, moved clear of the edge
    // guides, splits it inside its edge and leaves the central group alone;
    // an outer guide pins the tab to its edge or puts it on the rail. The
    // page goes along. Every other edge and arm is in drop-target.
    void eachGuideDocksWhereItShows_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<int>("placement");
        QTest::addColumn<int>("edge");
        QTest::addColumn<bool>("pinned");
        QTest::newRow("narrow-right") << QStringLiteral("narrow") << int(Placement::Right) << 0 << false;
        QTest::newRow("pinned-left-group-top") << QStringLiteral("pinned") << int(Placement::Top) << int(Edge::Left) << true;
        QTest::newRow("pinned-bottom-group-right") << QStringLiteral("pinned") << int(Placement::Right) << int(Edge::Bottom) << true;
        QTest::newRow("edge-left-rail") << QStringLiteral("edge") << 0 << int(Edge::Left) << false;
        QTest::newRow("edge-bottom-pinned") << QStringLiteral("edge") << 0 << int(Edge::Bottom) << true;
    }
    void eachGuideDocksWhereItShows()
    {
        QFETCH(QString, kind);
        QFETCH(int, placement);
        QFETCH(int, edge);
        QFETCH(bool, pinned);
        Desk desk;
        auto& manager = desk.manager;
        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(420, 360)});
        const auto a = manager.addTab(source, named(QStringLiteral("A")));
        manager.addTab(source, named(QStringLiteral("Kept")));
        const auto target = manager.createWindow(WindowKind::Workbench,
            {QStringLiteral("Target"), kind == QLatin1String("narrow") ? QSize(560, 500) : QSize(740, 560)});
        const auto b = manager.addTab(target, named(QStringLiteral("B")));
        const auto c = manager.addTab(target, named(QStringLiteral("C")));
        if (kind == QLatin1String("narrow")) QVERIFY(manager.moveTab(c, manager.model().groupForTab(b), Placement::Right));
        if (kind == QLatin1String("pinned")) QVERIFY(manager.moveTabToEdge(b, Edge(edge), true));
        const auto destination = manager.model().groupForTab(b);
        if (kind == QLatin1String("pinned"))
            QVERIFY(manager.execute(QStringLiteral("layout.setEdgeExtent"), {{"group", destination}, {"extent", 100}}, target));
        const auto central = manager.model().centralGroups(target);
        QVERIFY(desk.show({source, target}));
        QTRY_VERIFY(desk.content(a));
        const QPointer<QQuickItem> page = desk.content(a);
        auto* dock = desk.dock(target);
        const auto area = dock->groupRects().value(destination);
        QVERIFY(!area.isEmpty());
        if (kind == QLatin1String("narrow")) QVERIFY(area.width() < 340 && area.width() >= 120);
        const auto guides = desk.guides(target, destination);
        QPoint drop;
        int sideArms = 0;
        for (const auto& guide : guides) {
            if (kind == QLatin1String("edge")) {
                if (!guide.toEdge || guide.edge != Edge(edge) || guide.pinned != pinned) continue;
                const auto strips = dock->tabBarRects().values() + dock->edgeBarRects().values();
                for (const auto& strip : strips) QVERIFY(!guide.rect.intersects(strip));
                drop = guide.rect.center();
            } else if (!guide.toEdge && guide.placement != Placement::Center) {
                ++sideArms;
                for (const auto& edgeGuide : guides) if (edgeGuide.toEdge) QVERIFY(!guide.rect.intersects(edgeGuide.rect));
                if (guide.placement == Placement(placement)) drop = guide.rect.center();
            }
        }
        if (kind == QLatin1String("pinned")) QCOMPARE(sideArms, 4);
        QVERIFY(!drop.isNull());

        auto* from = desk.view(source);
        test::QuickPointer pointer(from);
        pointer.press(desk.tab(a));
        pointer.move(tornOut(desk.tab(a)));
        const auto carrier = desk.windowOf(a);
        pointer.move(area.center());
        // A short pinned group's cross lies over its neighbour: the pointer
        // gets there in one move; moving in steps it
        // would cross the neighbour's strip, which then takes the guides.
        if (kind == QLatin1String("pinned")) pointer.jump(drop); else pointer.move(drop);
        pointer.release(drop);
        QTRY_COMPARE(desk.windowOf(a), target);
        QTRY_VERIFY(!manager.model().window(carrier));
        const auto created = manager.model().groupForTab(a);
        QVERIFY(created != destination);
        const auto* group = manager.model().group(created);
        QCOMPARE(group->tabs, QVector<TabId>{a});
        if (kind == QLatin1String("narrow")) {
            QCOMPARE(manager.model().centralGroups(target).size(), 3);
            QCOMPARE(group->location, GroupLocation::Central);
        } else if (kind == QLatin1String("pinned")) {
            QCOMPARE(group->location, GroupLocation::Pinned);
            QCOMPARE(group->edge, Edge(edge));
            QCOMPARE(manager.model().group(destination)->tabs, QVector<TabId>{b});
            QCOMPARE(manager.model().centralGroups(target), central);
            QTRY_VERIFY(!dock->groupRects().value(created).isEmpty());
            const auto moved = dock->groupRects().value(created), kept = dock->groupRects().value(destination);
            switch (Placement(placement)) {
            case Placement::Left: QVERIFY(moved.right() < kept.left()); break;
            case Placement::Right: QVERIFY(moved.left() > kept.right()); break;
            case Placement::Top: QVERIFY(moved.bottom() < kept.top()); break;
            case Placement::Bottom: QVERIFY(moved.top() > kept.bottom()); break;
            case Placement::Center: break;
            }
            if (Placement(placement) == Placement::Left || Placement(placement) == Placement::Right) {
                QCOMPARE(moved.top(), kept.top()); QCOMPARE(moved.bottom(), kept.bottom());
            } else {
                QCOMPARE(moved.left(), kept.left()); QCOMPARE(moved.right(), kept.right());
            }
        } else {
            QCOMPARE(group->edge, Edge(edge));
            QCOMPARE(group->location, pinned ? GroupLocation::Pinned : GroupLocation::AutoHide);
        }
        QVERIFY(page);
        QCOMPARE(desk.content(a), page.data());
        if (group->location != GroupLocation::AutoHide) {
            QTRY_COMPARE(page->window(), desk.view(target));
            QTRY_VERIFY(page->isVisible());
        }
        QVERIFY(!from->mouseGrabberItem());
        QVERIFY(manager.model().validate().ok);
    }

    // A strip takes what is released over it at the released place: a
    // torn-out tab before the first tab, a whole floating window's tabs in
    // their order between two tabs.
    void aStripTakesTheDropWhereItIsReleased_data()
    {
        QTest::addColumn<bool>("whole");
        QTest::newRow("torn-out-tab") << false;
        QTest::newRow("floating-window") << true;
    }
    void aStripTakesTheDropWhereItIsReleased()
    {
        QFETCH(bool, whole);
        Desk desk;
        auto& manager = desk.manager;
        const auto root = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Strip"), QSize(620, 420)});
        const auto a = manager.addTab(root, named(QStringLiteral("Alpha")));
        const auto b = manager.addTab(root, named(QStringLiteral("Beta")));
        const auto c = manager.addTab(root, named(QStringLiteral("Gamma")));
        QVector<WindowId> shown{root};
        WindowId floating;
        if (whole) {
            floating = manager.createWindow(WindowKind::Floating, {QStringLiteral("Floating"), QSize(360, 260)}, root);
            manager.addTab(floating, named(QStringLiteral("First")));
            manager.addTab(floating, named(QStringLiteral("Second")));
            shown.prepend(floating);
        }
        QVERIFY(desk.show(shown));
        const auto group = manager.model().groupForTab(a);
        QTRY_VERIFY(desk.dock(root)->group(group) && desk.dock(root)->group(group)->count() == 3);
        const auto leading = [&](TabId tab) {
            auto* bar = desk.dock(root)->group(group)->tabBar();
            const auto& strip = bar->controller();
            const auto label = strip.tabLayout().tabs.at(strip.indexOf(tab)).translated(strip.tabOrigin());
            return bar->mapToGlobal(QPointF(label.left() + 5, label.center().y())).toPoint();
        };
        if (whole) {
            const auto carried = manager.model().group(manager.model().centralGroups(floating).first())->tabs;
            auto* from = desk.view(floating);
            test::QuickPointer pointer(from);
            pointer.press(from->mapToGlobal(QPoint(from->width() / 2, WindowChromeItem::rowHeight() / 2)));
            pointer.move(pointer.last + QPoint(25, 0));
            const auto drop = leading(b);
            pointer.move(drop);
            pointer.release(drop);
            QTRY_COMPARE(manager.model().group(group)->tabs, (QVector<TabId>{a, carried.at(0), carried.at(1), b, c}));
            QTRY_VERIFY(!manager.model().window(floating));
        } else {
            test::QuickPointer pointer(desk.view(root));
            pointer.press(desk.tab(c));
            pointer.move(tornOut(desk.tab(c)));
            QCOMPARE(manager.model().windows().size(), 2);
            const auto drop = leading(a);
            pointer.move(drop);
            pointer.release(drop);
            QTRY_COMPARE(manager.model().group(group)->tabs, (QVector<TabId>{c, a, b}));
            QTRY_COMPARE(manager.model().windows().size(), 1);
        }
        QVERIFY(manager.model().validate().ok);
    }

    // A rail tab dragged off its rail leaves it at once and carries its
    // page. It goes back among the rail's other groups where it is
    // released, or onto another window's rail between two tabs; Escape
    // brings back its emptied group, with its ID, its button and the whole
    // layout as before.
    void aRailTabLandsAmongRailsAndEscapeRestoresItsGroup_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<int>("edge");
        QTest::newRow("reorder-left") << QStringLiteral("reorder") << int(Edge::Left);
        QTest::newRow("reorder-bottom") << QStringLiteral("reorder") << int(Edge::Bottom);
        QTest::newRow("another-window") << QStringLiteral("window") << int(Edge::Top);
        QTest::newRow("escape") << QStringLiteral("escape") << int(Edge::Right);
    }
    void aRailTabLandsAmongRailsAndEscapeRestoresItsGroup()
    {
        QFETCH(QString, kind);
        QFETCH(int, edge);
        const auto side = Edge(edge);
        Desk desk;
        auto& manager = desk.manager;
        const auto root = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Rails"), QSize(620, 460)});
        manager.addTab(root, named(QStringLiteral("Center")));
        const auto a = manager.addTab(root, named(QStringLiteral("A")));
        const auto b = manager.addTab(root, named(QStringLiteral("B")));
        const auto c = manager.addTab(root, named(QStringLiteral("C")));
        const auto sourceEdge = kind == QLatin1String("window") ? Edge::Left : side;
        QVERIFY(manager.moveTabToEdge(a, sourceEdge));
        WindowId target = root;
        if (kind == QLatin1String("window")) {
            target = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(520, 420)});
            manager.addTab(target, named(QStringLiteral("Other")));
            QVERIFY(manager.moveTabToWindow(b, target));
            QVERIFY(manager.moveTabToWindow(c, target));
            QVERIFY(manager.moveTabToEdge(b, side));
            QVERIFY(manager.moveTabToEdge(c, side));
        } else {
            QVERIFY(manager.moveTab(b, manager.model().groupForTab(a)));
            QVERIFY(manager.moveTabToEdge(c, side));
            if (kind == QLatin1String("escape")) QVERIFY(manager.moveTabToEdge(b, side));
        }
        if (kind == QLatin1String("escape")) QVERIFY(manager.activateTab(a));
        const auto before = manager.model().toJson();
        const auto sourceGroup = manager.model().groupForTab(a);
        QVERIFY(desk.show(target == root ? QVector<WindowId>{root} : QVector<WindowId>{root, target}));
        QTRY_VERIFY(desk.content(a));
        const QPointer<QQuickItem> page = desk.content(a);
        QTRY_VERIFY(desk.button(root, sourceEdge, a));
        auto* own = desk.button(root, sourceEdge, a);
        const auto start = own->mapToGlobal(own->boundingRect().center()).toPoint();
        const int away = 80;
        const QPoint inward = sourceEdge == Edge::Left ? QPoint(away, 0) : sourceEdge == Edge::Right ? QPoint(-away, 0)
            : sourceEdge == Edge::Top ? QPoint(0, away) : QPoint(0, -away);
        test::QuickPointer pointer(desk.view(root));
        pointer.press(start);
        pointer.move(start + inward);
        QCOMPARE(manager.model().windows().size(), target == root ? 2 : 3);
        const auto carrier = desk.windowOf(a);
        QVERIFY(carrier != root && carrier != target);
        QVERIFY(desk.view(carrier) && desk.view(carrier)->isVisible());
        QTRY_VERIFY(!desk.button(root, sourceEdge, a));
        QCOMPARE(desk.content(a), page.data());

        if (kind == QLatin1String("escape")) {
            QVERIFY(!manager.model().group(sourceGroup));
            pointer.escape();
            QCOMPARE(manager.model().toJson(), before);
            QCOMPARE(manager.model().groupForTab(a), sourceGroup);
            QTRY_VERIFY(desk.button(root, side, a));
        } else {
            if (kind == QLatin1String("reorder"))
                QCOMPARE(manager.model().autoHiddenTabs(root, side), (QVector<TabId>{b, c}));
            else
                QVERIFY(!manager.model().group(sourceGroup));
            QTRY_VERIFY(desk.button(target, side, c));
            auto* next = desk.button(target, side, c);
            const bool along = side == Edge::Left || side == Edge::Right;
            const auto length = along ? int(next->height()) : int(next->width());
            const auto center = next->mapToGlobal(next->boundingRect().center()).toPoint();
            // Past c on its own rail; on the other window's rail, just before
            // c's middle.
            const auto drop = kind == QLatin1String("reorder")
                ? center + (along ? QPoint(0, length) : QPoint(length, 0))
                : center - QPoint(8, 0);
            pointer.move(drop);
            pointer.release(drop);
            QTRY_COMPARE(manager.model().autoHiddenTabs(target, side),
                         kind == QLatin1String("reorder") ? (QVector<TabId>{b, c, a}) : (QVector<TabId>{b, a, c}));
            QCOMPARE(desk.windowOf(a), target);
            QTRY_VERIFY(!manager.model().window(carrier));
            QCOMPARE(manager.model().windows().size(), target == root ? 1 : 2);
        }
        QVERIFY(page);
        QCOMPARE(desk.content(a), page.data());
        QVERIFY(manager.model().validate().ok);
    }

    // Closing every window during a drag ends the drag first: the close
    // approval and the save before the last window closes see the layout
    // from before the tear-out, and a refused close leaves it and the page
    // as they were.
    void closingAllWindowsEndsADragFirst_data()
    {
        QTest::addColumn<bool>("approved");
        QTest::newRow("approved") << true;
        QTest::newRow("refused") << false;
    }
    void closingAllWindowsEndsADragFirst()
    {
        QFETCH(bool, approved);
        Desk desk;
        auto& manager = desk.manager;
        const auto root = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Close all"), QSize(560, 400)});
        const auto tab = manager.addTab(root, named(QStringLiteral("Original")));
        QVERIFY(desk.show({root}));
        QTRY_VERIFY(desk.content(tab));
        const QPointer<QQuickItem> page = desk.content(tab);
        const auto before = manager.saveLayout();
        auto* view = desk.view(root);
        test::QuickPointer pointer(view);
        pointer.press(desk.tab(tab));
        pointer.move(tornOut(desk.tab(tab)));
        QCOMPARE(manager.model().windows().size(), 2);
        const auto carrier = desk.windowOf(tab);
        QVERIFY(carrier != root);
        QVector<TabId> requested;
        QJsonObject approval, saved;
        manager.setCloseGuard([&](const QVector<TabId>& tabs) {
            requested = tabs; approval = manager.saveLayout(); return approved;
        });
        connect(&manager, &WindowManager::lastWindowAboutToClose, this, [&] { saved = manager.saveLayout(); });
        int closed = 0;
        connect(&manager, &WindowManager::allWindowsClosed, this, [&] { ++closed; });
        QCOMPARE(manager.requestCloseAllWindows(), approved);
        QCOMPARE(requested, QVector<TabId>{tab});
        QCOMPARE(approval, before);
        QVERIFY(!manager.model().window(carrier));
        if (approved) {
            QCOMPARE(saved, before);
            QCOMPARE(closed, 1);
            QVERIFY(manager.model().windows().isEmpty());
        } else {
            QCOMPARE(manager.saveLayout(), before);
            QCOMPARE(closed, 0);
            QVERIFY(page);
            QCOMPARE(desk.content(tab), page.data());
            QVERIFY(!view->mouseGrabberItem());
        }
        manager.setCloseGuard({});
    }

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

WINDOW_SYSTEM_TEST_MAIN(QuickDragDropsTest, "quick-drag-drops", Gui)
#include "quick_drag_drops_test.moc"
