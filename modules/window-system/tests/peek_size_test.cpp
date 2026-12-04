// SPDX-License-Identifier: MIT
// Auto-hide panel sizes on Quick windows. Dimensions: the rail's edge, the
// handle dragged (inner edge, along the rail, corner), live changes and
// resets per tab, pinned extents apart from panel sizes, sizes larger than
// the window, moving and restoring a tab, invalid input, the size commands
// and dialog, and a host that deletes everything from a content callback.
#include "translation_checks.hpp"
#include "commands/menu_description.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/peek_item.hpp"
#include "quick/rail_button_item.hpp"
#include "quick/rail_item.hpp"
#include "quick_menu_test_support.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QSignalSpy>
#include <QTest>
#include <algorithm>
#include <limits>
#include <memory>

using namespace window_system;
using namespace quick_menu_test;

namespace {

// One past the largest size a window may take.
constexpr int tooLarge = 1 << 24;

// Host content that can run code when the panel resizes it.
class Content final : public QQuickItem {
public:
    Content() { setActiveFocusOnTab(true); }
    std::function<void()> resized;
protected:
    void geometryChange(const QRectF& now, const QRectF& previous) override
    {
        QQuickItem::geometryChange(now, previous);
        if (now.size() == previous.size()) return;
        const auto callback = resized;
        if (callback) callback();
    }
};

void edgeRows()
{
    QTest::addColumn<int>("edge");
    QTest::newRow("left") << int(Edge::Left); QTest::newRow("right") << int(Edge::Right);
    QTest::newRow("top") << int(Edge::Top); QTest::newRow("bottom") << int(Edge::Bottom);
}

bool horizontal(Edge edge) { return edge == Edge::Left || edge == Edge::Right; }
int extent(QSize size, Edge edge) { return horizontal(edge) ? size.width() : size.height(); }
QRect area(const QQuickItem* item) { return QRectF(item->position(), item->size()).toRect(); }
QPoint centre(const QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); }

// The dock's room for a panel: inside its shown rails.
QRect available(const quick::DockSurfaceItem* dock)
{
    QRectF room(0, 0, dock->width(), dock->height());
    for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom}) {
        const auto* rail = dock->rail(edge);
        if (!rail || !rail->isVisible()) continue;
        const auto rect = rail->mapRectToItem(dock, rail->boundingRect());
        switch (edge) {
        case Edge::Left: room.setLeft(rect.right()); break;
        case Edge::Right: room.setRight(rect.left()); break;
        case Edge::Top: room.setTop(rect.bottom()); break;
        case Edge::Bottom: room.setBottom(rect.top()); break;
        }
    }
    return room.toRect();
}

void drag(QQuickWindow* view, const QQuickItem* handle, QPoint delta)
{
    const auto start = centre(handle);
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, start);
    for (int step = 1; step <= 8; ++step) QTest::mouseMove(view, start + delta * step / 8);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, start + delta);
}

QQuickWindow* dialogWindow(const QString& name)
{
    for (auto* window : QGuiApplication::topLevelWindows())
        if (window->objectName() == name && window->isVisible()) return qobject_cast<QQuickWindow*>(window);
    return nullptr;
}

QSize windowSize()
{
    const auto room = QGuiApplication::primaryScreen()->availableGeometry().size();
    return {std::min(1100, room.width()), std::min(740, room.height())};
}

// A workbench with a central tab; side tabs are added per test.
struct Fixture {
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>(WindowManager::Presentation::External);
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(*manager);
    WindowId window;
    int creations = 0;

    Fixture()
    {
        workspace->setContentFactory([this](const TabOptions&, PaneId) { ++creations; return new Content; });
        window = manager->createWindow(WindowKind::Workbench, {QStringLiteral("Main"), windowSize()});
        manager->addTab(window, {QStringLiteral("Central")});
    }
    ~Fixture() { workspace.reset(); }
    TabId side(Edge edge, const QString& title = QStringLiteral("Side"), bool pinned = false)
    {
        const auto tab = manager->addTab(window, {title});
        return manager->moveTabToEdge(tab, edge, pinned) ? tab : TabId{};
    }
    QQuickWindow* view(WindowId id = {}) const { return workspace->window(id.isNull() ? window : id); }
    bool show(WindowId id = {})
    {
        QQuickWindow* shown = nullptr;
        if (!QTest::qWaitFor([&] { return (shown = view(id)); })) return false;
        shown->requestActivate();
        return QTest::qWaitForWindowActive(shown);
    }
    quick::DockSurfaceItem* dock(WindowId id = {}) const
    {
        auto* shown = view(id);
        return shown ? shown->contentItem()->findChild<quick::DockSurfaceItem*>() : nullptr;
    }
    quick::PeekItem* peek(WindowId id = {}) const { auto* surface = dock(id); return surface ? surface->peek() : nullptr; }
    // Opens the tab's panel, as activating a sidebar tab does, and returns
    // it once laid out.
    quick::PeekItem* open(TabId tab, WindowId id = {})
    {
        if (!manager->activateTab(tab)) return nullptr;
        const auto opened = [&] { auto* panel = peek(id); return panel && dock(id)->peekTab() == tab && panel->width() > 0 ? panel : nullptr; };
        QTest::qWaitFor([&] { return opened() != nullptr; });
        return opened();
    }
    Content* content(TabId tab) const
    {
        return dynamic_cast<Content*>(workspace->content(manager->model().tab(tab)->activePane));
    }
};

} // namespace

