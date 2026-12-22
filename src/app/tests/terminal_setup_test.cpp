// SPDX-License-Identifier: MIT
// Terminals in a real workspace with a real cmd.exe. Nothing here may copy:
// the clipboard is the user's.
#include "terminal_setup.hpp"

#include "terminal/terminal_pane.hpp"

#include <terminal_view/terminal_view.hpp>
#include <window_system/window_manager.hpp>

#include <QQuickWindow>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;
using terminal_core::Terminal;

class TerminalSetupTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        manager_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*manager_);
        terminals_ = new TerminalSetup(*manager_, *workspace_);
        workspace_->setContentFactory([this](const TabOptions& tab, PaneId pane) { return terminals_->create(tab, pane); });
        window_ = manager_->createWindow(WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
        tab_ = open();
        QTRY_VERIFY(terminal(tab_));
        QTRY_VERIFY(text(tab_).contains(u'>'));
    }
    void cleanup()
    {
        workspace_.reset();
        manager_.reset();
    }

    void runsAShell()
    {
        type(tab_, u"set /a 40+2"_s);
        QTRY_VERIFY(text(tab_).contains(u"\n42"_s));
        type(tab_, u"echo [%TERM_PROGRAM%] [%COLORTERM%]"_s);
        QTRY_VERIFY(text(tab_).contains(u"\n[Muxora] [truecolor]"_s));
    }

    void opensEveryShellByCommand()
    {
        const auto before = manager_->model().tabs().size();
        QVERIFY(manager_->execute(u"terminal.new"_s));
        QCOMPARE(manager_->model().tabs().size(), before + 1);
        QVERIFY(!terminals_->creationCommands().isEmpty());
        for (const QString& command : terminals_->creationCommands())
            QVERIFY2(manager_->commands().find(command), qPrintable(command));
    }

    void keepsRunningInAnotherWindow()
    {
        type(tab_, u"set KEPT=yes"_s);
        const auto* before = terminal(tab_);
        open(); // So that the first window stays.
        const WindowId other = manager_->detachTab(tab_);
        QTRY_VERIFY(workspace_->window(other) && terminal(tab_)->window() == workspace_->window(other));
        QCOMPARE(terminal(tab_), before);
        type(tab_, u"echo [%KEPT%]"_s);
        QTRY_VERIFY(text(tab_).contains(u"\n[yes]"_s));
    }

    void anEndedShellClosesItsPaneOnly()
    {
        const PaneId first = manager_->model().panes(tab_).first();
        const PaneId second = manager_->splitPane(tab_, first, Placement::Right);
        QTRY_VERIFY(qobject_cast<TerminalPane*>(workspace_->content(second)));
        // What still runs next to it is not in question.
        runSomething(first);
        QTRY_VERIFY(text(second).contains(u'>'));
        type(second, u"exit"_s);
        QTRY_COMPARE(manager_->model().panes(tab_), QVector<PaneId>{first});
        QVERIFY(!dialog());
    }

    void aFailedShellStays()
    {
        type(tab_, u"exit 3"_s);
        QTRY_VERIFY(!terminal(tab_)->session().running());
        QTRY_VERIFY(text(tab_).contains(u"code 3"_s));
        QVERIFY(manager_->model().tab(tab_));
    }

    void closingAsksAboutRunningPrograms()
    {
        const TabId other = open(); // So that the window stays.
        runSomething(manager_->model().panes(tab_).first());
        QVERIFY(!manager_->closeTab(tab_));
        QTRY_VERIFY(dialog());
        QTest::keyClick(dialog(), Qt::Key_Escape);
        QTRY_VERIFY(!dialog());
        QVERIFY(manager_->model().tab(tab_));
        QVERIFY(!manager_->closeTab(tab_));
        QTRY_VERIFY(dialog());
        QTest::keyClick(dialog(), Qt::Key_Return);
        QTRY_VERIFY(!manager_->model().tab(tab_));
        QVERIFY(manager_->closeTab(other)); // Nothing runs there.
    }

    void restoresAsANewShell()
    {
        const auto saved = manager_->saveLayout();
        QVERIFY(manager_->restoreLayout(saved).ok);
        QTRY_VERIFY(terminal(tab_));
        QTRY_VERIFY(text(tab_).contains(u'>'));
        QVERIFY(terminal(tab_)->session().running());
    }

private:
    TabId open()
    {
        return manager_->addTab(window_, {u"cmd"_s, u"terminal.local"_s, {{u"profile"_s, u"cmd"_s}}});
    }
    // Of a pane or of a tab's first one, here and below.
    TerminalPane* terminal(QUuid id) const
    {
        const auto panes = manager_->model().panes(id);
        return qobject_cast<TerminalPane*>(workspace_->content(panes.isEmpty() ? id : panes.first()));
    }
    QString text(QUuid id) const
    {
        return terminal(id)->session().terminal()->access([](Terminal& terminal) {
            terminal.selectAll();
            const QString all = terminal.selectedText();
            terminal.clearSelection();
            return all;
        });
    }
    void type(QUuid id, const QString& line)
    {
        terminal(id)->session().terminal()->access([&](Terminal& terminal) { terminal.sendText(line + u'\r'); });
    }
    void runSomething(PaneId pane)
    {
        QTRY_VERIFY(text(pane).contains(u'>'));
        type(pane, u"ping -n 60 127.0.0.1"_s);
        QTRY_VERIFY(!terminal(pane)->session().runningPrograms().isEmpty());
    }
    static QQuickWindow* dialog()
    {
        for (auto* window : QGuiApplication::topLevelWindows()) {
            if (window->isVisible() && window->objectName() == u"CloseTerminalDialog"_s)
                return qobject_cast<QQuickWindow*>(window);
        }
        return nullptr;
    }

    std::unique_ptr<WindowManager> manager_;
    std::unique_ptr<QuickWorkspace> workspace_;
    TerminalSetup* terminals_ = nullptr;
    WindowId window_;
    TabId tab_;
};

QTEST_MAIN(TerminalSetupTest)
#include "terminal_setup_test.moc"
