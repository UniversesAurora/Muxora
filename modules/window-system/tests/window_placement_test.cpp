// SPDX-License-Identifier: MIT
// Where windows open, and return to from maximized, minimized, full screen
// and a restart: inside a screen, at their normal size. Placement does not
// depend on the window's kind, so each case takes one.
#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>

#include <QGuiApplication>
#include <QJsonArray>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QSignalSpy>
#include <QTest>

using namespace window_system;

namespace {

WindowId createFixture(WindowManager& manager, bool floating)
{
    const auto root = manager.createWindow();
    const auto target = floating ? manager.createWindow(WindowKind::Floating, {}, root) : root;
    manager.addTab(target, {"Placement", "test.label", {}});
    return target;
}

void useContentFactory(QuickWorkspace& workspace)
{
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
}

QJsonObject windowRecord(const QJsonObject& snapshot, WindowId id)
{
    for (const auto& entry : snapshot.value("windows").toArray()) {
        const auto object = entry.toObject();
        if (WindowId(object.value("id").toString()) == id) return object;
    }
    return {};
}

QRect recordGeometry(const QJsonObject& record)
{
    return {record.value("x").toInt(), record.value("y").toInt(),
            record.value("width").toInt(), record.value("height").toInt()};
}

void replaceRecordGeometry(QJsonObject& snapshot, WindowId id, const QRect& geometry, bool maximized)
{
    auto windows = snapshot.value("windows").toArray();
    for (qsizetype index = 0; index < windows.size(); ++index) {
        auto record = windows.at(index).toObject();
        if (WindowId(record.value("id").toString()) != id) continue;
        record.insert("x", geometry.x()); record.insert("y", geometry.y());
        record.insert("width", geometry.width()); record.insert("height", geometry.height());
        record.insert("maximized", maximized); windows[index] = record;
    }
    snapshot.insert("windows", windows);
}

QRect visibleFixtureGeometry(QScreen* screen, QPoint offset = {})
{
    const auto available = screen->availableGeometry();
    const QSize size(std::min(900, available.width()), std::min(650, available.height()));
    QRect geometry(available.topLeft(), size);
    geometry.moveCenter(available.center() + offset);
    return geometry.intersected(available);
}

} // namespace

class WindowPlacementTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void cleanup() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }
    void newWorkbenchesFitTheirInitialScreen();
    void firstFullscreenHasAVisibleRestorePlacement_data();
    void firstFullscreenHasAVisibleRestorePlacement();
    void movingAndResizingNotifyTheHost();
    void freshManagerRestoresNormalPlacement();
    void aWindowClosedInFullscreenRestoresItsNormalPlacement_data();
    void aWindowClosedInFullscreenRestoresItsNormalPlacement();
    void maximizeStateChangeNotifiesTheHost();
    void maximizedAndMinimizedPreserveNormalPlacement_data();
    void maximizedAndMinimizedPreserveNormalPlacement();
    void partiallyOffscreenSnapshotsBecomeReachable();
    void restoringOverAnExistingMaximizedWindowHonorsNormalState();
    void closingTheLastWindowSavesWhereItJustMoved();
};

// Only the first show fits a new workbench larger than its screen: the
// user's later moves, and hiding it again, are kept.
void WindowPlacementTest::newWorkbenchesFitTheirInitialScreen()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    useContentFactory(workspace);
    const auto area = qApp->primaryScreen()->availableGeometry();
    const auto id = manager.createWindow(WindowKind::Workbench, {"New workbench", area.size() * 2});
    QTRY_VERIFY(workspace.window(id));
    auto* window = workspace.window(id);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QTRY_VERIFY(area.contains(window->frameGeometry()));
    QVERIFY(window->width() <= area.width()); QVERIFY(window->height() <= area.height());
    const auto initial = window->geometry();
    window->setPosition(initial.topLeft() - QPoint(40, 40));
    QTRY_COMPARE(window->position(), initial.topLeft() - QPoint(40, 40));
    const auto moved = window->geometry(); window->hide(); manager.showWindow(id);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QTRY_COMPARE(window->geometry(), moved);
}

void WindowPlacementTest::firstFullscreenHasAVisibleRestorePlacement_data()
{
    QTest::addColumn<int>("modeValue"); QTest::addColumn<bool>("zen");
    QTest::newRow("window") << int(ViewMode::WindowFullscreen) << false;
    QTest::newRow("group-zen") << int(ViewMode::GroupFullscreen) << true;
}

