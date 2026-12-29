// SPDX-License-Identifier: MIT
// Auto-hide panel sizes on Quick windows. Dimensions: the side of the window,
// the edge of the panel that is dragged, live changes and resets per tab, pinned extents apart from panel sizes, sizes larger than
// the window, moving and restoring a tab, the size dialog, and a host that
// deletes everything from a content callback. Invalid sizes and the size
// commands are in view-state.
#include "translation_checks.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/peek_item.hpp"
#include "quick/edge_bar_item.hpp"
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
#include "support/test_main.hpp"
#include <algorithm>
#include <memory>

using namespace window_system;
using namespace quick_menu_test;

namespace {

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

// One edge for each axis a panel is sized across.
void axisRows()
{
    QTest::addColumn<int>("edge");
    QTest::newRow("left") << int(Edge::Left); QTest::newRow("top") << int(Edge::Top);
}

bool horizontal(Edge edge) { return edge == Edge::Left || edge == Edge::Right; }
int extent(QSize size, Edge edge) { return horizontal(edge) ? size.width() : size.height(); }
QPoint centre(const QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); }
QSize sizeOf(const quick::PeekItem* panel) { return panel->place().size().toSize(); }
// The usual size where only one length was chosen.
QSize across(QSize usual, Edge edge, int length)
{
    return horizontal(edge) ? QSize(length, usual.height()) : QSize(usual.width(), length);
}
PeekSizePolicy only(Edge edge, int length)
{
    return horizontal(edge) ? PeekSizePolicy{length, std::nullopt} : PeekSizePolicy{std::nullopt, length};
}
// The edge of an open panel away from the side of the window it belongs to.
QString innerEdge(Edge edge)
{
    return QStringLiteral("Peek%1Edge").arg(QLatin1String(edge == Edge::Left ? "Right" : edge == Edge::Right ? "Left"
        : edge == Edge::Top ? "Bottom" : "Top"));
}
// Inside its window, and not over the bar with its tab.
bool liesBesideTheBar(const quick::DockSurfaceItem* dock, Edge edge)
{
    const auto* panel = dock->peek();
    const QRect place(panel->mapToGlobal(panel->place().topLeft()).toPoint(), sizeOf(panel));
    const auto* window = dock->window();
    return QRect(window->position(), window->size()).contains(place) && !place.intersects(dock->edgeBar(edge)->barRectGlobal());
}

void drag(QQuickWindow* view, const QQuickItem* handle, QPoint delta)
{
    const auto start = centre(handle);
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, start);
    for (int step = 1; step <= 8; ++step) QTest::mouseMove(view, start + delta * step / 8);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, start + delta);
}

