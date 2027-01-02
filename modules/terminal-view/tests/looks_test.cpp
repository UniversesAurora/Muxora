#include "contrast.hpp"
#include "cursor_animation.hpp"

#include <QtTest>

using namespace terminal_view;
using namespace terminal_view::detail;
using terminal_core::Rgb;

namespace {
constexpr double frame = 1.0 / 60;
constexpr QSizeF cell{10, 20};
QRectF at(int column, int row) { return {{column * cell.width(), row * cell.height()}, cell}; }
} // namespace

// What changes how the terminal looks without the terminal: how the cursor
// moves and blinks, and which colours text gets.
class LooksTest final : public QObject {
    Q_OBJECT

private slots:
    void slides()
    {
        CursorAnimation cursor;
        cursor.moveTo(at(0, 0), cell, CursorMotion::Jump);
        QVERIFY(!cursor.active());
        cursor.moveTo(at(1, 0), cell, CursorMotion::Slide);
        QCOMPARE(cursor.look().offset, QPointF(-10, 0)); // Still where it was.
        cursor.advance(frame);
        const double first = cursor.look().offset.x();
        QVERIFY(first > -10 && first < 0);
        // The next key comes before it has arrived: it goes on from there.
        cursor.moveTo(at(2, 0), cell, CursorMotion::Slide);
        QCOMPARE(cursor.look().offset.x(), first - 10);
        for (int i = 0; i < 60 && cursor.active(); ++i)
            cursor.advance(frame);
        QVERIFY(!cursor.active());
        QCOMPARE(cursor.look().offset, QPointF());
    }

    void slidesOnWhileOutputArrivesAtTheSamePlace()
    {
        CursorAnimation cursor;
        CursorAnimation undisturbed;
        cursor.moveTo(at(0, 0), cell, CursorMotion::Jump);
        undisturbed.moveTo(at(0, 0), cell, CursorMotion::Jump);
        cursor.moveTo(at(5, 0), cell, CursorMotion::Slide);
        undisturbed.moveTo(at(5, 0), cell, CursorMotion::Slide);

        for (int i = 0; i < 10 && undisturbed.active(); ++i) {
            undisturbed.advance(frame);
            cursor.advance(frame);
            cursor.moveTo(at(5, 0), cell, CursorMotion::Slide);
            QCOMPARE(cursor.look().offset, undisturbed.look().offset);
            QCOMPARE(cursor.active(), undisturbed.active());
        }
        QVERIFY(!cursor.active());

        // Scrolling or losing focus at that same place still stops the slide at once.
        cursor.moveTo(at(0, 0), cell, CursorMotion::Jump);
        cursor.moveTo(at(5, 0), cell, CursorMotion::Slide);
        cursor.advance(frame);
        QVERIFY(cursor.active());
        cursor.moveTo(at(5, 0), cell, CursorMotion::Jump);
        QVERIFY(!cursor.active());
        QCOMPARE(cursor.look().offset, QPointF());
    }

    void leavesATrail()
    {
        CursorAnimation cursor;
        cursor.moveTo(at(0, 0), cell, CursorMotion::Jump);
        cursor.moveTo(at(1, 0), cell, CursorMotion::Trail);
        QVERIFY(!cursor.look().trail); // Not while typing.
        cursor.moveTo(at(30, 0), cell, CursorMotion::Trail);
        QCOMPARE(cursor.look().offset, QPointF());
        cursor.advance(frame);
        QVERIFY(cursor.look().trail);
        const Corners trail = *cursor.look().trail;
        // The front is further on than the end.
        QVERIFY(at(30, 0).right() - trail[1].x() < at(30, 0).left() - trail[0].x());
        for (int i = 0; i < 120 && cursor.active(); ++i)
            cursor.advance(frame);
        QVERIFY(!cursor.active());

        cursor.moveTo(at(0, 0), cell, CursorMotion::Trail);
        cursor.moveTo(at(5, 5), cell, CursorMotion::Jump); // Something else is seen.
        QVERIFY(!cursor.look().trail);
    }

    void blinksForAWhile_data()
    {
        QTest::addColumn<CursorBlink>("kind");
        QTest::newRow("smooth") << CursorBlink::Smooth;
        QTest::newRow("phase") << CursorBlink::Phase;
        QTest::newRow("expand") << CursorBlink::Expand;
    }

    void blinksForAWhile()
    {
        QFETCH(CursorBlink, kind);
        CursorAnimation cursor;
        const auto shown = [&] { return cursor.look().opacity * cursor.look().height; };
        cursor.blink(kind, 0.5);
        QCOMPARE(shown(), 1.0);
        cursor.advance(0.5);
        QCOMPARE(shown(), 0.0);
        cursor.advance(0.5);
        QCOMPARE(shown(), 1.0);
        for (int i = 0; i < 60 && cursor.active(); ++i)
            cursor.advance(0.5);
        QVERIFY(!cursor.active());
        QCOMPARE(shown(), 1.0);
    }

    void makesTextReadable_data()
    {
        QTest::addColumn<Rgb>("text");
        QTest::addColumn<Rgb>("ground");
        QTest::addColumn<bool>("lighter");
        QTest::newRow("blue on black") << 0xff0037dau << 0xff0c0c0cu << true;
        QTest::newRow("yellow on white") << 0xffffff00u << 0xffffffffu << false;
        QTest::newRow("the same, dark") << 0xff101010u << 0xff101010u << true;
        // White would not be enough, so it has to pass the ground.
        QTest::newRow("light on a light grey") << 0xffd0d0d0u << 0xffc0c0c0u << false;
    }

    void makesTextReadable()
    {
        QFETCH(Rgb, text);
        QFETCH(Rgb, ground);
        QFETCH(bool, lighter);
        QVERIFY(contrast(text, ground) < 4.5);
        const Rgb shown = readable(text, ground, 4.5);
        QVERIFY(contrast(shown, ground) >= 4.5);
        QVERIFY(contrast(shown, ground) < 5); // No more than it takes.
        QCOMPARE(contrast(shown, 0xff000000) > contrast(text, 0xff000000), lighter);
    }

    void leavesReadableText()
    {
        QCOMPARE(contrast(0xffffffff, 0xff000000), 21.0);
        QCOMPARE(readable(0xffcccccc, 0xff0c0c0c, 4.5), 0xffccccccu);
        // Nothing has that much on grey: as far as it goes.
        QCOMPARE(readable(0xff808080, 0xff909090, 21), 0xff000000u);
    }
};

QTEST_APPLESS_MAIN(LooksTest)
#include "looks_test.moc"