// A new workbench too large for its screen, full screen before it first
// shows, returns to a rectangle inside the screen.
void WindowPlacementTest::firstFullscreenHasAVisibleRestorePlacement()
{
    QFETCH(int, modeValue); QFETCH(bool, zen);
    WindowManager manager;
    QuickWorkspace workspace(manager);
    useContentFactory(workspace);
    const auto mode = ViewMode(modeValue);
    auto behavior = manager.behavior(); behavior.zenFullscreenMode = mode; manager.setBehavior(behavior);
    const auto area = qApp->primaryScreen()->availableGeometry();
    const auto id = manager.createWindow(WindowKind::Workbench, {"Placement", area.size() * 2});
    manager.addTab(id, {"Placement", "test.label", {}});
    QVERIFY(!workspace.window(id));
    QVERIFY(zen ? manager.setZenMode(id, true) : manager.setViewMode(id, mode));
    QTRY_VERIFY(workspace.window(id));
    auto* window = workspace.window(id);
    QVERIFY(QTest::qWaitForWindowExposed(window)); QTRY_VERIFY(window->windowStates() & Qt::WindowFullScreen);
    QCOMPARE(manager.viewMode(id), mode); QCOMPARE(manager.zenMode(id), zen);
    QVERIFY(manager.setViewMode(id, ViewMode::Normal));
    QTRY_VERIFY(!(window->windowStates() & Qt::WindowFullScreen)); QTRY_VERIFY(area.contains(window->frameGeometry()));
    QVERIFY(area.contains(recordGeometry(windowRecord(manager.saveLayout(), id))));
}

// The host hears of each new place once the window rests there, and nothing
// when it did not change.
void WindowPlacementTest::movingAndResizingNotifyTheHost()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    useContentFactory(workspace);
    const auto id = createFixture(manager, true);
    QRect saved;
    connect(&manager, &WindowManager::layoutChanged, this, [&] { saved = recordGeometry(windowRecord(manager.saveLayout(), id)); });
    QTRY_VERIFY(workspace.window(id));
    auto* window = workspace.window(id);
    const auto first = visibleFixtureGeometry(qApp->primaryScreen());
    window->setGeometry(first); manager.showWindow(id);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QTRY_COMPARE(saved, first);
    const QRect moved(first.topLeft() + QPoint(21, 17), first.size());
    window->setPosition(moved.topLeft());
    QTRY_COMPARE(saved, moved);
    const QRect resized(moved.topLeft(), first.size() - QSize(31, 23));
    window->resize(resized.size());
    QTRY_COMPARE(saved, resized);
    QSignalSpy changed(&manager, &WindowManager::layoutChanged);
    window->setGeometry(resized);
    // Longer than a window has to rest before it tells its place.
    QTest::qWait(200);
    QCOMPARE(changed.size(), 0);
}

void WindowPlacementTest::freshManagerRestoresNormalPlacement()
{
    WindowManager original;
    QuickWorkspace originalWorkspace(original);
    useContentFactory(originalWorkspace);
    const auto id = createFixture(original, false);
    QTRY_VERIFY(originalWorkspace.window(id));
    auto* window = originalWorkspace.window(id); QVERIFY(window);
    const auto expected = visibleFixtureGeometry(qApp->primaryScreen());
    window->setGeometry(expected); original.showWindow(id);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QTRY_COMPARE(window->geometry(), expected);
    const auto snapshot = original.saveLayout();
    originalWorkspace.window(id)->hide();
    WindowManager restored;
    QuickWorkspace restoredWorkspace(restored);
    useContentFactory(restoredWorkspace);

    QVERIFY(restored.restoreLayout(snapshot));
    QTRY_VERIFY(restoredWorkspace.window(id));
    auto* result = restoredWorkspace.window(id); QVERIFY(result);
    QVERIFY(QTest::qWaitForWindowExposed(result));
    QTRY_COMPARE(result->geometry(), expected);
    QVERIFY(!result->windowStates().testFlag(Qt::WindowMaximized));
    QCOMPARE(restored.model().window(id)->kind, original.model().window(id)->kind);
    QCOMPARE(recordGeometry(windowRecord(restored.saveLayout(), id)), expected);
}

