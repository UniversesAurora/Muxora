// SPDX-License-Identifier: MIT
// Closing tabs, panes, groups of tabs, windows and the whole workspace, as
// the manager decides it, without windows. Dimensions: what is closed, the
// host's answer, what its callbacks change meanwhile, and who destroys the
// manager. That windows and content go is in quick-workspace.
#include "fake_window_presenter.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QPointer>
#include <QSet>
#include <QSignalSpy>
#include <QTest>
#include "support/test_main.hpp"
#include <memory>

using namespace window_system;

namespace {
QSet<QUuid> asSet(const QVector<QUuid>& ids) { return {ids.cbegin(), ids.cend()}; }
TabId add(WindowManager& manager, WindowId window, const QString& title)
{
    return manager.addTab(window, {title, QStringLiteral("test"), {}});
}
} // namespace

class ClosingTest final : public QObject {
    Q_OBJECT
private slots:
    // A window closes with the floating windows of its family, after one
    // question about all their tabs; a floating window closes alone.
    void aWindowAsksOnceForItsWholeFamily()
    {
        WindowManager manager;
        const auto root = manager.createWindow();
        const auto rootTab = add(manager, root, "Root");
        const auto floatingTab = add(manager, root, "Float");
        const auto secondTab = add(manager, root, "Second float");
        const auto floating = manager.detachTab(floatingTab);
        const auto second = manager.detachTab(secondTab);
        QVector<QVector<TabId>> asked;
        bool answer = false;
        manager.setCloseGuard([&](const QVector<TabId>& tabs) { asked.append(tabs); return answer; });
        const auto before = manager.model().toJson();
        QVERIFY(!manager.requestCloseWindow(root));
        QCOMPARE(asked.size(), 1);
        QCOMPARE(asSet(asked.first()), (QSet<QUuid>{rootTab, floatingTab, secondTab}));
        QCOMPARE(manager.model().toJson(), before);
        answer = true;
        QVERIFY(manager.requestCloseWindow(second));
        QCOMPARE(asked.last(), QVector<TabId>{secondTab});
        QVERIFY(manager.model().tab(rootTab) && manager.model().window(floating) && !manager.model().tab(secondTab));
        QVERIFY(manager.requestCloseWindow(root));
        QVERIFY(manager.model().windows().isEmpty());
    }

    // The program ends with its last workbench, so what is open besides has to
    // be asked about too, and the next start knows nothing of it.
    void theLastWorkbenchTakesIndependentWindowsWithIt()
    {
        WindowManager manager;
        const auto first = manager.createWindow(), second = manager.createWindow();
        const auto firstTab = add(manager, first, "First");
        add(manager, second, "Second");
        const auto independent = manager.createWindow(WindowKind::Floating, {.independent = true});
        const auto tab = add(manager, independent, "Independent");
        QVector<QVector<TabId>> asked;
        manager.setCloseGuard([&](const QVector<TabId>& tabs) { asked.append(tabs); return true; });
        QJsonObject saved;
        connect(&manager, &WindowManager::lastWindowAboutToClose, &manager, [&] { saved = manager.saveLayout(); });
        QVERIFY(manager.requestCloseWindow(second));
        QVERIFY(manager.model().window(independent) && saved.isEmpty());
        QVERIFY(manager.requestCloseWindow(first));
        QCOMPARE(asSet(asked.last()), (QSet<QUuid>{firstTab, tab}));
        QVERIFY(manager.model().windows().isEmpty());
        QVERIFY(manager.restoreLayout(saved));
        QCOMPARE(manager.model().windowOrder(), QVector<WindowId>{first});
    }

    // A guard that asks the user refuses first and repeats the request later.
    void aRefusedCloseCanBeRepeated_data()
    {
        QTest::addColumn<QString>("request");
        for (const char* request : {"tab", "pane", "tabs", "window", "all"}) QTest::newRow(request) << QString(request);
    }
    void aRefusedCloseCanBeRepeated()
    {
        QFETCH(QString, request);
        WindowManager manager;
        const auto window = manager.createWindow();
        const auto first = add(manager, window, "First"), second = add(manager, window, "Second");
        add(manager, manager.createWindow(), "Other");
        const auto pane = manager.splitPane(first, manager.model().panes(first).first(), Placement::Right);
        const auto otherPane = manager.model().panes(first).first();
        const auto secondPane = manager.model().panes(second).first();
        WindowManager::PendingClose pending;
        bool answer = false;
        manager.setCloseGuard([&](const QVector<TabId>&) { pending = manager.pendingClose(); return answer; });
        const auto before = manager.model().toJson();
        if (request == "tab") QVERIFY(!manager.closeTab(first));
        if (request == "pane") QVERIFY(!manager.closePane(first, pane));
        if (request == "tabs") QVERIFY(!manager.closeTabs({first, second}));
        if (request == "window") QVERIFY(!manager.requestCloseWindow(window));
        if (request == "all") QVERIFY(!manager.requestCloseAllWindows());
        QCOMPARE(manager.model().toJson(), before);
        QVERIFY(!manager.pendingClose().repeat);
        QCOMPARE(pending.panes.contains(otherPane), request != "pane");
        QVERIFY(pending.panes.contains(pane));
        QCOMPARE(pending.panes.contains(secondPane), request != "tab" && request != "pane");
        answer = true;
        const auto repeat = pending.repeat;
        QVERIFY(repeat);
        repeat();
        const auto& model = manager.model();
        QCOMPARE(model.panes(first).size(), request == "pane" ? 1 : 0);
        QCOMPARE(!model.tab(second), request != "tab" && request != "pane");
        QCOMPARE(model.windows().size(), request == "all" ? 0 : request == "window" ? 1 : 2);
    }

