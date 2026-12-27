// SPDX-License-Identifier: MIT
// Tabs, folders and floating windows dragged within and across Quick windows:
// reordering in place, dropping into another bar's regular tabs, sticky
// section or tab folder, carrying a whole folder or floating window, tearing
// out into a window, docking on the guides of every side and center, dropping
// onto auto-hide rails, cancelling with Escape or command without side
// effects, keeping scroll and focus, and surviving mid-drag destruction of
// windows, the workspace or the manager.
#include "quick_pointer.hpp"
#include "quick_tabs.hpp"
#include "docking/dock_guides.hpp"
#include "docking/drop_target.hpp"
#include "quick/dock_guide_item.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/peek_item.hpp"
#include "quick/rail_button_item.hpp"
#include "quick/rail_item.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/toolbar_layout.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QPointer>
#include <QProcess>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegion>
#include <QScreen>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTest>
#include <QWheelEvent>
#include "support/test_main.hpp"
#include <algorithm>
#include <functional>
#include <memory>

using namespace window_system;
using namespace window_system::quick;

namespace {

TabOptions named(const QString& title) { return {title, QStringLiteral("test"), {}}; }

QRect globalRect(const QQuickItem* item) { return QRectF(item->mapToGlobal(QPointF()), item->size()).toRect(); }
QRectF sceneRect(const QQuickItem* item) { return item->mapRectToScene(item->boundingRect()); }

// Past the zone in which a lifted tab stays in its bar.
QPoint tornOut(QPoint start) { return start + QPoint(20, 120); }

// Activates a tab's DragHandler in two jumps so no extra moves reach a window
// that the tear-out itself closes or destroys.
void flickOut(test::QuickPointer& pointer, QPoint start)
{
    pointer.press(start);
    pointer.jump(start + QPoint(12, 0));
    pointer.jump(tornOut(start));
}

Placement inward(Edge side)
{
    return side == Edge::Left ? Placement::Right : side == Edge::Right ? Placement::Left
        : side == Edge::Top ? Placement::Bottom : Placement::Top;
}

QVector<QRect> guideRects(const DropTarget& target)
{
    QVector<QRect> rects;
    for (const auto& guide : target.guides) rects.append(guide.rect);
    return rects;
}

// A page that takes the keyboard and counts the keys it gets.
class FocusPage final : public QQuickItem {
public:
    FocusPage() { setActiveFocusOnTab(true); }
    int keys = 0;

protected:
    void keyPressEvent(QKeyEvent* event) override { ++keys; event->accept(); }
};

// Content declaring a small minimum, as a narrow tool page does.
QQuickItem* narrowContent()
{
    static auto* engine = new QQmlEngine(qApp);
    QQmlComponent component(engine);
    component.setData("import QtQuick\nimport QtQuick.Layouts\nItem { Layout.minimumWidth: 40; Layout.minimumHeight: 40 }", {});
    return qobject_cast<QQuickItem*>(component.create());
}

// Test windows laid out side by side from the screen's top left.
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
    [[nodiscard]] GroupItem* groupView(GroupId id) const
    {
        const auto* record = manager.model().group(id);
        auto* surface = record ? dock(record->windowId) : nullptr;
        return surface ? surface->group(id) : nullptr;
    }
    [[nodiscard]] GroupItem* groupOf(TabId tab) const { return groupView(manager.model().groupForTab(tab)); }
    bool show(const QVector<WindowId>& windows)
    {
        if (!QTest::qWaitFor([&] { return std::all_of(windows.cbegin(), windows.cend(), [&](WindowId id) { return view(id); }); }))
            return false;
        auto origin = QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(16, 40);
        for (const auto id : windows) {
            if (view(id)->windowStates() == Qt::WindowNoState) view(id)->setPosition(origin);
            if (!QTest::qWaitForWindowExposed(view(id))) return false;
            origin.rx() += view(id)->frameGeometry().width() + 40;
        }
        return QTest::qWaitFor([&] {
            return std::all_of(windows.cbegin(), windows.cend(), [&](WindowId id) { return dock(id) && !dock(id)->groupRects().isEmpty(); });
        });
    }
    [[nodiscard]] WindowId windowOf(TabId tab) const { return manager.model().group(manager.model().groupForTab(tab))->windowId; }
    [[nodiscard]] QQuickItem* content(TabId tab) const { return workspace->content(manager.model().tab(tab)->activePane); }
    [[nodiscard]] QPoint tab(TabId id) const
    {
        auto* group = groupOf(id);
        return group ? test::tabPoint(group, id) : QPoint();
    }
    [[nodiscard]] bool ready(TabId id) const { return test::tabReady(groupOf(id), id); }
    [[nodiscard]] RailButtonItem* button(WindowId window, Edge edge, TabId tab) const
    {
        if (auto* rail = dock(window) ? dock(window)->rail(edge) : nullptr)
            for (auto* found : rail->buttons()) if (found->tab() == tab && found->isVisible()) return found;
        return nullptr;
    }
    [[nodiscard]] QPoint railPoint(WindowId window, Edge edge) const
    {
        const auto area = dock(window)->edgeBarRects().value(edge);
        return edge == Edge::Left || edge == Edge::Right ? QPoint(area.center().x(), area.top() + 8)
                                                         : QPoint(area.left() + 8, area.center().y());
    }
    [[nodiscard]] QVector<DockGuide> guides(WindowId window, GroupId group) const
    {
        DropQuery query;
        query.global = dock(window)->groupContentRect(group).center();
        return dropTargetAt(*dock(window), manager.model(), query).guides;
    }
    [[nodiscard]] QVector<DockGuide> guidesOver(WindowId window, QRect area) const
    {
        const auto* surface = dock(window);
        return dockGuides(surface->globalRect(), area, true, surface->dockStrips(), surface->edgeBarRects());
    }
    [[nodiscard]] QPoint guide(WindowId window, GroupId group, const std::function<bool(const DockGuide&)>& match) const
    {
        for (const auto& found : guides(window, group)) if (match(found)) return found.rect.center();
        return {};
    }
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

enum class StripKind { Central, AutoHide };

void addStripRows()
{
    QTest::addColumn<int>("kindValue"); QTest::addColumn<int>("edgeValue");
    QTest::newRow("central") << int(StripKind::Central) << int(Edge::Top);
    QTest::newRow("rail-left") << int(StripKind::AutoHide) << int(Edge::Left);
    QTest::newRow("rail-bottom") << int(StripKind::AutoHide) << int(Edge::Bottom);
}

// One window whose tabs sit either in the central bar or on an edge's rail.
struct StripFixture {
    StripFixture(StripKind kind, Edge edge, int count = 3) : kind(kind), edge(edge)
    {
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        id = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Strip drag"), QSize(760, 460)});
        if (kind != StripKind::Central) manager.addTab(id, named(QStringLiteral("Central")));
        static const QStringList shortNames{QStringLiteral("Alpha"), QStringLiteral("Beta"), QStringLiteral("Gamma")};
        for (int index = 0; index < count; ++index) {
            const auto title = count == 3 ? shortNames.at(index) : QStringLiteral("Long label %1").arg(index);
            tabs << manager.addTab(id, named(title));
        }
        if (kind != StripKind::Central) {
            ready = manager.moveTabToEdge(tabs[0], edge);
            for (int index = 1; index < tabs.size(); ++index)
                ready = ready && manager.moveTab(tabs[index], manager.model().groupForTab(tabs[0]));
        }
        sourceGroup = manager.model().groupForTab(tabs[0]);
    }
    bool show()
    {
        if (!ready || !QTest::qWaitFor([this] { return view(); }) || !QTest::qWaitForWindowExposed(view())) return false;
        dock = view()->contentItem()->findChild<DockSurfaceItem*>();
        pointer = std::make_unique<test::QuickPointer>(view());
        return dock && QTest::qWaitFor([this] {
            if (kind == StripKind::AutoHide) return rail() && rail()->buttons().size() == tabs.size();
            return source() && source()->tabs()->rowCount() == tabs.size()
                && test::tabReady(source(), tabs.last());
        });
    }
    [[nodiscard]] QQuickWindow* view() const { return workspace.window(id); }
    [[nodiscard]] bool vertical() const { return kind == StripKind::AutoHide && (edge == Edge::Left || edge == Edge::Right); }
    [[nodiscard]] QPoint along(int distance) const { return vertical() ? QPoint(0, distance) : QPoint(distance, 0); }
    [[nodiscard]] RailItem* rail() const { return dock->rail(edge); }
    [[nodiscard]] GroupItem* source() const { return dock->group(sourceGroup); }
    [[nodiscard]] QQuickItem* flow() const { return test::tabFlow(source()); }
    [[nodiscard]] RailButtonItem* button(TabId tab) const
    {
        if (!rail()) return nullptr;
        for (auto* item : rail()->buttons()) if (item->tab() == tab) return item;
        return nullptr;
    }
    [[nodiscard]] QRect labelRect(TabId tab) const
    {
        if (kind == StripKind::AutoHide) {
            auto* item = button(tab);
            return item && item->isVisible() ? globalRect(item) : QRect();
        }
        auto* group = dock->group(manager.model().groupForTab(tab));
        auto* item = group ? test::tabItem(group, tab) : nullptr;
        return item && item->isVisible() ? globalRect(item) : QRect();
    }
    [[nodiscard]] QRect viewportRect() const
    {
        if (kind == StripKind::AutoHide) return rail()->viewportRectGlobal();
        auto* item = flow();
        const auto viewRect = item->property("view").toRectF();
        return QRectF(item->mapToGlobal(viewRect.topLeft()), viewRect.size()).toRect();
    }
    [[nodiscard]] QRect stripRect() const { return kind == StripKind::AutoHide ? globalRect(rail()) : source()->barRectGlobal(); }
    [[nodiscard]] int offset() const
    {
        return kind == StripKind::AutoHide ? rail()->scrollOffset() : qRound(flow()->property("scroll").toDouble());
    }
    [[nodiscard]] int maximum() const
    {
        return kind == StripKind::AutoHide ? rail()->maximumOffset() : qRound(flow()->property("range").toDouble());
    }
    void setOffset(int value)
    {
        if (kind == StripKind::AutoHide) rail()->restoreScrollOffset(value);
        else flow()->setProperty("scroll", double(value));
    }
    [[nodiscard]] QPoint endpoint(bool last) const
    {
        const auto viewport = viewportRect();
        return vertical() ? QPoint(viewport.center().x(), last ? viewport.bottom() - 3 : viewport.top() + 3)
                          : QPoint(last ? viewport.right() - 3 : viewport.left() + 3, viewport.center().y());
    }
    [[nodiscard]] QPoint outside() const
    {
        const auto bounds = stripRect();
        if (kind != StripKind::AutoHide) return QPoint(bounds.center().x(), bounds.bottom() + 40);
        switch (edge) {
        case Edge::Left: return QPoint(bounds.right() + 40, bounds.center().y());
        case Edge::Right: return QPoint(bounds.left() - 40, bounds.center().y());
        case Edge::Top: return QPoint(bounds.center().x(), bounds.bottom() + 40);
        case Edge::Bottom: return QPoint(bounds.center().x(), bounds.top() - 40);
        }
        return {};
    }
    [[nodiscard]] QVector<TabId> order() const
    {
        return kind == StripKind::AutoHide ? manager.model().autoHiddenTabs(id, edge)
                                           : manager.model().group(manager.model().groupForTab(tabs[0]))->tabs;
    }
    bool begin(TabId tab, int distance = 16)
    {
        if (kind == StripKind::Central && !QTest::qWaitFor([this, tab] { return test::tabReady(source(), tab); })) return false;
        const auto start = labelRect(tab).center();
        if (!viewportRect().contains(start + along(distance))) return false;
        pointer->press(start);
        pointer->move(start + along(distance));
        if (kind == StripKind::AutoHide) return button(tab) && !button(tab)->isVisible();
        return flow() && flow()->property("dragging").toBool();
    }
    [[nodiscard]] QQuickWindow* carrier(TabId tab) const
    {
        const auto* group = manager.model().group(manager.model().groupForTab(tab));
        return group && group->windowId != id ? workspace.window(group->windowId) : nullptr;
    }

