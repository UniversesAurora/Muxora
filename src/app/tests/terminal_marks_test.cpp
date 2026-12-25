// SPDX-License-Identifier: MIT
// Going through a terminal with keys, in a real workspace with a made-up
// program. Runs without a desktop, so that it has a clipboard of its own and
// leaves the user's alone.
#include "terminal_find.hpp"
#include "terminal_marks.hpp"

#include "terminal/terminal_pane.hpp"

#include <terminal_view/terminal_view.hpp>
#include <window_system/window_manager.hpp>

#include <QClipboard>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;
using terminal_core::Terminal;

namespace {

class Program final : public TerminalTransport {
public:
    explicit Program(QByteArray& received) : received_(received) {}
    bool write(QByteArrayView bytes) override
    {
        received_ += bytes;
        return true;
    }
    void resize(const terminal_core::Size&) override {}
    void close() override {}

private:
    QByteArray& received_;
};

} // namespace

class TerminalMarksTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        received_.clear();
        manager_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*manager_);
        TerminalFind::addCommands(*manager_, *workspace_, QuickWorkspace::engine());
        TerminalMarks::addCommands(*manager_, *workspace_, QuickWorkspace::engine());
        workspace_->setContentFactory([this](const TabOptions&, PaneId) {
            pane_ = new TerminalPane(std::make_unique<TerminalSession>(terminal_core::Options(),
                [this](const terminal_core::Size&, TerminalTransport::Callbacks callbacks, QString*) {
                    callbacks_ = std::move(callbacks);
                    return std::make_unique<Program>(received_);
                }));
            return pane_;
        });
        const WindowId window = manager_->createWindow(WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
        manager_->addTab(window, {u"Terminal"_s, u"terminal.local"_s});
        QTRY_VERIFY(callbacks_.received && pane_->window());
        QTRY_VERIFY(pane_->view().hasActiveFocus());
    }
    void cleanup()
    {
        workspace_.reset();
        manager_.reset();
        callbacks_ = {};
    }

    void movesWithKeys_data()
    {
        QTest::addColumn<QByteArray>("keys"); // From the first cell.
        QTest::addColumn<int>("row");
        QTest::addColumn<int>("column");
        QTest::newRow("by words, with a count") << QByteArray("2w") << 0 << 11;
        // A zero is a digit after others, and a command of its own else.
        QTest::newRow("a count with a zero") << QByteArray("10l") << 0 << 10;
        QTest::newRow("to the start of the line") << QByteArray("5l0") << 0 << 0;
        QTest::newRow("a count only once") << QByteArray("3ll") << 0 << 4;
        QTest::newRow("a count given up") << QByteArray("5\x1bl") << 0 << 1;
        QTest::newRow("a count too high") << QByteArray("99999l") << 0 << 1;
        QTest::newRow("to a character") << QByteArray("fg") << 0 << 11;
        QTest::newRow("to the second such character") << QByteArray("2fa") << 0 << 9;
        QTest::newRow("before a character") << QByteArray("tg") << 0 << 10;
        QTest::newRow("to that character again") << QByteArray("fa;;") << 0 << 12;
        QTest::newRow("and back") << QByteArray("fa;;,") << 0 << 9;
        // Which is a command else.
        QTest::newRow("to a digit") << QByteArray("jjf3") << 2 << 6;
        QTest::newRow("to a character given up") << QByteArray("f\x1bl") << 0 << 1;
        QTest::newRow("a count given up with the keys after it") << QByteArray("3gxl") << 0 << 1;
        QTest::newRow("to the end") << QByteArray("G") << 3 << 0;
        QTest::newRow("to the end and back") << QByteArray("Ggg") << 0 << 0;
        QTest::newRow("to the end of the paragraph") << QByteArray("}") << 3 << 0;
        QTest::newRow("to the bracket") << QByteArray("j%") << 1 << 8;
        QTest::newRow("to the next prompt") << QByteArray("]]") << 2 << 0;
        QTest::newRow("to the same word below") << QByteArray("*") << 1 << 1;
        QTest::newRow("to the same word above") << QByteArray("*#") << 0 << 0;
    }

    void movesWithKeys()
    {
        QFETCH(QByteArray, keys);
        QFETCH(int, row);
        QFETCH(int, column);
        browse();
        press(keys);
        QTRY_COMPARE(place(), std::pair(row, column));
        QCOMPARE(received_, QByteArray()); // It has seen none of that.
    }

    void copies_data()
    {
        QTest::addColumn<QByteArray>("keys");
        QTest::addColumn<QString>("copied");
        QTest::addColumn<int>("column"); // Where the user is then, in the first line.
        QTest::newRow("characters") << QByteArray("wvey") << u"beta"_s << 9;
        QTest::newRow("with the return key") << QByteArray("vl\r") << u"al"_s << 1;
        QTest::newRow("a line") << QByteArray("wVy") << u"alpha beta gamma"_s << 6;
        QTest::newRow("with the other end moved") << QByteArray("wveoby") << u"alpha beta"_s << 0;
        QTest::newRow("a word") << QByteArray("wlviwy") << u"beta"_s << 9;
        QTest::newRow("at once, a move") << QByteArray("wye") << u"beta"_s << 6;
        QTest::newRow("at once, a move with a count") << QByteArray("2yw") << u"alpha beta"_s << 0;
        QTest::newRow("at once, a move of two keys") << QByteArray("Gygg") << u"alpha beta gamma\n(alpha b)\nline 23"_s << 0;
        QTest::newRow("at once, a word") << QByteArray("wlyiw") << u"beta"_s << 6;
        QTest::newRow("at once, a line") << QByteArray("wyy") << u"alpha beta gamma"_s << 6;
        QTest::newRow("at once, lines") << QByteArray("w2yy") << u"alpha beta gamma\n(alpha b)"_s << 6;
        QTest::newRow("nothing to copy") << QByteArray("wy\r") << QString() << 6;
    }

    void copies()
    {
        QFETCH(QByteArray, keys);
        QFETCH(QString, copied);
        QFETCH(int, column);
        QGuiApplication::clipboard()->clear();
        browse();
        press(keys);
        QCOMPARE(QGuiApplication::clipboard()->text(), copied);
        QCOMPARE(place(), std::pair(0, column));
        QCOMPARE(pane_->view().marking(), terminal_core::MarkSelection::None);
        QCOMPARE(received_, QByteArray());
    }

    void waitsForACharacterAfterThePalette()
    {
        browse();
        QQuickItem palette;
        palette.setParentItem(pane_->window()->contentItem());
        palette.forceActiveFocus();
        QVERIFY(manager_->execute(u"terminal.markMode.moveToCharacter"_s));
        pane_->view().forceActiveFocus();
        press("g");
        QCOMPARE(place(), std::pair(0, 11));
    }

    // Which would otherwise go on in the program.
    void leavesNothingOfTheKeyHeldDown()
    {
        browse();
        press("i");
        QKeyEvent held(QEvent::KeyPress, Qt::Key_I, Qt::NoModifier, u"i"_s, true);
        QCoreApplication::sendEvent(pane_->window(), &held);
        QVERIFY(!pane_->view().marking());
        QCOMPARE(received_, QByteArray());
    }

    void hearsNothingFromOtherTerminals()
    {
        browse();
        TerminalPane other(std::make_unique<TerminalSession>(terminal_core::Options(),
            [](const terminal_core::Size&, TerminalTransport::Callbacks, QString*) { return nullptr; }));
        other.setCompanions({&other, pane_});
        QKeyEvent key(QEvent::KeyPress, Qt::Key_X, Qt::NoModifier, u"x"_s);
        QCoreApplication::sendEvent(&other.view(), &key);
        QCOMPARE(received_, QByteArray());
        press("i");
        QCoreApplication::sendEvent(&other.view(), &key);
        QCOMPARE(received_, "x");
    }

    void goesStepByStep()
    {
        browse();
        QVERIFY(sign());
        press("v");
        QCOMPARE(pane_->view().marking(), terminal_core::MarkSelection::Characters);
        press("V"); // Another kind goes on, the same one ends it.
        QCOMPARE(pane_->view().marking(), terminal_core::MarkSelection::Lines);
        press("V");
        QCOMPARE(pane_->view().marking(), terminal_core::MarkSelection::None);
        press("v\x1b");
        QCOMPARE(pane_->view().marking(), terminal_core::MarkSelection::None);
        press("\x1b");
        QVERIFY(!pane_->view().marking());
        QTRY_VERIFY(!sign());
        press("i"); // The program's again.
        QCOMPARE(received_, "i");
        enter();
        press("i");
        QVERIFY(!pane_->view().marking());
        QCOMPARE(received_, "i");
    }

    void signDoesNotCoverThePlace()
    {
        browse();
        const terminal_core::Size size = pane_->view().gridSize();
        callbacks_.received(QByteArray(size.columns * size.rows, 'x'));
        press("i");
        enter();
        press("G$");
        QCOMPARE(place(), std::pair(size.rows - 1, size.columns - 1));
        const auto covers = [this] {
            return QRectF(sign()->position(), sign()->size()).intersects(pane_->view().cursorRectangle());
        };
        QTRY_COMPARE(pane_->view().cursorRectangle(), pane_->view().cellRectangle(size.columns - 1, size.rows - 1));
        QVERIFY(!covers());
        press("k");
        QTRY_COMPARE(pane_->view().cursorRectangle(), pane_->view().cellRectangle(size.columns - 1, size.rows - 2));
        QVERIFY(!covers());
    }

    void finds()
    {
        browse();
        press("2j/");
        press("alpha");
        QTRY_COMPARE(place(), std::pair(0, 0)); // Round at the end.
        press("\x1b"); // Back to where it was.
        QCOMPARE(place(), std::pair(2, 0));
        press("?alpha");
        QTRY_COMPARE(place(), std::pair(1, 1));
        press("\r");
        QVERIFY(pane_->view().hasActiveFocus());
        press("n");
        QCOMPARE(place(), std::pair(0, 0));
        press("N");
        QCOMPARE(place(), std::pair(1, 1));
        press("i");
        QCOMPARE(pane_->view().searchProgress(), terminal_core::SearchProgress());
        QCOMPARE(received_, QByteArray());
    }

    void staysWithAnEndedProgram()
    {
        browse();
        callbacks_.ended({});
        press("vl\r");
        QCOMPARE(place(), std::pair(0, 1));
        QVERIFY(pane_->view().marking()); // It has not started again.
    }