    void contentAddedDuringTheQuestionKeepsTheWindow_data()
    {
        QTest::addColumn<bool>("newFloatingWindow");
        QTest::newRow("new-tab") << false;
        QTest::newRow("new-family-window") << true;
    }
    void contentAddedDuringTheQuestionKeepsTheWindow()
    {
        QFETCH(bool, newFloatingWindow);
        WindowManager manager;
        const auto root = manager.createWindow();
        const auto original = add(manager, root, "Original");
        TabId added;
        QVector<TabId> approved;
        manager.setCloseGuard([&](const QVector<TabId>& tabs) {
            approved = tabs;
            added = add(manager, newFloatingWindow ? manager.createWindow(WindowKind::Floating, {}, root) : root, "Added");
            return true;
        });
        QVERIFY(!manager.requestCloseWindow(root));
        QCOMPARE(approved, QVector<TabId>{original});
        QVERIFY(manager.model().tab(original) && manager.model().tab(added));
        QVERIFY(manager.model().validate().ok);
        manager.setCloseGuard({});
        QVERIFY(manager.requestCloseWindow(root));
        QVERIFY(manager.model().windows().isEmpty());
    }

    void aPaneAddedDuringTheQuestionKeepsTheTab_data()
    {
        QTest::addColumn<bool>("closeOnePane");
        QTest::newRow("close-tab") << false;
        QTest::newRow("close-pane") << true;
    }
    void aPaneAddedDuringTheQuestionKeepsTheTab()
    {
        QFETCH(bool, closeOnePane);
        WindowManager manager;
        const auto tab = add(manager, manager.createWindow(), "Original");
        const auto pane = manager.model().tab(tab)->activePane;
        if (closeOnePane) QVERIFY(!manager.splitPane(tab, pane, Placement::Right).isNull());
        auto expected = asSet(manager.model().panes(tab));
        manager.setCloseGuard([&](const QVector<TabId>&) {
            expected.insert(manager.splitPane(tab, pane, Placement::Bottom));
            return true;
        });
        QVERIFY(!(closeOnePane ? manager.closePane(tab, pane) : manager.closeTab(tab)));
        QCOMPARE(asSet(manager.model().panes(tab)), expected);
        QVERIFY(manager.model().validate().ok);
    }

    // Closing again from the question, even after dropping the guard, does
    // nothing until the first question is answered.
    void closingFromTheQuestionDoesNothing_data()
    {
        QTest::addColumn<bool>("all");
        QTest::newRow("window") << false;
        QTest::newRow("all") << true;
    }
    void closingFromTheQuestionDoesNothing()
    {
        QFETCH(bool, all);
        WindowManager manager;
        const auto root = manager.createWindow(), empty = manager.createWindow();
        const auto tab = add(manager, root, "Retained");
        const auto pane = manager.model().tab(tab)->activePane;
        int asked = 0;
        QVector<bool> nested;
        manager.setCloseGuard([&](const QVector<TabId>&) {
            ++asked;
            manager.setCloseGuard({});
            nested = {manager.requestCloseAllWindows(), manager.requestCloseWindow(root), manager.closeTab(tab),
                      manager.closeTabs({tab}), manager.closePane(tab, pane), all && manager.requestCloseWindow(empty)};
            return false;
        });
        const auto close = [&] { return all ? manager.requestCloseAllWindows() : manager.requestCloseWindow(root); };
        const auto before = manager.model().toJson();
        QVERIFY(!close());
        QCOMPARE(asked, 1);
        QCOMPARE(nested, QVector<bool>(6, false));
        QCOMPARE(manager.model().toJson(), before);
        QVERIFY(close());
    }

    void anUnknownPaneCannotCloseItsTab()
    {
        WindowManager manager;
        const auto tab = add(manager, manager.createWindow(), "Retained");
        QVERIFY(!manager.closePane(tab, QUuid::createUuid()));
        QVERIFY(manager.model().tab(tab));
    }