    WindowManager manager;
    QuickWorkspace workspace{manager};
    StripKind kind;
    Edge edge;
    WindowId id;
    GroupId sourceGroup;
    QVector<TabId> tabs;
    DockSurfaceItem* dock = nullptr;
    std::unique_ptr<test::QuickPointer> pointer;
    bool ready = true;
};

// A window of another process over a rectangle: opaque, or letting clicks through.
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

    // Until a dragged tab leaves its own bar or rail nothing in the model,
    // page or open peek panel changes; Escape cancels, a release in place
    // keeps the order, and a release at either end reorders the tabs.
    void aDragWithinItsStripChangesNothingUntilReleased_data()
    {
        QTest::addColumn<int>("kindValue"); QTest::addColumn<int>("edgeValue"); QTest::addColumn<bool>("peek");
        QTest::newRow("central") << int(StripKind::Central) << int(Edge::Top) << true;
        QTest::newRow("rail-left") << int(StripKind::AutoHide) << int(Edge::Left) << false;
        QTest::newRow("rail-left-peek") << int(StripKind::AutoHide) << int(Edge::Left) << true;
        QTest::newRow("rail-bottom-peek") << int(StripKind::AutoHide) << int(Edge::Bottom) << true;
    }
    void aDragWithinItsStripChangesNothingUntilReleased()
    {
        QFETCH(int, kindValue); QFETCH(int, edgeValue); QFETCH(bool, peek);
        StripFixture f{StripKind(kindValue), Edge(edgeValue)};
        QVERIFY(f.show());
        auto& pointer = *f.pointer;
        const bool rail = f.kind == StripKind::AutoHide;
        const auto moving = f.tabs[1];
        const auto pane = f.manager.model().tab(moving)->activePane;
        const bool shown = !rail || peek;
        if (shown) {
            QVERIFY(f.manager.activateTab(moving));
            QTRY_VERIFY(f.workspace.content(pane) && f.workspace.content(pane)->isVisible());
            if (rail) QTRY_VERIFY(f.dock->peek());
        }
        QPointer<QQuickItem> page = f.workspace.content(pane);
        const QPointer<QQuickItem> parent = page ? page->parentItem() : nullptr;
        const auto pageRect = page ? sceneRect(page) : QRectF();
        QPointer<PeekItem> panel = f.dock->peek();
        const auto before = f.manager.model().toJson();
        const auto group = f.manager.model().groupForTab(moving);
        const auto pageKept = [&] {
            if (!page) return !f.workspace.content(pane);
            return f.workspace.content(pane) == page && page->parentItem() == parent && page->isVisible() == shown;
        };

        QVERIFY(f.begin(moving));
        pointer.move(f.endpoint(true));
        QCOMPARE(f.manager.model().windows().size(), 1);
        QCOMPARE(f.manager.model().toJson(), before);
        QCOMPARE(f.manager.model().groupForTab(moving), group);
        QVERIFY(pageKept());
        if (page) QCOMPARE(sceneRect(page), pageRect);
        if (panel) { QVERIFY(panel->isVisible()); QVERIFY(panel->isAncestorOf(page)); }
        if (rail) QVERIFY(!f.dock->railInsertionRectGlobal(f.edge).isEmpty());
        else QVERIFY(f.flow()->property("dragging").toBool());

        pointer.escape();
        QCOMPARE(f.manager.model().toJson(), before);
        QVERIFY(pageKept());
        if (rail) {
            QVERIFY(f.dock->railInsertionRectGlobal(f.edge).isEmpty());
            QVERIFY(f.button(moving)->isVisible());
        } else {
            QVERIFY(!f.flow()->property("dragging").toBool());
        }

        // Released inside its own label past the drag threshold: order and model stay untouched.
        const auto own = f.labelRect(moving);
        const int distance = std::max(QGuiApplication::styleHints()->startDragDistance() + 1,
                                      std::min(16, (f.vertical() ? own.height() : own.width()) / 2 - 2));
        const auto released = own.center() + f.along(distance);
        QVERIFY2(own.contains(released), "The drag threshold must be reached inside the label");
        QVERIFY(f.begin(moving, distance));
        pointer.release(released);
        QTRY_VERIFY(rail ? f.button(moving)->isVisible() : !f.flow()->property("dragging").toBool());
        QCOMPARE(f.order(), f.tabs);
        QCOMPARE(f.manager.model().toJson(), before);
        QVERIFY(pageKept());

        // Released at either end of the strip or rail, it moves there.
        QVERIFY(f.begin(f.tabs[0]));
        pointer.move(f.endpoint(true));
        pointer.release(f.endpoint(true));
        QTRY_COMPARE(f.order(), (QVector<TabId>{f.tabs[1], f.tabs[2], f.tabs[0]}));
        QVERIFY(f.begin(f.tabs[0]));
        pointer.move(f.endpoint(false));
        pointer.release(f.endpoint(false));
        QTRY_COMPARE(f.order(), f.tabs);
        QCOMPARE(f.manager.model().windows().size(), 1);
        QCOMPARE(f.manager.model().groupForTab(f.tabs[0]), group);
        QCOMPARE(f.workspace.content(pane), page.data());
        QVERIFY(f.manager.model().validate());
    }

