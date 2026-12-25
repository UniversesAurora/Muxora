// SPDX-License-Identifier: MIT
// The drop-down terminal with a real cmd.exe, called by its command. The
// hotkey is in shortcut-priority of the window system. That the window in front
// before gets the focus back only happens on the desktop of the user.
#include "dropdown_terminal.hpp"
#include "terminal_setup.hpp"
#include "test_environment.hpp"

#include <QCursor>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>

#include <memory>
#include <optional>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class DropdownTerminalTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        manager_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*manager_);
        TerminalSetup::declareSettings(manager_->settings());
        DropdownTerminal::declareSettings(manager_->settings());
        const TerminalProfile cmd{u"cmd"_s, u"cmd"_s, u"\"%1\\System32\\cmd.exe\" /d"_s.arg(qEnvironmentVariable("SystemRoot"))};
        auto* terminals = new TerminalSetup(*manager_, *workspace_, {cmd}, directory_->path());
        workspace_->setContentFactory([terminals](const TabOptions& tab, PaneId pane) { return terminals->create(tab, pane); });
        new DropdownTerminal(*manager_, *workspace_, *terminals);
        main_ = manager_->createWindow(WindowKind::Workbench, {u"Main"_s, QSize(700, 400)});
        manager_->addTab(main_, {u"cmd"_s, u"terminal.local"_s, {{u"profile"_s, u"cmd"_s}}});
        QTRY_VERIFY(workspace_->window(main_));
        workspace_->window(main_)->requestActivate();
        QTRY_VERIFY(workspace_->window(main_)->isActive());
    }
    void cleanup()
    {
        workspace_.reset();
        manager_.reset();
        directory_.reset();
    }

    void comesDownOverTheScreenAndGoesWithTheSameTerminal_data()
    {
        QTest::addColumn<bool>("animated");
        QTest::newRow("at once") << false;
        QTest::newRow("sliding") << true;
    }
    void comesDownOverTheScreenAndGoesWithTheSameTerminal()
    {
        QFETCH(bool, animated);
        std::optional<SystemAnimations> animations;
        if (animated)
            animations.emplace();
        QQuickWindow* window = summon();
        const QRect area = window->screen()->availableGeometry();
        QCOMPARE(window->geometry().topLeft(), area.topLeft());
        QCOMPARE(window->width(), area.width());
        QVERIFY(window->height() < area.height());
        const auto tabs = manager_->model().orderedTabs(dropdown());

        QVERIFY(manager_->execute(command_));
        QTRY_VERIFY(!window->isVisible());
        QCOMPARE(manager_->context().window, main_);
        QCOMPARE(summon(), window);
        QCOMPARE(manager_->model().orderedTabs(dropdown()), tabs);
    }

    void keepsTheHeightThatTheUserGaveIt()
    {
        QQuickWindow* window = summon();
        const int height = window->height() + 60;
        window->resize(window->width(), height);
        QTRY_COMPARE(window->height(), height);
        QVERIFY(manager_->execute(command_));
        QTRY_VERIFY(!window->isVisible());
        QVERIFY(qAbs(summon()->height() - height) <= 1);
    }

    void losingFocus_hidesItUnlessTheUserWantsItToStay_data()
    {
        QTest::addColumn<bool>("hides");
        QTest::newRow("hides") << true;
        QTest::newRow("stays") << false;
    }
    void losingFocus_hidesItUnlessTheUserWantsItToStay()
    {
        QFETCH(bool, hides);
        manager_->settings().setValue(u"terminal.dropdown.hideOnFocusLoss"_s, hides);
        QQuickWindow* window = summon();
        QWindow menu; // As its menus and dialogs are.
        menu.setTransientParent(window);
        menu.show();
        menu.requestActivate();
        QTRY_VERIFY(menu.isActive());
        QTest::qWait(50);
        QVERIFY(window->isVisible());

        menu.hide();
        workspace_->window(main_)->requestActivate();
        QTRY_VERIFY(workspace_->window(main_)->isActive());
        if (hides) {
            QTRY_VERIFY(!window->isVisible());
            return;
        }
        QTest::qWait(50);
        QVERIFY(window->isVisible());
        QCOMPARE(summon(), window); // Comes to the front instead of going.
    }

    void minimizing_hidesIt()
    {
        QQuickWindow* window = summon();
        window->showMinimized();
        QTRY_VERIFY(!window->isVisible());
        QCOMPARE(summon(), window);
        QCOMPARE(window->windowState(), Qt::WindowNoState);
    }

    void closedByTheUser_itStartsAnew()
    {
        summon();
        const WindowId closed = dropdown();
        QVERIFY(manager_->requestCloseWindow(closed));
        summon();
        QVERIFY(dropdown() != closed);
    }

private:
    WindowId dropdown() const
    {
        for (const WindowId id : manager_->model().windowOrder()) {
            if (manager_->model().isIndependent(id))
                return id;
        }
        return {};
    }
    QQuickWindow* summon()
    {
        manager_->execute(command_);
        const auto window = [this] { return workspace_->window(dropdown()); };
        if (!QTest::qWaitFor([&] { return window() && window()->isVisible() && window()->isActive(); }))
            qFatal("The window does not come.");
        return window();
    }

    const QString command_ = u"terminal.dropdown"_s;
    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<WindowManager> manager_;
    std::unique_ptr<QuickWorkspace> workspace_;
    WindowId main_;
};

QTEST_MAIN(DropdownTerminalTest)
#include "dropdown_terminal_test.moc"