void WindowPlacementTest::aWindowClosedInFullscreenRestoresItsNormalPlacement_data()
{
    QTest::addColumn<bool>("maximized");
    QTest::newRow("normal") << false; QTest::newRow("maximized") << true;
}

// Full screen and zen are not saved: the layout has the place, and the
// maximized state, the window had before them.
void WindowPlacementTest::aWindowClosedInFullscreenRestoresItsNormalPlacement()
{
    QFETCH(bool, maximized);
    WindowManager original;
    QuickWorkspace originalWorkspace(original);
    useContentFactory(originalWorkspace);
    const auto id = createFixture(original, false);
    QTRY_VERIFY(originalWorkspace.window(id));
    auto* window = originalWorkspace.window(id);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto normal = visibleFixtureGeometry(qApp->primaryScreen());
    window->setGeometry(normal); QTRY_COMPARE(window->geometry(), normal);
    if (maximized) { window->showMaximized(); QTRY_VERIFY(window->windowStates().testFlag(Qt::WindowMaximized)); }
    QVERIFY(original.setViewMode(id, ViewMode::WindowFullscreen));
    QVERIFY(original.setZenMode(id, true));
    QTRY_VERIFY(window->windowStates().testFlag(Qt::WindowFullScreen));
    const auto snapshot = original.saveLayout();
    QCOMPARE(recordGeometry(windowRecord(snapshot, id)), normal);
    QCOMPARE(windowRecord(snapshot, id).value("maximized").toBool(), maximized);
    window->hide();
    WindowManager restored;
    QuickWorkspace restoredWorkspace(restored);
    useContentFactory(restoredWorkspace);
    QVERIFY(restored.restoreLayout(snapshot));
    QCOMPARE(restored.viewMode(id), ViewMode::Normal); QVERIFY(!restored.zenMode(id));
    QTRY_VERIFY(restoredWorkspace.window(id));
    auto* result = restoredWorkspace.window(id);
    QVERIFY(QTest::qWaitForWindowExposed(result));
    QVERIFY(!result->windowStates().testFlag(Qt::WindowFullScreen));
    QTRY_COMPARE(result->windowStates().testFlag(Qt::WindowMaximized), maximized);
    if (!maximized) QTRY_COMPARE(result->geometry(), normal);
    QCOMPARE(recordGeometry(windowRecord(restored.saveLayout(), id)), normal);
}

void WindowPlacementTest::maximizedAndMinimizedPreserveNormalPlacement_data()
{
    QTest::addColumn<bool>("floating");
    QTest::addColumn<bool>("maximized");
    QTest::newRow("normal-floating-minimized") << true << false;
    QTest::newRow("maximized-workbench-minimized") << false << true;
}

void WindowPlacementTest::maximizeStateChangeNotifiesTheHost()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    useContentFactory(workspace);
    const auto id = createFixture(manager, false);
    QJsonObject saved;
    connect(&manager, &WindowManager::layoutChanged, this, [&] { saved = windowRecord(manager.saveLayout(), id); });
    QTRY_VERIFY(workspace.window(id));
    auto* window = workspace.window(id);
    const auto normal = visibleFixtureGeometry(qApp->primaryScreen());
    window->setGeometry(normal);
    manager.showWindow(id); QVERIFY(QTest::qWaitForWindowExposed(window));
    // The notice of its first place would hide a missing one below.
    QTRY_COMPARE(recordGeometry(saved), normal);
    QVERIFY(!saved.value("maximized").toBool());
    window->showMaximized();
    QTRY_VERIFY(saved.value("maximized").toBool());
    window->showNormal();
    QTRY_VERIFY(!saved.value("maximized").toBool());
}