class PeekSizeTest final : public QObject {
    Q_OBJECT
    translation_test::ChineseUiCatalog chineseUi_;
private slots:
    void initTestCase() { QVERIFY(chineseUi_.install()); }
    void cleanup() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }

    void eachTabKeepsItsSizeInTheLivePanel_data() { edgeRows(); }
    // Two tabs of one sidebar group keep their own sizes. Changing or
    // resetting a size changes the open panel in place: the same panel,
    // content and focus, one notice, and the pinned extent untouched.
    void eachTabKeepsItsSizeInTheLivePanel()
    {
        QFETCH(int, edge); const auto direction = Edge(edge);
        Fixture f;
        auto& manager = *f.manager;
        const auto first = f.side(direction, QStringLiteral("First")), second = f.side(direction, QStringLiteral("Second"));
        const auto group = manager.model().groupForTab(first);
        QVERIFY(manager.moveTab(second, group)); QCOMPARE(manager.model().groupForTab(second), group);
        QCOMPARE(manager.peekSize(first, direction), QSize(250, 170)); QCOMPARE(manager.peekSize(second, direction), QSize(250, 170));
        QVERIFY(f.show());
        QPointer<quick::PeekItem> panel = f.open(first); QVERIFY(panel);
        const QPointer<Content> content = f.content(first); QVERIFY(content);
        content->forceActiveFocus(); QTRY_VERIFY(content->hasActiveFocus());
        const auto pinnedExtent = manager.model().group(group)->edgeExtent;
        QSignalSpy changes(&manager, &WindowManager::layoutChanged);
        const auto firstSize = horizontal(direction) ? PeekSizePolicy{350, std::nullopt} : PeekSizePolicy{std::nullopt, 210};
        const auto secondSize = horizontal(direction) ? PeekSizePolicy{305, std::nullopt} : PeekSizePolicy{std::nullopt, 190};
        QVERIFY(manager.setPeekSizePolicy(first, direction, firstSize));
        QCOMPARE(changes.size(), 1);
        QTRY_COMPARE(extent(panel->size().toSize(), direction), extent(QSize(350, 210), direction));
        QCOMPARE(f.peek(), panel.data()); QCOMPARE(f.content(first), content.data()); QVERIFY(content->hasActiveFocus());
        QCOMPARE(manager.model().group(group)->edgeExtent, pinnedExtent);
        QVERIFY(manager.setPeekSizePolicy(second, direction, secondSize));
        QCOMPARE(f.peek(), panel.data());
        QCOMPARE(manager.peekSize(first, direction), horizontal(direction) ? QSize(350, 170) : QSize(250, 210));
        f.dock()->closePeek(); QVERIFY(!panel);
        QVERIFY(f.open(second));
        QTRY_COMPARE(extent(f.peek()->size().toSize(), direction), extent(QSize(305, 190), direction));
        QVERIFY(f.open(first));
        QTRY_COMPARE(extent(f.peek()->size().toSize(), direction), extent(QSize(350, 210), direction));
        panel = f.peek();
        QVERIFY(manager.resetPeekSize(first, direction));
        QCOMPARE(f.peek(), panel.data()); QCOMPARE(manager.peekSizePolicy(first, direction), PeekSizePolicy{});
        QCOMPARE(manager.peekSize(second, direction), horizontal(direction) ? QSize(305, 170) : QSize(250, 190));
        QTRY_COMPARE(extent(panel->size().toSize(), direction), extent(QSize(250, 170), direction));
        QCOMPARE(f.content(first), content.data());
    }

    void resizeCallbacksMayChangeTheModel_data() { edgeRows(); }
    // The content's resize, inside the panel's layout, may change the model;
    // the new size still applies to the same panel and content.
    void resizeCallbacksMayChangeTheModel()
    {
        QFETCH(int, edge); const auto direction = Edge(edge);
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = f.side(direction, QStringLiteral("Reentrant resize"));
        const auto pane = manager.model().tab(tab)->activePane;
        QVERIFY(manager.setPeekSizePolicy(tab, direction,
            horizontal(direction) ? PeekSizePolicy{300, std::nullopt} : PeekSizePolicy{std::nullopt, 190}));
        QVERIFY(f.show());
        QPointer<quick::PeekItem> panel = f.open(tab); QVERIFY(panel);
        const QPointer<Content> content = f.content(tab); QVERIFY(content);
        bool ran = false, activated = false;
        content->resized = [&] {
            if (std::exchange(ran, true)) return;
            activated = manager.focusPane(tab, pane);
        };
        const auto revision = manager.model().revision();
        QVERIFY(manager.setPeekSizePolicy(tab, direction,
            horizontal(direction) ? PeekSizePolicy{345, std::nullopt} : PeekSizePolicy{std::nullopt, 235}));
        QTRY_VERIFY(ran); QVERIFY(activated);
        QVERIFY(manager.model().revision() >= revision + 2);
        QCOMPARE(f.peek(), panel.data()); QCOMPARE(f.content(tab), content.data());
        QCOMPARE(manager.peekSize(tab, direction), horizontal(direction) ? QSize(345, 170) : QSize(250, 235));
        QTRY_COMPARE(extent(panel->size().toSize(), direction), extent(QSize(345, 235), direction));
        QVERIFY(content->isVisible()); QVERIFY(manager.model().validate());
        content->resized = {};
    }

    void dragsSaveTheAxesTheyMove_data() { edgeRows(); }
    // A new panel takes the default size across and the whole rail along.
    // Its inner edge saves only the size across, the handle along the rail
    // only the size along, the corner both; the content and pinned extent
    // stay, and the size returns with the panel and after a restore.
    void dragsSaveTheAxesTheyMove()
    {
        QFETCH(int, edge); const auto direction = Edge(edge);
        const bool across = horizontal(direction);
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = f.side(direction);
        QVERIFY(f.show());
        QPointer<quick::PeekItem> panel = f.open(tab); QVERIFY(panel);
        const QPointer<Content> content = f.content(tab); QVERIFY(content);
        auto* view = f.view();
        const auto room = available(f.dock());
        QTRY_COMPARE(panel->size().toSize(), across ? QSize(250, room.height()) : QSize(room.width(), 170));
        auto* inner = panel->findChild<QQuickItem*>(QStringLiteral("PeekResizeHandle"));
        auto* along = panel->findChild<QQuickItem*>(QStringLiteral("PeekAlongResizeHandle"));
        auto* corner = panel->findChild<QQuickItem*>(QStringLiteral("PeekCornerResizeHandle"));
        QVERIFY(inner && along && corner);
        QCOMPARE(inner->cursor().shape(), across ? Qt::SizeHorCursor : Qt::SizeVerCursor);
        QCOMPARE(along->cursor().shape(), across ? Qt::SizeVerCursor : Qt::SizeHorCursor);
        QVERIFY(corner->cursor().shape() == Qt::SizeFDiagCursor || corner->cursor().shape() == Qt::SizeBDiagCursor);
        const auto group = manager.model().groupForTab(tab);
        const auto pinnedExtent = manager.model().group(group)->edgeExtent;
        const auto kept = [&](const char* step) {
            QVERIFY2(f.peek() == panel.data(), step);
            QVERIFY2(f.content(tab) == content.data(), step);
            QVERIFY2(manager.model().group(group)->edgeExtent == pinnedExtent, step);
        };

        const int grow = direction == Edge::Left || direction == Edge::Top ? 1 : -1;
        drag(view, inner, across ? QPoint(grow * 36, 0) : QPoint(0, grow * 28));
        const QSize afterInner = across ? QSize(286, room.height()) : QSize(room.width(), 198);
        QTRY_COMPARE(panel->size().toSize(), afterInner);
        QCOMPARE(manager.peekSizePolicy(tab, direction),
                 across ? (PeekSizePolicy{286, std::nullopt}) : (PeekSizePolicy{std::nullopt, 198}));
        kept("inner edge");

        drag(view, along, across ? QPoint(0, -40) : QPoint(-40, 0));
        const QSize afterAlong = across ? QSize(286, room.height() - 40) : QSize(room.width() - 40, 198);
        QTRY_COMPARE(panel->size().toSize(), afterAlong);
        QCOMPARE(manager.peekSizePolicy(tab, direction), (PeekSizePolicy{afterAlong.width(), afterAlong.height()}));
        kept("along");

        drag(view, corner, QPoint(direction == Edge::Right ? -24 : 24, direction == Edge::Bottom ? -18 : 18));
        const QSize afterCorner = afterAlong + QSize(24, 18);
        QTRY_COMPARE(panel->size().toSize(), afterCorner);
        QCOMPARE(manager.peekSize(tab, direction), afterCorner);
        kept("corner");

        f.dock()->closePeek();
        QVERIFY(f.open(tab));
        QTRY_COMPARE(f.peek()->size().toSize(), afterCorner);
        QCOMPARE(f.content(tab), content.data());

        const auto saved = manager.saveLayout();
        WindowManager restored(WindowManager::Presentation::External);
        QuickWorkspace workspace(restored);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new Content; });
        QVERIFY(restored.restoreLayout(saved));
        QCOMPARE(restored.peekSizePolicy(tab, direction), (PeekSizePolicy{afterCorner.width(), afterCorner.height()}));
        QTRY_VERIFY(workspace.window(f.window));
        QVERIFY(restored.activateTab(tab));
        quick::DockSurfaceItem* dock = nullptr;
        QTRY_VERIFY((dock = workspace.window(f.window)->contentItem()->findChild<quick::DockSurfaceItem*>()) && dock->peek());
        QTRY_COMPARE(dock->peek()->size().toSize(), afterCorner);
    }

    void pinnedAndPanelSizesStayApart_data() { edgeRows(); }
    // A pinned group's extent and the tab's panel size are separate: each
    // keeps its value through pinning, unpinning and resetting the other.
    void pinnedAndPanelSizesStayApart()
    {
        QFETCH(int, edge); const auto direction = Edge(edge);
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = f.side(direction, QStringLiteral("Side"), true);
        const auto group = manager.model().groupForTab(tab);
        QVERIFY(manager.execute(QStringLiteral("layout.setEdgeExtent"), {{"group", group}, {"extent", 190}}, f.window));
        QVERIFY(f.show());
        auto* dock = f.dock();
        QTRY_VERIFY(dock->group(group));
        QTRY_COMPARE(manager.model().group(group)->edgeExtent, 190);
        const auto pinned = [&] { return extent(dock->groupRect(group).size(), direction); };
        QTRY_VERIFY(pinned() > 0);
        QCoreApplication::processEvents();
        const int pinnedExtent = pinned();
        const QPointer<Content> content = f.content(tab); QVERIFY(content);
        QVERIFY(manager.setPeekSizePolicy(tab, direction,
            horizontal(direction) ? PeekSizePolicy{360, std::nullopt} : PeekSizePolicy{std::nullopt, 225}));
        QCoreApplication::processEvents();
        QCOMPARE(pinned(), pinnedExtent); QCOMPARE(manager.model().group(group)->edgeExtent, 190);
        QVERIFY(manager.pinTab(tab, false));
        auto* panel = f.open(tab); QVERIFY(panel);
        QTRY_COMPARE(extent(panel->size().toSize(), direction), extent(QSize(360, 225), direction));
        QVERIFY(manager.setPeekSizePolicy(tab, direction,
            horizontal(direction) ? PeekSizePolicy{330, std::nullopt} : PeekSizePolicy{std::nullopt, 205}));
        QVERIFY(manager.pinTab(tab, true));
        QTRY_VERIFY(dock->group(group) && !dock->peek());
        QTRY_COMPARE(pinned(), pinnedExtent); QCOMPARE(manager.model().group(group)->edgeExtent, 190);
        QCOMPARE(manager.peekSize(tab, direction), horizontal(direction) ? QSize(330, 170) : QSize(250, 205));
        QVERIFY(manager.resetPeekSize(tab, direction));
        QCoreApplication::processEvents();
        QCOMPARE(pinned(), pinnedExtent);
        QVERIFY(manager.pinTab(tab, false));
        panel = f.open(tab); QVERIFY(panel);
        QTRY_COMPARE(extent(panel->size().toSize(), direction), extent(QSize(250, 170), direction));
        QCOMPARE(f.content(tab), content.data());
    }

    void largeSizesShowClampedAndStaySaved_data() { edgeRows(); }
    // A size larger than the window fills the room inside the rails and
    // stays saved as asked, also while the window shrinks and grows. A drag
    // starts from what is shown and saves only its axis.
    void largeSizesShowClampedAndStaySaved()
    {
        QFETCH(int, edge); const auto direction = Edge(edge);
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = f.side(direction);
        QVERIFY(manager.setPeekSizePolicy(tab, direction,
            horizontal(direction) ? PeekSizePolicy{2000, std::nullopt} : PeekSizePolicy{std::nullopt, 2000}));
        const auto requested = horizontal(direction) ? QSize(2000, 170) : QSize(250, 2000);
        QVERIFY(f.show());
        QPointer<quick::PeekItem> panel = f.open(tab); QVERIFY(panel);
        auto* dock = f.dock();
        auto* view = f.view();
        QTRY_COMPARE(area(panel), available(dock));
        QCOMPARE(manager.peekSize(tab, direction), requested);
        const auto before = view->size();
        view->resize(std::max(480, before.width() - 120), std::max(320, before.height() - 70));
        QTRY_COMPARE(int(dock->width()), view->width());
        QTRY_COMPARE(area(panel), available(dock)); QCOMPARE(manager.peekSize(tab, direction), requested);
        view->resize(before);
        QTRY_COMPARE(int(dock->width()), view->width());
        QTRY_COMPARE(area(panel), available(dock)); QCOMPARE(manager.peekSize(tab, direction), requested);
        auto* handle = panel->findChild<QQuickItem*>(QStringLiteral("PeekResizeHandle")); QVERIFY(handle);
        const int shown = extent(panel->size().toSize(), direction);
        const int shrink = direction == Edge::Left || direction == Edge::Top ? -1 : 1;
        drag(view, handle, horizontal(direction) ? QPoint(shrink * 30, 0) : QPoint(0, shrink * 30));
        QTRY_COMPARE(extent(manager.peekSize(tab, direction), direction), shown - 30);
        const auto policy = manager.peekSizePolicy(tab, direction);
        QVERIFY(horizontal(direction) ? !policy.height : !policy.width);
        QTRY_COMPARE(extent(panel->size().toSize(), direction), shown - 30);
    }

    void shortPanelsFollowTheirTabAndStayInside_data() { edgeRows(); }
    // A panel shorter than its rail starts at its tab's button, follows it
    // when the rail scrolls, and stays inside the room; a full one fills it.
    void shortPanelsFollowTheirTabAndStayInside()
    {
        QFETCH(int, edge); const auto direction = Edge(edge);
        const bool vertical = horizontal(direction);
        Fixture f;
        auto& manager = *f.manager;
        for (int index = 0; index < 16; ++index) QVERIFY(!f.side(direction, QStringLiteral("Sidebar section %1").arg(index)).isNull());
        QVERIFY(f.show());
        auto* dock = f.dock();
        quick::RailItem* rail = nullptr;
        QTRY_VERIFY((rail = dock->rail(direction)) && rail->buttons().size() == 16 && rail->maximumOffset() > 0);
        // The third button, with the rail at its start.
        auto* trigger = rail->buttons().at(2);
        const auto tab = trigger->tab();
        QPointer<quick::PeekItem> panel = f.open(tab); QVERIFY(panel);
        const QPointer<Content> content = f.content(tab); QVERIFY(content);
        rail->restoreScrollOffset(0);
        QTRY_COMPARE(rail->scrollOffset(), 0);
        const auto origin = [&] { return vertical ? panel->y() : panel->x(); };
        const auto expected = [&] {
            const auto room = available(dock);
            const auto position = trigger->mapRectToItem(dock, trigger->boundingRect()).toRect().topLeft();
            return vertical ? std::clamp(position.y(), room.top(), room.bottom() - int(panel->height()) + 1)
                            : std::clamp(position.x(), room.left(), room.right() - int(panel->width()) + 1);
        };
        QVERIFY(manager.setPeekSizePolicy(tab, direction, {300, 180}));
        QTRY_COMPARE(panel->size().toSize(), QSize(300, 180));
        QTRY_COMPARE(int(origin()), expected());
        QVERIFY(origin() > (vertical ? available(dock).top() : available(dock).left()));
        QVERIFY(available(dock).contains(area(panel)));
        const int offset = rail->scrollOffset();
        rail->scrollByWheel({0, -36}, false);
        QTRY_VERIFY(rail->scrollOffset() > offset);
        QTRY_COMPARE(int(origin()), expected());
        const auto room = available(dock);
        QVERIFY(manager.setPeekSizePolicy(tab, direction, {room.width(), room.height()}));
        QTRY_COMPARE(area(panel), room);
        QVERIFY(manager.setPeekSizePolicy(tab, direction, {300, 180}));
        QTRY_COMPARE(panel->size().toSize(), QSize(300, 180));
        QTRY_COMPARE(int(origin()), expected());
        QCOMPARE(f.peek(), panel.data()); QCOMPARE(f.content(tab), content.data());
        QVERIFY(content->isVisible()); QVERIFY(manager.model().validate());
    }

    // Sizes go with the tab to another window and side, are saved and
    // restored, and reset per orientation. A restore with a fractional size
    // fails before making content and keeps the live one.
    void sizesMoveAndRestoreWithTheTab()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = f.side(Edge::Left);
        const auto pane = manager.model().tab(tab)->activePane;
        QTRY_VERIFY(f.content(tab));
        const QPointer<Content> content = f.content(tab);
        QVERIFY(manager.setPeekSizePolicy(tab, Edge::Left, {340, std::nullopt}));
        QVERIFY(manager.setPeekSizePolicy(tab, Edge::Top, {std::nullopt, 205}));
        const auto floating = manager.detachTab(tab); QVERIFY(!floating.isNull());
        QCOMPARE(manager.peekSize(tab, Edge::Left), QSize(340, 170));
        QVERIFY(manager.moveTabToEdge(tab, Edge::Bottom)); QCOMPARE(manager.peekSize(tab, Edge::Bottom), QSize(250, 205));
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Left), (PeekSizePolicy{340, std::nullopt}));
        QTRY_COMPARE(f.content(tab), content.data());
        const auto saved = manager.saveLayout();

        WindowManager restored(WindowManager::Presentation::External);
        QuickWorkspace workspace(restored);
        int creations = 0;
        workspace.setContentFactory([&](const TabOptions&, PaneId) { ++creations; return new Content; });
        QVERIFY(restored.restoreLayout(saved));
        QCOMPARE(restored.peekSize(tab, Edge::Bottom), QSize(250, 205));
        QCOMPARE(restored.peekSizePolicy(tab, Edge::Right), (PeekSizePolicy{340, std::nullopt}));
        QCOMPARE(restored.model().group(restored.model().groupForTab(tab))->edge, Edge::Bottom);
        QTRY_VERIFY(workspace.window(floating));
        workspace.window(floating)->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(workspace.window(floating)));
        QVERIFY(restored.activateTab(tab));
        quick::DockSurfaceItem* dock = nullptr;
        QTRY_VERIFY((dock = workspace.window(floating)->contentItem()->findChild<quick::DockSurfaceItem*>()) && dock->peek());
        QTRY_COMPARE(int(dock->peek()->height()), 205);
        QVERIFY(restored.resetPeekSize(tab, Edge::Bottom));
        QCOMPARE(restored.peekSizePolicy(tab, Edge::Bottom), PeekSizePolicy{});
        QCOMPARE(restored.peekSizePolicy(tab, Edge::Left), (PeekSizePolicy{340, std::nullopt}));
        for (const auto& value : restored.saveLayout().value("model").toObject().value("tabs").toArray()) {
            const auto record = value.toObject();
            if (TabId(record.value("id").toString()) != tab) continue;
            QCOMPARE(record.value("horizontalPeekSize").toObject(), QJsonObject{});
            QCOMPARE(record.value("verticalPeekSize").toObject(), (QJsonObject{{"width", 340}}));
        }
        QTRY_VERIFY(workspace.content(pane));
        const QPointer<QQuickItem> live = workspace.content(pane);
        const int made = creations;
        const auto before = restored.saveLayout();
        for (const auto* field : {"verticalPeekSize", "horizontalPeekSize"}) {
            auto malformed = saved; auto model = malformed.value("model").toObject();
            auto records = model.value("tabs").toArray();
            for (int index = 0; index < records.size(); ++index) {
                auto record = records[index].toObject();
                if (TabId(record.value("id").toString()) != tab) continue;
                record.insert(field, QJsonObject{{"width", 320.5}, {"height", 180}});
                records[index] = record;
            }
            model.insert("tabs", records); malformed.insert("model", model);
            QVERIFY(!restored.restoreLayout(malformed));
            QCoreApplication::processEvents();
            QCOMPARE(creations, made); QCOMPARE(restored.saveLayout(), before);
            QCOMPARE(workspace.content(pane), live.data());
        }
    }

    // Sizes below the minimum, past the largest, on an unknown edge or tab
    // change nothing: no notice, the same layout, panel and content. Setting
    // the same size again sends no notice either.
    void invalidSizesChangeNothing()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = f.side(Edge::Left);
        QVERIFY(manager.setPeekSize(tab, Edge::Left, QSize(345, 235)));
        QVERIFY(f.show());
        QPointer<quick::PeekItem> panel = f.open(tab); QVERIFY(panel);
        const QPointer<Content> content = f.content(tab); QVERIFY(content);
        QTRY_COMPARE(panel->size().toSize(), QSize(345, 235));
        const auto geometry = area(panel);
        const auto before = manager.saveLayout();
        QSignalSpy changes(&manager, &WindowManager::layoutChanged);
        for (const auto size : {QSize(139, 170), QSize(250, 99), QSize(-1, -1), QSize(tooLarge, 170)})
            QVERIFY(!manager.setPeekSize(tab, Edge::Left, size));
        QVERIFY(!manager.setPeekSize(tab, Edge::Right, QSize(139, 170)));
        QVERIFY(!manager.setPeekSizePolicy(tab, Edge::Left, {250, 99}));
        QVERIFY(!manager.setPeekSizePolicy(tab, Edge(-1), {}));
        const auto unknown = TabId(QUuid::createUuid());
        QVERIFY(!manager.setPeekSize(unknown, Edge::Left, QSize(300, 200))); QVERIFY(!manager.resetPeekSize(unknown, Edge::Left));
        QCOMPARE(manager.peekSize(unknown, Edge::Left), QSize());
        QCoreApplication::processEvents();
        QCOMPARE(changes.size(), 0); QCOMPARE(manager.saveLayout(), before);
        QCOMPARE(f.peek(), panel.data()); QCOMPARE(area(panel), geometry); QCOMPARE(f.content(tab), content.data());
        QVERIFY(manager.setPeekSizePolicy(tab, Edge::Left, {345, 235})); QCOMPARE(changes.size(), 0);
    }

    void invalidCommandArgumentsAreAtomic_data()
    {
        QTest::addColumn<QVariantMap>("args");
        QTest::newRow("missing-width") << QVariantMap{{"height", 180}};
        QTest::newRow("missing-height") << QVariantMap{{"width", 320}};
        QTest::newRow("fraction") << QVariantMap{{"width", 320.5}, {"height", 180}};
        QTest::newRow("boolean") << QVariantMap{{"width", true}, {"height", 180}};
        QTest::newRow("numeric-text") << QVariantMap{{"width", "320"}, {"height", 180}};
        QTest::newRow("null") << QVariantMap{{"width", QVariant()}, {"height", 180}};
        QTest::newRow("nonfinite") << QVariantMap{{"width", std::numeric_limits<double>::infinity()}, {"height", 180}};
        QTest::newRow("small-width") << QVariantMap{{"width", 139}, {"height", 180}};
        QTest::newRow("small-height") << QVariantMap{{"width", 320}, {"height", 99}};
        QTest::newRow("too-large") << QVariantMap{{"width", tooLarge}, {"height", 180}};
    }

    void invalidCommandArgumentsAreAtomic()
    {
        QFETCH(QVariantMap, args);
        WindowManager manager(WindowManager::Presentation::External); const auto window = manager.createWindow();
        const auto tab = manager.addTab(window, {"Side", "label", {}});
        QVERIFY(manager.moveTabToEdge(tab, Edge::Right)); QVERIFY(manager.activateTab(tab));
        const auto before = manager.saveLayout(); QSignalSpy changes(&manager, &WindowManager::layoutChanged);
        QVERIFY(!manager.execute("tab.peek.setSize", args, window)); QCOMPARE(manager.saveLayout(), before);
        QCOMPARE(changes.size(), 0); QCOMPARE(manager.peekSize(tab, Edge::Right), QSize(250, 170));
    }

    // The size commands act on the tab they were opened on, not the active
    // one, and are offered only for sidebar tabs.
    void sizeCommandsUseTheirTabOnly()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto first = f.side(Edge::Left, QStringLiteral("First")), second = f.side(Edge::Left, QStringLiteral("Second"));
        const auto central = manager.model().orderedTabs(f.window).first();
        QVERIFY(manager.activateTab(first));
        auto captured = manager.context(f.window); captured.group = manager.model().groupForTab(second); captured.tab = second;
        const auto offered = [&](const QString& id) {
            const auto action = describeCommandAction(&manager, id, captured);
            return action && action->visible && action->enabled;
        };
        QVERIFY(offered(QStringLiteral("tab.peek.setSize"))); QVERIFY(offered(QStringLiteral("tab.peek.resetSize")));
        captured.args = {{"width", 335}, {"height", 195}};
        QVERIFY(manager.commands().execute(QStringLiteral("tab.peek.setSize"), captured));
        QCOMPARE(manager.peekSize(second, Edge::Left), QSize(335, 195)); QCOMPARE(manager.peekSize(first, Edge::Left), QSize(250, 170));
        captured.args.clear();
        QVERIFY(manager.commands().execute(QStringLiteral("tab.peek.resetSize"), captured));
        QCOMPARE(manager.peekSize(second, Edge::Left), QSize(250, 170)); QCOMPARE(manager.peekSizePolicy(second, Edge::Left), PeekSizePolicy{});
        QVERIFY(manager.pinTab(second, true));
        captured.group = manager.model().groupForTab(second);
        QVERIFY(!offered(QStringLiteral("tab.peek.setSize")));
        captured.args = {{"width", 335}, {"height", 195}};
        QVERIFY(!manager.commands().execute(QStringLiteral("tab.peek.setSize"), captured));
        captured.tab = central; captured.group = manager.model().groupForTab(central); captured.args.clear();
        QVERIFY(!offered(QStringLiteral("tab.peek.setSize")));
        QVERIFY(!manager.commands().execute(QStringLiteral("tab.peek.resetSize"), captured));
    }

    // A shortcut from the panel's content opens the size dialog with both
    // sizes empty, named as defaults; the keyboard sets both.
    void theSizeDialogTakesBothSizesFromTheKeyboard()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = f.side(Edge::Left);
        QVERIFY(manager.commands().setShortcut(QStringLiteral("tab.peek.setSize"), QKeySequence(QStringLiteral("Ctrl+Alt+P"))));
        QVERIFY(f.show());
        QPointer<quick::PeekItem> panel = f.open(tab); QVERIFY(panel);
        const QPointer<Content> content = f.content(tab); QVERIFY(content);
        content->forceActiveFocus(); QTRY_VERIFY(content->hasActiveFocus());
        QTest::keyClick(f.view(), Qt::Key_P, Qt::ControlModifier | Qt::AltModifier);
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("PeekSizeDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        auto* width = namedItem(dialog->contentItem(), QStringLiteral("PeekWidthInput"));
        auto* height = namedItem(dialog->contentItem(), QStringLiteral("PeekHeightInput"));
        QVERIFY(width && height);
        QTRY_VERIFY(width->hasActiveFocus());
        QCOMPARE(width->property("displayText").toString(), QStringLiteral("默认宽度"));
        QCOMPARE(height->property("displayText").toString(), QStringLiteral("填满高度"));
        QTest::keyClick(dialog, Qt::Key_A, Qt::ControlModifier);
        for (const char letter : QByteArrayLiteral("369")) QTest::keyClick(dialog, letter);
        QTest::keyClick(dialog, Qt::Key_Tab);
        QTRY_VERIFY(height->hasActiveFocus());
        QTest::keyClick(dialog, Qt::Key_A, Qt::ControlModifier);
        for (const char letter : QByteArrayLiteral("217")) QTest::keyClick(dialog, letter);
        QTest::keyClick(dialog, Qt::Key_Return);
        QTRY_VERIFY(!dialogWindow(QStringLiteral("PeekSizeDialog")));
        QCOMPARE(manager.peekSize(tab, Edge::Left), QSize(369, 217));
        QTRY_COMPARE(f.peek() ? int(f.peek()->width()) : 0, 369);
        QVERIFY(content->isVisible());
    }

    void theSizeDialogEndsWithoutChangesWhenItsTabGoes_data()
    {
        QTest::addColumn<QString>("action");
        for (const auto* action : {"cancel", "remove", "pin", "destroy"}) QTest::newRow(action) << QString::fromLatin1(action);
    }
    // Cancelling the dialog, closing or pinning its tab, or deleting the
    // whole host closes it and leaves the size as it was.
    void theSizeDialogEndsWithoutChangesWhenItsTabGoes()
    {
        QFETCH(QString, action);
        Fixture f;
        const auto tab = f.side(Edge::Top);
        QVERIFY(f.manager->setPeekSizePolicy(tab, Edge::Top, {std::nullopt, 185}));
        QVERIFY(f.show());
        QVERIFY(f.open(tab));
        QVERIFY(f.manager->execute(QStringLiteral("tab.peek.setSize"), {}, f.window));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("PeekSizeDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        if (action == "cancel") QTest::keyClick(dialog, Qt::Key_Escape);
        else if (action == "remove") QVERIFY(f.manager->closeTab(tab));
        else if (action == "pin") QVERIFY(f.manager->pinTab(tab, true));
        else { f.workspace.reset(); f.manager.reset(); }
        QTRY_VERIFY(!dialogWindow(QStringLiteral("PeekSizeDialog")));
        if (action == "remove") QVERIFY(!f.manager->model().tab(tab));
        else if (action != "destroy") QCOMPARE(f.manager->peekSize(tab, Edge::Top), QSize(250, 185));
    }

    void aSynchronousSaverCanDeleteTheManager()
    {
        auto* manager = new WindowManager(WindowManager::Presentation::External); QPointer<WindowManager> retained(manager);
        const auto window = manager->createWindow();
        const auto tab = manager->addTab(window, {"Side", "label", {}});
        QVERIFY(manager->moveTabToEdge(tab, Edge::Left));
        QJsonObject saved;
        connect(manager, &WindowManager::layoutChanged, this, [&] { saved = manager->saveLayout(); delete manager; });
        QVERIFY(manager->setPeekSizePolicy(tab, Edge::Left, {330, std::nullopt})); QVERIFY(!retained);
        LayoutModel model; QVERIFY(model.fromJson(saved.value("model").toObject()));
        QCOMPARE(model.tab(tab)->verticalPeekSize, (std::optional<PeekSizePolicy>{PeekSizePolicy{330, std::nullopt}}));
        QVERIFY(!model.tab(tab)->horizontalPeekSize);
    }

    // The content's resize may delete the workspace and manager: the
    // callback runs once with the new size saved, and the windows and
    // content go with the workspace.
    void contentResizeMayDeleteTheHost()
    {
        Fixture f;
        const auto tab = f.side(Edge::Left);
        QVERIFY(f.show());
        QVERIFY(f.open(tab));
        const QPointer<Content> content = f.content(tab); QVERIFY(content);
        const QPointer<QQuickWindow> view = f.view();
        const QPointer<WindowManager> owner = f.manager.get();
        QSize saved;
        int callbacks = 0;
        content->resized = [&] {
            ++callbacks; saved = f.manager->peekSize(tab, Edge::Left); content->resized = {};
            f.workspace.reset(); f.manager.reset();
        };
        f.manager->setPeekSizePolicy(tab, Edge::Left, {330, std::nullopt});
        QTRY_VERIFY(!owner);
        QCOMPARE(callbacks, 1); QCOMPARE(saved, QSize(330, 170));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QTRY_VERIFY(!content && !view);
    }

    // The left and right sides share one size, the top and bottom another;
    // moving the tab shows the size of the side it reaches, and resetting
    // one side leaves the other orientation.
    void oppositeSidesShareSizes()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = manager.addTab(f.window, {QStringLiteral("Side")});
        QVERIFY(manager.setPeekSize(tab, Edge::Left, QSize(340, 245)));
        QVERIFY(manager.setPeekSize(tab, Edge::Top, QSize(730, 185)));
        QVERIFY(f.show());
        for (const auto direction : {Edge::Left, Edge::Top, Edge::Right, Edge::Bottom, Edge::Left}) {
            QVERIFY(manager.moveTabToEdge(tab, direction));
            auto* panel = f.open(tab); QVERIFY(panel);
            const QSize expected = horizontal(direction) ? QSize(340, 245) : QSize(730, 185);
            QTRY_COMPARE(f.peek()->size().toSize(), expected);
            QCOMPARE(manager.peekSize(tab, direction), expected);
        }
        QVERIFY(manager.resetPeekSize(tab, Edge::Right));
        QCOMPARE(manager.peekSize(tab, Edge::Left), QSize(250, 170));
        QCOMPARE(manager.peekSize(tab, Edge::Bottom), QSize(730, 185));
        QTRY_COMPARE(f.peek()->size().toSize(), QSize(250, available(f.dock()).height()));
        const auto saved = manager.saveLayout();
        WindowManager restored(WindowManager::Presentation::External);
        QVERIFY(restored.restoreLayout(saved));
        QCOMPARE(restored.peekSizePolicy(tab, Edge::Right), PeekSizePolicy{});
        QCOMPARE(restored.peekSize(tab, Edge::Top), QSize(730, 185));
        QVERIFY(restored.resetPeekSize(tab, Edge::Top));
        QCOMPARE(restored.peekSizePolicy(tab, Edge::Left), PeekSizePolicy{});
        QCOMPARE(restored.peekSizePolicy(tab, Edge::Bottom), PeekSizePolicy{});
    }

    // Zero in the size command leaves that axis automatic: the panel fills
    // the rail along it. Each orientation keeps its own size.
    void zeroInTheSizeCommandMeansAutomatic()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = f.side(Edge::Left);
        QVERIFY(f.show());
        QVERIFY(f.open(tab));
        QVERIFY(manager.execute(QStringLiteral("tab.peek.setSize"), {{"width", 375}, {"height", 0}}, f.window));
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Right), (PeekSizePolicy{375, std::nullopt}));
        QTRY_COMPARE(f.peek()->size().toSize(), QSize(375, available(f.dock()).height()));
        QVERIFY(manager.moveTabToEdge(tab, Edge::Bottom));
        QVERIFY(f.open(tab));
        QVERIFY(manager.execute(QStringLiteral("tab.peek.setSize"), {{"width", 0}, {"height", 195}}, f.window));
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Top), (PeekSizePolicy{std::nullopt, 195}));
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Left), (PeekSizePolicy{375, std::nullopt}));
        QTRY_COMPARE(f.peek()->size().toSize(), QSize(available(f.dock()).width(), 195));
        QVERIFY(manager.execute(QStringLiteral("tab.peek.resetSize"), {}, f.window));
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Bottom), PeekSizePolicy{});
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Left), (PeekSizePolicy{375, std::nullopt}));
    }
};

QTEST_MAIN(PeekSizeTest)
#include "peek_size_test.moc"