    // Dragging within a group's own bar updates stickiness, folder membership
    // and whole-folder position on release, keeping folders out of sticky tabs.
    void inBarDropsReorderPinAndJoinFolders_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::newRow("regular-into-sticky") << QStringLiteral("into-sticky");
        QTest::newRow("sticky-into-regular") << QStringLiteral("out-of-sticky");
        QTest::newRow("tab-into-folder") << QStringLiteral("into-folder");
        QTest::newRow("tab-out-of-folder") << QStringLiteral("out-of-folder");
        QTest::newRow("folder-before-tab") << QStringLiteral("folder-before");
        QTest::newRow("folder-clamped-past-sticky") << QStringLiteral("folder-over-sticky");
    }
    void inBarDropsReorderPinAndJoinFolders()
    {
        QFETCH(QString, kind);
        Desk desk;
        auto& manager = desk.manager;
        auto appearance = manager.tabAppearance();
        appearance.minimumTabWidth = 60; appearance.showNewTabButton = false;
        QVERIFY(manager.setTabAppearance(appearance));
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("In-bar"), QSize(860, 380)});
        const auto s0 = manager.addTab(window, named(QStringLiteral("S0")));
        const auto s1 = manager.addTab(window, named(QStringLiteral("S1")));
        const auto a = manager.addTab(window, named(QStringLiteral("A")));
        const auto f1 = manager.addTab(window, named(QStringLiteral("F1")));
        const auto f2 = manager.addTab(window, named(QStringLiteral("F2")));
        const auto b = manager.addTab(window, named(QStringLiteral("B")));
        QVERIFY(manager.setTabSticky(s0, true));
        QVERIFY(manager.setTabSticky(s1, true));
        const auto folder = manager.createTabFolder({f1, f2}, QStringLiteral("Pair"));
        QVERIFY(!folder.isNull());
        const auto group = manager.model().groupForTab(s0);
        QVERIFY(desk.show({window}));
        auto* view = desk.groupView(group);
        QTRY_VERIFY(view && test::tabReady(view, s0) && test::tabReady(view, a) && test::tabReady(view, folder) && test::tabReady(view, f2) && test::tabReady(view, b));

        QUuid dragged = a;
        QUuid over = s0;
        QVector<TabId> expectedOrder;
        int expectedSticky = 2;
        if (kind == QLatin1String("into-sticky")) {
            dragged = a; over = s0;
            expectedOrder = {a, s0, s1, f1, f2, b}; expectedSticky = 3;
        } else if (kind == QLatin1String("out-of-sticky")) {
            dragged = s0; over = a;
            expectedOrder = {s1, a, s0, f1, f2, b}; expectedSticky = 1;
        } else if (kind == QLatin1String("into-folder")) {
            dragged = a; over = f1;
            expectedOrder = {s0, s1, f1, a, f2, b};
        } else if (kind == QLatin1String("out-of-folder")) {
            dragged = f2; over = a;
            expectedOrder = {s0, s1, f2, a, f1, b};
        } else if (kind == QLatin1String("folder-before")) {
            dragged = folder; over = a;
            expectedOrder = {s0, s1, f1, f2, a, b};
        } else {
            dragged = folder; over = s0;
            expectedOrder = {s0, s1, f1, f2, a, b};
        }

        const auto start = test::tabPoint(view, dragged);
        // Past the middle of the tab whose place it takes.
        const auto destination = test::tabPoint(view, over) + QPoint(over == s0 || dragged == f2 || dragged == folder ? -6 : 6, 0);
        test::QuickPointer pointer(desk.view(window));
        pointer.press(start);
        pointer.move(start + QPoint(14, 0));
        pointer.move(destination);
        pointer.release(destination);
        QTRY_COMPARE(manager.model().group(group)->tabs, expectedOrder);
        QCOMPARE(manager.model().group(group)->stickyTabs, expectedSticky);
        if (kind == QLatin1String("into-folder")) QCOMPARE(manager.model().tab(a)->folder, folder);
        if (kind == QLatin1String("out-of-folder")) {
            QVERIFY(manager.model().tab(f2)->folder.isNull());
            QCOMPARE(manager.model().tab(f1)->folder, folder);
        }
        if (dragged == folder) {
            QCOMPARE(manager.model().tab(f1)->folder, folder);
            QCOMPARE(manager.model().tab(f2)->folder, folder);
        }
        QVERIFY(manager.model().validate());
    }

    // Over another window's bar the carrier hides, the target welcomes the
    // guest without mutating the committed layout, and leaving restores both;
    // releasing drops single tabs or a whole floating window's tabs at the
    // chosen place, sticky section or tab folder, closing the carrier unseen.
    void crossBarDropsPlaceIntoOrderFolderOrStickySection_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<bool>("whole");
        QTest::addColumn<bool>("sourceSticky");
        QTest::newRow("tab-before-regular") << QStringLiteral("before-a") << false << false;
        QTest::newRow("tab-into-sticky") << QStringLiteral("into-sticky") << false << false;
        QTest::newRow("sticky-tab-into-regular") << QStringLiteral("after-folder") << false << true;
        QTest::newRow("tab-into-folder") << QStringLiteral("into-folder") << false << false;
        QTest::newRow("tab-after-folder") << QStringLiteral("after-folder") << false << false;
        QTest::newRow("tab-at-end") << QStringLiteral("at-end") << false << false;
        QTest::newRow("window-before-regular") << QStringLiteral("after-folder") << true << false;
        QTest::newRow("window-into-sticky") << QStringLiteral("into-sticky") << true << false;
    }
    void crossBarDropsPlaceIntoOrderFolderOrStickySection()
    {
        QFETCH(QString, kind);
        QFETCH(bool, whole);
        QFETCH(bool, sourceSticky);
        Desk desk;
        auto& manager = desk.manager;
        auto appearance = manager.tabAppearance();
        appearance.minimumTabWidth = 60; appearance.showNewTabButton = false;
        QVERIFY(manager.setTabAppearance(appearance));

        const auto root = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(380, 320)});
        TabId m1, m2;
        WindowId source = root;
        if (whole) {
            manager.addTab(root, named(QStringLiteral("Owner")));
            source = manager.createWindow(WindowKind::Floating, {QStringLiteral("Floating"), QSize(340, 260)}, root);
            m1 = manager.addTab(source, named(QStringLiteral("M1")));
            m2 = manager.addTab(source, named(QStringLiteral("M2")));
        } else {
            m1 = manager.addTab(root, named(QStringLiteral("Moving")));
            manager.addTab(root, named(QStringLiteral("Kept")));
            if (sourceSticky) QVERIFY(manager.setTabSticky(m1, true));
        }

        const auto target = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(1000, 380)});
        const auto s0 = manager.addTab(target, named(QStringLiteral("S0")));
        const auto a = manager.addTab(target, named(QStringLiteral("A")));
        const auto f1 = manager.addTab(target, named(QStringLiteral("F1")));
        const auto f2 = manager.addTab(target, named(QStringLiteral("F2")));
        const auto b = manager.addTab(target, named(QStringLiteral("B")));
        QVERIFY(manager.setTabSticky(s0, true));
        const auto folder = manager.createTabFolder({f1, f2}, QStringLiteral("Pair"));
        QVERIFY(!folder.isNull());
        const auto targetGroup = manager.model().groupForTab(s0);

        QVERIFY(desk.show(whole ? QVector<WindowId>{root, source, target} : QVector<WindowId>{source, target}));
        QTRY_VERIFY(desk.content(m1) && (!whole || desk.content(m2)));
        const QPointer<QQuickItem> firstPage = desk.content(m1);
        const QPointer<QQuickItem> secondPage = whole ? desk.content(m2) : nullptr;
        auto* targetView = desk.groupView(targetGroup);
        QTRY_VERIFY(targetView && test::tabReady(targetView, s0) && test::tabReady(targetView, b));
        if (!whole) QTRY_VERIFY(desk.ready(m1));

        auto* from = desk.view(source);
        test::QuickPointer pointer(from);
        QJsonObject committed;
        if (whole) {
            pointer.press(test::titleGrip(from));
            pointer.move(pointer.last + QPoint(25, 0));
        } else {
            pointer.press(desk.tab(m1));
            committed = manager.saveLayout(); // Pressing it chose it.
            pointer.move(tornOut(desk.tab(m1)));
            QTRY_VERIFY(desk.windowOf(m1) != source);
        }
        const auto carrierId = desk.windowOf(m1);
        QPointer<QQuickWindow> carrier = desk.view(carrierId);
        QVERIFY(carrier);
        const auto modelDuringDrag = manager.model().toJson();

        // Enter at the trailing end of the target bar: the carrier hides and
        // the bar welcomes a guest without mutating the model.
        const auto entry = test::tabPoint(targetView, b) + QPoint(20, 0);
        pointer.move(entry);
        QTRY_COMPARE(carrier->opacity(), 0.0);
        QVERIFY(targetView->tabs()->guest().has_value());
        QCOMPARE(manager.model().toJson(), modelDuringDrag);
        if (!whole) QCOMPARE(manager.saveLayout(), committed);

        // Leaving the bar shows the carrier again and dismisses the guest.
        const auto beside = desk.offGuides(target, targetGroup);
        pointer.move(beside);
        QTRY_COMPARE(carrier->opacity(), 1.0);
        QVERIFY(!targetView->tabs()->guest().has_value());

        // Re-enter at the end, wait for the tabs with the guest in place, then
        // aim directly at the target slot.
        pointer.move(entry);
        QTRY_COMPARE(carrier->opacity(), 0.0);
        QTRY_VERIFY(targetView->tabs()->guest().has_value() && test::tabReady(targetView, s0) && test::tabReady(targetView, b));
        TabId before;
        if (kind == QLatin1String("into-sticky")) before = s0;
        else if (kind == QLatin1String("before-a")) before = a;
        else if (kind == QLatin1String("into-folder")) before = f2;
        else if (kind == QLatin1String("after-folder")) before = b;
        QPoint drop = entry;
        if (!before.isNull()) {
            QTRY_VERIFY(test::tabReady(targetView, before));
            drop = test::tabPoint(targetView, before);
            pointer.move(drop);
        }

        QVector<qreal> opacities;
        connect(carrier, &QWindow::opacityChanged, this, [&](qreal opacity) { opacities.append(opacity); });
        pointer.release(drop);

        const QVector<TabId> carried = whole ? QVector<TabId>{m1, m2} : QVector<TabId>{m1};
        QVector<TabId> expected{s0, a, f1, f2, b};
        const int at = before.isNull() ? int(expected.size()) : int(expected.indexOf(before));
        for (int i = 0; i < carried.size(); ++i) expected.insert(at + i, carried.at(i));

        QTRY_COMPARE(manager.model().group(targetGroup)->tabs, expected);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QTRY_VERIFY(!carrier);
        QVERIFY(!opacities.contains(1.0));
        QVERIFY(!targetView->tabs()->guest().has_value());
        const bool stickyExpected = kind == QLatin1String("into-sticky");
        QCOMPARE(manager.model().group(targetGroup)->stickyTabs, stickyExpected ? 1 + int(carried.size()) : 1);
        for (const auto id : carried) {
            QCOMPARE(manager.isTabSticky(id), stickyExpected);
            QCOMPARE(manager.model().tab(id)->folder, kind == QLatin1String("into-folder") ? folder : FolderId{});
        }
        QCOMPARE(desk.content(m1), firstPage.data());
        if (whole) QCOMPARE(desk.content(m2), secondPage.data());
        QVERIFY(manager.model().validate());
    }

    // A folder dragged out of its bar moves whole into a floating window:
    // Escape restores it, another bar or a dock guide keeps the folder intact
    // (never among sticky tabs), releasing outside leaves it floating, and a
    // rail unpacks its tabs one by one.
    void aDraggedFolderMovesWholeOrUnpacksOntoARail_data()
    {
        QTest::addColumn<QString>("destination");
        QTest::newRow("escape") << QStringLiteral("escape");
        QTest::newRow("release-outside") << QStringLiteral("outside");
        QTest::newRow("another-bar") << QStringLiteral("bar");
        QTest::newRow("another-bar-over-sticky") << QStringLiteral("bar-sticky");
        QTest::newRow("dock-guide") << QStringLiteral("guide");
        QTest::newRow("rail") << QStringLiteral("rail");
    }
    void aDraggedFolderMovesWholeOrUnpacksOntoARail()
    {
        QFETCH(QString, destination);
        Desk desk;
        auto& manager = desk.manager;
        auto appearance = manager.tabAppearance();
        appearance.minimumTabWidth = 60; appearance.showNewTabButton = false;
        QVERIFY(manager.setTabAppearance(appearance));

        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(560, 400)});
        const auto kept = manager.addTab(source, named(QStringLiteral("Kept")));
        const auto first = manager.addTab(source, named(QStringLiteral("First")));
        const auto second = manager.addTab(source, named(QStringLiteral("Second")));
        const auto folder = manager.createTabFolder({first, second}, QStringLiteral("Pair"));
        QVERIFY(!folder.isNull());
        const auto railed = manager.addTab(source, named(QStringLiteral("Railed")));
        QVERIFY(manager.moveTabToEdge(railed, Edge::Left));
        const auto sourceGroup = manager.model().groupForTab(kept);

        const auto target = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(520, 400)});
        const auto sticky = manager.addTab(target, named(QStringLiteral("Sticky")));
        const auto other = manager.addTab(target, named(QStringLiteral("Other")));
        QVERIFY(manager.setTabSticky(sticky, true));
        const auto targetGroup = manager.model().groupForTab(sticky);

        QVERIFY(desk.show({source, target}));
        QTRY_VERIFY(desk.content(first) && desk.content(second));
        const QPointer<QQuickItem> firstPage = desk.content(first);
        const QPointer<QQuickItem> secondPage = desk.content(second);
        auto* sourceView = desk.groupView(sourceGroup);
        auto* targetView = desk.groupView(targetGroup);
        QTRY_VERIFY(sourceView && test::tabReady(sourceView, folder) && desk.button(source, Edge::Left, railed));
        QTRY_VERIFY(targetView && test::tabReady(targetView, sticky) && test::tabReady(targetView, other));

        const auto start = test::tabPoint(sourceView, folder);
        const auto away = desk.view(target)->frameGeometry().topRight() + QPoint(140, 120);
        test::QuickPointer pointer(desk.view(source));
        pointer.press(start);
        pointer.move(away);
        QTRY_VERIFY(desk.windowOf(first) != source);
        const auto carrier = desk.windowOf(first);
        QCOMPARE(desk.windowOf(second), carrier);
        QCOMPARE(manager.model().tab(first)->folder, folder);
        QCOMPARE(manager.model().tab(second)->folder, folder);
        QCOMPARE(manager.model().group(sourceGroup)->tabs, QVector<TabId>{kept});

        if (destination == QLatin1String("escape")) {
            pointer.escape();
            QTRY_COMPARE(manager.model().group(sourceGroup)->tabs, (QVector<TabId>{kept, first, second}));
            QCOMPARE(manager.model().tab(first)->folder, folder);
            QCOMPARE(manager.model().tab(second)->folder, folder);
            QTRY_VERIFY(!manager.model().window(carrier));
        } else if (destination == QLatin1String("outside")) {
            pointer.release(away);
            QTest::qWait(50);
            QCOMPARE(desk.windowOf(first), carrier);
            QCOMPARE(manager.model().tab(first)->folder, folder);
            QCOMPARE(manager.model().tab(second)->folder, folder);
        } else if (destination.startsWith(QLatin1String("bar"))) {
            const auto entry = test::tabPoint(targetView, other) + QPoint(20, 0);
            pointer.move(entry);
            QTRY_VERIFY(targetView->tabs()->guest().has_value() && test::tabReady(targetView, sticky) && test::tabReady(targetView, other));
            const auto anchor = destination == QLatin1String("bar-sticky") ? sticky : other;
            const auto* place = test::tabItem(targetView, anchor);
            const auto drop = test::tabPoint(targetView, anchor) - QPoint(int(place->width() / 2) - 8, 0);
            pointer.move(drop);
            pointer.release(drop);
            QTRY_COMPARE(manager.model().group(targetGroup)->tabs, (QVector<TabId>{sticky, first, second, other}));
            QCOMPARE(manager.model().group(targetGroup)->stickyTabs, 1);
            QCOMPARE(manager.model().tab(first)->folder, folder);
            QCOMPARE(manager.model().tab(second)->folder, folder);
            QTRY_VERIFY(!manager.model().window(carrier));
        } else if (destination == QLatin1String("guide")) {
            const auto drop = desk.guide(source, sourceGroup,
                [](const DockGuide& g) { return !g.toEdge && g.placement == Placement::Bottom; });
            QVERIFY(!drop.isNull());
            pointer.move(drop);
            pointer.release(drop);
            QTRY_COMPARE(desk.windowOf(first), source);
            const auto docked = manager.model().groupForTab(first);
            QVERIFY(docked != sourceGroup);
            QCOMPARE(manager.model().group(docked)->tabs, (QVector<TabId>{first, second}));
            QCOMPARE(manager.model().tab(first)->folder, folder);
            QCOMPARE(manager.model().tab(second)->folder, folder);
            QTRY_VERIFY(desk.dock(source)->groupRect(docked).top() > desk.dock(source)->groupRect(sourceGroup).top());
            QTRY_VERIFY(!manager.model().window(carrier));
        } else {
            auto* railButton = desk.button(source, Edge::Left, railed);
            const auto drop = railButton->mapToGlobal(QPointF(railButton->width() / 2, railButton->height() * 0.75)).toPoint();
            pointer.move(drop);
            pointer.release(drop);
            QTRY_COMPARE(manager.model().autoHiddenTabs(source, Edge::Left), (QVector<TabId>{railed, first, second}));
            QVERIFY(!manager.model().folder(folder));
            QTRY_VERIFY(!manager.model().window(carrier));
        }
        QCOMPARE(desk.content(first), firstPage.data());
        QCOMPARE(desk.content(second), secondPage.data());
        QVERIFY(manager.model().validate());
    }

    // Torn out of a split, the tab moves into a floating window of the
    // source's family that holds its page and follows the pointer while its
    // emptied group closes; released outside it stays floating or promotes per
    // behavior, and Escape restores its split group.
    void aTornOutTabCarriesItsPageUntilReleasedOrEscaped_data()
    {
        QTest::addColumn<QString>("outcome");
        QTest::newRow("release-floating") << QStringLiteral("floating");
        QTest::newRow("release-workbench") << QStringLiteral("workbench");
        QTest::newRow("escape") << QStringLiteral("escape");
    }
    void aTornOutTabCarriesItsPageUntilReleasedOrEscaped()
    {
        QFETCH(QString, outcome);
        Desk desk;
        auto& manager = desk.manager;
        if (outcome == QLatin1String("workbench")) {
            auto behavior = manager.behavior();
            behavior.dragOutsideKind = WindowKind::Workbench;
            manager.setBehavior(behavior);
        }
        const auto root = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Tear off"), QSize(760, 480)});
        const auto a = manager.addTab(root, named(QStringLiteral("A")));
        const auto b = manager.addTab(root, named(QStringLiteral("B")));
        QVERIFY(manager.moveTab(b, manager.model().groupForTab(a), Placement::Right));
        const auto sourceGroup = manager.model().groupForTab(b);
        QVERIFY(desk.show({root}));
        QTRY_VERIFY(desk.content(b) && desk.ready(b));
        const QPointer<QQuickItem> page = desk.content(b);
        auto* from = desk.view(root);
        test::QuickPointer pointer(from);

        // Lifted within its bar, the group's only tab keeps the group.
        const auto start = desk.tab(b);
        pointer.press(start);
        pointer.move(start + QPoint(QGuiApplication::styleHints()->startDragDistance() + 4, 0));
        QVERIFY(test::tabFlow(desk.groupView(sourceGroup))->property("dragging").toBool());
        QCOMPARE(manager.model().windows().size(), 1);
        QVERIFY(manager.model().group(sourceGroup));

        pointer.move(tornOut(start));
        QTRY_COMPARE(manager.model().windows().size(), 2);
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

        if (outcome == QLatin1String("escape")) {
            pointer.escape();
            QCOMPARE(manager.model().windows().size(), 1);
            QCOMPARE(manager.model().groupForTab(b), sourceGroup);
            QTRY_VERIFY(!carried);
            QTRY_COMPARE(page->window(), from);
        } else {
            pointer.release(pointer.last);
            QTest::qWait(50);
            QCOMPARE(desk.windowOf(b), carrier);
            QCOMPARE(manager.model().window(carrier)->kind,
                     outcome == QLatin1String("workbench") ? WindowKind::Workbench : WindowKind::Floating);
            QVERIFY(carried && carried->isVisible());
            QCOMPARE(page->window(), carried.data());
        }
        QCOMPARE(desk.content(b), page.data());
        QVERIFY(!from->mouseGrabberItem());
        QVERIFY(manager.model().validate());
    }

    // A sticky tab on its own row tears out only past both rows. Over another
    // bar its carrier hides and the bar welcomes it while the saved layout and
    // stickiness stay intact; Escape restores the layout.
    void aStickyTabTearsOutOnlyPastBothRows_data()
    {
        QTest::addColumn<bool>("bottom"); QTest::addColumn<bool>("folded");
        QTest::newRow("top-one-row") << false << false;
        QTest::newRow("bottom-folded-rows") << true << true;
    }
    void aStickyTabTearsOutOnlyPastBothRows()
    {
        QFETCH(bool, bottom); QFETCH(bool, folded);
        Desk desk;
        auto& manager = desk.manager;
        auto appearance = manager.tabAppearance();
        appearance.stickyTabsOnSeparateRow = true;
        appearance.centralPlacement = bottom ? TabBarPlacement::Bottom : TabBarPlacement::Top;
        appearance.multiline = appearance.wheelExpandRows = folded;
        QVERIFY(manager.setTabAppearance(appearance));
        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(380, 300)});
        const auto moving = manager.addTab(source, named(QStringLiteral("Moving")));
        const auto staying = manager.addTab(source, named(QStringLiteral("Staying")));
        QVERIFY(manager.setTabSticky(moving, true));
        QVERIFY(manager.activateTab(moving));
        const auto target = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(560, 300)});
        const auto targetTab = manager.addTab(target, named(QStringLiteral("Target")));
        QVERIFY(desk.show({source, target}));
        QTRY_VERIFY(desk.ready(moving) && desk.ready(staying) && desk.ready(targetTab));
        QTRY_VERIFY(desk.tab(staying).y() != desk.tab(moving).y());
        const QPointer<QQuickItem> page = desk.content(moving);

        const auto start = desk.tab(moving);
        const auto bar = desk.groupOf(moving)->barRectGlobal();
        test::QuickPointer pointer(desk.view(source));
        pointer.press(start);
        const auto committed = manager.saveLayout();
        pointer.move(start + QPoint(QGuiApplication::styleHints()->startDragDistance() + 4, 0));
        // Onto the other row: still inside the bar.
        pointer.move(QPoint(start.x(), desk.tab(staying).y()));
        QCOMPARE(manager.model().windows().size(), 2);

        const QPoint outside(start.x(), bottom ? bar.top() - 50 : bar.bottom() + 50);
        pointer.move(outside);
        QTRY_VERIFY(desk.windowOf(moving) != source);
        QPointer<QQuickWindow> carrier = desk.view(desk.windowOf(moving));
        QVERIFY(carrier);
        const auto point = desk.tab(targetTab);
        for (int visit = 0; visit < 2; ++visit) {
            pointer.move(point);
            QTRY_COMPARE(carrier->opacity(), 0.0);
            QVERIFY(desk.groupOf(targetTab)->tabs()->guest().has_value());
            QCOMPARE(desk.content(moving), page.data());
            QCOMPARE(page->window(), carrier.data());
            QCOMPARE(manager.saveLayout(), committed);
            QVERIFY(manager.isTabSticky(moving));
            pointer.move(outside);
            QTRY_COMPARE(carrier->opacity(), 1.0);
            QVERIFY(!desk.groupOf(targetTab)->tabs()->guest().has_value());
        }
        pointer.escape();
        QTRY_COMPARE(desk.windowOf(moving), source);
        QCOMPARE(manager.saveLayout(), committed);
        QCOMPARE(desk.content(moving), page.data());
        QVERIFY(manager.isTabSticky(moving));
        QVERIFY(manager.model().validate());
    }

    // Leaving a scrolled bar or rail tears the tab out with its page, keeps
    // the source scroll position (also after auto-scrolling near an end), and
    // Escape puts everything back.
    void aTornOutTabKeepsItsPageAndTheSourceScroll_data() { addStripRows(); }
    void aTornOutTabKeepsItsPageAndTheSourceScroll()
    {
        QFETCH(int, kindValue); QFETCH(int, edgeValue);
        StripFixture f{StripKind(kindValue), Edge(edgeValue), 18};
        QVERIFY(f.show());
        auto& pointer = *f.pointer;
        const bool rail = f.kind == StripKind::AutoHide;
        QTRY_VERIFY(f.maximum() > 400);
        f.setOffset(0);
        QTRY_VERIFY(f.viewportRect().contains(f.labelRect(f.tabs.first()).center()));
        const auto firstBefore = f.labelRect(f.tabs.first());
        f.setOffset(std::min(360, f.maximum() / 2));
        QTRY_VERIFY(f.labelRect(f.tabs.first()) != firstBefore);

        TabId neighbor, moving;
        for (const auto tab : f.tabs) {
            const auto label = f.labelRect(tab);
            if (!f.viewportRect().contains(label) || !f.viewportRect().contains(label.center() + f.along(20))) continue;
            if (neighbor.isNull()) neighbor = tab;
            else { moving = tab; break; }
        }
        QVERIFY(!neighbor.isNull() && !moving.isNull());
        // Make another visible tab the fallback so tearing `moving` out needs no reveal jump.
        QVERIFY(f.manager.activateTab(neighbor));
        QVERIFY(f.manager.activateTab(moving));
        const auto pane = f.manager.model().tab(moving)->activePane;
        QTRY_VERIFY(f.workspace.content(pane) && f.workspace.content(pane)->isVisible());
        if (rail) QTRY_VERIFY(f.dock->peek());
        else QTRY_VERIFY(test::tabReady(f.source(), moving)); // It has come into sight.
        QPointer<QQuickItem> page = f.workspace.content(pane);
        const int offset = f.offset();
        QVERIFY(offset > 0);
        const auto before = f.manager.model().toJson();

        QVERIFY(f.begin(moving));
        QCOMPARE(f.offset(), offset);
        pointer.move(f.outside());
        QTRY_COMPARE(f.manager.model().windows().size(), 2);
        QPointer<QQuickWindow> carrier = f.carrier(moving);
        QVERIFY(carrier && carrier->isVisible());
        QCOMPARE(f.manager.model().window(f.manager.model().group(f.manager.model().groupForTab(moving))->windowId)->kind, WindowKind::Floating);
        QCOMPARE(f.workspace.content(pane), page.data());
        QCOMPARE(page->window(), carrier.data());
        if (rail) QVERIFY(!f.dock->peek());
        QCOMPARE(f.offset(), offset);

        // Back over the strip or rail: carrier hides and target shows the drop preview.
        pointer.move(f.viewportRect().center());
        QCOMPARE(f.manager.model().windows().size(), 2);
        QCOMPARE(f.carrier(moving), carrier.data());
        QTRY_COMPARE(carrier->opacity(), 0.0);
        if (rail) QVERIFY(!f.dock->railInsertionRectGlobal(f.edge).isEmpty());
        else QVERIFY(f.source()->tabs()->guest().has_value());
        QCOMPARE(f.workspace.content(pane), page.data());

        pointer.escape();
        QTRY_COMPARE(f.manager.model().windows().size(), 1);
        QCOMPARE(f.manager.model().toJson(), before);
        QCOMPARE(f.workspace.content(pane), page.data());
        QTRY_COMPARE(f.offset(), offset);
        if (!rail) {
            QVERIFY(f.manager.activateTab(f.tabs.first()));
            QTRY_COMPARE(f.offset(), 0);
        }

        // Resting near the end auto-scrolls; leaving stops scrolling and keeps that offset.
        f.setOffset(0);
        QTRY_COMPARE(f.offset(), 0);
        QTRY_VERIFY(f.viewportRect().contains(f.labelRect(f.tabs.first()).center()));
        // The next one, which is shown then, is still well in sight, however
        // far the strip has scrolled until the pointer leaves it.
        if (!rail) f.view()->resize(f.view()->width() + 400, f.view()->height());
        QTRY_VERIFY(f.viewportRect().contains(f.labelRect(f.tabs[rail ? 2 : 4])));
        QVERIFY(f.manager.activateTab(f.tabs[rail ? 2 : 4]));
        QVERIFY(f.begin(f.tabs[rail ? 2 : 4]));
        pointer.move(f.endpoint(true));
        QTRY_VERIFY(f.offset() >= 80);
        pointer.jump(f.outside());
        QTRY_COMPARE(f.manager.model().windows().size(), 2);
        const int left = f.offset();
        QVERIFY(left >= 80);
        QTest::qWait(100);
        QCOMPARE(f.offset(), left);
        pointer.escape();
        QTRY_COMPARE(f.manager.model().windows().size(), 1);
        QVERIFY(f.manager.model().validate());
    }

    // While a tab is carried, in its bar/rail or torn out, the wheel scrolls
    // the strip under the pointer by angle and by pixels without switching tabs.
    void theWheelScrollsTheStripUnderACarriedTab_data() { addStripRows(); }
    void theWheelScrollsTheStripUnderACarriedTab()
    {
        QFETCH(int, kindValue); QFETCH(int, edgeValue);
        StripFixture f{StripKind(kindValue), Edge(edgeValue), 18};
        QVERIFY(f.show());
        auto& pointer = *f.pointer;
        const bool rail = f.kind == StripKind::AutoHide;
        QTRY_VERIFY(f.maximum() > 400);
        for (const bool detached : {false, true}) {
            f.setOffset(0);
            QTRY_VERIFY(f.viewportRect().contains(f.labelRect(f.tabs[0]).center()));
            QVERIFY(f.manager.activateTab(f.tabs[1]));
            QVERIFY(f.manager.activateTab(f.tabs[0]));
            QVERIFY(f.begin(f.tabs[0]));
            if (detached) {
                pointer.move(f.outside());
                QTRY_COMPARE(f.manager.model().windows().size(), 2);
            }
            pointer.move(f.viewportRect().center());
            const auto active = f.manager.context(f.id).tab;
            const int initial = f.offset();
            const int step = !rail && !detached ? 80 : 40;
            pointer.wheel({}, {0, -120});
            QTRY_COMPARE(f.offset(), initial + step);
            pointer.wheel(f.along(-17), {});
            QTRY_COMPARE(f.offset(), initial + step + 17);
            pointer.wheel({}, {0, 120});
            QTRY_COMPARE(f.offset(), initial + 17);
            QCOMPARE(f.manager.context(f.id).tab, active);
            pointer.move(f.outside());
            QTRY_COMPARE(f.manager.model().windows().size(), 2);
            if (detached) QCOMPARE(f.offset(), initial + 17);
            pointer.escape();
            QTRY_COMPARE(f.manager.model().windows().size(), 1);
        }
    }

    // A sidebar panel covering a strip takes the wheel itself; a strip hidden
    // by a full-screen group takes none.
    void theWheelLeavesCoveredAndHiddenStripsAlone()
    {
        StripFixture f(StripKind::Central, Edge::Top, 18);
        const auto hidden = f.manager.addTab(f.id, named(QStringLiteral("Peek")));
        QVERIFY(f.manager.moveTabToEdge(hidden, Edge::Left));
        QVERIFY(f.manager.setPeekSizePolicy(hidden, Edge::Left, {420, std::nullopt}));
        // Beside another group its bar is above the page, not in the title.
        const auto other = f.manager.addTab(f.id, named(QStringLiteral("Other")));
        QVERIFY(f.manager.moveTab(other, f.sourceGroup, Placement::Right));
        QVERIFY(f.manager.activateTab(f.tabs.last()));
        QVERIFY(f.show());
        QTRY_VERIFY(f.maximum() > 0);
        QVERIFY(f.manager.activateTab(hidden));
        QTRY_VERIFY(f.dock->peek());
        const auto viewport = f.viewportRect();
        const QPoint over(viewport.left() + 80, viewport.center().y());
        QVERIFY(globalRect(f.dock->peek()).contains(over));
        const int before = f.offset();
        f.pointer->last = over;
        QWheelEvent wheel(QPointF(f.view()->mapFromGlobal(over)), QPointF(over), {}, {0, -120},
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(f.view(), &wheel);
        QTest::qWait(50);
        QCOMPARE(f.offset(), before);

        f.setOffset(120);
        const int scrolled = f.offset();
        QVERIFY(f.manager.activateTab(other));
        QVERIFY(f.manager.setViewMode(f.id, ViewMode::GroupFullscreen));
        QTRY_VERIFY(!f.source() || !f.source()->isVisible());
        QVERIFY(!f.dock->scrollStripAt(viewport.center(), {0, -40}, false));
        if (f.source()) QCOMPARE(f.offset(), scrolled);
    }

    // The source window moving or shrinking under a resting pointer counts as
    // the pointer leaving the strip: the tab tears out with its page.
    void sourceWindowChangesTearTheTabOut_data()
    {
        QTest::addColumn<int>("kindValue"); QTest::addColumn<bool>("resize");
        QTest::newRow("central-resize") << int(StripKind::Central) << true;
        QTest::newRow("rail-move") << int(StripKind::AutoHide) << false;
    }
    void sourceWindowChangesTearTheTabOut()
    {
        QFETCH(int, kindValue); QFETCH(bool, resize);
        StripFixture f{StripKind(kindValue), Edge::Top};
        auto behavior = f.manager.behavior(); behavior.revealDuringDrag = false; f.manager.setBehavior(behavior);
        QVERIFY(f.show());
        const auto moving = f.tabs[1];
        QVERIFY(f.manager.activateTab(moving));
        const auto pane = f.manager.model().tab(moving)->activePane;
        QTRY_VERIFY(f.workspace.content(pane));
        QPointer<QQuickItem> page = f.workspace.content(pane);
        QVERIFY(f.begin(moving));
        const auto oldStrip = f.stripRect();
        if (resize) {
            f.pointer->move(f.endpoint(true));
            f.view()->setWidth(f.view()->width() - 160);
        } else {
            f.view()->setPosition(f.view()->position() + QPoint(24, 80));
        }
        QTRY_COMPARE(f.manager.model().windows().size(), 2);
        QVERIFY(f.stripRect() != oldStrip);
        QVERIFY(f.carrier(moving));
        QCOMPARE(f.workspace.content(pane), page.data());
        QCOMPARE(page->window(), f.carrier(moving));
        f.pointer->escape();
        QTRY_COMPARE(f.manager.model().windows().size(), 1);
        QVERIFY(f.manager.model().validate());
    }

    // Center guide over another window's group merges a torn-out tab or a
    // whole floating window there (also through a click-through overlay); an
    // opaque overlay or content off the guides drops nothing.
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
        QTRY_VERIFY(desk.content(a) && (whole || desk.ready(a)));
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
            pointer.press(test::titleGrip(from));
            pointer.move(pointer.last + QPoint(25, 0));
        } else {
            const auto start = desk.tab(a);
            pointer.press(start);
            pointer.move(tornOut(start));
            QTRY_VERIFY(desk.windowOf(a) != source);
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
        QVERIFY(manager.model().validate());
    }

    // Side guides split central or narrow pinned groups on all four directions,
    // and outer window-edge guides pin or auto-hide on the chosen edge.
    void eachGuideDocksWhereItShows_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<int>("placement");
        QTest::addColumn<int>("edge");
        QTest::addColumn<bool>("pinned");
        QTest::newRow("narrow-left") << QStringLiteral("narrow") << int(Placement::Left) << 0 << false;
        QTest::newRow("narrow-right") << QStringLiteral("narrow") << int(Placement::Right) << 0 << false;
        QTest::newRow("pinned-left-group-top") << QStringLiteral("pinned") << int(Placement::Top) << int(Edge::Left) << true;
        QTest::newRow("pinned-top-group-bottom") << QStringLiteral("pinned") << int(Placement::Bottom) << int(Edge::Top) << true;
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
            QVERIFY(manager.execute(QStringLiteral("layout.setEdgeExtent"), {{"group", destination}, {"extent", 160}}, target));
        const auto central = manager.model().centralGroups(target);
        QVERIFY(desk.show({source, target}));
        QTRY_VERIFY(desk.content(a) && desk.ready(a) && desk.ready(b) && desk.ready(c));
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
        const auto start = desk.tab(a);
        pointer.press(start);
        pointer.move(tornOut(start));
        QTRY_VERIFY(desk.windowOf(a) != source);
        const auto carrier = desk.windowOf(a);
        pointer.move(area.center());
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
        QVERIFY(manager.model().validate());
    }

    // Crossing the blank between a narrow pinned group's guides keeps its
    // cross; leaving the cross for the neighbour switches to the neighbour's.
    void theGuidesHoldTheirTargetAcrossGapsAndNeighbours_data()
    {
        QTest::addColumn<int>("edgeValue"); QTest::addColumn<bool>("leave");
        QTest::newRow("left-hold") << int(Edge::Left) << false;
        QTest::newRow("top-leave") << int(Edge::Top) << true;
    }
    void theGuidesHoldTheirTargetAcrossGapsAndNeighbours()
    {
        QFETCH(int, edgeValue); QFETCH(bool, leave);
        const auto side = Edge(edgeValue);
        Desk desk;
        desk.workspace->setContentFactory([](const TabOptions&, PaneId) { return narrowContent(); });
        auto& manager = desk.manager;
        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(380, 300)});
        const auto moving = manager.addTab(source, named(QStringLiteral("Moving")));
        manager.addTab(source, named(QStringLiteral("Staying")));
        QVERIFY(manager.activateTab(moving));
        const auto target = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(780, 560)});
        const auto central = manager.addTab(target, named(QStringLiteral("Central")));
        const auto pinned = manager.addTab(target, named(QStringLiteral("Pinned")));
        QVERIFY(manager.moveTabToEdge(pinned, side, true));
        const auto pinnedGroup = manager.model().groupForTab(pinned), centralGroup = manager.model().groupForTab(central);
        QVERIFY(manager.execute(QStringLiteral("layout.setEdgeExtent"), {{"group", pinnedGroup}, {"extent", 100}}, target));
        QVERIFY(desk.show({source, target}));
        QTRY_VERIFY(desk.content(moving) && desk.ready(moving));
        const QPointer<QQuickItem> page = desk.content(moving);

        test::QuickPointer pointer(desk.view(source));
        const auto start = desk.tab(moving);
        pointer.press(start);
        pointer.move(tornOut(start));
        QTRY_VERIFY(desk.windowOf(moving) != source);

        auto* dock = desk.dock(target);
        QTRY_VERIFY(!dock->groupRects().value(pinnedGroup).isEmpty());
        const auto groupRect = dock->groupRects().value(pinnedGroup);
        pointer.move(groupRect.center());
        QRect center, arm, cross;
        for (const auto& guide : desk.guidesOver(target, groupRect)) if (!guide.toEdge) {
            cross = cross.united(guide.rect);
            if (guide.placement == Placement::Center) center = guide.rect;
            if (guide.placement == inward(side)) arm = guide.rect;
        }
        QVERIFY(!center.isEmpty() && !arm.isEmpty());
        QVERIFY(dock->groupRects().value(centralGroup).contains(arm.center()));
        QPoint gap;
        if (side == Edge::Left) gap = {center.right() + 2, center.center().y()};
        if (side == Edge::Right) gap = {center.left() - 2, center.center().y()};
        if (side == Edge::Top) gap = {center.center().x(), center.bottom() + 2};
        if (side == Edge::Bottom) gap = {center.center().x(), center.top() - 2};
        QVERIFY(cross.contains(gap));
        for (const auto& guide : desk.guidesOver(target, groupRect)) if (!guide.toEdge) QVERIFY(!guide.rect.contains(gap));

        pointer.jump(center.center()); pointer.jump(gap); pointer.jump(arm.center());
        auto destination = arm.center();
        if (leave) {
            const auto centralRect = dock->groupRects().value(centralGroup);
            QVERIFY(!cross.contains(centralRect.center()));
            pointer.move(centralRect.center());
            for (const auto& guide : desk.guidesOver(target, centralRect))
                if (!guide.toEdge && guide.placement == Placement::Center) destination = guide.rect.center();
            pointer.move(destination);
        }
        pointer.release(destination);
        QTRY_COMPARE(desk.windowOf(moving), target);
        const auto resultId = manager.model().groupForTab(moving);
        const auto* result = manager.model().group(resultId);
        if (leave) QCOMPARE(resultId, centralGroup);
        else {
            QCOMPARE(result->location, GroupLocation::Pinned); QCOMPARE(result->edge, side);
            QVERIFY(resultId != pinnedGroup); QCOMPARE(manager.model().groupForTab(pinned), pinnedGroup);
        }
        QCOMPARE(desk.content(moving), page.data());
        QVERIFY(manager.model().validate());
    }

    // Over a tab bar the guides clear, so the places their overhanging arms had
    // take nothing when released afterwards.
    void aStripTakesOverFromTheGuides()
    {
        constexpr auto side = Edge::Left;
        Desk desk;
        desk.workspace->setContentFactory([](const TabOptions&, PaneId) { return narrowContent(); });
        auto& manager = desk.manager;
        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(380, 300)});
        const auto moving = manager.addTab(source, named(QStringLiteral("Moving")));
        manager.addTab(source, named(QStringLiteral("Staying")));
        QVERIFY(manager.activateTab(moving));
        const auto target = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(780, 560)});
        const auto central = manager.addTab(target, named(QStringLiteral("Central")));
        const auto pinned = manager.addTab(target, named(QStringLiteral("Pinned")));
        QVERIFY(manager.moveTabToEdge(pinned, side, true));
        const auto pinnedGroup = manager.model().groupForTab(pinned), centralGroup = manager.model().groupForTab(central);
        QVERIFY(manager.execute(QStringLiteral("layout.setEdgeExtent"), {{"group", pinnedGroup}, {"extent", 100}}, target));
        QVERIFY(desk.show({source, target}));
        QTRY_VERIFY(desk.content(moving) && desk.ready(moving));
        const QPointer<QQuickItem> page = desk.content(moving);

        test::QuickPointer pointer(desk.view(source));
        const auto start = desk.tab(moving);
        pointer.press(start);
        pointer.move(tornOut(start));
        QTRY_VERIFY(desk.windowOf(moving) != source);
        const auto carrierId = desk.windowOf(moving);
        auto* dock = desk.dock(target);
        QTRY_VERIFY(!dock->tabBarRects().value(pinnedGroup).isEmpty());
        pointer.move(dock->tabBarRects().value(pinnedGroup).center());
        QTRY_COMPARE(desk.view(carrierId)->opacity(), 0.0);
        auto* overlay = dock->findChild<DockGuideItem*>();
        QVERIFY(overlay && overlay->target().guides.isEmpty());

        QPoint stale;
        for (const auto& guide : desk.guidesOver(target, dock->groupRects().value(pinnedGroup)))
            if (!guide.toEdge && guide.placement == inward(side)) stale = guide.rect.center();
        QVERIFY(!stale.isNull());
        QVERIFY(dock->groupRects().value(centralGroup).contains(stale));
        for (const auto& guide : desk.guidesOver(target, dock->groupRects().value(centralGroup))) QVERIFY(!guide.rect.contains(stale));
        pointer.move(stale);
        pointer.release(stale);
        QTest::qWait(50);
        QCOMPARE(desk.windowOf(moving), carrierId);
        QCOMPARE(manager.model().window(carrierId)->kind, WindowKind::Floating);
        QCOMPARE(manager.model().group(pinnedGroup)->tabs, QVector<TabId>{pinned});
        QCOMPARE(manager.model().group(centralGroup)->tabs, QVector<TabId>{central});
        QCOMPARE(desk.content(moving), page.data());
        QCOMPARE(page->window(), desk.view(carrierId));
        QVERIFY(manager.model().validate());
    }

    // A target window that moves, resizes or maximizes under a still pointer
    // updates its guides at once, and a guide there docks the tab.
    void theGuidesFollowATargetWindowThatChanges_data()
    {
        QTest::addColumn<QString>("change");
        for (const auto* change : {"move", "resize", "maximize"}) QTest::newRow(change) << QString::fromLatin1(change);
    }
    void theGuidesFollowATargetWindowThatChanges()
    {
        QFETCH(QString, change);
        Desk desk;
        auto& manager = desk.manager;
        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(380, 300)});
        const auto moving = manager.addTab(source, named(QStringLiteral("Moving")));
        manager.addTab(source, named(QStringLiteral("Staying")));
        QVERIFY(manager.activateTab(moving));
        const auto target = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(640, 420)});
        manager.addTab(target, named(QStringLiteral("Target")));
        QVERIFY(desk.show({source, target}));
        QTRY_VERIFY(desk.content(moving) && desk.ready(moving));
        const QPointer<QQuickItem> page = desk.content(moving);

        test::QuickPointer pointer(desk.view(source));
        const auto start = desk.tab(moving);
        pointer.press(start);
        pointer.move(tornOut(start));
        QTRY_VERIFY(desk.windowOf(moving) != source);

        auto* view = desk.view(target);
        auto* dock = desk.dock(target);
        const auto hover = dock->centralRectGlobal().center() + QPoint(50, 0);
        pointer.move(hover);
        auto* overlay = dock->findChild<DockGuideItem*>();
        QVERIFY(overlay);
        QTRY_VERIFY(!overlay->target().guides.isEmpty());
        const auto before = guideRects(overlay->target());
        const auto bounds = dock->globalRect();
        if (change == QLatin1String("move")) view->setPosition(view->position() + QPoint(60, 40));
        else if (change == QLatin1String("resize")) view->resize(view->size() + QSize(160, 80));
        else view->showMaximized();
        QTRY_VERIFY(dock->globalRect() != bounds);
        const auto fresh = [&] {
            DropQuery query; query.global = hover; query.edgeThickness = manager.interfaceTheme().metrics.edgeThickness;
            return guideRects(dropTargetAt(*dock, manager.model(), query));
        };
        QTRY_COMPARE(guideRects(overlay->target()), fresh());
        QVERIFY(guideRects(overlay->target()) != before);
        const auto drop = [&] {
            for (const auto& guide : desk.guidesOver(target, dock->centralRectGlobal()))
                if (guide.toEdge && !guide.pinned && guide.edge == Edge::Left) return guide.rect.center();
            return QPoint();
        }();
        QVERIFY(!drop.isNull());
        pointer.move(drop);
        pointer.release(drop);
        QTRY_COMPARE(desk.windowOf(moving), target);
        const auto* group = manager.model().group(manager.model().groupForTab(moving));
        QCOMPARE(group->edge, Edge::Left);
        QCOMPARE(group->location, GroupLocation::AutoHide);
        QCOMPARE(desk.content(moving), page.data());
        QTRY_VERIFY(overlay->target().guides.isEmpty());
        QVERIFY(manager.model().validate());
    }

    // A strip tab dragged onto a rail shows a checked carrier button and opens
    // a rail gap while its floating window hides; releasing inserts it there.
    void aStripTabDropsOntoARail()
    {
        Desk desk;
        auto& manager = desk.manager;
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Rails"), QSize(560, 400)});
        const auto moving = manager.addTab(window, named(QStringLiteral("Moving")));
        manager.addTab(window, named(QStringLiteral("Staying")));
        const auto first = manager.addTab(window, named(QStringLiteral("First")));
        const auto second = manager.addTab(window, named(QStringLiteral("Second")));
        QVERIFY(manager.moveTabToEdge(first, Edge::Left));
        QVERIFY(manager.moveTabToEdge(second, Edge::Left));
        QVERIFY(desk.show({window}));
        auto* dock = desk.dock(window);
        QTRY_VERIFY(dock->rail(Edge::Left) && dock->rail(Edge::Left)->buttons().size() == 2 && desk.ready(moving));

        auto* secondButton = desk.button(window, Edge::Left, second);
        QVERIFY(secondButton);
        const auto to = secondButton->mapToGlobal(QPointF(secondButton->width() / 2, secondButton->height() * 0.25)).toPoint();
        test::QuickPointer pointer(desk.view(window));
        pointer.press(desk.tab(moving));
        pointer.move(to);
        QTRY_VERIFY(!dock->railInsertionRectGlobal(Edge::Left).isEmpty());
        const auto* carrier = desk.view(desk.windowOf(moving));
        QVERIFY(carrier && carrier != desk.view(window));
        QCOMPARE(carrier->opacity(), 0.0);
        const auto carried = [&]() -> RailButtonItem* {
            for (auto* item : dock->findChildren<RailButtonItem*>())
                if (item->tab() == moving && item->isVisible() && globalRect(item).contains(to)) return item;
            return nullptr;
        };
        QVERIFY(carried() && carried()->isChecked());
        pointer.release(to);
        QTRY_COMPARE(manager.model().autoHiddenTabs(window, Edge::Left), (QVector<TabId>{first, moving, second}));
        QVERIFY(dock->railInsertionRectGlobal(Edge::Left).isEmpty());
        QVERIFY(manager.model().validate());
    }

    // A rail tab dragged off its rail reorders across its rail's groups, lands
    // on another window's rail, or restores its emptied group on Escape.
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
        const QPoint inwardPoint = sourceEdge == Edge::Left ? QPoint(away, 0) : sourceEdge == Edge::Right ? QPoint(-away, 0)
            : sourceEdge == Edge::Top ? QPoint(0, away) : QPoint(0, -away);
        test::QuickPointer pointer(desk.view(root));
        pointer.press(start);
        pointer.move(start + inwardPoint);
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
            const bool vertical = side == Edge::Left || side == Edge::Right;
            const auto length = vertical ? int(next->height()) : int(next->width());
            const auto center = next->mapToGlobal(next->boundingRect().center()).toPoint();
            const auto drop = kind == QLatin1String("reorder")
                ? center + (vertical ? QPoint(0, length) : QPoint(length, 0))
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
        QVERIFY(manager.model().validate());
    }

    // Over a rail or strip the carried page keeps keyboard focus while the
    // carrier hides and shows; Escape restores the layout and clears the rail.
    void aRailTargetKeepsTheCarriedPageFocused_data()
    {
        QTest::addColumn<int>("edgeValue");
        QTest::newRow("left") << int(Edge::Left);
        QTest::newRow("top") << int(Edge::Top);
    }
    void aRailTargetKeepsTheCarriedPageFocused()
    {
        QFETCH(int, edgeValue);
        const auto edge = Edge(edgeValue);
        Desk desk;
        desk.workspace->setContentFactory([](const TabOptions&, PaneId) { return new FocusPage; });
        auto& manager = desk.manager;
        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(380, 300)});
        const auto moving = manager.addTab(source, named(QStringLiteral("Moving")));
        manager.addTab(source, named(QStringLiteral("Staying")));
        QVERIFY(manager.activateTab(moving));
        const auto target = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(700, 450)});
        const auto a = manager.addTab(target, named(QStringLiteral("Railed")));
        const auto b = manager.addTab(target, named(QStringLiteral("Second")));
        const auto central = manager.addTab(target, named(QStringLiteral("Central")));
        QVERIFY(manager.moveTabToEdge(a, edge)); QVERIFY(manager.moveTabToEdge(b, edge));
        QVERIFY(desk.show({source, target}));
        QTRY_VERIFY(desk.content(moving) && desk.ready(moving) && desk.ready(central));
        auto* page = static_cast<FocusPage*>(desk.content(moving));
        const auto before = manager.model().toJson();
        const auto committed = manager.saveLayout();

        test::QuickPointer pointer(desk.view(source));
        const auto start = desk.tab(moving);
        pointer.press(start);
        pointer.move(tornOut(start));
        QTRY_VERIFY(desk.windowOf(moving) != source);
        QPointer<QQuickWindow> carrier = desk.view(desk.windowOf(moving));
        carrier->requestActivate();
        page->forceActiveFocus();
        QTRY_VERIFY(page->hasActiveFocus());

        auto* dock = desk.dock(target);
        const auto point = desk.railPoint(target, edge);
        pointer.move(point);
        QTRY_COMPARE(carrier->opacity(), 0.0);
        const auto gap = dock->railInsertionRectGlobal(edge);
        QVERIFY(!gap.isEmpty());
        const bool vertical = edge == Edge::Left || edge == Edge::Right;
        QCOMPARE(vertical ? gap.height() : gap.width(), dock->railExtent(edge, {moving}));
        QCOMPARE(desk.content(moving), page); QCOMPARE(page->window(), carrier.data());
        QVERIFY(page->hasActiveFocus());
        QCOMPARE(manager.saveLayout(), committed);

        const auto beside = desk.view(target)->frameGeometry().topRight() + QPoint(200, 100);
        pointer.move(beside);
        QTRY_COMPARE(carrier->opacity(), 1.0);
        QVERIFY(dock->railInsertionRectGlobal(edge).isEmpty());
        QVERIFY(page->hasActiveFocus());
        pointer.move(desk.tab(central));
        QTRY_COMPARE(carrier->opacity(), 0.0);
        QVERIFY(page->hasActiveFocus());
        pointer.move(point);
        QTRY_VERIFY(!dock->railInsertionRectGlobal(edge).isEmpty());
        pointer.escape();
        QTRY_COMPARE(manager.model().toJson(), before);
        QCOMPARE(desk.content(moving), page);
        QTRY_VERIFY(dock->railInsertionRectGlobal(edge).isEmpty());
        QVERIFY(manager.model().validate());
    }

    // Carrying a multi-group floating window over a rail reserves room for
    // every carried tab and drops them all onto the rail or clears on exit.
    void wholeWindowRailPreviewAndDropIncludeEveryGroup_data()
    {
        QTest::addColumn<bool>("drop");
        QTest::newRow("escape-after-exit") << false;
        QTest::newRow("drop-all-tabs") << true;
    }
    void wholeWindowRailPreviewAndDropIncludeEveryGroup()
    {
        QFETCH(bool, drop);
        Desk desk;
        auto& manager = desk.manager;
        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(380, 300)});
        manager.addTab(source, named(QStringLiteral("Owner")));
        const auto target = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(700, 450)});
        manager.addTab(target, named(QStringLiteral("Center")));
        const auto side = manager.addTab(target, named(QStringLiteral("Side")));
        QVERIFY(manager.moveTabToEdge(side, Edge::Left));
        const auto floating = manager.createWindow(WindowKind::Floating, {QStringLiteral("Carrier"), QSize(520, 320)}, source);
        const auto first = manager.addTab(floating, named(QStringLiteral("First")));
        const auto second = manager.addTab(floating, named(QStringLiteral("Second")));
        QVERIFY(manager.moveTab(second, manager.model().groupForTab(first), Placement::Right));
        QVERIFY(desk.show({source, target}));
        QTRY_VERIFY(desk.view(floating));
        auto* carrier = desk.view(floating);
        carrier->setPosition(desk.view(target)->position() + QPoint(260, 120));
        QVERIFY(QTest::qWaitForWindowExposed(carrier));
        auto* dock = desk.dock(target);
        test::QuickPointer pointer(carrier);
        pointer.press(test::titleGrip(carrier));
        const auto onRail = desk.railPoint(target, Edge::Left);
        pointer.move(onRail);
        QTRY_COMPARE(dock->railInsertionRectGlobal(Edge::Left).height(), dock->railExtent(Edge::Left, {first, second}));
        QVERIFY(desk.dock(source)->railInsertionRectGlobal(Edge::Left).isEmpty());
        if (drop) {
            pointer.release(onRail);
            QTRY_COMPARE(manager.model().autoHiddenTabs(target, Edge::Left), (QVector<TabId>{first, second, side}));
            QTRY_VERIFY(!manager.model().window(floating));
        } else {
            pointer.move(desk.view(target)->frameGeometry().topRight() + QPoint(200, 100));
            QTRY_VERIFY(dock->railInsertionRectGlobal(Edge::Left).isEmpty());
            pointer.escape();
            QVERIFY(manager.model().window(floating));
        }
        QVERIFY(manager.model().validate());
    }

    // A floating window carried by its title over a rail and off again keeps
    // its page's keyboard focus, and Escape restores its original position.
    void aWindowCarriedByItsTitleKeepsItsFocus_data()
    {
        QTest::addColumn<bool>("cancel");
        QTest::newRow("cancel") << true;
        QTest::newRow("release") << false;
    }
    void aWindowCarriedByItsTitleKeepsItsFocus()
    {
        QFETCH(bool, cancel);
        Desk desk;
        desk.workspace->setContentFactory([](const TabOptions&, PaneId) { return new FocusPage; });
        auto& manager = desk.manager;
        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(380, 300)});
        manager.addTab(source, named(QStringLiteral("Owner")));
        const auto target = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(700, 450)});
        manager.addTab(target, named(QStringLiteral("Center")));
        const auto side = manager.addTab(target, named(QStringLiteral("Side")));
        QVERIFY(manager.moveTabToEdge(side, Edge::Left));
        const auto floating = manager.createWindow(WindowKind::Floating, {QStringLiteral("Carrier"), QSize(420, 300)}, source);
        const auto tab = manager.addTab(floating, named(QStringLiteral("Keyboard")));
        QVERIFY(desk.show({source, target}));
        QTRY_VERIFY(desk.view(floating));
        auto* carrier = desk.view(floating);
        carrier->setPosition(desk.view(target)->position() + QPoint(260, 120));
        QVERIFY(QTest::qWaitForWindowExposed(carrier));
        QTRY_VERIFY(desk.content(tab));
        auto* page = static_cast<FocusPage*>(desk.content(tab));
        carrier->requestActivate();
        page->forceActiveFocus();
        QTRY_VERIFY(page->hasActiveFocus());
        const auto model = manager.model().toJson();
        const auto position = carrier->position();
        test::QuickPointer pointer(carrier);
        const auto title = test::titleGrip(carrier);
        pointer.press(title);
        pointer.move(title + QPoint(60, 40));
        QTRY_VERIFY(carrier->position() != position);
        pointer.move(desk.railPoint(target, Edge::Left));
        QTRY_COMPARE(carrier->opacity(), 0.0);
        QVERIFY(page->hasActiveFocus());
        const auto outside = desk.view(target)->frameGeometry().topRight() + QPoint(200, 100);
        pointer.move(outside);
        QTRY_COMPARE(carrier->opacity(), 1.0);
        QVERIFY(page->hasActiveFocus());
        if (cancel) pointer.escape(); else pointer.release(outside);
        QTRY_VERIFY(page->hasActiveFocus());
        QCOMPARE(carrier->opacity(), 1.0);
        QCOMPARE(desk.content(tab), page);
        QCOMPARE(manager.model().toJson(), model);
        if (cancel) QTRY_COMPARE(carrier->position(), position);
        const int keys = page->keys;
        QTest::keyClick(carrier, Qt::Key_X);
        QCOMPARE(page->keys, keys + 1);
    }

    // Saves during a drag keep the committed pre-drag layout; the cancel
    // command restores it, while a drop or API change commits the new layout.
    void aSaveDuringADragKeepsTheCommittedLayout_data()
    {
        QTest::addColumn<QString>("end");
        for (const auto* end : {"command", "drop", "api"}) QTest::newRow(end) << QString::fromLatin1(end);
    }
    void aSaveDuringADragKeepsTheCommittedLayout()
    {
        QFETCH(QString, end);
        Desk desk;
        auto& manager = desk.manager;
        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(380, 300)});
        const auto moving = manager.addTab(source, named(QStringLiteral("Moving")));
        manager.addTab(source, named(QStringLiteral("Staying")));
        QVERIFY(manager.activateTab(moving));
        const auto target = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(760, 520)});
        const auto central = manager.addTab(target, named(QStringLiteral("Central")));
        const auto side = manager.addTab(target, named(QStringLiteral("Side")));
        QVERIFY(manager.moveTabToEdge(side, Edge::Left));
        QVERIFY(desk.show({source, target}));
        QTRY_VERIFY(desk.content(moving) && desk.ready(moving));
        const QPointer<QQuickItem> page = desk.content(moving);
        const auto committed = manager.saveLayout();
        QVector<QJsonObject> saves;
        connect(&manager, &WindowManager::layoutChanged, this, [&] { saves.append(manager.saveLayout()); });

        test::QuickPointer pointer(desk.view(source));
        const auto start = desk.tab(moving);
        pointer.press(start);
        pointer.move(tornOut(start));
        QTRY_VERIFY(desk.windowOf(moving) != source);
        const auto carrierId = desk.windowOf(moving);
        const auto point = desk.railPoint(target, Edge::Left);
        pointer.move(point);
        QTRY_COMPARE(desk.view(carrierId)->opacity(), 0.0);
        QVERIFY(!saves.isEmpty());
        for (const auto& save : saves) QCOMPARE(save, committed);
        QCOMPARE(manager.saveLayout(), committed);

        if (end == QLatin1String("command")) {
            QVERIFY(manager.execute(QStringLiteral("window.drag.cancel"), {}, source));
            pointer.release(point);
        } else if (end == QLatin1String("api")) {
            QVERIFY(manager.moveTab(moving, manager.model().groupForTab(central)));
            pointer.release(point);
        } else {
            pointer.release(point);
        }
        QTRY_VERIFY(!manager.model().window(carrierId));
        const auto completed = manager.saveLayout();
        if (end == QLatin1String("command")) {
            QCOMPARE(completed.value("model"), committed.value("model"));
        } else {
            const auto* group = manager.model().group(manager.model().groupForTab(moving));
            QCOMPARE(group->windowId, target);
            QCOMPARE(group->location, end == QLatin1String("drop") ? GroupLocation::AutoHide : GroupLocation::Central);
            QVERIFY(completed.value("model") != committed.value("model"));
        }
        QCOMPARE(saves.back(), completed);
        for (const auto& save : saves) QVERIFY(save == committed || save == completed);
        QCOMPARE(desk.content(moving), page.data());
        QVERIFY(manager.model().validate());
    }

    void escapeCannotUndoCloseDuringTearOut()
    {
        Desk desk;
        auto& manager = desk.manager;
        const auto root = manager.createWindow();
        manager.addTab(root, named(QStringLiteral("C")));
        const auto closed = manager.addTab(root, named(QStringLiteral("B")));
        const auto dragged = manager.addTab(root, named(QStringLiteral("A")));
        QVERIFY(desk.show({root}));
        QTRY_VERIFY(desk.ready(dragged));
        connect(&manager, &WindowManager::layoutChanged, this, [&] {
            if (manager.model().windows().size() == 2 && manager.model().tab(closed))
                QVERIFY(manager.closeTab(closed));
        });
        test::QuickPointer pointer(desk.view(root));
        flickOut(pointer, desk.tab(dragged));
        QTRY_VERIFY(!manager.model().tab(closed));
        pointer.escape();
        QVERIFY(!manager.model().tab(closed));
        QVERIFY(manager.model().validate());
    }

    void hidingTornOutContentCanDestroyWorkspace()
    {
        Desk desk;
        auto& manager = desk.manager;
        const auto root = manager.createWindow();
        manager.addTab(root, named(QStringLiteral("B")));
        const auto tab = manager.addTab(root, named(QStringLiteral("A")));
        const auto pane = manager.model().tab(tab)->activePane;
        QVERIFY(desk.show({root}));
        QTRY_VERIFY(desk.ready(tab));
        bool visible = false;
        manager.setContentVisibilityHandler([&](const QVector<ContentVisibilityChange>& changes) {
            for (const auto& change : changes) if (change.pane == pane) {
                if (change.visible) visible = true;
                else if (visible) desk.workspace.reset();
            }
        });
        QTRY_VERIFY(visible);
        test::QuickPointer pointer(desk.view(root));
        flickOut(pointer, desk.tab(tab));
        QTRY_VERIFY(!desk.workspace);
        QVERIFY(manager.model().validate());
    }

    // Closing every window during a drag ends the drag first so approval and
    // final save observe the pre-drag layout; refusal leaves everything intact.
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
        QTRY_VERIFY(desk.content(tab) && desk.ready(tab));
        const QPointer<QQuickItem> page = desk.content(tab);
        const auto before = manager.saveLayout();
        auto* view = desk.view(root);
        test::QuickPointer pointer(view);
        const auto start = desk.tab(tab);
        pointer.press(start);
        pointer.move(tornOut(start));
        QTRY_COMPARE(manager.model().windows().size(), 2);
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
    // window's title, leaves it maximized and preserves its normal geometry.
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
        QTRY_VERIFY(desk.content(tab) && desk.ready(tab));
        const QPointer<QQuickItem> page = desk.content(tab);
        const auto model = manager.model().toJson();
        test::QuickPointer pointer(view);
        if (whole) {
            pointer.press(test::titleGrip(view));
            pointer.move(pointer.last + QPoint(32, 20));
        } else {
            const auto start = desk.tab(tab);
            pointer.press(start);
            pointer.move(tornOut(start));
            QTRY_VERIFY(desk.windowOf(tab) != source);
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

    // Escape restores a customized floating window's place, toolbar layouts,
    // hidden bars and workbench layout, whether a folder tear-out emptied and
    // closed the window or its sole tab carried the window itself.
    void escapeBringsBackAnEmptiedWindowWithItsBars_data()
    {
        QTest::addColumn<bool>("emptiedByFolder");
        QTest::newRow("emptied-by-folder") << true;
        QTest::newRow("sole-tab-carries-window") << false;
    }
    void escapeBringsBackAnEmptiedWindowWithItsBars()
    {
        QFETCH(bool, emptiedByFolder);
        Desk desk;
        auto& manager = desk.manager;
        auto behavior = manager.behavior(); behavior.hideSingleTabFloating = false; manager.setBehavior(behavior);
        const auto owner = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Owner"), QSize(480, 360)});
        manager.addTab(owner, named(QStringLiteral("Owner tab")));
        const auto source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Customized"), QSize(620, 440)});
        const auto tab = manager.addTab(source, named(QStringLiteral("Live")));
        FolderId folder;
        if (emptiedByFolder) {
            const auto second = manager.addTab(source, named(QStringLiteral("Mate")));
            folder = manager.createTabFolder({tab, second}, QStringLiteral("Pair"));
            QVERIFY(!folder.isNull());
        }
        const auto saved = [&] {
            for (const auto& item : manager.saveLayout().value("windows").toArray()) {
                const auto record = item.toObject();
                if (record.value("id").toString() != source.toString(QUuid::WithoutBraces)) continue;
                QJsonObject bars;
                for (const char* key : {"strips", "stripLayouts", "barLayouts"})
                    bars.insert(QLatin1String(key), record.value(QLatin1String(key)));
                return bars;
            }
            return QJsonObject{};
        };
        QTRY_VERIFY(desk.view(source));
        QVERIFY(manager.setToolbarsLocked(source, false));
        QVERIFY(manager.moveToolbar(source, QStringLiteral("title"), ToolbarArea::Top, 1, 0));
        QVERIFY(manager.setToolbarVisible(source, QStringLiteral("menu"), false));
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
        const auto group = manager.model().groupForTab(tab);
        const QUuid handle = emptiedByFolder ? QUuid(folder) : QUuid(tab);
        QTRY_VERIFY(test::tabReady(desk.groupView(group), handle));
        const auto place = desk.view(source)->geometry();

        test::QuickPointer pointer(desk.view(source));
        const auto start = test::tabPoint(desk.groupView(group), handle);
        if (emptiedByFolder) {
            flickOut(pointer, start);
            QTRY_VERIFY(!manager.model().window(source));
            QTest::keyClick(desk.view(desk.windowOf(tab)), Qt::Key_Escape);
            QVERIFY(manager.model().window(source));
            QTRY_VERIFY(desk.view(source) && desk.view(source)->isVisible());
            QTest::mouseRelease(desk.view(source), Qt::LeftButton, {},
                                QPoint(desk.view(source)->width() / 2, desk.view(source)->height() / 2));
        } else {
            pointer.press(start);
            pointer.move(tornOut(start));
            QCOMPARE(desk.windowOf(tab), source);
            QTRY_VERIFY(desk.view(source)->geometry() != place);
            pointer.escape();
        }
        QTRY_COMPARE(desk.view(source)->geometry(), place);
        QCOMPARE(saved(), bars);
        QCOMPARE(desk.content(tab), page.data());
        QVERIFY(manager.promoteWindow(source));
        QCOMPARE(saved().value("strips"), workbench);
        QVERIFY(manager.model().validate());
    }

    // Deleting the workspace and manager from layout notifications or while the
    // target-window picker is open, or closing the carrier mid-drag, leaves no
    // crash, open popup or dangling mouse grab.
    void theManagerMayGoDuringADrag_data()
    {
        QTest::addColumn<QString>("when");
        QTest::newRow("drop-in-its-bar") << QStringLiteral("drop");
        QTest::newRow("tear-out-notification") << QStringLiteral("detach");
        QTest::newRow("picker-closes-carrier") << QStringLiteral("close");
        QTest::newRow("picker-destroys-manager") << QStringLiteral("destroy");
        QTest::newRow("close-all-destroys-manager") << QStringLiteral("close-all");
    }
    void theManagerMayGoDuringADrag()
    {
        QFETCH(QString, when);
        auto manager = std::make_unique<WindowManager>();
        auto workspace = std::make_unique<QuickWorkspace>(*manager);
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto source = manager->createWindow(WindowKind::Workbench, {QStringLiteral("Lifetime"), QSize(600, 360)});
        const auto kept = manager->addTab(source, named(QStringLiteral("Kept")));
        const auto moving = manager->addTab(source, named(QStringLiteral("Moving")));
        const auto group = manager->model().groupForTab(moving);
        QTRY_VERIFY(workspace->window(source));
        QPointer<QQuickWindow> view = workspace->window(source);
        QVERIFY(QTest::qWaitForWindowExposed(view));
        auto* dock = view->contentItem()->findChild<DockSurfaceItem*>();
        QTRY_VERIFY(dock && dock->group(group) && test::tabReady(dock->group(group), moving));
        const auto pane = manager->model().tab(moving)->activePane;
        QTRY_VERIFY(workspace->content(pane));
        QPointer<QQuickItem> page = workspace->content(pane);

        test::QuickPointer pointer(view);
        const auto start = test::tabPoint(dock->group(group), moving);
        pointer.press(start);
        pointer.move(start + QPoint(16, 0));
        QVERIFY(test::tabFlow(dock->group(group))->property("dragging").toBool());
        const auto bounds = dock->group(group)->barRectGlobal();
        const QPoint outside(bounds.center().x(), bounds.bottom() + 40);
        const auto openPopup = [] {
            for (auto* window : QGuiApplication::topLevelWindows())
                if (window->type() == Qt::Popup && window->isVisible()) return window;
            return static_cast<QWindow*>(nullptr);
        };
        QPointer<QQuickWindow> carrier;
        const auto gone = [&] { workspace.reset(); manager.reset(); };

        if (when == QLatin1String("drop")) {
            // The place of a window that was just shown is a change as well.
            connect(manager.get(), &WindowManager::layoutChanged, this, [&] {
                if (manager && manager->model().group(group)->tabs.first() == moving) gone();
            });
            const auto place = test::tabPoint(dock->group(group), kept);
            pointer.move(place);
            pointer.release(place);
            QTRY_VERIFY(!manager);
        } else if (when == QLatin1String("detach")) {
            bool destroyed = false;
            connect(manager.get(), &WindowManager::layoutChanged, this, [&] {
                if (!manager || manager->model().windows().size() != 2) return;
                const auto* moved = manager->model().group(manager->model().groupForTab(moving));
                if (!moved || moved->windowId == source) return;
                carrier = workspace->window(moved->windowId);
                destroyed = true;
                gone();
            });
            pointer.jump(outside);
            QTRY_VERIFY(destroyed);
        } else if (when == QLatin1String("close-all")) {
            pointer.move(outside);
            QTRY_COMPARE(manager->model().windows().size(), 2);
            carrier = workspace->window(manager->model().group(manager->model().groupForTab(moving))->windowId);
            QVERIFY(carrier);
            connect(manager.get(), &WindowManager::layoutChanged, this, [&] { if (manager) gone(); });
            QVERIFY(!manager->requestCloseAllWindows());
            QVERIFY(!manager);
        } else {
            pointer.move(outside);
            QTRY_COMPARE(manager->model().windows().size(), 2);
            const auto carrierId = manager->model().group(manager->model().groupForTab(moving))->windowId;
            carrier = workspace->window(carrierId);
            QVERIFY(carrier);
            QTest::keyClick(view, Qt::Key_Tab);
            QTRY_VERIFY(openPopup());
            if (when == QLatin1String("destroy")) gone();
            else {
                QVERIFY(manager->execute(QStringLiteral("window.close"), {}, carrierId));
                pointer.move(outside + QPoint(10, 10));
            }
        }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QTRY_VERIFY(!openPopup());
        QVERIFY(!carrier);
        QVERIFY(!page);
        if (manager) {
            QVERIFY(view);
            QCOMPARE(manager->model().windows().size(), 1);
            QVERIFY(manager->model().tab(kept));
            QVERIFY(!manager->model().tab(moving));
            QVERIFY(manager->model().validate());
            pointer.release(pointer.last);
        } else {
            QVERIFY(!view);
            QVERIFY(!QGuiApplication::focusWindow() || QGuiApplication::focusWindow()->type() != Qt::Popup);
        }
    }
};

WINDOW_SYSTEM_TEST_MAIN(QuickDragDropsTest, "quick-drag-drops", Gui)
#include "quick_drag_drops_test.moc"
