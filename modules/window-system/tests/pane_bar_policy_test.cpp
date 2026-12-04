// SPDX-License-Identifier: MIT
// Tab and pane bars on a Quick workbench, beyond the sharing, ownership and
// extraction cases in quick-workspace-content: tab bars around every pane
// and missing pane bars taking no room, policy changes keeping the bars,
// their focus and the split, a bar replaced from its own input, and a
// restored layout keeping the policies. Invalid policy calls change
// nothing.
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QMouseEvent>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>
#include <functional>
#include <memory>

using namespace window_system;

namespace {
class Bar final : public QQuickItem {
public:
    Bar() { setImplicitHeight(24); setAcceptedMouseButtons(Qt::LeftButton); }
    std::function<void()> pressed;
protected:
    void mousePressEvent(QMouseEvent* event) override { event->accept(); if (pressed) pressed(); }
};

QRectF area(const QQuickItem* item) { return item->mapRectToScene(item->boundingRect()); }

// A Quick workbench whose content items stay with their panes.
struct Fixture {
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>(WindowManager::Presentation::External);
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(*manager);
    Fixture() { workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; }); }
    ~Fixture() { workspace.reset(); }
    QQuickWindow* show(WindowId window) const
    {
        QQuickWindow* view = nullptr;
        if (!QTest::qWaitFor([&] { return (view = workspace->window(window)); })) return nullptr;
        view->requestActivate();
        return QTest::qWaitForWindowActive(view) ? view : nullptr;
    }
    QQuickItem* content(PaneId pane) const { return workspace->content(pane); }
    // Runs the sync the last changes requested.
    void sync() const { QCoreApplication::sendPostedEvents(workspace.get(), QEvent::MetaCall); }
};
} // namespace

class PaneBarPolicyTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void cleanup() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }
    void tabBarsFrameThePanesAndMissingPaneBarsTakeNoRoom();
    void changingPolicyKeepsTheBarsTheirFocusAndTheSplit();
    void replacingABarHidesItAndReleasesItAfterItsInput_data();
    void replacingABarHidesItAndReleasesItAfterItsInput();
    void aRestoredLayoutKeepsThePoliciesAndTakesNewBars();
    void invalidCallsLeaveThePoliciesUnchanged();
};

// With per-pane bars, the tab's own bars show once, above and below all
// its panes. A pane bar takes exactly its height from its pane, and a pane
// without one gives none.
void PaneBarPolicyTest::tabBarsFrameThePanesAndMissingPaneBarsTakeNoRoom()
{
    Fixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, {QStringLiteral("Fallback")});
    const auto first = manager.model().tab(tab)->activePane;
    const auto second = manager.splitPane(tab, first, Placement::Bottom);
    QVERIFY(manager.setTabTopBarSharing(tab, PaneBarSharing::PerPane));
    QVERIFY(manager.setTabBottomBarSharing(tab, PaneBarSharing::PerPane));
    QTRY_VERIFY(f.content(second));
    QVERIFY(f.show(window));
    QPointer<QQuickItem> tabTop = new Bar, tabBottom = new Bar;
    QVERIFY(f.workspace->setTabBar(tab, tabTop, true));
    QVERIFY(f.workspace->setTabBar(tab, tabBottom, false));
    auto* upper = f.content(first);
    auto* lower = f.content(second);
    QTRY_VERIFY(tabTop->isVisible() && tabBottom->isVisible());
    QTRY_VERIFY(area(tabTop).bottom() <= area(upper).top() && area(tabBottom).top() >= area(lower).bottom());
    const auto plain = std::pair(area(upper), area(lower));
    QPointer<QQuickItem> firstTop = new Bar, secondBottom = new Bar;
    QVERIFY(f.workspace->setPaneBar(first, firstTop, true));
    QVERIFY(f.workspace->setPaneBar(second, secondBottom, false));
    QTRY_VERIFY(firstTop->isVisible() && secondBottom->isVisible());
    QTRY_COMPARE(area(upper).top(), plain.first.top() + area(firstTop).height());
    QCOMPARE(area(upper).bottom(), plain.first.bottom());
    QCOMPARE(area(lower).top(), plain.second.top());
    QCOMPARE(area(lower).bottom(), plain.second.bottom() - area(secondBottom).height());
    QVERIFY(area(tabTop).bottom() <= area(firstTop).top());
    QVERIFY(area(tabBottom).top() >= area(secondBottom).bottom());
    QVERIFY(f.workspace->setPaneBar(first, nullptr, true));
    QVERIFY(f.workspace->setPaneBar(second, nullptr, false));
    QTRY_VERIFY(!firstTop && !secondBottom);
    QTRY_COMPARE(std::pair(area(upper), area(lower)), plain);
    QVERIFY(tabTop->isVisible() && tabBottom->isVisible());
    QVERIFY(f.workspace->setTabBar(tab, nullptr, true));
    QVERIFY(f.workspace->setTabBar(tab, nullptr, false));
    QTRY_VERIFY(area(upper).top() < plain.first.top() && area(lower).bottom() > plain.second.bottom());
}