void WindowPlacementTest::maximizedAndMinimizedPreserveNormalPlacement()
{
    QFETCH(bool, floating); QFETCH(bool, maximized);
    WindowManager original;
    QuickWorkspace originalWorkspace(original);
    useContentFactory(originalWorkspace);
    const auto id = createFixture(original, floating);
    QTRY_VERIFY(originalWorkspace.window(id));
    auto* window = originalWorkspace.window(id);
    const auto expected = visibleFixtureGeometry(qApp->primaryScreen());
    window->setGeometry(expected); original.showWindow(id);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QTRY_COMPARE(window->geometry(), expected);
    if (maximized) {
        window->showMaximized(); QTRY_VERIFY(window->windowStates().testFlag(Qt::WindowMaximized));
        QTRY_COMPARE(recordGeometry(windowRecord(original.saveLayout(), id)), expected);
        QVERIFY(windowRecord(original.saveLayout(), id).value("maximized").toBool());
    }
    window->showMinimized(); QTRY_VERIFY(window->windowStates().testFlag(Qt::WindowMinimized));
    const auto snapshot = original.saveLayout();
    QCOMPARE(recordGeometry(windowRecord(snapshot, id)), expected);
    QCOMPARE(windowRecord(snapshot, id).value("maximized").toBool(), maximized);
    window->hide();
    WindowManager restored;
    QuickWorkspace restoredWorkspace(restored);
    useContentFactory(restoredWorkspace);
    QVERIFY(restored.restoreLayout(snapshot));
    QTRY_VERIFY(restoredWorkspace.window(id));
    auto* result = restoredWorkspace.window(id);
    QVERIFY(QTest::qWaitForWindowExposed(result));
    QTRY_COMPARE(result->windowStates().testFlag(Qt::WindowMaximized), maximized);
    QVERIFY(!result->windowStates().testFlag(Qt::WindowMinimized));
    QCOMPARE(recordGeometry(windowRecord(restored.saveLayout(), id)), expected);
    result->showNormal();
    QTRY_COMPARE(result->geometry(), expected);
}

void WindowPlacementTest::partiallyOffscreenSnapshotsBecomeReachable()
{
    WindowManager manager;
    QuickWorkspace managerWorkspace(manager);
    useContentFactory(managerWorkspace);
    const auto id = createFixture(manager, false);
    QCoreApplication::sendPostedEvents(&managerWorkspace, QEvent::MetaCall);
    auto snapshot = manager.saveLayout();
    const auto available = qApp->primaryScreen()->availableGeometry();
    const QRect outside(available.right() - 20, available.bottom() - 20, 900, 650);
    replaceRecordGeometry(snapshot, id, outside, false);
    QVERIFY(manager.restoreLayout(snapshot));
    QTRY_VERIFY(managerWorkspace.window(id));
    auto* window = managerWorkspace.window(id); QVERIFY(window);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QRegion desktop;
    for (const auto* screen : qApp->screens()) desktop += screen->availableGeometry();
    QTRY_VERIFY(QRegion(window->geometry()).subtracted(desktop).isEmpty());
    QVERIFY(window->geometry() != outside);
    QCOMPARE(recordGeometry(windowRecord(manager.saveLayout(), id)), window->geometry());
}

void WindowPlacementTest::restoringOverAnExistingMaximizedWindowHonorsNormalState()
{
    WindowManager manager;
    QuickWorkspace managerWorkspace(manager);
    useContentFactory(managerWorkspace);
    const auto id = createFixture(manager, true);
    QTRY_VERIFY(managerWorkspace.window(id));
    auto* window = managerWorkspace.window(id); QVERIFY(window);
    const auto expected = visibleFixtureGeometry(qApp->primaryScreen());
    window->setGeometry(expected); manager.showWindow(id);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto normal = manager.saveLayout();
    window->showMaximized(); QTRY_VERIFY(window->windowStates().testFlag(Qt::WindowMaximized));
    QVERIFY(manager.restoreLayout(normal));
    QCOMPARE(managerWorkspace.window(id), window);
    QTRY_VERIFY(!window->windowStates().testFlag(Qt::WindowMaximized));
    QTRY_COMPARE(window->geometry(), expected);
    QCOMPARE(recordGeometry(windowRecord(manager.saveLayout(), id)), expected);
}

void WindowPlacementTest::closingTheLastWindowSavesWhereItJustMoved()
{
    WindowManager manager;
    QuickWorkspace managerWorkspace(manager);
    useContentFactory(managerWorkspace);
    const auto id = manager.createWindow();
    manager.addTab(id, {"one", "label", {}});
    QTRY_VERIFY(managerWorkspace.window(id));
    auto* window = managerWorkspace.window(id);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QJsonObject saved;
    connect(&manager, &WindowManager::lastWindowAboutToClose, this, [&] { saved = manager.saveLayout(); });
    window->setGeometry(100, 120, 640, 480);
    QVERIFY(manager.requestCloseWindow(id));
    QCOMPARE(recordGeometry(windowRecord(saved, id)), QRect(100, 120, 640, 480));
}

QTEST_MAIN(WindowPlacementTest)
#include "window_placement_test.moc"