    // Closing empty windows spares one whose floating windows hold tabs, and
    // takes it with the last of them.
    void anEmptyWindowStaysWhileItsFamilyHasTabs()
    {
        WindowManager manager;
        const auto root = manager.createWindow();
        const auto tab = add(manager, root, "Only");
        auto behavior = manager.behavior(); behavior.closeEmptyWorkbench = true; manager.setBehavior(behavior);
        const auto floating = manager.detachTab(tab);
        QCoreApplication::processEvents();
        QVERIFY(manager.model().window(root) && manager.model().window(floating));
        QVERIFY(manager.model().orderedTabs(root).isEmpty());
        QVERIFY(manager.requestCloseWindow(floating));
        QTRY_VERIFY(manager.model().windows().isEmpty());
    }

    void closingSeveralTabsStaysInTheirGroup_data()
    {
        QTest::addColumn<QString>("scope"); QTest::addColumn<QVector<int>>("surviving");
        QTest::newRow("left") << QStringLiteral("left") << QVector<int>{1, 2, 3};
        QTest::newRow("right") << QStringLiteral("right") << QVector<int>{0, 1};
        QTest::newRow("others") << QStringLiteral("others") << QVector<int>{1};
        QTest::newRow("all") << QStringLiteral("all") << QVector<int>{};
    }
    void closingSeveralTabsStaysInTheirGroup()
    {
        QFETCH(QString, scope); QFETCH(QVector<int>, surviving);
        WindowManager manager;
        const auto window = manager.createWindow();
        QVector<TabId> tabs, expected;
        for (int i = 0; i < 4; ++i) tabs << add(manager, window, QString::number(i));
        const auto other = add(manager, window, "Other group");
        QVERIFY(manager.moveTab(other, manager.model().groupForTab(tabs.first()), Placement::Right));
        QVERIFY(manager.activateTab(tabs[1]));
        QVERIFY(manager.execute("workspace.closeTabs." + scope, {}, window));
        for (const int index : surviving) expected << tabs[index];
        expected << other;
        QCOMPARE(manager.model().orderedTabs(window), expected);
        QVERIFY(manager.model().validate().ok);
    }

    void closingSeveralTabsSkipsStickyOnes()
    {
        WindowManager manager;
        const auto window = manager.createWindow();
        const auto sticky = add(manager, window, "Sticky"), kept = add(manager, window, "Kept");
        add(manager, window, "Closed");
        QVERIFY(manager.setTabSticky(sticky, true));
        QVERIFY(manager.activateTab(kept));
        QVERIFY(manager.execute("workspace.closeTabs.others", {}, window));
        QCOMPARE(manager.model().orderedTabs(window), (QVector<TabId>{sticky, kept}));
        QVERIFY(manager.execute("workspace.closeTabs.all", {}, window));
        QCOMPARE(manager.model().orderedTabs(window), QVector<TabId>{sticky});
        QVERIFY(!manager.commands().find("workspace.closeTabs.all")->enabled(manager.context(window)));
    }

    // Several tabs close all or not at all, and never one added meanwhile.
    void severalTabsCloseTogetherOrNotAtAll()
    {
        WindowManager manager;
        const auto window = manager.createWindow();
        const auto a = add(manager, window, "A"), b = add(manager, window, "B");
        int asked = 0;
        manager.setCloseGuard([&](const QVector<TabId>& tabs) { ++asked; return tabs.size() == 1; });
        const auto before = manager.model().toJson();
        QVERIFY(!manager.closeTabs({a, b}));
        QCOMPARE(asked, 1); QCOMPARE(manager.model().toJson(), before);
        TabId added;
        manager.setCloseGuard([&](const QVector<TabId>& tabs) {
            added = add(manager, window, "New");
            return asSet(tabs) == QSet<QUuid>{a, b};
        });
        QVERIFY(manager.closeTabs({a, b}));
        QCOMPARE(manager.model().orderedTabs(window), QVector<TabId>{added});
        QVERIFY(manager.model().validate().ok);
    }