// Switching the policies back and forth keeps the bars, the text field's
// text, caret and focus, the contents and the split; setting the current
// policy again moves nothing.
void PaneBarPolicyTest::changingPolicyKeepsTheBarsTheirFocusAndTheSplit()
{
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData("import QtQuick; TextInput { text: 'retain text' }", QUrl());
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    Fixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, {QStringLiteral("Focus")});
    const auto first = manager.model().tab(tab)->activePane;
    const auto second = manager.splitPane(tab, first, Placement::Right);
    QTRY_VERIFY(f.content(second));
    const QPointer<QQuickItem> firstContent = f.content(first), secondContent = f.content(second);
    QPointer<QQuickItem> firstTop = qobject_cast<QQuickItem*>(component.create());
    QPointer<QQuickItem> secondTop = new Bar, firstBottom = new Bar;
    QVERIFY(f.workspace->setPaneBar(first, firstTop, true));
    QVERIFY(f.workspace->setPaneBar(second, secondTop, true));
    QVERIFY(f.workspace->setPaneBar(first, firstBottom, false));
    QVERIFY(f.show(window));
    QVERIFY(manager.focusPane(tab, first));
    QTRY_VERIFY(firstTop->isVisible());
    firstTop->forceActiveFocus(Qt::MouseFocusReason);
    QTRY_VERIFY(firstTop->hasActiveFocus());
    firstTop->setProperty("cursorPosition", 4);
    const auto tree = manager.model().tab(tab)->panes;
    QSignalSpy changes(f.manager.get(), &WindowManager::layoutChanged);
    for (int iteration = 0; iteration < 6; ++iteration) {
        const bool perPane = iteration % 2 == 0;
        const auto policy = perPane ? PaneBarSharing::PerPane : PaneBarSharing::Shared;
        QVERIFY(manager.setTabTopBarSharing(tab, policy));
        QVERIFY(manager.setTabBottomBarSharing(tab, policy));
        f.sync();
        QVERIFY(firstTop && secondTop && firstBottom);
        QCOMPARE(f.content(first), firstContent.data()); QCOMPARE(f.content(second), secondContent.data());
        QCOMPARE(manager.model().tab(tab)->panes, tree);
        QCOMPARE(manager.model().tab(tab)->activePane, first);
        QTRY_VERIFY(firstTop->isVisible() && firstBottom->isVisible());
        QTRY_COMPARE(secondTop->isVisible(), perPane);
        QCOMPARE(firstTop->property("text").toString(), QStringLiteral("retain text"));
        QCOMPARE(firstTop->property("cursorPosition").toInt(), 4);
        QVERIFY(firstTop->hasActiveFocus());
    }
    QVERIFY(changes.count() >= 12);
    auto* parent = firstTop->parentItem();
    QVERIFY(manager.setTabTopBarSharing(tab, PaneBarSharing::Shared));
    f.sync();
    QCOMPARE(firstTop->parentItem(), parent);
    QVERIFY(firstTop->hasActiveFocus());
}

void PaneBarPolicyTest::replacingABarHidesItAndReleasesItAfterItsInput_data()
{
    QTest::addColumn<bool>("top");
    QTest::newRow("top") << true;
    QTest::newRow("bottom") << false;
}