private:
    void enter() { QTest::keyClick(pane_->window(), Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier); }
    void browse()
    {
        callbacks_.received("alpha beta gamma\r\n(alpha b)\r\n\x1b]133;A\x07line 23\r\n");
        enter();
        QVERIFY(pane_->view().marking());
        press("gg");
        QCOMPARE(place(), std::pair(0, 0));
    }
    void press(QByteArrayView keys)
    {
        for (const char key : keys) {
            const bool shift = (key >= 'A' && key <= 'Z') || QByteArrayView("~!@#$%^&*()_+{}|:\"<>?").contains(key);
            QTest::keyClick(pane_->window(), key, shift ? Qt::ShiftModifier : Qt::NoModifier);
        }
    }
    [[nodiscard]] std::pair<int, int> place() const
    {
        const auto cursor = pane_->session().terminal()->access([](Terminal& terminal) { return terminal.frame().cursor; });
        return {cursor.row, cursor.column};
    }
    [[nodiscard]] QQuickItem* sign() const { return pane_->findChild<QQuickItem*>(u"TerminalMarkSign"_s); }

    std::unique_ptr<WindowManager> manager_;
    std::unique_ptr<QuickWorkspace> workspace_;
    TerminalTransport::Callbacks callbacks_;
    QByteArray received_;
    TerminalPane* pane_ = nullptr;
};

QTEST_MAIN(TerminalMarksTest)
#include "terminal_marks_test.moc"
