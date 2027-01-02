// A pane with a made-up program at its other end. Runs without a desktop, so
// that it has a clipboard of its own and leaves the user's alone.
#include "terminal/terminal_pane.hpp"

#include <terminal_view/terminal_view.hpp>

#include <QClipboard>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QMimeData>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

using namespace Qt::StringLiterals;
using namespace muxora;
using terminal_core::Size;
using terminal_core::Terminal;

namespace {

struct Program {
    TerminalTransport::Callbacks callbacks;
    Size size;
    QByteArray received;
    bool stuck = false; // Takes no more input.
};

class FakeTransport final : public TerminalTransport {
public:
    explicit FakeTransport(std::shared_ptr<Program> program) : program_(std::move(program)) {}
    bool write(QByteArrayView bytes) override
    {
        if (!program_->stuck)
            program_->received += bytes;
        return !program_->stuck;
    }
    void resize(const Size& size) override { program_->size = size; }
    void close() override {}

private:
    std::shared_ptr<Program> program_;
};

class MenuCatcher : public QObject {
public:
    QList<QPoint> positions;
    bool eventFilter(QObject*, QEvent* event) override
    {
        if (event->type() != QEvent::ContextMenu)
            return false;
        positions << static_cast<QContextMenuEvent*>(event)->globalPos();
        event->accept();
        return true;
    }
};

} // namespace

class TerminalPaneTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        programs_.clear();
        error_.clear();
        connect_ = [this](const Size& size, TerminalTransport::Callbacks callbacks,
                              QString* error) -> std::unique_ptr<TerminalTransport> {
            if (!error_.isEmpty()) {
                *error = error_;
                return nullptr;
            }
            auto program = std::make_shared<Program>(Program{std::move(callbacks), size, {}});
            programs_ << program;
            return std::make_unique<FakeTransport>(program);
        };
        window_ = std::make_unique<QQuickWindow>();
        window_->resize(800, 600);
        pane_ = new TerminalPane(std::make_unique<TerminalSession>(terminal_core::Options(), connect_),
                                 window_->contentItem());
        window_->show();
        QVERIFY(QTest::qWaitForWindowExposed(window_.get()));
        pane_->forceActiveFocus();
        QVERIFY(programs_.isEmpty()); // It has no size yet.
    }
    void cleanup() { window_.reset(); }

    void startsOnceItHasASize()
    {
        show();
        QCOMPARE(programs_.size(), 1);
        QCOMPARE(programs_.first()->size.columns, pane_->view().gridSize().columns);
        const int before = programs_.first()->size.columns;
        pane_->setSize({400, 300});
        QCOMPARE(programs_.size(), 1);
        QVERIFY(programs_.first()->size.columns < before);
    }

    void talksToTheProgram()
    {
        show();
        output("hello");
        QVERIFY(text().contains(u"hello"_s));
        QTest::keyClick(window_.get(), Qt::Key_A);
        QCOMPARE(programs_.first()->received, "a");
        // Answers to questions of the program go the same way.
        programs_.first()->received.clear();
        output("\x1b[6n");
        QCOMPARE(programs_.first()->received, "\x1b[1;6R");
    }

    // The program sends a file with sz, and the user does not want it.
    void leavesTheTerminalToATransfer()
    {
        show();
        QSignalSpy offered(&pane_->session(), &TerminalSession::filesOffered);
        output("$ sz file\r\nrz\r**\x18" "B00000000000000\r\x8a\x11");
        QVERIFY(offered.wait());
        QTest::keyClick(window_.get(), Qt::Key_A);
        QCOMPARE(programs_.first()->received, "");
        // An answer about an earlier one, whose connection was lost.
        pane_->session().receiveFiles(offered.first().first().toInt() - 1, {});
        QVERIFY(!text().contains(u"Canceling"_s));
        QTest::keyClick(window_.get(), Qt::Key_C, Qt::ControlModifier);
        QTRY_VERIFY(text().contains(u"Canceling"_s)); // It waits for the program now.
        output("what is left of it" + QByteArray(10, 0x18) + "$ ");
        QTRY_VERIFY(text().contains(u"The transfer was canceled."_s));
        QTRY_VERIFY(text().trimmed().endsWith(u'$'));
        QVERIFY(!text().contains(u"what is left"_s));
        programs_.first()->received.clear();
        QTest::keyClick(window_.get(), Qt::Key_A);
        QCOMPARE(programs_.first()->received, "a");
    }

    void tellsWhenInputIsNotTaken()
    {
        show();
        QSignalSpy refused(&pane_->session(), &TerminalSession::inputRefused);
        QTest::keyClick(window_.get(), Qt::Key_A);
        QCOMPARE(refused.count(), 0);
        programs_.first()->stuck = true;
        QTest::keyClick(window_.get(), Qt::Key_B);
        QCOMPARE(refused.count(), 1);
    }

    // A server's connection is not kept for the text that stays.
    void anEndLetsTheConnectionGo()
    {
        show();
        const std::weak_ptr<Program> program = programs_.takeFirst();
        program.lock()->callbacks.ended({3, {}});
        QTRY_VERIFY(program.expired());
        QVERIFY(text().contains(u"3"_s));
    }

    void aPlannedEndClosesThePane()
    {
        show();
        QSignalSpy close(pane_, &TerminalPane::closeRequested);
        end({0, {}});
        QTRY_COMPARE(close.count(), 1);
    }

    void anUnplannedEndStaysAndCanStartAgain()
    {
        show();
        QSignalSpy close(pane_, &TerminalPane::closeRequested);
        output("before\x1b[?1000h\x1b[?25l");
        end({3, {}});
        QTRY_VERIFY(text().contains(u"3"_s));
        QCOMPARE(close.count(), 0);
        QVERIFY(text().contains(u"before"_s));
        // What the program had turned on is over.
        QVERIFY(!pane_->session().terminal()->access([](Terminal& terminal) { return terminal.wantsMouse(); }));
        QTest::keyClick(window_.get(), Qt::Key_A);
        QCOMPARE(programs_.size(), 1);
        QTest::keyClick(window_.get(), Qt::Key_Return);
        QCOMPARE(programs_.size(), 2);
        QCOMPARE(programs_.last()->received, "");
        // A late word from the first program ends nothing.
        end({0, {}}, 0);
        QCoreApplication::processEvents();
        QVERIFY(pane_->session().running());
        QCOMPARE(close.count(), 0);
    }

    void connectsAgainWhenTheNetworkFails()
    {
        QList<int> attempts;
        bool over = false;
        pane_->session().setRetry([&](int attempt) {
            attempts << attempt;
            return attempt < 4 && !over;
        });
        show();
        programs_.last()->callbacks.opened();
        output("before");
        end({std::nullopt, u"Lost"_s, TransportEnd::Network::Lost});
        QTRY_VERIFY(pane_->session().retrying());
        QVERIFY(text().contains(u"before"_s) && text().contains(u"Lost"_s));
        QTRY_COMPARE(programs_.size(), 2); // By itself.
        programs_.last()->callbacks.progress(u"Reaching"_s);
        end({std::nullopt, u"Unreachable"_s, TransportEnd::Network::Unreachable});
        QTRY_VERIFY2(text().contains(u"Unreachable"_s), qPrintable(text()));
        // In place of what was said before.
        QVERIFY2(!text().contains(u"Reaching"_s) && !text().contains(u"Lost"_s), qPrintable(text()));
        QVERIFY2(text().contains(u"before"_s), qPrintable(text()));
        QTest::keyClick(window_.get(), Qt::Key_Return); // Without waiting.
        QCOMPARE(programs_.size(), 3);
        // Meant for the program that is gone.
        QTest::keyClick(window_.get(), Qt::Key_X);
        QCOMPARE(programs_.last()->received, "");
        programs_.last()->callbacks.opened();
        output("after");
        QTest::keyClick(window_.get(), Qt::Key_Y);
        QCOMPARE(programs_.last()->received, "y");
        QVERIFY(text().contains(u"before"_s) && text().contains(u"after"_s));
        QCOMPARE(attempts, QList<int>({1, 1, 2})); // The first once more when its time came.
        // One that breaks at once is another try, and there is an end to that.
        end({std::nullopt, u"Lost"_s, TransportEnd::Network::Lost});
        QTRY_COMPARE(attempts.size(), 4);
        QTest::keyClick(window_.get(), Qt::Key_Return);
        end({std::nullopt, u"Refused"_s});
        QTRY_VERIFY(!pane_->session().retrying());
        QVERIFY(!pane_->session().running());

        // Not when that is no longer wanted by the time of the next try.
        QTest::keyClick(window_.get(), Qt::Key_Return);
        programs_.last()->callbacks.opened();
        attempts.clear();
        end({std::nullopt, u"Lost"_s, TransportEnd::Network::Lost});
        QTRY_VERIFY(pane_->session().retrying());
        const auto before = programs_.size();
        over = true;
        QTRY_VERIFY(!pane_->session().retrying());
        QCOMPARE(programs_.size(), before);
    }

    void showsWhatWasThereBefore()
    {
        show();
        output("\x1b[32mearlier\x1b[m\r\n$ ");
        auto& session = pane_->session();
        QByteArray kept = session.contentToKeep(100, 1000, false).value();
        QVERIFY(kept.contains("earlier"));
        QVERIFY(!session.contentToKeep(100, 1000, false)); // Nothing new.
        // A program that fills the screen does not count, but hides the rest only until the end.
        output("\x1b[?1049h\x1b[Heditor");
        QVERIFY(!session.contentToKeep(100, 1000, false));
        kept = session.contentToKeep(100, 1000, true).value();
        QVERIFY(kept.contains("earlier") && !kept.contains("editor"));
        QVERIFY(text().contains(u"editor"_s));
        output("\x1b[?1049l");
        QByteArray many;
        for (int i = 0; i < 1000; ++i)
            many += "line " + QByteArray::number(i) + "\r\n";
        output(many);
        const QByteArray last = session.contentToKeep(1000, 1000, false).value();
        QVERIFY(last.size() <= 1000 && last.contains("line 999"));
        output("\x1b[3J\x1b[2J\x1b[H");
        QCOMPARE(session.contentToKeep(100, 1000, false), QByteArray()); // Not what the user has cleared.

        delete pane_;
        pane_ = new TerminalPane(std::make_unique<TerminalSession>(terminal_core::Options(), connect_), window_->contentItem());
        pane_->session().showEarlier(kept, u"Restored"_s);
        show();
        QVERIFY(text().contains(u"earlier"_s) && text().contains(u"Restored"_s));
        programs_.last()->callbacks.opened();
        output("\x1b[2J\x1b[Hnew");
        QVERIFY2(text().contains(u"earlier"_s) && text().contains(u"new"_s), qPrintable(text()));
    }

    void stopsConnectingAgainWhenTold()
    {
        pane_->session().setRetry([](int) { return true; });
        show();
        end({std::nullopt, u"Lost"_s, TransportEnd::Network::Lost});
        QTRY_VERIFY(pane_->session().retrying());
        QTest::keyClick(window_.get(), Qt::Key_C, Qt::ControlModifier);
        QVERIFY(!pane_->session().retrying());
        QTest::keyClick(window_.get(), Qt::Key_Return);
        QCOMPARE(programs_.size(), 2);
        // Also while it is connecting.
        end({std::nullopt, u"Lost"_s, TransportEnd::Network::Lost});
        QTRY_VERIFY(pane_->session().retrying());
        QTest::keyClick(window_.get(), Qt::Key_Return);
        QTest::keyClick(window_.get(), Qt::Key_C, Qt::ControlModifier);
        QVERIFY(!pane_->session().retrying() && !pane_->session().running());
    }

    void doesNotConnectAgainToWhatNeverWorked()
    {
        pane_->session().setRetry([](int) { return true; });
        show();
        end({std::nullopt, u"Unreachable"_s, TransportEnd::Network::Unreachable});
        QTRY_VERIFY(!pane_->session().running());
        QVERIFY(!pane_->session().retrying());
    }

    void saysThatItEndedBelowAllText_data()
    {
        QTest::addColumn<QByteArray>("written");
        QTest::addColumn<QString>("lastLine");
        QTest::newRow("ended by itself") << QByteArray("first\r\nlast\r\n") << u"last"_s;
        QTest::newRow("in the middle of a line") << QByteArray("first\r\nlast") << u"last"_s;
        QTest::newRow("cursor above the text") << QByteArray("first\r\nlast\x1b[H") << u"last"_s;
        QTest::newRow("with margins") << QByteArray("first\r\n\r\n\r\nlast\x1b[1;2r\x1b[H") << u"last"_s;
        QTest::newRow("other screen") << QByteArray("first\r\nlast\r\n\x1b[?1049h\x1b[Heditor") << u"last"_s;
        QTest::newRow("full screen of text") << QByteArray("line\r\n").repeated(200) + "last\x1b[H" << u"last"_s;
    }
    void saysThatItEndedBelowAllText()
    {
        QFETCH(QByteArray, written);
        QFETCH(QString, lastLine);
        show();
        output(written);
        const QString before = pane_->session().terminal()->access([](Terminal& terminal) { return terminal.allText(); });
        end({7, {}});
        QTRY_VERIFY(!pane_->session().running());
        const QString after = pane_->session().terminal()->access([](Terminal& terminal) { return terminal.allText(); });
        const qsizetype said = after.indexOf(u"The program ended with code 7."_s);
        QVERIFY2(said >= 0, qPrintable(after));
        QVERIFY2(after.first(said).trimmed().endsWith(u'\n' + lastLine), qPrintable(after));
        if (!before.contains(u"editor"_s))
            QVERIFY2(after.startsWith(before.trimmed()), qPrintable(after));
        QVERIFY(after.indexOf(u"Press Enter"_s) > said);
    }

    void saysWhyItDidNotStart()
    {
        error_ = u"No such shell"_s;
        show();
        QVERIFY(text().contains(error_));
        error_.clear();
        QTest::keyClick(window_.get(), Qt::Key_Return);
        QCOMPARE(programs_.size(), 1);
    }

    void pastes()
    {
        show();
        QSignalSpy question(pane_, &TerminalPane::pasteNeedsConfirmation);
        QGuiApplication::clipboard()->setText(u"one"_s);
        pane_->paste();
        QCOMPARE(programs_.first()->received, "one");
        programs_.first()->received.clear();
        QGuiApplication::clipboard()->setText(u"one\ntwo\n"_s);
        pane_->paste();
        QCOMPARE(programs_.first()->received, "");
        QCOMPARE(question.count(), 1);
        pane_->pasteConfirmed(question.first().first().toString());
        QCOMPARE(programs_.first()->received, "one\rtwo\r");
    }

    void copiesTheSelection()
    {
        show();
        QGuiApplication::clipboard()->setText(u"old"_s);
        output("word");
        QVERIFY(!pane_->copy());
        QCOMPARE(QGuiApplication::clipboard()->text(), u"old"_s);
        // A double click selects a word, and that copies it.
        const QPoint at = pane_->view().mapToScene(pane_->view().cellRectangle(1, 0).center()).toPoint();
        QTest::mouseClick(window_.get(), Qt::LeftButton, {}, at);
        QTest::mouseDClick(window_.get(), Qt::LeftButton, {}, at);
        QCOMPARE(QGuiApplication::clipboard()->text(), u"word"_s);
        // The right button pastes.
        programs_.first()->received.clear();
        QTest::mouseClick(window_.get(), Qt::RightButton, {}, at);
        QCOMPARE(programs_.first()->received, "word");
    }

    void doesWithTheMouseWhatTheUserHasSet()
    {
        show();
        QGuiApplication::clipboard()->setText(u"old\nlines\n"_s);
        output("word");
        pane_->setBehavior({.copyOnSelect = false, .confirmMultilinePaste = false,
                            .rightClick = TerminalBehavior::RightClick::Menu});
        const QPoint at = pane_->view().mapToScene(pane_->view().cellRectangle(1, 0).center()).toPoint();
        QTest::mouseClick(window_.get(), Qt::LeftButton, {}, at);
        QTest::mouseDClick(window_.get(), Qt::LeftButton, {}, at);
        QCOMPARE(QGuiApplication::clipboard()->text(), u"old\nlines\n"_s);
        QVERIFY(pane_->copy()); // It is selected.
        QGuiApplication::clipboard()->setText(u"old\nlines\n"_s);
        MenuCatcher menus;
        window_->contentItem()->installEventFilter(&menus);
        programs_.first()->received.clear();
        QTest::mouseClick(window_.get(), Qt::RightButton, {}, at);
        QCOMPARE(programs_.first()->received, "");
        QCOMPARE(menus.positions, QList<QPoint>{window_->mapToGlobal(at)});
        QTest::mouseClick(window_.get(), Qt::MiddleButton, {}, at);
        QCOMPARE(programs_.first()->received, "old\rlines\r");
        QCOMPARE(menus.positions.size(), 1);
        // A program that uses the mouse gets the click alone; Shift takes it back.
        output("\x1b[?1000h");
        QTest::mouseClick(window_.get(), Qt::RightButton, {}, at);
        QCOMPARE(menus.positions.size(), 1);
        QTest::mouseClick(window_.get(), Qt::RightButton, Qt::ShiftModifier, at);
        QCOMPARE(menus.positions.size(), 2);
        output("\x1b[?1000l");
        // Pasting is all that the button does then.
        pane_->setBehavior({});
        QTest::mouseClick(window_.get(), Qt::RightButton, {}, at);
        QCOMPARE(menus.positions.size(), 2);
    }

    void closesWhenTheUserWantsThat_data()
    {
        using Close = TerminalBehavior::Close;
        QTest::addColumn<Close>("when");
        QTest::addColumn<int>("code");
        QTest::addColumn<bool>("closes");
        QTest::newRow("always") << Close::Always << 3 << true;
        QTest::newRow("never") << Close::Never << 0 << false;
    }

    void closesWhenTheUserWantsThat()
    {
        QFETCH(TerminalBehavior::Close, when);
        QFETCH(int, code);
        QFETCH(bool, closes);
        show();
        pane_->setBehavior({.closeOnExit = when});
        QSignalSpy close(pane_, &TerminalPane::closeRequested);
        end({code, {}});
        QTRY_VERIFY(!pane_->session().running());
        QCOMPARE(close.count(), closes ? 1 : 0);
        QCOMPARE(text().contains(u"Enter"_s), !closes);
    }

    void programsReplaceTheClipboard()
    {
        show();
        output("\x1b]52;c;aGVsbG8=\x07");
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), u"hello"_s);
        // But not while the user is elsewhere.
        QSignalSpy requested(&pane_->session(), &TerminalSession::clipboardRequested);
        QQuickItem elsewhere(window_->contentItem());
        elsewhere.forceActiveFocus();
        output("\x1b]52;c;b25l\x07\x1b]52;c;dHdv\x07");
        QTRY_COMPARE(requested.count(), 1);
        QCOMPARE(requested.first().first().toString(), u"two"_s);
        QCOMPARE(QGuiApplication::clipboard()->text(), u"hello"_s);
    }

    void keepsALog_data()
    {
        QTest::addColumn<bool>("raw");
        QTest::addColumn<QByteArray>("kept");
        QTest::newRow("lines") << false << QByteArray("red\nlast\n");
        QTest::newRow("everything") << true << QByteArray("\x1b[31mred\x1b[m\r\nlast");
    }
    void keepsALog()
    {
        QFETCH(bool, raw);
        QFETCH(QByteArray, kept);
        const QTemporaryDir directory;
        show();
        output("before\r\n");
        pane_->setBehavior({.log = {.path = directory.filePath(u"new/a.log"_s), .raw = raw}});
        QString error;
        QVERIFY2(pane_->startLog(&error), qPrintable(error));
        const QString path = pane_->session().logPath();
        output("\x1b[31mred\x1b[m\r\nlast");
        pane_->session().stopLog();
        output("after\r\n");
        const auto content = [](const QString& name) {
            QFile file(name);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QCOMPARE(content(path), kept);
        // The next one does not write over it.
        QVERIFY(pane_->startLog(&error));
        QVERIFY(pane_->session().logPath() != path);
        QCOMPARE(content(path), kept);
        pane_->session().stopLog(); // Its directory can only be removed once the file is closed.
    }

    void looksForWhatTheUserWants()
    {
        show();
        QSignalSpy triggered(&pane_->session(), &TerminalSession::triggered);
        pane_->session().setTriggers({{QRegularExpression(u"error (\\d+)"_s), {}, u"help $1\n"_s, {}}});
        programs_.first()->callbacks.echoed("error 7\r\n"); // Of the user, not of the program.
        QVERIFY(text().contains(u"error 7"_s));
        output("error 4");
        QCOMPARE(programs_.first()->received, ""); // There may be more of it.
        output("2\r\n");
        QCOMPARE(programs_.first()->received, "help 42\r");
        QTRY_COMPARE(triggered.count(), 1);
        QCOMPARE(triggered.first().at(1).toStringList(), QStringList({u"error 42"_s, u"42"_s}));
    }

    void answersAfterEachLogin()
    {
        pane_->session().setLoginScript(LoginScript(QJsonArray{QJsonObject{{u"expect"_s, u"host"_s}, {u"send"_s, u"2\n"_s}}}));
        show();
        for (int login = 1; login <= 2; ++login) {
            const auto program = programs_.last();
            program->callbacks.progress(u"Connecting to host"_s); // Our own words.
            program->callbacks.opened();
            QCOMPARE(program->received, "");
            output("host? ");
            QCOMPARE(program->received, "2\r");
            output("2\r\nhost? ");
            QCOMPARE(program->received, "2\r");
            end({3, {}});
            QTRY_VERIFY(!pane_->session().running());
            QTest::keyClick(window_.get(), Qt::Key_Return);
            QCOMPARE(programs_.size(), login + 1);
        }
    }

    void typesIntoOthersToo()
    {
        show();
        auto* other = new TerminalPane(std::make_unique<TerminalSession>(terminal_core::Options(), connect_), window_->contentItem());
        other->setSize({400, 300});
        QTRY_COMPARE(programs_.size(), 2);
        const auto* frame = pane_->findChild<QQuickItem*>(u"TerminalTogetherFrame"_s);
        QVERIFY(!frame->isVisible());
        pane_->setCompanions({pane_, other});
        QVERIFY(frame->isVisible());
        programs_.last()->callbacks.received("\x1b[?1h"); // Wants its arrows in another way.
        QTest::keyClick(window_.get(), Qt::Key_A);
        QTest::keyClick(window_.get(), Qt::Key_Up);
        QCOMPARE(programs_.first()->received, "a\x1b[A");
        QCOMPARE(programs_.last()->received, "a\x1bOA");
        for (const auto& program : std::as_const(programs_))
            program->received.clear();
        QGuiApplication::clipboard()->setText(u"one\ntwo"_s);
        QSignalSpy question(pane_, &TerminalPane::pasteNeedsConfirmation);
        pane_->paste();
        QCOMPARE(question.count(), 1); // One for all.
        pane_->pasteConfirmed(question.first().first().toString());
        QCOMPARE(programs_.first()->received, "one\rtwo");
        QCOMPARE(programs_.last()->received, "one\rtwo");
        // One that would not ask has nothing either until the answer.
        other->setBehavior({.confirmMultilinePaste = false});
        for (const auto& program : std::as_const(programs_))
            program->received.clear();
        pane_->paste();
        QCOMPARE(question.count(), 2);
        QCOMPARE(programs_.last()->received, "");
        pane_->setCompanions({});
        QVERIFY(!frame->isVisible());
        QTest::keyClick(window_.get(), Qt::Key_B);
        QCOMPARE(programs_.last()->received, "");
    }

    void doesNotObeyErrors()
    {
        show();
        output("before");
        end({std::nullopt, u"KILL\x1b[2J\x9b" "2J\x1b]52;c;aGVsbG8=\x07\nwhy"_s});
        QTRY_VERIFY(text().contains(u"KILL[2J2J]52;c;aGVsbG8=\nwhy"_s));
        QVERIFY(text().contains(u"before"_s));
    }

    void insertsDroppedFilePaths()
    {
        show();
        pane_->setDropFormatter([](const QMimeData& mime) {
            QStringList paths;
            for (const QUrl& url : mime.urls()) {
                if (url.isLocalFile())
                    paths << url.toLocalFile();
            }
            return TerminalPane::formatDroppedPaths(paths, [](const QString& path) { return path; });
        });
        const QPointF center = pane_->mapToScene(pane_->boundingRect().center());
        const auto sendDrop = [&](const QMimeData& mime, Qt::DropActions actions = Qt::CopyAction | Qt::MoveAction) {
            QDragEnterEvent enter(center.toPoint(), actions, &mime, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(window_.get(), &enter);
            if (!enter.isAccepted()) {
                // Match OS drag cancellation so QQuickDeliveryAgent clears its per-drag ignoreList.
                QDragLeaveEvent leave;
                QCoreApplication::sendEvent(window_.get(), &leave);
                return std::pair(false, Qt::IgnoreAction);
            }
            QDragMoveEvent move(center.toPoint(), actions, &mime, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(window_.get(), &move);
            QDropEvent drop(center, actions, &mime, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(window_.get(), &drop);
            return std::pair(drop.isAccepted(), drop.dropAction());
        };

        // Focus elsewhere first: dropping onto the terminal brings focus back.
        QQuickItem elsewhere(window_->contentItem());
        elsewhere.forceActiveFocus();
        QVERIFY(!pane_->view().hasActiveFocus());

        QMimeData files;
        files.setUrls({QUrl::fromLocalFile(u"C:/work/a.txt"_s), QUrl::fromLocalFile(u"C:/work/b.txt"_s)});
        const auto [accepted, action] = sendDrop(files);
        QVERIFY(accepted);
        QCOMPARE(action, Qt::CopyAction);
        QVERIFY(pane_->view().hasActiveFocus());
        QCOMPARE(programs_.first()->received, "C:/work/a.txt C:/work/b.txt");

        // MoveAction-only drags must be refused instead of claiming a move succeeded.
        programs_.first()->received.clear();
        const auto [moveAccepted, moveAction] = sendDrop(files, Qt::MoveAction);
        QVERIFY(!moveAccepted);
        QCOMPARE(moveAction, Qt::IgnoreAction);
        QVERIFY(programs_.first()->received.isEmpty());

        // Control characters in any path reject the entire drop and emit dropRejected.
        QSignalSpy rejectedSpy(pane_, &TerminalPane::dropRejected);
        QMimeData unsafeFiles;
        unsafeFiles.setUrls({QUrl::fromLocalFile(u"C:/work/ok.txt"_s), QUrl::fromLocalFile(u"C:/work/bad\x03.txt"_s)});
        const auto [unsafeAccepted, unsafeAction] = sendDrop(unsafeFiles);
        QVERIFY(!unsafeAccepted);
        QCOMPARE(unsafeAction, Qt::IgnoreAction);
        QCOMPARE(rejectedSpy.count(), 1);
        QVERIFY(!rejectedSpy.first().first().toString().isEmpty());
        QVERIFY(programs_.first()->received.isEmpty());

        // With bracketed paste enabled, dropped paths are wrapped as a paste.
        programs_.first()->received.clear();
        output("\x1b[?2004h");
        const auto [bracketed, bracketedAction] = sendDrop(files);
        QVERIFY(bracketed);
        QCOMPARE(bracketedAction, Qt::CopyAction);
        QCOMPARE(programs_.first()->received, "\x1b[200~C:/work/a.txt C:/work/b.txt\x1b[201~");

        // Unhandled MIME data and disconnected panes reject drops.
        QMimeData plain;
        plain.setText(u"ignored"_s);
        QVERIFY(!sendDrop(plain).first);
        end({1, {}});
        QTRY_VERIFY(!pane_->session().acceptsInput());
        QVERIFY(!sendDrop(files).first);
    }

    void clearsRunningProgressWhenEnteringRetry()
    {
        show();
        pane_->session().setRetry([](int attempt) { return attempt == 1; });
        output("\x1b]9;4;1;60\x07");
        QTRY_COMPARE(pane_->session().activity().progress().percent, 60);
        end({std::nullopt, u"Connection lost"_s, TransportEnd::Network::Lost});
        QTRY_VERIFY(pane_->session().retrying());
        QTRY_COMPARE(pane_->session().activity().progress().state, terminal_core::Progress::State::None);
    }

    void trimsAndConfirmsPastes()
    {
        show();
        QSignalSpy question(pane_, &TerminalPane::pasteNeedsConfirmation);

        // Single-line trailing blanks and line breaks are trimmed by default; blank-only pastes are ignored.
        QGuiApplication::clipboard()->setText(u"echo hi \t\r\n"_s);
        pane_->paste();
        QCOMPARE(question.count(), 0);
        QCOMPARE(programs_.first()->received, "echo hi");

        programs_.first()->received.clear();
        QGuiApplication::clipboard()->setText(u"  \t\r\n"_s);
        pane_->paste();
        QCOMPARE(question.count(), 0);
        QCOMPARE(programs_.first()->received, "");

        // Multi-line pastes keep trailing line breaks; turning trimPaste off keeps single-line trailing blanks too.
        pane_->setBehavior({.trimPaste = true, .confirmMultilinePaste = false});
        QGuiApplication::clipboard()->setText(u"one\ntwo\n"_s);
        pane_->paste();
        QCOMPARE(programs_.first()->received, "one\rtwo\r");

        programs_.first()->received.clear();
        pane_->setBehavior({.trimPaste = false, .confirmMultilinePaste = false});
        QGuiApplication::clipboard()->setText(u"echo hi \n"_s);
        pane_->paste();
        QCOMPARE(programs_.first()->received, "echo hi \r");

        // Pastes over 5 KiB ask even on a single line or under bracketed paste; large multi-line asks once for both.
        pane_->setBehavior({});
        output("\x1b[?2004h");
        const QString bigSingle(5 * 1024 + 1, u'x');
        QGuiApplication::clipboard()->setText(bigSingle);
        programs_.first()->received.clear();
        pane_->paste();
        QCOMPARE(programs_.first()->received, "");
        QCOMPARE(question.count(), 1);
        pane_->pasteConfirmed(question.last().at(0).toString());
        QCOMPARE(programs_.first()->received.size(), bigSingle.size() + 12);

        output("\x1b[?2004l");
        const QString bigMulti = QString(5 * 1024, u'y') + u"\nnext"_s;
        QGuiApplication::clipboard()->setText(bigMulti);
        programs_.first()->received.clear();
        pane_->paste();
        QCOMPARE(question.count(), 2);

        // scrollOnInput controls whether pasting returns a scrolled-back viewport to the bottom.
        output(QByteArray("line\r\n").repeated(80));
        pane_->session().terminal()->access([](Terminal& terminal) { terminal.scroll(-5); });
        const qint64 scrolledRow = pane_->session().terminal()->access([](Terminal& terminal) { return terminal.frame().firstRow; });
        pane_->setBehavior({.confirmMultilinePaste = false, .confirmLargePaste = false, .scrollOnInput = false});
        QGuiApplication::clipboard()->setText(u"stay"_s);
        pane_->paste();
        QCOMPARE(pane_->session().terminal()->access([](Terminal& terminal) { return terminal.frame().firstRow; }), scrolledRow);

        pane_->setBehavior({.confirmMultilinePaste = false, .confirmLargePaste = false, .scrollOnInput = true});
        pane_->paste();
        QVERIFY(pane_->session().terminal()->access([](Terminal& terminal) { return terminal.frame().firstRow; }) > scrolledRow);
    }

    void obeysRightMiddleClickAndClipboardWriteSettings()
    {
        show();
        MenuCatcher menus;
        window_->contentItem()->installEventFilter(&menus);
        output("alpha beta");
        const auto spotAt = [this](int column) {
            return pane_->view().mapToScene(pane_->view().cellRectangle(column, 0).center()).toPoint();
        };

        // allowClipboardWrite = false blocks OSC 52 even while the terminal has active focus.
        QGuiApplication::clipboard()->setText(u"kept"_s);
        pane_->setBehavior({.allowClipboardWrite = false});
        output("\x1b]52;c;aGVsbG8=\x07");
        QCoreApplication::processEvents();
        QCOMPARE(QGuiApplication::clipboard()->text(), u"kept"_s);

        // middleClick = Nothing leaves the program and clipboard untouched.
        pane_->setBehavior({.copyOnSelect = false, .middleClick = TerminalBehavior::MiddleClick::Nothing});
        programs_.first()->received.clear();
        QTest::mouseClick(window_.get(), Qt::MiddleButton, {}, spotAt(1));
        QCOMPARE(programs_.first()->received, "");

        // rightClick = CopyOrPaste copies and clears an active selection, then pastes on the next right click.
        pane_->setBehavior({.copyOnSelect = false, .rightClick = TerminalBehavior::RightClick::CopyOrPaste});
        QTest::mouseClick(window_.get(), Qt::LeftButton, {}, spotAt(1));
        QTest::mouseDClick(window_.get(), Qt::LeftButton, {}, spotAt(1));
        QVERIFY(pane_->session().terminal()->access([](Terminal& terminal) { return terminal.hasSelection(); }));
        QTest::mouseClick(window_.get(), Qt::RightButton, {}, spotAt(1));
        QCOMPARE(QGuiApplication::clipboard()->text(), u"alpha"_s);
        QVERIFY(!pane_->session().terminal()->access([](Terminal& terminal) { return terminal.hasSelection(); }));
        QCOMPARE(programs_.first()->received, "");
        QVERIFY(menus.positions.isEmpty());

        QTest::mouseClick(window_.get(), Qt::RightButton, {}, spotAt(1));
        QCOMPARE(programs_.first()->received, "alpha");
        QVERIFY(menus.positions.isEmpty());

        // rightClick = SelectWordAndMenu selects the word under the pointer (unless clicking inside an existing selection) and opens the menu.
        pane_->setBehavior({.copyOnSelect = false, .rightClick = TerminalBehavior::RightClick::SelectWordAndMenu});
        programs_.first()->received.clear();
        QTest::mouseClick(window_.get(), Qt::RightButton, {}, spotAt(7));
        QCOMPARE(pane_->session().terminal()->access([](Terminal& terminal) { return terminal.selectedText(); }), u"beta"_s);
        QCOMPARE(menus.positions.size(), 1);

        pane_->session().terminal()->access([](Terminal& terminal) { terminal.selectAll(); });
        QTest::mouseClick(window_.get(), Qt::RightButton, {}, spotAt(1));
        QCOMPARE(pane_->session().terminal()->access([](Terminal& terminal) { return terminal.selectedText(); }), u"alpha beta"_s);
        QCOMPARE(menus.positions.size(), 2);

        // rightClick = Nothing neither pastes nor opens a context menu.
        pane_->setBehavior({.copyOnSelect = false, .rightClick = TerminalBehavior::RightClick::Nothing});
        QTest::mouseClick(window_.get(), Qt::RightButton, {}, spotAt(1));
        QCOMPARE(programs_.first()->received, "");
        QCOMPARE(menus.positions.size(), 2);
    }

    void copiesWithFormattingWhenThatIsWanted()
    {
        show();
        QFont font;
        font.setFamilies({u"JetBrains Mono"_s, u"Consolas"_s});
        font.setPointSizeF(15);
        pane_->view().setFont(font);
        output("\x1b[1mhello\x1b[m world");
        QVERIFY(!pane_->copy(true)); // Nothing is selected.

        pane_->session().terminal()->access([](Terminal& terminal) { terminal.selectAll(); });
        QVERIFY(pane_->copy());
        QVERIFY(!QGuiApplication::clipboard()->mimeData()->hasHtml());

        QVERIFY(pane_->copy(true));
        QCOMPARE(QGuiApplication::clipboard()->text(), u"hello world"_s);
        const QString html = QGuiApplication::clipboard()->mimeData()->html();
        for (const QString& expected : {u"'JetBrains Mono', 'Consolas'"_s, u"font-size: 15pt"_s, u"font-weight: bold"_s})
            QVERIFY2(html.contains(expected), qPrintable(html));

        pane_->setBehavior({.copyFormatting = true});
        QVERIFY(pane_->copy());
        QVERIFY(QGuiApplication::clipboard()->mimeData()->hasHtml());
    }

private:
    void show() { pane_->setSize({800, 600}); }
    void output(QByteArrayView bytes) { programs_.last()->callbacks.received(bytes); }
    void end(const TransportEnd& how, int program = -1)
    {
        programs_.at(program < 0 ? programs_.size() - 1 : program)->callbacks.ended(how);
    }
    QString text() const
    {
        return pane_->session().terminal()->access([](Terminal& terminal) {
            terminal.selectAll();
            const QString all = terminal.selectedText();
            terminal.clearSelection();
            return all;
        });
    }

    QList<std::shared_ptr<Program>> programs_;
    QString error_;
    TerminalSession::Connect connect_;
    std::unique_ptr<QQuickWindow> window_;
    TerminalPane* pane_ = nullptr;
};

QTEST_MAIN(TerminalPaneTest)
#include "terminal_pane_test.moc"
