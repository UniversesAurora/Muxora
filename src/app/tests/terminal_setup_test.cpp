// SPDX-License-Identifier: MIT
// Terminals in a real workspace with a real cmd.exe. Nothing here may copy
// or paste: the clipboard is the user's.
#include "native_input.hpp"
#include "page_items.hpp"
#include "terminal_find.hpp"
#include "terminal_hints.hpp"
#include "terminal_histories.hpp"
#include "terminal_scroll_bar.hpp"
#include "terminal_setup.hpp"
#include "test_environment.hpp"

#include "terminal/terminal_pane.hpp"

#include <terminal_view/terminal_view.hpp>
#include <window_system/window_manager.hpp>

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QUrlQuery>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;
using terminal_core::Terminal;

// Takes what would open in other programs.
class LinkCatcher final : public QObject {
    Q_OBJECT

public:
    explicit LinkCatcher(QStringList& opened) : opened_(opened)
    {
        for (const QString& scheme : schemes_)
            QDesktopServices::setUrlHandler(scheme, this, "take");
    }
    ~LinkCatcher() override
    {
        for (const QString& scheme : schemes_)
            QDesktopServices::unsetUrlHandler(scheme);
    }

public slots:
    void take(const QUrl& url) { opened_ << url.toString(); }

private:
    const QStringList schemes_{u"https"_s, u"file"_s, u"catcher"_s};
    QStringList& opened_;
};

class TerminalSetupTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        prompt_ = qgetenv("PROMPT");
        qputenv("PROMPT", "$P$G");
    }
    void cleanupTestCase()
    {
        if (prompt_.isNull())
            qunsetenv("PROMPT");
        else
            qputenv("PROMPT", prompt_);
    }
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        begin();
        window_ = manager_->createWindow(WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
        tab_ = open();
        QTRY_VERIFY(terminal(tab_));
        QTRY_VERIFY(text(tab_).contains(u'>'));
    }
    void cleanup()
    {
        workspace_.reset();
        histories_.reset();
        hints_.reset();
        manager_.reset();
    }

    void runsAShell()
    {
        type(tab_, u"set /a 40+2"_s);
        QTRY_VERIFY(text(tab_).contains(u"\n42"_s));
        type(tab_, u"echo [%TERM_PROGRAM%] [%COLORTERM%]"_s);
        QTRY_VERIFY(text(tab_).contains(u"\n[Muxora] [truecolor]"_s));
        type(tab_, u"echo [%MUXORA_TERMINAL%]"_s);
        QTRY_VERIFY(text(tab_).contains(u"\n[%1]"_s.arg(manager_->model().panes(tab_).first().toString(QUuid::WithoutBraces))));
    }

    void showsTheTextAgainAfterARestart()
    {
        type(tab_, u"echo earl^ier"_s);
        QTRY_VERIFY(text(tab_).contains(u"\nearlier"_s));
        const PaneId closed = manager_->splitPane(tab_, manager_->model().panes(tab_).first(), Placement::Right);
        QTRY_VERIFY(terminal(closed));
        QTRY_VERIFY(text(closed).contains(u'>'));
        const auto files = [this] { return QDir(histories()).entryList(QDir::Files); };
        const auto restart = [&] {
            const QJsonObject layout = manager_->saveLayout();
            QVERIFY(manager_->requestCloseAllWindows());
            cleanup();
            begin();
            QVERIFY(manager_->restoreLayout(layout).ok);
            QTRY_VERIFY(terminal(tab_));
        };
        restart();
        if (QTest::currentTestFailed())
            return;
        QCOMPARE(files().size(), 2);
        QTRY_VERIFY(text(tab_).section(u"new from here on"_s, 1).contains(u'>'));
        // The new shell clears its screen, not what was there before.
        type(tab_, u"echo la^ter"_s);
        QTRY_VERIFY2(text(tab_).contains(u"\nlater"_s) && text(tab_).contains(u"\nearlier"_s), qPrintable(text(tab_)));
        // Not what the user has closed.
        QVERIFY(manager_->closePane(tab_, closed));
        QTRY_COMPARE(files().size(), 1);
        QVERIFY(manager_->settings().setValue(u"terminal.restoreHistory"_s, false));
        QTRY_COMPARE(files().size(), 0);
        restart();
        if (QTest::currentTestFailed())
            return;
        QTRY_VERIFY(text(tab_).contains(u'>'));
        QVERIFY(!text(tab_).contains(u"later"_s));
    }

    void looksAsTheUserWants()
    {
        SettingsRegistry& settings = manager_->settings();
        const auto cursor = [this] {
            return terminal(tab_)->view().terminal()->access([](Terminal& shown) { return shown.frame().cursor; });
        };
        QVERIFY(settings.setValue(u"terminal.cursorStyle"_s, u"bar"_s));
        QTRY_COMPARE(cursor().shape, terminal_core::CursorShape::Bar);
        QVERIFY(settings.setValue(u"terminal.cursorBlinking"_s, true));
        QTRY_VERIFY(cursor().blinking);

        const auto rows = [this] { return terminal(tab_)->view().gridSize().rows; };
        const auto columns = [this] { return terminal(tab_)->view().gridSize().columns; };
        const auto rowsBefore = rows();
        const auto columnsBefore = columns();
        QVERIFY(settings.setValue(u"terminal.lineHeight"_s, 1.5));
        QTRY_VERIFY(rows() < rowsBefore);
        QVERIFY(settings.setValue(u"terminal.letterSpacing"_s, 3.0));
        QTRY_VERIFY(columns() < columnsBefore);
    }

    void opensEveryShellByCommand()
    {
        const auto before = manager_->model().tabs().size();
        QVERIFY(manager_->execute(u"terminal.new"_s));
        QCOMPARE(manager_->model().tabs().size(), before + 1);
        QVERIFY(!terminals_->creationMenu().isEmpty());
        for (const QString& command : terminals_->creationMenu())
            QVERIFY2(manager_->commands().find(command), qPrintable(command));
    }

    void settingsChangeOpenTerminals()
    {
        // Fewer characters fit, and the program is told.
        const auto columns = [this] { return terminal(tab_)->session().terminal()->access([](Terminal& terminal) { return terminal.frame().columns; }); };
        const int before = columns();
        QVERIFY(manager_->settings().setValue(u"terminal.fontSize"_s, 2 * terminal(tab_)->view().font().pointSizeF()));
        QTRY_VERIFY(columns() < before);
    }

    void scrollbackLimitChangesOpenTerminals()
    {
        const auto historyRows = [this] {
            return terminal(tab_)->session().terminal()->access([](const Terminal& t) { return t.bufferSize().historyRows; });
        };
        const QByteArray batch = QByteArray(60, 'x').append("\r\n").repeated(1000);
        for (int i = 0; i < 6; ++i)
            terminal(tab_)->session().terminal()->write(batch);
        const qint64 initial = historyRows();
        QVERIFY2(initial >= 5000, qPrintable(QString::number(initial)));

        QVERIFY(manager_->settings().setValue(u"terminal.scrollbackLines"_s, 1000));
        QTRY_VERIFY2(historyRows() < 2000, qPrintable(QString::number(historyRows())));

        QVERIFY(manager_->settings().setValue(u"terminal.scrollbackLines"_s, 0));
        QTRY_COMPARE(historyRows(), 0);

        QVERIFY(manager_->settings().setValue(u"terminal.scrollbackLines"_s, 20'000));
        for (int i = 0; i < 15; ++i)
            terminal(tab_)->session().terminal()->write(batch);
        QTRY_VERIFY2(historyRows() > 10'000, qPrintable(QString::number(historyRows())));
    }

    void showsTheBackgroundPictureOfTheUser()
    {
        const auto shown = [this](PaneId pane) { return terminal(pane)->view().backgroundPicture().image; };
        const QString file = directory_->filePath(u"picture.png"_s);
        QImage picture(30, 20, QImage::Format_RGB32);
        picture.fill(Qt::red);
        QVERIFY(picture.save(file));
        const PaneId first = manager_->model().panes(tab_).first();
        QVERIFY(manager_->settings().setValue(u"terminal.background.image"_s, file));
        QTRY_VERIFY(shown(first));
        QCOMPARE(shown(first)->pixelColor(0, 0), QColor(Qt::red));
        // A second terminal takes no memory of its own for it.
        const PaneId second = manager_->splitPane(tab_, first, Placement::Right);
        QTRY_VERIFY(terminal(second));
        QTRY_COMPARE(shown(second), shown(first));

        QVERIFY(manager_->settings().setValue(u"terminal.background.image"_s, directory_->filePath(u"missing.png"_s)));
        QTRY_VERIFY([&] {
            const auto* status = itemNamed(terminal(first)->window()->contentItem(), u"StatusPart/message"_s);
            return status && status->property("text").toString().contains(u"missing.png"_s);
        }());
        QVERIFY(!shown(first) && !shown(second));
    }

    void letsTheUserSeeWhatIsBehindTheWindow()
    {
        QQuickWindow* window = workspace_->window(window_);
        const QRect place = window->geometry();
        QVERIFY(!window->format().hasAlpha()); // It costs the system more to show.
        QVERIFY(manager_->settings().setValue(u"terminal.background.transparency"_s, 40));
        QTRY_VERIFY(window->format().hasAlpha());
        QCOMPARE(terminal(tab_)->view().backgroundTransparency(), 0.4);
        // To the user it is the same window.
        QVERIFY(window->isVisible());
        QCOMPARE(window->geometry(), place);
        type(tab_, u"echo st^ill"_s);
        QTRY_VERIFY(text(tab_).contains(u"\nstill"_s));

        // Any other window that the terminal comes to.
        const WindowId other = manager_->createWindow(WindowKind::Workbench, {u"Other"_s, QSize(900, 600)});
        QVERIFY(manager_->moveTabToWindow(tab_, other));
        QTRY_VERIFY(workspace_->window(other) && workspace_->window(other)->format().hasAlpha());
    }

    void showsTheTitleThatTheUserWants()
    {
        const auto title = [this] { return manager_->model().tab(tab_)->title; };
        QCOMPARE(title(), u"cmd"_s);
        QVERIFY(manager_->settings().setValue(u"terminal.tabTitle"_s, u"${profile}: ${title}"_s));
        type(tab_, u"title working"_s);
        QTRY_COMPARE(title(), u"cmd: working"_s);
        // Whichever part is empty.
        QVERIFY(manager_->settings().setValue(u"terminal.tabTitle"_s, u"${host}"_s));
        QCOMPARE(title(), u"cmd"_s);
        QVERIFY(manager_->settings().setValue(u"terminal.tabTitle"_s, u"${cwd}"_s));
        type(tab_, u"cd /d %SystemRoot%\\System32"_s);
        QTRY_VERIFY(title().compare(systemRoot_ + u"\\System32"_s, Qt::CaseInsensitive) == 0);
    }

    void keysAndTheMenuReachTheCommands()
    {
        // With nothing selected, copying says so and leaves the clipboard.
        QSignalSpy failed(manager_.get(), &WindowManager::commandFailed);
        auto* item = terminal(tab_);
        auto* window = item->window();
        QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(failed.count(), 1);
        QVERIFY(failed.at(0).first().toString().contains(u"terminal.copy"_s));

        QCOMPARE(item->behavior().rightClick, TerminalBehavior::RightClick::Paste);
        QVERIFY(manager_->settings().setValue(u"terminal.rightClickBehavior"_s, u"menu"_s));
        QTest::mouseClick(window, Qt::RightButton, {}, item->mapToScene(item->boundingRect().center()).toPoint());
        const auto menu = [window]() -> QWindow* {
            for (auto* other : QGuiApplication::topLevelWindows()) {
                if (other != window && other->isVisible() && other->type() == Qt::Popup)
                    return other;
            }
            return nullptr;
        };
        QTRY_VERIFY(menu());
        // What the terminal can do comes first.
        QTest::keyClick(menu(), Qt::Key_Down);
        QTest::keyClick(menu(), Qt::Key_Return);
        QTRY_COMPARE(failed.count(), 2);
        QVERIFY(failed.at(1).first().toString().contains(u"terminal.copy"_s));
    }

    void scrollsWithTheBar()
    {
        auto* pane = terminal(tab_);
        auto* window = pane->window();
        auto& view = pane->view();
        const auto bar = [&view] { return view.findChild<QQuickItem*>(u"TerminalScrollBar"_s); };
        type(tab_, u"for /l %i in (1,1,200) do @echo line %i"_s);
        QTRY_VERIFY(text(tab_).section(u"\nline 200"_s, 1).contains(u'>')); // No more output comes.
        QTRY_VERIFY(bar() && view.scrollable());
        QVERIFY(view.atEnd());
        auto* thumb = bar()->property("contentItem").value<QQuickItem*>();
        const auto turn = [&](int angle) {
            for (int i = 0; i < 4; ++i)
                QTest::wheelEvent(window, view.mapToScene(view.boundingRect().center()), {0, angle});
        };
        turn(120);
        QTRY_COMPARE(view.pixelsBelow(), 4 * QGuiApplication::styleHints()->wheelScrollLines() * view.rowPixels());
        turn(-120);
        QTRY_VERIFY(view.atEnd());
        view.scrollTo(0.5);
        QTRY_VERIFY(!view.atEnd() && thumb->isVisible());
        QTRY_COMPARE(bar()->property("position").toReal(), view.scrollPosition());
        QTRY_VERIFY(!thumb->isVisible()); // Though earlier output is still shown.
        const QPoint from = thumb->mapToScene(QRectF({}, thumb->size()).center()).toPoint();
        const QPoint top(from.x(), qCeil(bar()->mapToScene({}).y()));
        QTest::mouseMove(window, from); // The bar takes the pointer only from here on.
        QTRY_VERIFY(bar()->property("interactive").toBool());
        QTest::mousePress(window, Qt::LeftButton, {}, from);
        QTest::mouseMove(window, (from + top) / 2);
        QTest::mouseMove(window, top);
        QTRY_COMPARE(view.scrollPosition(), 0.0);
        QTest::mouseRelease(window, Qt::LeftButton, {}, top);
        const QPoint bottom(from.x(), qFloor(bar()->mapToScene({0, bar()->height()}).y()) - 1);
        QTest::mouseClick(window, Qt::LeftButton, {}, bottom);
        QTRY_VERIFY(view.atEnd());
    }

    void goesToACommandOnTheScrollBar()
    {
        auto& view = terminal(tab_)->view();
        const auto run = [&](const QByteArray& name, int code) {
            view.terminal()->write("\x1b]133;A\x07$ \x1b]133;B\x07" + name + "\r\n\x1b]133;C\x07" + QByteArray("more\r\n").repeated(200)
                                   + "\x1b]133;D;" + QByteArray::number(code) + "\x07");
        };
        run("first", 0);
        run("second", 1);
        run("third", 0);
        view.terminal()->write("\x1b]133;A\x07$ \x1b]133;B\x07");
        const auto [second, rows] = view.terminal()->access([](Terminal& terminal) {
            const terminal_core::BufferSize size = terminal.bufferSize();
            return std::pair(terminal.commands().at(terminal.commands().size() - 2).row, size.historyRows + size.rows);
        });
        QTRY_VERIFY(view.scrollable());
        view.scrollTo(0); // The bar shows when something else is seen.
        QTRY_COMPARE(view.scrollPosition(), 0.0);
        const auto* marks = view.findChild<QQuickItem*>(u"TerminalScrollBarMarks"_s);
        QTRY_VERIFY(marks && marks->isVisible());
        QTest::mouseClick(view.window(), Qt::LeftButton, {},
                          marks->mapToScene({marks->width() / 2, marks->height() * double(second) / double(rows)}).toPoint());
        QTRY_COMPARE(qRound64(view.scrollPosition() * double(rows)), second);
        // Something found in the command before, next to where that one's mark is.
        view.scrollTo(1);
        view.search({u"second"_s});
        QTRY_VERIFY(view.searchProgress().found > 0);
        QVERIFY(QQuickTest::qWaitForPolish(view.window()));
        QTest::mouseClick(view.window(), Qt::LeftButton, {},
                          marks->mapToScene({marks->width() / 4, marks->height() * double(second) / double(rows)}).toPoint());
        QTRY_COMPARE(qRound64(view.scrollPosition() * double(rows)), second);
        QVERIFY(manager_->settings().setValue(u"terminal.scrollBarMarks"_s, false));
        view.scrollTo(0.2);
        QVERIFY(!marks->isVisible());
    }

    void dimsPanesWithoutTheFocus()
    {
        const PaneId first = manager_->model().panes(tab_).first();
        QVERIFY(manager_->settings().setValue(u"terminal.dimInactivePanes"_s, 40));
        QCOMPARE(terminal(first)->view().dimming(), 0.0); // It is alone.
        const PaneId second = manager_->splitPane(tab_, first, Placement::Right);
        QTRY_VERIFY(terminal(second));
        QVERIFY(manager_->focusPane(tab_, second));
        QTRY_COMPARE(terminal(first)->view().dimming(), 0.4);
        QCOMPARE(terminal(second)->view().dimming(), 0.0);
        QVERIFY(manager_->focusPane(tab_, first));
        QTRY_COMPARE(terminal(second)->view().dimming(), 0.4);
        QCOMPARE(terminal(first)->view().dimming(), 0.0);
        manager_->closePane(tab_, second);
        QTRY_COMPARE(manager_->model().panes(tab_).size(), 1);
        QCOMPARE(terminal(first)->view().dimming(), 0.0);
    }

    void saysTheSizeWhileAnEdgeIsDragged()
    {
        const PaneId first = manager_->model().panes(tab_).first();
        const PaneId second = manager_->splitPane(tab_, first, Placement::Right);
        QTRY_VERIFY(terminal(second) && terminal(second)->view().gridSize().columns > 1);
        auto* pane = terminal(first);
        const auto sign = [pane] { return pane->findChild<QQuickItem*>(u"TerminalSizeSign"_s); };
        QVERIFY(!sign()); // Splitting is no dragging.
        QQuickWindow* window = pane->window();
        const QPointF right = pane->mapToScene({pane->width(), pane->height() / 2});
        const QPointF left = terminal(second)->mapToScene({0, pane->height() / 2});
        const QPoint edge = ((right + left) / 2).toPoint();
        const int columns = pane->view().gridSize().columns;
        QTest::mousePress(window, Qt::LeftButton, {}, edge);
        QTest::mouseMove(window, edge - QPoint(60, 0));
        QTest::mouseMove(window, edge - QPoint(120, 0));
        QTRY_VERIFY(pane->view().gridSize().columns < columns);
        QTRY_VERIFY(sign() && sign()->isVisible());
        const terminal_core::Size size = pane->view().gridSize();
        const auto labels = sign()->findChildren<QQuickItem*>();
        QVERIFY(std::ranges::any_of(labels, [&](const QQuickItem* label) {
            return label->property("text").toString() == u"%1 \u00d7 %2"_s.arg(size.columns).arg(size.rows);
        }));
        QTest::mouseRelease(window, Qt::LeftButton, {}, edge - QPoint(120, 0));
        QTRY_VERIFY(!sign()->isVisible());
    }

    // The view has no window then, and the program crashed.
    void anotherTabMayComeWhileTheWheelScrolls()
    {
        SystemAnimations animations;
        auto& view = terminal(tab_)->view();
        terminal(tab_)->session().terminal()->write(QByteArray("line\r\n").repeated(200));
        QTRY_VERIFY(view.scrollable());
        const auto turn = [&] { QTest::wheelEvent(view.window(), view.mapToScene(view.boundingRect().center()), {0, 120}); };
        for (int i = 0; i < 4; ++i)
            turn();
        open();
        QTRY_VERIFY(!view.window());
        const qint64 below = view.pixelsBelow();

        QVERIFY(manager_->activateTab(tab_));
        QTRY_VERIFY(view.window() && view.isVisible());
        turn();
        QTRY_VERIFY(view.pixelsBelow() > below);
        QTRY_COMPARE(view.pixelsBelow() % view.rowPixels(), 0);
    }

    void findsText()
    {
        type(tab_, u"echo Needle & echo needles"_s);
        QTRY_VERIFY(text(tab_).contains(u"\nneedles"_s));
        auto* pane = terminal(tab_);
        auto* window = pane->window();
        const auto progress = [pane] { return pane->view().searchProgress(); };
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
        auto* bar = pane->findChild<QQuickItem*>(u"TerminalFindBar"_s);
        QVERIFY(bar);
        for (const char c : {'n', 'e', 'e', 'd', 'l', 'e'})
            QTest::keyClick(window, c);
        // Twice in the command and once in each line of output.
        QTRY_COMPARE(progress(), (terminal_core::SearchProgress{4, 0, true}));
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(progress().current, 1);
        QTest::keyClick(window, Qt::Key_F3);
        QCOMPARE(progress().current, 2);
        QTest::keyClick(window, Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(progress().current, 1);
        QTest::keyClick(window, Qt::Key_C, Qt::AltModifier);
        QTRY_COMPARE(progress().found, 2);
        QTest::keyClick(window, Qt::Key_W, Qt::AltModifier);
        QTRY_COMPARE(progress(), (terminal_core::SearchProgress{0, -1, true}));
        QTest::keyClick(window, Qt::Key_R, Qt::AltModifier);
        QTest::keyClick(window, '.');
        QTRY_COMPARE(progress().found, 2);
        QTest::keyClick(window, '(');
        QTRY_VERIFY(!bar->findChild<QQuickItem*>(u"TerminalFindResult"_s)->property("text").toString().isEmpty());
        QCOMPARE(progress(), terminal_core::SearchProgress());
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(progress(), terminal_core::SearchProgress());
        QVERIFY(pane->view().hasActiveFocus());
        // F3 is the program's again: cmd brings back the last command.
        QTest::keyClick(window, Qt::Key_F3);
        QTRY_VERIFY(text(tab_).endsWith(u">echo Needle & echo needles"_s));
    }

    // A terminal calls the user back from elsewhere, until they have been there.
    void aTerminalInTheBackgroundCallsTheUser()
    {
        const auto pane = manager_->context().pane;
        auto* first = terminal(tab_);
        const TabId other = open();
        QTRY_VERIFY(terminal(other));
        QTRY_VERIFY(terminal(other)->window() && QGuiApplication::focusWindow());
        // cmd tells nothing by itself.
        first->session().terminal()->write("\x1b]133;C\x07\x1b]133;D;1\x07\x1b]777;notify;Build;ready\x07");
        QTRY_COMPARE(manager_->paneActivity(pane).unread, 1); // The command was short.
        QCOMPARE(manager_->paneActivity(pane).notice, u"Build: ready"_s);
        QVERIFY(notifications_.isEmpty());
        QVERIFY(manager_->execute(u"workspace.nextAttention"_s));
        QTRY_COMPARE(manager_->paneActivity(pane), PaneActivity());
        QCOMPARE(manager_->context().pane, pane);
        QCOMPARE(first->session().activity().unread(), 0);
        QVERIFY(manager_->panesNeedingUser().isEmpty());
    }

    void aTerminalCallsWhenMuxoraIsInTheBackground_data()
    {
        QTest::addColumn<bool>("disabled");
        QTest::newRow("by default") << false;
        QTest::newRow("system notifications off") << true;
    }

    void aTerminalCallsWhenMuxoraIsInTheBackground()
    {
        QFETCH(bool, disabled);
        if (disabled)
            QVERIFY(manager_->settings().setValue(u"notifications.system"_s, false));
        const auto pane = manager_->context().pane;
        workspace_->window(window_)->hide();
        QTRY_VERIFY(!QGuiApplication::focusWindow() && QGuiApplication::applicationState() != Qt::ApplicationActive);
        terminal(tab_)->session().terminal()->write("\x1b]777;notify;Build;ready\x07");
        QTRY_COMPARE(manager_->paneActivity(pane).notice, u"Build: ready"_s);
        if (disabled) {
            QVERIFY(notifications_.isEmpty());
            return;
        }
        QCOMPARE(notifications_.size(), 1);
        const auto& notice = notifications_.first();
        QCOMPARE(notice.title, manager_->model().tab(tab_)->title);
        QCOMPARE(notice.text, u"Build: ready"_s);
        QCOMPARE(notice.window, window_);
        QCOMPARE(notice.pane, pane);
    }

    void picksAProfile()
    {
        const auto before = manager_->model().tabs().size();
        QVERIFY(manager_->execute(u"terminal.newWithProfile"_s));
        QTRY_VERIFY(picker(u"ProfilePicker"_s));
        auto* window = picker(u"ProfilePicker"_s);
        for (const char c : {'c', 'm', 'd', '.', 'e', 'x', 'e'})
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(manager_->model().tabs().size(), before + 1);
        const auto tab = manager_->context().tab;
        QTRY_VERIFY(terminal(tab));
        QTRY_VERIFY(text(tab).contains(u"Microsoft Windows"_s));
    }

    void addsAProfile()
    {
        const auto before = terminals_->creationMenu();
        const QVector<CommandBinding> changed{{QKeySequence(u"Ctrl+Alt+F9"_s)}};
        QVERIFY(manager_->commands().setBindings(before.first(), changed));
        QVERIFY(manager_->execute(u"terminal.addProfile"_s));
        QTRY_VERIFY(dialog(u"AddProfileDialog"_s));
        auto* window = dialog(u"AddProfileDialog"_s);
        const auto fill = [window](const QByteArray& text) {
            QTRY_VERIFY(window->activeFocusItem());
            for (const char c : text)
                QTest::keyClick(window, c);
        };
        fill("Mine");
        QTest::keyClick(window, Qt::Key_Tab);
        fill("cmd.exe /d /k set MINE");
        QTest::keyClick(window, Qt::Key_Tab);
        fill(QDir::fromNativeSeparators(systemRoot_).toLatin1());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(terminals_->creationMenu().size(), before.size() + 2);
        QVERIFY(terminals_->creationMenu().at(before.size()).isEmpty()); // In a group of its own.
        QCOMPARE(manager_->commands().bindings(before.first()), changed);
        QVERIFY(manager_->execute(terminals_->creationMenu().last()));
        const auto tab = manager_->context().tab;
        QCOMPARE(manager_->model().tab(tab)->title, u"Mine"_s);
        QTRY_VERIFY(terminal(tab));
        QTRY_VERIFY(text(tab).contains(systemRoot_ + u'>', Qt::CaseInsensitive));

        QVERIFY(manager_->execute(u"terminal.duplicateProfile"_s));
        QTRY_VERIFY(dialog(u"AddProfileDialog"_s));
        QTest::keyClick(dialog(u"AddProfileDialog"_s), Qt::Key_Return);
        QTRY_VERIFY(QFile::exists(directory_->filePath(u"terminals/mine-2.json"_s)));
    }

    void keepsRunningInAnotherWindow()
    {
        type(tab_, u"set KEPT=yes"_s);
        const auto* before = terminal(tab_);
        // The bar draws a part of the terminal once more, in the same window.
        QTest::keyClick(terminal(tab_)->window(), Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(before->findChild<QQuickItem*>(u"TerminalFindBar"_s));
        open(); // So that the first window stays.
        const WindowId other = manager_->detachTab(tab_);
        QTRY_VERIFY(workspace_->window(other) && terminal(tab_)->window() == workspace_->window(other));
        QCOMPARE(terminal(tab_), before);
        QTest::keyClick(terminal(tab_)->window(), Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
        QTest::keyClick(terminal(tab_)->window(), Qt::Key_Escape);
        QTRY_VERIFY(terminal(tab_)->view().hasActiveFocus());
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

    void asksBeforeRunningProgramsEnd()
    {
        const PaneId pane = manager_->model().panes(tab_).first();
        runSomething(pane);
        QVERIFY(manager_->execute(u"terminal.restart"_s));
        QTRY_VERIFY(dialog());
        QTest::keyClick(dialog(), Qt::Key_Escape);
        QTRY_VERIFY(!dialog());
        QVERIFY(!terminal(tab_)->session().runningPrograms().isEmpty());
        QVERIFY(manager_->execute(u"terminal.restart"_s));
        QTRY_VERIFY(dialog());
        QTest::keyClick(dialog(), Qt::Key_Return);
        QTRY_VERIFY(terminal(tab_)->session().runningPrograms().isEmpty());
        QVERIFY(terminal(tab_)->session().running());

        const TabId other = open(); // So that the window stays.
        runSomething(pane);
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

        QVERIFY(manager_->settings().setValue(u"terminal.confirmOnKill"_s, false));
        const TabId last = open();
        QTRY_VERIFY(terminal(last));
        runSomething(manager_->model().panes(last).first());
        QVERIFY(manager_->closeTab(last));
    }

    void staysInItsDirectory()
    {
        const auto directory = [this](PaneId pane) { return manager_->paneOptions(pane).state.value(u"directory"_s).toString(); };
        const PaneId pane = manager_->model().panes(tab_).first();
        QTRY_VERIFY(!directory(pane).isEmpty());
        type(tab_, u"cd /d %SystemRoot%\\System32"_s);
        const QString expected = systemRoot_ + u"\\System32"_s;
        QTRY_VERIFY(directory(pane).compare(expected, Qt::CaseInsensitive) == 0);
        const PaneId split = manager_->splitPane(tab_, pane, Placement::Right);
        QTRY_VERIFY(terminal(split) && text(split).contains(expected + u'>', Qt::CaseInsensitive));
        // A pane that is as it was saved stays, so what is saved is changed.
        const auto restoreIn = [&](const QString& profile, const QString& place) {
            const QVariantMap now = manager_->paneOptions(pane).state;
            QVERIFY(manager_->setPaneState(pane, {{u"profile"_s, profile}, {u"directory"_s, place}}));
            const QJsonObject saved = manager_->saveLayout();
            QVERIFY(manager_->setPaneState(pane, now));
            QVERIFY(manager_->restoreLayout(saved).ok);
        };
        // One that is gone by then.
        restoreIn(u"cmd"_s, u"C:\\no such directory"_s);
        QTRY_VERIFY(terminal(pane) && text(pane).contains(QDir::toNativeSeparators(QDir::homePath()) + u'>', Qt::CaseInsensitive));
        QTRY_VERIFY(text(split).contains(expected + u'>', Qt::CaseInsensitive));

        // Then a profile's own directory comes before the user's.
        QFile own(directory_->filePath(u"terminals/own.json"_s));
        QVERIFY(QDir().mkpath(QFileInfo(own).absolutePath()) && own.open(QIODevice::WriteOnly));
        own.write(R"({"commandLine": "cmd.exe /d", "startingDirectory": "%SystemRoot%"})");
        own.close();
        QTRY_VERIFY(terminals_->creationMenu().contains(QString()));
        restoreIn(u"own:own"_s, u"C:\\no such directory"_s);
        QTRY_VERIFY(terminal(pane)
                    && text(pane).contains(u'\n' + systemRoot_ + u'>', Qt::CaseInsensitive));
    }

    void keepsALogOfEachTerminal()
    {
        QVERIFY(manager_->settings().setValue(u"terminal.log.path"_s, directory_->filePath(u"${profile}-log.txt"_s)));
        QVERIFY(manager_->settings().setValue(u"terminal.log.enabled"_s, true));
        const TabId other = open();
        QTRY_VERIFY(terminal(other));
        const QString path = terminal(other)->session().logPath();
        QCOMPARE(QFileInfo(path), QFileInfo(directory_->filePath(u"cmd-log.txt"_s)));
        const auto kept = [&path] {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
        };
        type(other, u"echo k%OS%k"_s);
        QTRY_VERIFY(kept().contains(u"\nk%1k\n"_s.arg(qEnvironmentVariable("OS"))));
        QVERIFY(manager_->execute(u"terminal.toggleLog"_s));
        QVERIFY(terminal(other)->session().logPath().isEmpty());
        QVERIFY(manager_->execute(u"terminal.saveText"_s));
        QVERIFY(QFile::exists(directory_->filePath(u"cmd-log (2).txt"_s)));
    }

    void typesIntoAllTerminalsOfATab()
    {
        const PaneId first = manager_->model().panes(tab_).first();
        const PaneId second = manager_->splitPane(tab_, first, Placement::Right);
        QTRY_VERIFY(terminal(second) && text(second).contains(u'>'));
        const auto status = [this] {
            for (const auto& item : manager_->statusItems()) {
                if (item.id == u"terminal.together")
                    return item.text;
            }
            return QString();
        };
        QVERIFY(manager_->execute(u"terminal.together.tab"_s));
        QVERIFY(!status().isEmpty());
        auto* from = terminal(second);
        from->forceActiveFocus();
        QTest::keyClick(from->window(), Qt::Key_X);
        QTRY_VERIFY(text(first).contains(u">x"_s) && text(second).contains(u">x"_s));
        // Alone again when the other is gone.
        QVERIFY(manager_->closePane(tab_, first));
        QTRY_VERIFY(!terminal(first));
        QVERIFY(manager_->execute(u"terminal.together.stop"_s));
        QVERIFY(status().isEmpty());
    }

    void opensLinks()
    {
        QStringList opened;
        LinkCatcher catcher(opened);
        const PaneId pane = manager_->model().panes(tab_).first();
        auto* item = static_cast<TerminalPane*>(workspace_->content(pane));
        const auto site = u"https:/" "/example.com/"_s;
        emit item->linkActivated(site);
        QCOMPARE(opened, QStringList{site});
        const QUrl folder = QUrl::fromLocalFile(directory_->path());
        emit item->linkActivated(folder.toString());
        QCOMPARE(opened.size(), 2);
        QCOMPARE(QUrl(opened.last()), folder);
        // Neither a file of another computer nor another program at once.
        emit item->linkActivated(u"file:/" "/elsewhere/C$"_s);
        emit item->linkActivated(u"catcher:x"_s);
        QCOMPARE(opened.size(), 2);
        QTRY_VERIFY(dialog(u"OpenLinkDialog"_s));
        QTest::keyClick(dialog(u"OpenLinkDialog"_s), Qt::Key_Return);
        QTRY_COMPARE(opened.size(), 3);
        QCOMPARE(opened.last(), u"catcher:x"_s);
    }

    void searchesTheWebForWhatIsSelected()
    {
        QStringList opened;
        LinkCatcher catcher(opened);
        QVERIFY(manager_->settings().setValue(u"terminal.searchWebUrl"_s, u"https://example.test/?q=%s&from=terminal"_s));
        QVERIFY(!manager_->execute(u"terminal.searchWeb"_s)); // Nothing is selected.
        terminal(tab_)->session().terminal()->access([](Terminal& shown) {
            shown.reset();
            shown.write("foo & bar\r\n  baz");
            shown.selectAll();
        });
        QVERIFY(manager_->execute(u"terminal.searchWeb"_s));
        QCOMPARE(opened.size(), 1);
        QCOMPARE(QUrlQuery(QUrl(opened.first())).queryItemValue(u"q"_s, QUrl::FullyDecoded), u"foo & bar baz"_s);
    }

    void profileIconsUpdateTabAndCreationMenu()
    {
        const QString creationCommand = terminals_->creationMenu().first();
        QTRY_COMPARE(manager_->tabSymbol(tab_), u"terminal"_s);
        QCOMPARE(manager_->commands().find(creationCommand)->icon, u"terminal"_s);

        QVERIFY(manager_->execute(u"terminal.profileIcon"_s));
        QTRY_VERIFY(picker(u"IconPicker"_s));
        auto* pick = picker(u"IconPicker"_s);
        muxora::type(pick, u"Debian"_s);
        QTest::keyClick(pick, Qt::Key_Return);
        QTRY_COMPARE(manager_->tabSymbol(tab_), u"os/debian"_s);
        QCOMPARE(manager_->commands().find(creationCommand)->icon, u"os/debian"_s);
        QVERIFY(QFile::exists(directory_->filePath(u"terminal-profile-overrides.json"_s)));

        // Choosing Automatic restores the default icon.
        QVERIFY(manager_->execute(u"terminal.profileIcon"_s));
        QTRY_VERIFY(picker(u"IconPicker"_s));
        pick = picker(u"IconPicker"_s);
        muxora::type(pick, u"Automatic"_s);
        QTest::keyClick(pick, Qt::Key_Return);
        QTRY_COMPARE(manager_->tabSymbol(tab_), u"terminal"_s);
        QCOMPARE(manager_->commands().find(creationCommand)->icon, u"terminal"_s);
    }

    void profileCommandsAcceptArgumentsWithoutPickers()
    {
        const auto tabsBefore = manager_->model().tabs().size();
        QVERIFY(!manager_->execute(u"terminal.newWithProfile"_s, {{u"profile"_s, u"no-such-profile"_s}}));
        QVERIFY(!manager_->execute(u"terminal.newWithProfile"_s, {{u"profile"_s, 42}}));
        QVERIFY(!picker(u"ProfilePicker"_s));
        QCOMPARE(manager_->model().tabs().size(), tabsBefore);

        QVERIFY(manager_->execute(u"terminal.newWithProfile"_s, {{u"profile"_s, u"cmd"_s}}));
        QVERIFY(!picker(u"ProfilePicker"_s));
        QCOMPARE(manager_->model().tabs().size(), tabsBefore + 1);
        const TabId opened = manager_->context().tab;
        QTRY_VERIFY(terminal(opened));
        QTRY_VERIFY(text(opened).contains(u"Microsoft Windows"_s));

        const QString creationCommand = terminals_->creationMenu().first();
        QVERIFY(!manager_->execute(u"terminal.profileIcon"_s, {{u"icon"_s, u"no-such-icon"_s}}));
        QVERIFY(!manager_->execute(u"terminal.profileIcon"_s, {{u"icon"_s, true}}));
        QVERIFY(!picker(u"IconPicker"_s));
        QCOMPARE(manager_->tabSymbol(opened), u"terminal"_s);

        QVERIFY(manager_->execute(u"terminal.profileIcon"_s, {{u"icon"_s, u"os/debian"_s}}));
        QVERIFY(!picker(u"IconPicker"_s));
        QTRY_COMPARE(manager_->tabSymbol(opened), u"os/debian"_s);
        QCOMPARE(manager_->commands().find(creationCommand)->icon, u"os/debian"_s);

        QVERIFY(manager_->execute(u"terminal.profileIcon"_s, {{u"icon"_s, QString()}}));
        QVERIFY(!picker(u"IconPicker"_s));
        QTRY_COMPARE(manager_->tabSymbol(opened), u"terminal"_s);
        QCOMPARE(manager_->commands().find(creationCommand)->icon, u"terminal"_s);
    }

    void editCommandsWorkOnTerminalsAndDisableElsewhere()
    {
        QTRY_VERIFY(text(tab_).contains(u'>'));
        auto* pane = terminal(tab_);
        QVERIFY(pane);
        const auto enabled = [this](const QString& id) {
            const auto* cmd = manager_->commands().find(id);
            return cmd && (!cmd->enabled || cmd->enabled(manager_->context(window_)));
        };

        QVERIFY(enabled(u"terminal.selectAll"_s));
        QVERIFY(enabled(u"terminal.clear"_s));
        QVERIFY(enabled(u"terminal.reset"_s));
        QVERIFY(enabled(u"terminal.pasteSingleLine"_s));
        QVERIFY(!enabled(u"terminal.pasteSelection"_s));

        QVERIFY(manager_->execute(u"terminal.selectAll"_s));
        QVERIFY(pane->session().terminal()->access([](const Terminal& t) { return t.hasSelection(); }));
        QVERIFY(enabled(u"terminal.pasteSelection"_s));
        QVERIFY(manager_->execute(u"terminal.clear"_s));
        QVERIFY(manager_->execute(u"terminal.reset"_s));

        // On a non-terminal tab, Edit menu terminal actions gray out instead of running.
        const TabId other = manager_->addTab(window_, {u"Notes"_s, u"notes"_s, {}});
        QVERIFY(manager_->activateTab(other));
        for (const auto* id : {"terminal.copy", "terminal.paste", "terminal.pasteSelection",
                               "terminal.pasteSingleLine", "terminal.selectAll", "terminal.selectOutput",
                               "terminal.find", "terminal.clear", "terminal.reset"}) {
            QVERIFY2(!enabled(QString::fromLatin1(id)), id);
        }
    }

    // Prevents Main Menu Edit commands from targeting the terminal when a text
    // field has focus (or from losing text selection when opening the menu),
    // and keeps terminal-only Edit actions disabled outside terminal focus.
    void editCommandsFollowFocusedTextInputAndTerminal()
    {
        QTRY_VERIFY(text(tab_).contains(u'>'));
        auto* pane = terminal(tab_);
        auto* view = pane->window();
        QVERIFY(pane && view && QTest::qWaitForWindowActive(view));
        const auto enabled = [this](const QString& id) {
            const auto* cmd = manager_->commands().find(id);
            return cmd && (!cmd->enabled || cmd->enabled(manager_->context(window_)));
        };
        const auto dropRow = [view](const QString& id) -> QQuickItem* {
            for (auto* child : view->contentItem()->childItems()) {
                if (!child->inherits("QQuickOverlay"))
                    continue;
                if (auto* row = itemNamed(child, id); row && row->isVisible()) {
                    const auto* menu = row->property("menu").value<QObject*>();
                    const QSizeF whole(menu ? menu->property("width").toReal() : 0, menu ? menu->property("height").toReal() : 0);
                    return !menu || menu->property("drawn").toRectF().size() == whole ? row : nullptr;
                }
            }
            return nullptr;
        };

        // Open Find bar and focus its text field.
        QTest::keyClick(view, Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
        QQuickItem* findField = nullptr;
        QTRY_VERIFY((findField = itemNamed(pane, u"TerminalFindText"_s)) && findField->hasActiveFocus());
        muxora::type(view, u"hello world"_s);
        QCOMPARE(findField->property("text").toString(), u"hello world"_s);
        QCOMPARE(findField->property("selectedText").toString(), QString());

        // With text field focused and nothing selected: copy and terminal-only actions are disabled, selectAll is enabled.
        QVERIFY(!enabled(u"terminal.copy"_s));
        QVERIFY(enabled(u"terminal.selectAll"_s));
        for (const auto* id : {"terminal.pasteSelection", "terminal.pasteSingleLine",
                               "terminal.selectOutput", "terminal.clear", "terminal.reset"}) {
            QVERIFY2(!enabled(QString::fromLatin1(id)), id);
        }

        // Open the real Edit main menu and trigger Select all: acts on the find field, not the terminal.
        QQuickItem* menuStrip = itemNamed(view->contentItem(), u"Strip/menu"_s);
        QQuickItem* editMenu = menuStrip ? itemNamed(menuStrip, u"edit"_s) : nullptr;
        QVERIFY(editMenu && QQuickTest::qWaitForPolish(view));
        clickItem(editMenu);
        QQuickItem* selectAllRow = nullptr;
        QTRY_VERIFY((selectAllRow = dropRow(u"terminal.selectAll"_s)));
        QQuickItem* copyRow = dropRow(u"terminal.copy"_s);
        QQuickItem* clearRow = dropRow(u"terminal.clear"_s);
        QVERIFY(copyRow && clearRow && selectAllRow);
        QVERIFY(!copyRow->isEnabled());
        QVERIFY(!clearRow->isEnabled());
        QVERIFY(selectAllRow->isEnabled());
        clickItem(selectAllRow);
        QTRY_VERIFY(!dropRow(u"terminal.selectAll"_s));
        QTRY_COMPARE(findField->property("selectedText").toString(), u"hello world"_s);
        QVERIFY(!pane->session().terminal()->access([](const Terminal& t) { return t.hasSelection(); }));
        QVERIFY(enabled(u"terminal.copy"_s));

        // Pressing Alt to activate the menu bar must preserve text selection so Alt -> Edit -> Copy stays enabled.
        QTest::keyPress(view, Qt::Key_Alt, Qt::AltModifier);
        QTest::keyRelease(view, Qt::Key_Alt, Qt::NoModifier);
        QCoreApplication::processEvents();
        QCOMPARE(findField->property("selectedText").toString(), u"hello world"_s);
        QTest::keyClick(view, Qt::Key_E);
        QTRY_VERIFY((copyRow = dropRow(u"terminal.copy"_s)));
        clearRow = dropRow(u"terminal.clear"_s);
        QVERIFY(copyRow->isEnabled());
        QVERIFY(clearRow && !clearRow->isEnabled());
        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_VERIFY(!dropRow(u"terminal.copy"_s));

        // Focusing a non-text button disables Edit commands (neither text editor nor terminal).
        QQuickItem* closeBtn = itemNamed(pane, u"TerminalFindClose"_s);
        QVERIFY(closeBtn);
        closeBtn->forceActiveFocus();
        QTRY_VERIFY(closeBtn->hasActiveFocus());
        QVERIFY(!enabled(u"terminal.copy"_s));
        QVERIFY(!enabled(u"terminal.selectAll"_s));
        QVERIFY(!enabled(u"terminal.clear"_s));

        // Closing the find bar restores terminal focus and Ctrl+Shift+C terminal interception.
        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_VERIFY(pane->view().hasActiveFocus());
        QVERIFY(enabled(u"terminal.clear"_s));
        QVERIFY(enabled(u"terminal.selectAll"_s));
        QSignalSpy failed(manager_.get(), &WindowManager::commandFailed);
        QTest::keyClick(view, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(failed.count(), 1);
        QVERIFY(failed.first().first().toString().contains(u"terminal.copy"_s));
    }

    void defersOnlyVisualStudioProfilesOnColdStartAndKeepsOverridesOnFailure()
    {
        // Case 1: pending VS detection defers vs-* default open and restored vs-* tab, while cmd starts immediately.
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            QFile overrides(dir.filePath(u"terminal-profile-overrides.json"_s));
            QVERIFY(overrides.open(QIODevice::WriteOnly));
            overrides.write("{\"vs-cmd:one\": {\"name\": \"My VS\"}}\n");
            overrides.close();

            WindowManager windows;
            QuickWorkspace workspace(windows);
            TerminalSetup::declareSettings(windows.settings());
            QVERIFY(windows.settings().setValue(u"terminal.defaultProfile"_s, u"vs-cmd:one"_s));
            const TerminalProfile cmd{u"cmd"_s, u"cmd"_s, u"\"%1\\System32\\cmd.exe\" /d"_s.arg(systemRoot_)};
            std::function<void(VisualStudioDetection)> deliver;
            auto* setup = new TerminalSetup(windows, workspace, {cmd}, dir.path(), {},
                                            [&](QObject*, std::function<void(VisualStudioDetection)> done) {
                                                deliver = std::move(done);
                                                return true;
                                            });
            workspace.setContentFactory([setup](const TabOptions& tab, PaneId pane) { return setup->create(tab, pane); });
            const WindowId window = windows.createWindow(WindowKind::Workbench, {u"VS Cold Start"_s, QSize(700, 500)});
            const TabId vsTab = windows.addTab(window, {u"VS"_s, u"terminal.local"_s, {{u"profile"_s, u"vs-cmd:one"_s}}});
            const TabId cmdTab = windows.addTab(window, {u"cmd"_s, u"terminal.local"_s, {{u"profile"_s, u"cmd"_s}}});
            const auto paneOf = [&](TabId tab) {
                return qobject_cast<TerminalPane*>(workspace.content(windows.model().panes(tab).first()));
            };
            QTRY_VERIFY(paneOf(cmdTab) && paneOf(vsTab));
            QVERIFY(setup->isPendingProfile(u"vs-cmd:one"_s));
            QVERIFY(!setup->isPendingProfile(u"cmd"_s));
            // Non-VS tab starts immediately; restored vs-* tab stays deferred even when shown.
            QTRY_VERIFY(paneOf(cmdTab)->session().running());
            QVERIFY(windows.activateTab(vsTab));
            QTRY_VERIFY(!paneOf(vsTab)->size().isEmpty());
            QVERIFY(paneOf(vsTab)->startDeferred());
            QVERIFY(!paneOf(vsTab)->started());
            QVERIFY(!paneOf(vsTab)->session().running());

            // Default profile (vs-cmd:one) via terminal.new defers instead of falling back to cmd.
            const qsizetype tabsBefore = windows.model().tabs().size();
            QVERIFY(windows.execute(u"terminal.new"_s, {}, window));
            QCOMPARE(windows.model().tabs().size(), tabsBefore);

            // Deliver detected VS profile: restored tab starts and deferred default opens vs-cmd:one.
            const TerminalProfile vs{u"vs-cmd:one"_s, u"Developer Command Prompt"_s, u"\"%1\\System32\\cmd.exe\" /d"_s.arg(systemRoot_)};
            deliver({.ok = true, .profiles = {vs}});
            QTRY_VERIFY(!paneOf(vsTab)->startDeferred());
            QTRY_VERIFY(paneOf(vsTab)->session().running());
            QTRY_COMPARE(windows.model().tabs().size(), tabsBefore + 1);
            const PaneId openedPane = windows.context(window).pane;
            QCOMPARE(windows.paneOptions(openedPane).state.value(u"profile"_s).toString(), u"vs-cmd:one"_s);
        }

        // Case 2: failed detection keeps vs-* overrides and unblocks deferred tab.
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            QFile overrides(dir.filePath(u"terminal-profile-overrides.json"_s));
            QVERIFY(overrides.open(QIODevice::WriteOnly));
            overrides.write("{\"vs-cmd:keep\": {\"name\": \"Kept VS\"}}\n");
            overrides.close();

            WindowManager windows;
            QuickWorkspace workspace(windows);
            TerminalSetup::declareSettings(windows.settings());
            const TerminalProfile cmd{u"cmd"_s, u"cmd"_s, u"\"%1\\System32\\cmd.exe\" /d"_s.arg(systemRoot_)};
            std::function<void(VisualStudioDetection)> deliver;
            auto* setup = new TerminalSetup(windows, workspace, {cmd}, dir.path(), {},
                                            [&](QObject*, std::function<void(VisualStudioDetection)> done) {
                                                deliver = std::move(done);
                                                return true;
                                            });
            workspace.setContentFactory([setup](const TabOptions& tab, PaneId pane) { return setup->create(tab, pane); });
            const WindowId window = windows.createWindow(WindowKind::Workbench, {u"VS Failure"_s, QSize(700, 500)});
            const TabId vsTab = windows.addTab(window, {u"VS"_s, u"terminal.local"_s, {{u"profile"_s, u"vs-cmd:keep"_s}}});
            const auto pane = [&] { return qobject_cast<TerminalPane*>(workspace.content(windows.model().panes(vsTab).first())); };
            QTRY_VERIFY(pane() && pane()->startDeferred());

            deliver({.ok = false, .error = u"vswhere timed out."_s});
            QTRY_VERIFY(!pane()->startDeferred());
            QVERIFY(overrides.open(QIODevice::ReadOnly));
            QVERIFY(overrides.readAll().contains("vs-cmd:keep"));
        }
    }

    void appliesHabitSettingsToOpenTerminals()
    {
        SettingsRegistry& settings = manager_->settings();
        // Habit settings are global, except paste confirmations which may be overridden per profile/host.
        const QStringList rejected = settings.invalid(QJsonObject{
            {u"terminal.trimPaste"_s, false},
            {u"terminal.confirmLargePaste"_s, false},
            {u"terminal.confirmMultilinePaste"_s, false},
            {u"terminal.rightClickBehavior"_s, u"menu"_s},
            {u"terminal.wheelSpeed"_s, 2.0},
            {u"terminal.focusFollowsMouse"_s, true},
        });
        QVERIFY(rejected.contains(u"terminal.trimPaste"_s));
        QVERIFY(rejected.contains(u"terminal.rightClickBehavior"_s));
        QVERIFY(rejected.contains(u"terminal.wheelSpeed"_s));
        QVERIFY(rejected.contains(u"terminal.focusFollowsMouse"_s));
        QVERIFY(!rejected.contains(u"terminal.confirmLargePaste"_s));
        QVERIFY(!rejected.contains(u"terminal.confirmMultilinePaste"_s));

        // Pasting > 5 KiB of multi-line text (via pasteText, never touching the system clipboard) asks once in PasteDialog.
        const PaneId first = manager_->model().panes(tab_).first();
        auto* firstPane = terminal(first);
        const QString largeMultiline = u"rem "_s + QString(5 * 1024 + 16, u'a') + u"\necho habit_pasted\n"_s;
        firstPane->pasteText(largeMultiline);
        QTRY_VERIFY(dialog(u"PasteDialog"_s));
        QTest::keyClick(dialog(u"PasteDialog"_s), Qt::Key_Escape);
        QTRY_VERIFY(!dialog(u"PasteDialog"_s));
        QVERIFY(!text(first).contains(u"\nhabit_pasted"_s));

        firstPane->pasteText(largeMultiline);
        QTRY_VERIFY(dialog(u"PasteDialog"_s));
        QTest::keyClick(dialog(u"PasteDialog"_s), Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"PasteDialog"_s));
        QTRY_VERIFY(text(first).contains(u"\nhabit_pasted"_s));

        // Ctrl+Wheel zooms only that terminal without writing terminal.fontSize, and terminal.fontSizeReset restores it.
        const PaneId second = manager_->splitPane(tab_, first, Placement::Right);
        QTRY_VERIFY(terminal(second) && text(second).contains(u'>'));
        auto* secondPane = terminal(second);
        auto* window = firstPane->window();
        QVERIFY(window && QQuickTest::qWaitForPolish(window));

        const double configuredFontSize = settings.value(u"terminal.fontSize"_s).toDouble();
        const int firstCellBefore = firstPane->view().gridSize().cellHeight;
        const int secondCellBefore = secondPane->view().gridSize().cellHeight;
        const QPointF firstCenter = firstPane->view().mapToScene(firstPane->view().boundingRect().center());
        QTest::wheelEvent(window, firstCenter, {0, 240}, {}, Qt::ControlModifier);
        QVERIFY(firstPane->view().gridSize().cellHeight > firstCellBefore);
        QCOMPARE(secondPane->view().gridSize().cellHeight, secondCellBefore);
        QCOMPARE(settings.value(u"terminal.fontSize"_s).toDouble(), configuredFontSize);

        QVERIFY(manager_->goToPane(first));
        QVERIFY(manager_->execute(u"terminal.fontSizeReset"_s));
        QCOMPARE(firstPane->view().gridSize().cellHeight, firstCellBefore);

        // focusFollowsMouse switches pane focus across split panes when moving the pointer.
        QVERIFY(settings.setValue(u"terminal.focusFollowsMouse"_s, true));
        QVERIFY(QTest::qWaitForWindowActive(window));
        QVERIFY(manager_->goToPane(first));
        QTRY_VERIFY(firstPane->view().hasActiveFocus());
        QVERIFY(QQuickTest::qWaitForPolish(window));
        const QPoint secondCenter = secondPane->view().mapToScene(secondPane->view().boundingRect().center()).toPoint();
        native_input::mouse(window, secondCenter);
        QTRY_VERIFY(secondPane->view().hasActiveFocus());
        QCOMPARE(manager_->context().pane, second);
    }

private:
    void begin()
    {
        manager_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*manager_);
        // Without what the user has cmd run at its start.
        const TerminalProfile cmd{u"cmd"_s, u"cmd"_s, u"\"%1\\System32\\cmd.exe\" /d"_s.arg(systemRoot_)};
        TerminalSetup::declareSettings(manager_->settings());
        TerminalHistories::declareSettings(manager_->settings());
        notifications_.clear();
        terminals_ = new TerminalSetup(*manager_, *workspace_, {cmd}, directory_->path(), [this](const SystemNotification& notice) {
            notifications_.append(notice);
            return true;
        });
        histories_ = std::make_unique<TerminalHistories>(*manager_, histories());
        connect(terminals_, &TerminalSetup::terminalCreated, histories_.get(), &TerminalHistories::follow);
        TerminalFind::addCommands(*manager_, *workspace_, QuickWorkspace::engine());
        connect(terminals_, &TerminalSetup::terminalCreated, terminals_, [this](TerminalPane* pane) { addScrolling(*pane, manager_->settings(), QuickWorkspace::engine()); });
        hints_ = std::make_unique<TerminalHints>(*manager_, QuickWorkspace::engine());
        connect(terminals_, &TerminalSetup::terminalCreated, hints_.get(), &TerminalHints::follow);
        workspace_->setContentFactory([this](const TabOptions& tab, PaneId pane) { return terminals_->create(tab, pane); });
    }
    [[nodiscard]] QString histories() const { return directory_->filePath(u"histories"_s); }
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
    static QQuickWindow* dialog(const QString& name = u"EndProgramsDialog"_s)
    {
        for (auto* window : QGuiApplication::topLevelWindows()) {
            if (window->isVisible() && window->objectName() == name)
                return qobject_cast<QQuickWindow*>(window);
        }
        return nullptr;
    }

    const QString systemRoot_ = qEnvironmentVariable("SystemRoot");
    QByteArray prompt_;
    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<WindowManager> manager_;
    std::unique_ptr<QuickWorkspace> workspace_;
    QList<SystemNotification> notifications_;
    std::unique_ptr<TerminalHistories> histories_;
    std::unique_ptr<TerminalHints> hints_;
    TerminalSetup* terminals_ = nullptr;
    WindowId window_;
    TabId tab_;
};

QTEST_MAIN(TerminalSetupTest)
#include "terminal_setup_test.moc"
