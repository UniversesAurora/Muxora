// SPDX-License-Identifier: MIT
// What goes on in panes: when it has been seen, and which one comes next.
#include "platform/taskbar_progress.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;
using State = PaneActivity::State;

class PaneActivityTest final : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        manager_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*manager_);
        workspace_->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        window_ = manager_->createWindow();
        for (PaneId& pane : panes_)
            pane = manager_->model().panes(manager_->addTab(window_, {QStringLiteral("Tab"), QStringLiteral("test"), {}})).first();
        activate(panes_[0]);
        QTRY_VERIFY(QGuiApplication::focusWindow());
    }
    void cleanup()
    {
        workspace_.reset();
        manager_.reset();
    }

    void whatIsOverCountsUntilItIsSeen()
    {
        QSignalSpy seen(manager_.get(), &WindowManager::paneActivitySeen);
        manager_->setPaneActivity(panes_[1], {.state = State::Done, .message = QStringLiteral("built"), .unread = 2, .notice = QStringLiteral("hey")});
        QCoreApplication::processEvents();
        QCOMPARE(manager_->paneActivity(panes_[1]).unread, 2);
        QVERIFY(seen.isEmpty());
        activate(panes_[1]);
        QTRY_COMPARE(manager_->paneActivity(panes_[1]), PaneActivity());
        QCOMPARE(seen.size(), 1);
        // Where the user is, it is seen at once. What still goes on stays.
        manager_->setPaneActivity(panes_[1], {.state = State::Error});
        QCOMPARE(manager_->paneActivity(panes_[1]), PaneActivity());
        manager_->setPaneActivity(panes_[1], {.state = State::Waiting, .unread = 1});
        QCOMPARE(manager_->paneActivity(panes_[1]), PaneActivity{.state = State::Waiting});
        manager_->setPaneActivity(panes_[2], {.state = State::Waiting});
        QVERIFY(!seen.contains(QVariantList{panes_[2]}));
        activate(panes_[2]);
        QTRY_VERIFY(seen.contains(QVariantList{panes_[2]}));
        QCOMPARE(manager_->paneActivity(panes_[2]).state, State::Waiting);
    }

    void goesToWhatNeedsTheUserMost()
    {
        QVERIFY(!manager_->execute(QStringLiteral("workspace.nextAttention")));
        manager_->setPaneActivity(panes_[0], {.state = State::Working});
        manager_->setPaneActivity(panes_[1], {.state = State::Done});
        manager_->setPaneActivity(panes_[2], {.state = State::Waiting});
        manager_->setPaneActivity(panes_[3], {.state = State::Waiting});
        const auto next = [this] {
            return manager_->execute(QStringLiteral("workspace.nextAttention")) ? manager_->context().pane : PaneId();
        };
        QCOMPARE(next(), panes_[2]);
        QCOMPARE(next(), panes_[3]);
        QCOMPARE(next(), panes_[2]);
        manager_->setPaneActivity(panes_[2], {});
        manager_->setPaneActivity(panes_[3], {});
        QCOMPARE(next(), panes_[1]);
        QTRY_VERIFY(manager_->panesNeedingUser().isEmpty());
    }

    void movesWithItsPaneAndGoesWithIt()
    {
        manager_->setPaneActivity(panes_[1], {.state = State::Waiting});
        QVERIFY(!manager_->detachTab(manager_->model().tabForPane(panes_[1])).isNull());
        QCOMPARE(manager_->paneActivity(panes_[1]).state, State::Waiting);
        QVERIFY(manager_->closeTab(manager_->model().tabForPane(panes_[1])));
        QCOMPARE(manager_->paneActivity(panes_[1]), PaneActivity());
        QVERIFY(manager_->panesNeedingUser().isEmpty());
    }

    void updatesWindowTaskbarProgressAcrossStatesAndWindows()
    {
        using Progress = PaneActivity::Progress;
        QQuickWindow* mainWindow = workspace_->window(window_);
        QVERIFY(mainWindow);

        manager_->setPaneActivity(panes_[0], {.progress = Progress::Unknown});
        manager_->setPaneActivity(panes_[1], {.progress = Progress::Known, .percent = 45});
        manager_->setPaneActivity(panes_[2], {.progress = Progress::Paused, .percent = 20});
        manager_->setPaneActivity(panes_[3], {.progress = Progress::Failed, .percent = -1});
        QTRY_COMPARE(windowTaskbarProgress(mainWindow), std::optional(TaskbarProgress{Progress::Failed, -1}));

        // Detaching the failed pane moves its progress to the new window and updates both.
        const WindowId detached = manager_->detachTab(manager_->model().tabForPane(panes_[3]));
        QVERIFY(!detached.isNull());
        QQuickWindow* detachedWindow = nullptr;
        QTRY_VERIFY((detachedWindow = workspace_->window(detached)));
        QTRY_COMPARE(windowTaskbarProgress(mainWindow), std::optional(TaskbarProgress{Progress::Paused, 20}));
        QTRY_COMPARE(windowTaskbarProgress(detachedWindow), std::optional(TaskbarProgress{Progress::Failed, -1}));

        // Clearing the paused pane reveals the next highest priority (Known 45%) on the original window.
        manager_->setPaneActivity(panes_[2], {});
        QTRY_COMPARE(windowTaskbarProgress(mainWindow), std::optional(TaskbarProgress{Progress::Known, 45}));

        // Clearing remaining progress sends None to both windows.
        for (const PaneId pane : panes_)
            manager_->setPaneActivity(pane, {});
        QTRY_COMPARE(windowTaskbarProgress(mainWindow), std::optional(TaskbarProgress{Progress::None, -1}));
        QTRY_COMPARE(windowTaskbarProgress(detachedWindow), std::optional(TaskbarProgress{Progress::None, -1}));
    }

private:
    void activate(PaneId pane) { QVERIFY(manager_->activateTab(manager_->model().tabForPane(pane))); }

    std::unique_ptr<WindowManager> manager_;
    std::unique_ptr<QuickWorkspace> workspace_;
    WindowId window_;
    std::array<PaneId, 4> panes_;
};

WINDOW_SYSTEM_TEST_MAIN(PaneActivityTest, "pane-activity", Gui)
#include "pane_activity_test.moc"