    // Closing everything asks once, lets the host save while all is still
    // there, and says once that nothing is left.
    void closingAllAsksOnceAndSavesBeforehand()
    {
        WindowManager manager;
        const auto first = manager.createWindow(), second = manager.createWindow();
        const auto a = add(manager, first, "First"), b = add(manager, second, "Second"), c = add(manager, first, "Float");
        manager.detachTab(c);
        const auto before = manager.saveLayout();
        int asked = 0;
        bool answer = false;
        manager.setCloseGuard([&](const QVector<TabId>& tabs) { ++asked; return answer && asSet(tabs) == QSet<QUuid>{a, b, c}; });
        QJsonObject saved;
        connect(&manager, &WindowManager::lastWindowAboutToClose, &manager, [&] { saved = manager.saveLayout(); });
        QSignalSpy closed(&manager, &WindowManager::allWindowsClosed);
        QVERIFY(!manager.requestCloseAllWindows());
        QCOMPARE(asked, 1); QVERIFY(saved.isEmpty()); QCOMPARE(closed.count(), 0); QCOMPARE(manager.saveLayout(), before);
        answer = true;
        QVERIFY(manager.requestCloseAllWindows());
        QCOMPARE(asked, 2); QCOMPARE(saved, before); QCOMPARE(closed.count(), 1);
        QVERIFY(manager.model().windows().isEmpty() && manager.model().tabs().isEmpty());
        QVERIFY(!manager.requestCloseAllWindows()); QCOMPARE(closed.count(), 1);
    }

    // What the host approved, or saved last, is what closes: a change of the
    // layout, a window's options or its place in either callback keeps all.
    void closingAllRejectsChangesDuringCallbacks_data()
    {
        QTest::addColumn<bool>("notification"); QTest::addColumn<QString>("change");
        for (const bool notification : {false, true})
            for (const auto* change : {"tab", "options", "placement"})
                QTest::addRow("%s-%s", notification ? "saving" : "question", change) << notification << QString(change);
    }
    void closingAllRejectsChangesDuringCallbacks()
    {
        QFETCH(bool, notification); QFETCH(QString, change);
        FakeWindowPresenter presenter;
        presenter.normal = QRect(10, 20, 800, 600);
        WindowManager manager;
        manager.setPresenter(&presenter);
        const auto window = manager.createWindow();
        const auto tab = add(manager, window, "Original");
        bool changed = false;
        const auto apply = [&] {
            if (change == "tab") changed = !add(manager, window, "Added").isNull();
            else if (change == "options") changed = manager.setSideBarsVisible(window, false);
            else { presenter.normal.translate(30, 0); changed = true; }
        };
        manager.setCloseGuard([&](const QVector<TabId>&) { if (!notification) apply(); return true; });
        connect(&manager, &WindowManager::lastWindowAboutToClose, &manager, [&] { if (notification) apply(); });
        QSignalSpy closed(&manager, &WindowManager::allWindowsClosed);
        QVERIFY(!manager.requestCloseAllWindows());
        QVERIFY(changed); QCOMPARE(closed.count(), 0);
        QVERIFY(manager.model().tab(tab)); QVERIFY(manager.model().validate().ok);
        manager.setPresenter(nullptr);
    }

    // Activating the active tab from the question changes nothing.
    void closingAllAllowsAnUnchangedFocus()
    {
        WindowManager manager;
        const auto tab = add(manager, manager.createWindow(), "Original");
        bool focused = false;
        manager.setCloseGuard([&](const QVector<TabId>&) { focused = manager.activateTab(tab); return true; });
        QVERIFY(manager.requestCloseAllWindows()); QVERIFY(focused);
    }

    void closingAllAllowsManagerDestruction_data()
    {
        QTest::addColumn<QString>("stage");
        for (const auto* stage : {"question", "saving", "closed"}) QTest::newRow(stage) << QString(stage);
    }
    void closingAllAllowsManagerDestruction()
    {
        QFETCH(QString, stage);
        auto manager = std::make_unique<WindowManager>();
        add(*manager, manager->createWindow(), "Original");
        QPointer<WindowManager> observed(manager.get());
        if (stage == "question") manager->setCloseGuard([&](const QVector<TabId>&) { manager.reset(); return true; });
        else connect(manager.get(), stage == "saving" ? &WindowManager::lastWindowAboutToClose : &WindowManager::allWindowsClosed,
                     this, [&] { manager.reset(); });
        const bool accepted = manager->requestCloseAllWindows();
        QVERIFY(!observed); QCOMPARE(accepted, stage == "closed");
    }

    void closingAllFromALayoutChangeTellsOnce()
    {
        WindowManager manager;
        const auto tab = add(manager, manager.createWindow(), "Original");
        QSignalSpy closed(&manager, &WindowManager::allWindowsClosed), saving(&manager, &WindowManager::lastWindowAboutToClose);
        bool requested = false, accepted = false;
        connect(&manager, &WindowManager::layoutChanged, &manager, [&] {
            if (!std::exchange(requested, true)) accepted = manager.requestCloseAllWindows();
        });
        QVERIFY(manager.setTabIconVisible(tab, false)); QVERIFY(accepted);
        QCOMPARE(closed.count(), 1); QCOMPARE(saving.count(), 1); QVERIFY(manager.model().windows().isEmpty());
    }
};

WINDOW_SYSTEM_TEST_MAIN(ClosingTest, "closing", Gui)
#include "closing_test.moc"