// An edge or corner of the panel once that lies where it goes, null otherwise.
QQuickItem* handleOf(quick::PeekItem* panel, const QString& name)
{
    auto* handle = namedItem(panel, name);
    const auto still = [&] {
        const auto* sheet = handle->parentItem();
        // A MouseArea is enabled by a property of its own.
        return handle->property("enabled").toBool() && QRectF(sheet->mapToItem(panel, QPointF()), sheet->size()).toRect() == panel->place().toRect();
    };
    return handle && QTest::qWaitFor(still) ? handle : nullptr;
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
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>();
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(*manager);
    WindowId window;

    Fixture()
    {
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new Content; });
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
        const auto opened = [&] { auto* panel = peek(id); return panel && dock(id)->peekTab() == tab && !panel->place().isEmpty() ? panel : nullptr; };
        (void)QTest::qWaitFor([&] { return opened() != nullptr; });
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

    void eachTabKeepsItsSizeInTheLivePanel_data() { axisRows(); }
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
        const auto usual = manager.peekSize(first, direction);
        QCOMPARE(manager.peekSize(second, direction), usual);
        QVERIFY(f.show());
        QPointer<quick::PeekItem> panel = f.open(first); QVERIFY(panel);
        const QPointer<Content> content = f.content(first); QVERIFY(content);
        content->forceActiveFocus(); QTRY_VERIFY(content->hasActiveFocus());
        const auto pinnedExtent = manager.model().group(group)->edgeExtent;
        QSignalSpy changes(&manager, &WindowManager::layoutChanged);
        QVERIFY(manager.setPeekSizePolicy(first, direction, only(direction, 350)));
        QCOMPARE(changes.size(), 1);
        QTRY_COMPARE(sizeOf(panel), across(usual, direction, 350));
        QCOMPARE(f.peek(), panel.data()); QCOMPARE(f.content(first), content.data()); QVERIFY(content->hasActiveFocus());
        QCOMPARE(manager.model().group(group)->edgeExtent, pinnedExtent);
        QVERIFY(manager.setPeekSizePolicy(second, direction, only(direction, 305)));
        QCOMPARE(f.peek(), panel.data());
        QCOMPARE(manager.peekSize(first, direction), across(usual, direction, 350));
        f.dock()->closePeek(); QVERIFY(!f.peek());
        QVERIFY(f.open(second));
        QTRY_COMPARE(sizeOf(f.peek()), across(usual, direction, 305));
        QVERIFY(f.open(first));
        QTRY_COMPARE(sizeOf(f.peek()), across(usual, direction, 350));
        panel = f.peek();
        QVERIFY(manager.resetPeekSize(first, direction));
        QCOMPARE(f.peek(), panel.data()); QCOMPARE(manager.peekSizePolicy(first, direction), PeekSizePolicy{});
        QCOMPARE(manager.peekSize(second, direction), across(usual, direction, 305));
        QTRY_COMPARE(sizeOf(panel), usual);
        QCOMPARE(f.content(first), content.data());
    }

    // The content's resize, inside the panel's layout, may change the model;
    // the new size still applies to the same panel and content.
    void resizeCallbacksMayChangeTheModel()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = f.side(Edge::Left, QStringLiteral("Reentrant resize"));
        const auto pane = manager.model().tab(tab)->activePane;
        QVERIFY(manager.setPeekSizePolicy(tab, Edge::Left, {300, std::nullopt}));
        QVERIFY(f.show());
        QPointer<quick::PeekItem> panel = f.open(tab); QVERIFY(panel);
        const QPointer<Content> content = f.content(tab); QVERIFY(content);
        bool ran = false, activated = false;
        content->resized = [&] {
            if (std::exchange(ran, true)) return;
            activated = manager.focusPane(tab, pane);
        };
        const auto revision = manager.model().revision();
        QVERIFY(manager.setPeekSizePolicy(tab, Edge::Left, {345, std::nullopt}));
        QTRY_VERIFY(ran); QVERIFY(activated);
        QVERIFY(manager.model().revision() >= revision + 2);
        QCOMPARE(f.peek(), panel.data()); QCOMPARE(f.content(tab), content.data());
        QTRY_COMPARE(sizeOf(panel).width(), 345);
        QVERIFY(content->isVisible()); QVERIFY(manager.model().validate());
        content->resized = {};
    }

    void dragsSaveTheAxesTheyMove_data() { edgeRows(); }
    // Every edge of an open panel can be dragged and saves only the length it
    // changes, a corner both. The content and the pinned extent stay, and the
    // size returns with the panel and after a restore.
    void dragsSaveTheAxesTheyMove()
    {
        QFETCH(int, edge); const auto direction = Edge(edge);
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = f.side(direction);
        const auto usual = manager.peekSize(tab, direction);
        QVERIFY(f.show());
        QPointer<quick::PeekItem> panel = f.open(tab); QVERIFY(panel);
        const QPointer<Content> content = f.content(tab); QVERIFY(content);
        QTRY_COMPARE(sizeOf(panel), usual);
        const auto group = manager.model().groupForTab(tab);
        const auto pinnedExtent = manager.model().group(group)->edgeExtent;
        const auto pull = [&](const QString& name, QPoint by) {
            auto* handle = handleOf(panel, name);
            if (!handle) return false;
            drag(f.view(), handle, by);
            return true;
        };
        const auto kept = [&](const char* step) {
            QVERIFY2(f.peek() == panel.data(), step);
            QVERIFY2(f.content(tab) == content.data(), step);
            QVERIFY2(manager.model().group(group)->edgeExtent == pinnedExtent, step);
        };

        const int grow = direction == Edge::Left || direction == Edge::Top ? 1 : -1;
        QVERIFY(pull(innerEdge(direction), horizontal(direction) ? QPoint(grow * 36, 0) : QPoint(0, grow * 36)));
        const auto afterInner = across(usual, direction, extent(usual, direction) + 36);
        QTRY_COMPARE(sizeOf(panel), afterInner);
        QCOMPARE(manager.peekSizePolicy(tab, direction), only(direction, extent(afterInner, direction)));
        kept("inner edge");

        QVERIFY(pull(horizontal(direction) ? QStringLiteral("PeekBottomEdge") : QStringLiteral("PeekRightEdge"),
                     horizontal(direction) ? QPoint(0, -40) : QPoint(-40, 0)));
        const auto afterAlong = afterInner - (horizontal(direction) ? QSize(0, 40) : QSize(40, 0));
        QTRY_COMPARE(sizeOf(panel), afterAlong);
        QCOMPARE(manager.peekSizePolicy(tab, direction), (PeekSizePolicy{afterAlong.width(), afterAlong.height()}));
        kept("along");

        QVERIFY(pull(QStringLiteral("PeekTopLeftCorner"), QPoint(24, 18)));
        const auto afterCorner = afterAlong - QSize(24, 18);
        QTRY_COMPARE(sizeOf(panel), afterCorner);
        QCOMPARE(manager.peekSize(tab, direction), afterCorner);
        kept("corner");

        f.dock()->closePeek();
        QVERIFY(f.open(tab));
        QTRY_COMPARE(sizeOf(f.peek()), afterCorner);
        QCOMPARE(f.content(tab), content.data());

        const auto saved = manager.saveLayout();
        WindowManager restored;
        QVERIFY(restored.restoreLayout(saved));
        QCOMPARE(restored.peekSizePolicy(tab, direction), (PeekSizePolicy{afterCorner.width(), afterCorner.height()}));
    }

    // A double click on an edge brings the usual size back.
    void doubleClickOnAnEdgeResetsTheSize()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = f.side(Edge::Left);
        const auto usual = manager.peekSize(tab, Edge::Left);
        QVERIFY(manager.setPeekSizePolicy(tab, Edge::Left, {usual.width() + 50, usual.height() - 50}));
        QVERIFY(f.show());
        QPointer<quick::PeekItem> panel = f.open(tab); QVERIFY(panel);
        auto* handle = handleOf(panel, QStringLiteral("PeekRightEdge")); QVERIFY(handle);
        QTest::mouseDClick(f.view(), Qt::LeftButton, {}, centre(handle));
        QTRY_COMPARE(sizeOf(panel), usual);
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Left), PeekSizePolicy{});
    }

    void pinnedAndPanelSizesStayApart_data() { axisRows(); }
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
        const auto usual = manager.peekSize(tab, direction);
        QVERIFY(manager.setPeekSizePolicy(tab, direction, only(direction, 360)));
        QCoreApplication::processEvents();
        QCOMPARE(pinned(), pinnedExtent); QCOMPARE(manager.model().group(group)->edgeExtent, 190);
        QVERIFY(manager.pinTab(tab, false));
        auto* panel = f.open(tab); QVERIFY(panel);
        QTRY_COMPARE(sizeOf(panel), across(usual, direction, 360));
        QVERIFY(manager.setPeekSizePolicy(tab, direction, only(direction, 330)));
        QVERIFY(manager.pinTab(tab, true));
        QTRY_VERIFY(dock->group(group) && !dock->peek());
        QTRY_COMPARE(pinned(), pinnedExtent); QCOMPARE(manager.model().group(group)->edgeExtent, 190);
        QCOMPARE(manager.peekSize(tab, direction), across(usual, direction, 330));
        QVERIFY(manager.resetPeekSize(tab, direction));
        QCoreApplication::processEvents();
        QCOMPARE(pinned(), pinnedExtent);
        QVERIFY(manager.pinTab(tab, false));
        panel = f.open(tab); QVERIFY(panel);
        QTRY_COMPARE(sizeOf(panel), usual);
        QCOMPARE(f.content(tab), content.data());
    }

    void largeSizesShowClampedAndStaySaved_data() { axisRows(); }
    // A size larger than the window fills the room beside the bar and stays
    // saved as asked, also while the window shrinks and grows. A drag starts
    // from what is shown and saves only its axis.
    void largeSizesShowClampedAndStaySaved()
    {
        QFETCH(int, edge); const auto direction = Edge(edge);
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = f.side(direction);
        const auto requested = across(manager.peekSize(tab, direction), direction, 2000);
        QVERIFY(manager.setPeekSizePolicy(tab, direction, only(direction, 2000)));
        QVERIFY(f.show());
        QPointer<quick::PeekItem> panel = f.open(tab); QVERIFY(panel);
        auto* dock = f.dock();
        auto* view = f.view();
        QTRY_VERIFY(liesBesideTheBar(dock, direction));
        const int full = extent(sizeOf(panel), direction);
        QCOMPARE(manager.peekSize(tab, direction), requested);
        const auto before = view->size();
        view->resize(before - QSize(120, 70));
        QTRY_COMPARE(extent(sizeOf(panel), direction), full - extent(QSize(120, 70), direction));
        QVERIFY(liesBesideTheBar(dock, direction));
        QCOMPARE(manager.peekSize(tab, direction), requested);
        view->resize(before);
        QTRY_COMPARE(extent(sizeOf(panel), direction), full);
        QCOMPARE(manager.peekSize(tab, direction), requested);
        auto* handle = handleOf(panel, innerEdge(direction)); QVERIFY(handle);
        const int shrink = direction == Edge::Left || direction == Edge::Top ? -1 : 1;
        drag(view, handle, horizontal(direction) ? QPoint(shrink * 30, 0) : QPoint(0, shrink * 30));
        QTRY_COMPARE(extent(manager.peekSize(tab, direction), direction), full - 30);
        const auto policy = manager.peekSizePolicy(tab, direction);
        QVERIFY(horizontal(direction) ? !policy.height : !policy.width);
        QTRY_COMPARE(extent(sizeOf(panel), direction), full - 30);
    }

    void aPulledPanelStaysInsideASmallerWindow_data() { edgeRows(); }
    void aPulledPanelStaysInsideASmallerWindow()
    {
        QFETCH(int, edge); const auto direction = Edge(edge);
        Fixture f;
        const auto tab = f.side(direction);
        QVERIFY(f.show());
        QPointer<quick::PeekItem> panel = f.open(tab); QVERIFY(panel);
        QTRY_VERIFY(liesBesideTheBar(f.dock(), direction));
        auto* view = f.view();
        const auto before = view->size();
        for (const auto& name : {QStringLiteral("PeekRightEdge"), QStringLiteral("PeekBottomEdge")}) {
            auto* handle = handleOf(panel, name);
            if (handle && handle->isVisible()) drag(view, handle, QPoint(200, 200));
        }
        QTRY_VERIFY(liesBesideTheBar(f.dock(), direction));
        const auto pulled = sizeOf(panel);
        view->resize(before - QSize(400, 300));
        QTRY_VERIFY(liesBesideTheBar(f.dock(), direction));
        view->resize(before);
        QTRY_COMPARE(sizeOf(panel), pulled);
    }

    void panelsLieInsideTheWindowBesideTheirBar_data() { edgeRows(); }
    // Of the first tab of a long bar as well as of the last one.
    void panelsLieInsideTheWindowBesideTheirBar()
    {
        QFETCH(int, edge); const auto direction = Edge(edge);
        Fixture f;
        QVector<TabId> tabs;
        for (int index = 0; index < 12; ++index) tabs << f.side(direction, QStringLiteral("Panel %1").arg(index));
        QVERIFY(f.show());
        for (const auto tab : {tabs.first(), tabs.last()}) {
            QVERIFY(f.open(tab));
            QTRY_VERIFY(liesBesideTheBar(f.dock(), direction));
        }
    }

    // Sizes go with the tab to another window and side, are saved and
    // restored, and reset per orientation.
    void sizesMoveAndRestoreWithTheTab()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = f.side(Edge::Left);
        QTRY_VERIFY(f.content(tab));
        const QPointer<Content> content = f.content(tab);
        const auto upright = across(manager.peekSize(tab, Edge::Left), Edge::Left, 340);
        const auto level = across(manager.peekSize(tab, Edge::Bottom), Edge::Bottom, 205);
        QVERIFY(manager.setPeekSizePolicy(tab, Edge::Left, {340, std::nullopt}));
        QVERIFY(manager.setPeekSizePolicy(tab, Edge::Top, {std::nullopt, 205}));
        const auto floating = manager.detachTab(tab); QVERIFY(!floating.isNull());
        QCOMPARE(manager.peekSize(tab, Edge::Left), upright);
        QVERIFY(manager.moveTabToEdge(tab, Edge::Bottom)); QCOMPARE(manager.peekSize(tab, Edge::Bottom), level);
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Left), (PeekSizePolicy{340, std::nullopt}));
        QTRY_COMPARE(f.content(tab), content.data());
        const auto saved = manager.saveLayout();

        WindowManager restored;
        QuickWorkspace workspace(restored);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new Content; });
        QVERIFY(restored.restoreLayout(saved));
        QCOMPARE(restored.peekSize(tab, Edge::Bottom), level);
        QCOMPARE(restored.peekSizePolicy(tab, Edge::Right), (PeekSizePolicy{340, std::nullopt}));
        QCOMPARE(restored.model().group(restored.model().groupForTab(tab))->edge, Edge::Bottom);
        QTRY_VERIFY(workspace.window(floating));
        workspace.window(floating)->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(workspace.window(floating)));
        QVERIFY(restored.activateTab(tab));
        quick::DockSurfaceItem* dock = nullptr;
        QTRY_VERIFY((dock = workspace.window(floating)->contentItem()->findChild<quick::DockSurfaceItem*>()) && dock->peek());
        QTRY_COMPARE(sizeOf(dock->peek()).height(), 205);
        QVERIFY(restored.resetPeekSize(tab, Edge::Bottom));
        QCOMPARE(restored.peekSizePolicy(tab, Edge::Bottom), PeekSizePolicy{});
        QCOMPARE(restored.peekSizePolicy(tab, Edge::Left), (PeekSizePolicy{340, std::nullopt}));
        for (const auto& value : restored.saveLayout().value("model").toObject().value("tabs").toArray()) {
            const auto record = value.toObject();
            if (TabId(record.value("id").toString()) != tab) continue;
            QCOMPARE(record.value("horizontalPeekSize").toObject(), QJsonObject{});
            QCOMPARE(record.value("verticalPeekSize").toObject(), (QJsonObject{{"width", 340}}));
        }
    }

    // A shortcut from the panel's content opens the size dialog with both
    // sizes empty, named as defaults; the keyboard sets both. A width below
    // the minimum is not accepted.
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
        auto* accept = namedItem(dialog->contentItem(), QStringLiteral("DialogAccept"));
        QVERIFY(width && height && accept);
        QTRY_VERIFY(width->hasActiveFocus());
        QCOMPARE(width->property("displayText").toString(), QStringLiteral("默认宽度"));
        QCOMPARE(height->property("displayText").toString(), QStringLiteral("默认高度"));
        for (const char letter : QByteArrayLiteral("90")) QTest::keyClick(dialog, letter);
        QTRY_VERIFY(!accept->isEnabled());
        QTest::keyClick(dialog, Qt::Key_Return);
        QVERIFY(dialogWindow(QStringLiteral("PeekSizeDialog")));
        QTest::keyClick(dialog, Qt::Key_A, Qt::ControlModifier);
        for (const char letter : QByteArrayLiteral("369")) QTest::keyClick(dialog, letter);
        QTest::keyClick(dialog, Qt::Key_Tab);
        QTRY_VERIFY(height->hasActiveFocus());
        QTest::keyClick(dialog, Qt::Key_A, Qt::ControlModifier);
        for (const char letter : QByteArrayLiteral("217")) QTest::keyClick(dialog, letter);
        QTest::keyClick(dialog, Qt::Key_Return);
        QTRY_VERIFY(!dialogWindow(QStringLiteral("PeekSizeDialog")));
        QCOMPARE(manager.peekSize(tab, Edge::Left), QSize(369, 217));
        QTRY_COMPARE(f.peek() ? sizeOf(f.peek()) : QSize(), QSize(369, 217));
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
        const auto usual = f.manager->peekSize(tab, Edge::Top);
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
        else if (action != "destroy") QCOMPARE(f.manager->peekSize(tab, Edge::Top), across(usual, Edge::Top, 185));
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
        QCOMPARE(callbacks, 1); QCOMPARE(saved.width(), 330);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QTRY_VERIFY(!content && !view);
    }

    // Zero in the size command leaves that axis at the usual length. Each
    // orientation keeps its own size.
    void zeroInTheSizeCommandMeansAutomatic()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = f.side(Edge::Left);
        const auto upright = across(manager.peekSize(tab, Edge::Left), Edge::Left, 375);
        const auto level = across(manager.peekSize(tab, Edge::Bottom), Edge::Bottom, 195);
        QVERIFY(f.show());
        QVERIFY(f.open(tab));
        QVERIFY(manager.execute(QStringLiteral("tab.peek.setSize"), {{"width", 375}, {"height", 0}}, f.window));
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Right), (PeekSizePolicy{375, std::nullopt}));
        QTRY_COMPARE(sizeOf(f.peek()), upright);
        QVERIFY(manager.moveTabToEdge(tab, Edge::Bottom));
        QVERIFY(f.open(tab));
        QVERIFY(manager.execute(QStringLiteral("tab.peek.setSize"), {{"width", 0}, {"height", 195}}, f.window));
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Top), (PeekSizePolicy{std::nullopt, 195}));
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Left), (PeekSizePolicy{375, std::nullopt}));
        QTRY_COMPARE(sizeOf(f.peek()), level);
        QVERIFY(manager.execute(QStringLiteral("tab.peek.resetSize"), {}, f.window));
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Bottom), PeekSizePolicy{});
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Left), (PeekSizePolicy{375, std::nullopt}));
    }

    // Prevents cancelling a peek-edge drag via Escape or window deactivation
    // from writing a half-dragged size into the model or closing the panel.
    void cancellingAPeekEdgeDragRestoresTheSizeWithoutSaving()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto tab = f.side(Edge::Left);
        const auto usual = manager.peekSize(tab, Edge::Left);
        QVERIFY(f.show());
        QPointer<quick::PeekItem> panel = f.open(tab); QVERIFY(panel);
        QTRY_COMPARE(sizeOf(panel), usual);

        auto* handle = handleOf(panel, QStringLiteral("PeekRightEdge")); QVERIFY(handle);
        const QPoint start = centre(handle);
        const QPoint dragged = start + QPoint(48, 0);
        QTest::mousePress(f.view(), Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseMove(f.view(), dragged);
        QTRY_COMPARE(sizeOf(panel).width(), usual.width() + 48);
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Left), PeekSizePolicy{});

        // Escape cancels the resize, restores the size, and leaves the panel open.
        QTest::keyClick(f.view(), Qt::Key_Escape);
        QTRY_COMPARE(sizeOf(panel), usual);
        QCOMPARE(f.peek(), panel.data());
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Left), PeekSizePolicy{});
        QTest::mouseMove(f.view(), dragged + QPoint(20, 0));
        QTest::mouseRelease(f.view(), Qt::LeftButton, Qt::NoModifier, dragged + QPoint(20, 0));
        QCOMPARE(sizeOf(panel), usual);
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Left), PeekSizePolicy{});

        // Window deactivation mid-drag also restores the original size without saving.
        handle = handleOf(panel, QStringLiteral("PeekRightEdge")); QVERIFY(handle);
        const QPoint start2 = centre(handle);
        const QPoint dragged2 = start2 + QPoint(44, 0);
        QTest::mousePress(f.view(), Qt::LeftButton, Qt::NoModifier, start2);
        QTest::mouseMove(f.view(), dragged2);
        QTRY_COMPARE(sizeOf(panel).width(), usual.width() + 44);
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Left), PeekSizePolicy{});
        QEvent deactivate(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(f.view(), &deactivate);
        QTRY_COMPARE(sizeOf(panel), usual);
        QCOMPARE(manager.peekSizePolicy(tab, Edge::Left), PeekSizePolicy{});
    }
};

WINDOW_SYSTEM_TEST_MAIN(PeekSizeTest, "peek-size", Gui)
#include "peek_size_test.moc"