// A replaced bar hides at once and goes later; one replaced from its own
// press stays alive until the press returns.
void PaneBarPolicyTest::replacingABarHidesItAndReleasesItAfterItsInput()
{
    QFETCH(bool, top);
    Fixture f;
    const auto window = f.manager->createWindow();
    const auto tab = f.manager->addTab(window, {QStringLiteral("Bars")});
    auto* view = f.show(window); QVERIFY(view);
    const auto set = [&](QQuickItem* bar) { return f.workspace->setTabBar(tab, bar, top); };
    QPointer<Bar> first = new Bar;
    QVERIFY(set(first));
    QTRY_VERIFY(first->isVisible());
    QPointer<Bar> second = new Bar;
    QVERIFY(set(second));
    QVERIFY(first); QVERIFY(!first->isVisible());
    QTRY_VERIFY(!first);
    QTRY_VERIFY(second->isVisible());
    QPointer<QQuickItem> third;
    bool aliveDuringPress = false;
    second->pressed = [&] {
        third = new Bar;
        aliveDuringPress = set(third) && second;
    };
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, area(second).center().toPoint());
    QVERIFY(aliveDuringPress); QVERIFY(third);
    QTRY_VERIFY(!second);
    QTRY_VERIFY(third->isVisible());
    QVERIFY(set(nullptr));
    QTRY_VERIFY(!third);
}

// A restored layout gives the content factory each tab's bar policies and
// keeps them; bars set after the restore show in their panes.
void PaneBarPolicyTest::aRestoredLayoutKeepsThePoliciesAndTakesNewBars()
{
    Fixture original;
    const auto window = original.manager->createWindow();
    const auto tab = original.manager->addTab(window, {QStringLiteral("Persist"), QStringLiteral("test.editor"), {}});
    const auto first = original.manager->model().tab(tab)->activePane;
    const auto second = original.manager->splitPane(tab, first, Placement::Right);
    QVERIFY(original.manager->setTabTopBarSharing(tab, PaneBarSharing::PerPane));
    const auto snapshot = original.manager->saveLayout();
    Fixture restored;
    int creations = 0;
    restored.workspace->setContentFactory([&](const TabOptions& options, PaneId) -> QQuickItem* {
        ++creations;
        if (options.topBarSharing != PaneBarSharing::PerPane || options.bottomBarSharing != PaneBarSharing::Shared) return nullptr;
        return new QQuickItem;
    });
    QVERIFY(restored.manager->restoreLayout(snapshot).ok);
    QCOMPARE(creations, 2);
    QCOMPARE(restored.manager->tabOptions(tab).topBarSharing, PaneBarSharing::PerPane);
    QCOMPARE(restored.manager->tabOptions(tab).bottomBarSharing, PaneBarSharing::Shared);
    QVERIFY(restored.show(window));
    QPointer<QQuickItem> bar = new Bar;
    QVERIFY(restored.workspace->setPaneBar(second, bar, true));
    QTRY_VERIFY(bar->isVisible());
    const auto content = area(restored.content(second));
    QVERIFY(area(bar).bottom() <= content.top());
    QVERIFY(area(bar).left() >= content.left() - 1 && area(bar).right() <= content.right() + 1);
}

void PaneBarPolicyTest::invalidCallsLeaveThePoliciesUnchanged()
{
    WindowManager manager(WindowManager::Presentation::External);
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, {QStringLiteral("invalid"), {}, {}});
    const auto snapshot = manager.saveLayout();
    QVERIFY(!manager.setTabTopBarSharing(QUuid::createUuid(), PaneBarSharing::PerPane));
    QVERIFY(!manager.setTabBottomBarSharing(QUuid::createUuid(), PaneBarSharing::PerPane));
    QVERIFY(!manager.setTabTopBarSharing(tab, static_cast<PaneBarSharing>(-1)));
    QVERIFY(!manager.setTabBottomBarSharing(tab, static_cast<PaneBarSharing>(42)));
    QCOMPARE(manager.tabOptions(tab).topBarSharing, PaneBarSharing::Shared);
    QCOMPARE(manager.tabOptions(tab).bottomBarSharing, PaneBarSharing::Shared);
    QCOMPARE(manager.saveLayout(), snapshot);
}

QTEST_MAIN(PaneBarPolicyTest)
#include "pane_bar_policy_test.moc"
