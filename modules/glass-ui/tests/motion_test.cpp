// SPDX-License-Identifier: MIT
#include "motion/menu_motion.hpp"
#include "motion/press_motion.hpp"
#include "motion/slide_motion.hpp"

#include <QTest>

using namespace glass_ui;

class MotionTest : public QObject {
    Q_OBJECT
private slots:
    void spring_isWhereItWouldBeAtAnyFrameRate_data();
    void spring_isWhereItWouldBeAtAnyFrameRate();
    void spring_arrives_data();
    void spring_arrives();
    void spring_keepsItsSpeedForANewTarget();
    void pressedGlass_growsAndComesBack();
    void pulledGlass_followsThePointerALittle();
    void lightOfAPress_staysUnderThePointer();
    void pressWithoutASize_ends();
    void slidingKnob_stretchesOnItsWayAndHasItsShapeBackWhenItStops();
    void menu_comesOutOfItsButtonAndGoesBack_data();
    void menu_comesOutOfItsButtonAndGoesBack();
    void menu_turnsBackOnItsWay();
};

void MotionTest::spring_isWhereItWouldBeAtAnyFrameRate_data()
{
    QTest::addColumn<double>("damping");
    QTest::newRow("swings") << 0.4;
    QTest::newRow("critical") << 1.0;
    QTest::newRow("creeps") << 1.7;
}

void MotionTest::spring_isWhereItWouldBeAtAnyFrameRate()
{
    QFETCH(double, damping);
    const Spring spring{0.3, damping};
    SpringState once{0, 5, 1};
    SpringState often = once;
    once.advance(spring, 0.1);
    for (int frame = 0; frame < 24; ++frame)
        often.advance(spring, 0.1 / 24);
    QVERIFY(std::abs(once.value - often.value) < 1e-9);
    QVERIFY(std::abs(once.velocity - often.velocity) < 1e-7);
}

void MotionTest::spring_arrives_data()
{
    spring_isWhereItWouldBeAtAnyFrameRate_data();
}

void MotionTest::spring_arrives()
{
    QFETCH(double, damping);
    const Spring spring{0.3, damping};
    SpringState state{0, 0, 1};
    QVERIFY(!state.settled(spring, 0.01));
    state.advance(spring, 5);
    QVERIFY(state.settled(spring, 0.01));
    QVERIFY(std::abs(state.value - 1) < 0.01);
}

void MotionTest::spring_keepsItsSpeedForANewTarget()
{
    const Spring spring{0.3, 1};
    SpringState state{0, 0, 1};
    state.advance(spring, 0.05);
    const double before = state.value;
    // Turned around, it first runs on the way it was going.
    state.target = 0;
    state.advance(spring, 0.001);
    QVERIFY(state.value > before);
}

void MotionTest::pressedGlass_growsAndComesBack()
{
    PressMotion motion;
    motion.setSize({80, 30});
    QVERIFY(!motion.moving());
    motion.press({40, 15});
    motion.advance(5);
    QVERIFY(motion.scale().x() > 1);
    QVERIFY(motion.scale().y() > 1);
    QVERIFY(motion.light().narrow > 0);
    QVERIFY(!motion.moving()); // held still, nothing has to be drawn

    motion.release();
    QVERIFY(motion.moving());
    double smallest = 1;
    for (int count = 0; count < 60; ++count) {
        motion.advance(1.0 / 120);
        smallest = std::min(smallest, motion.scale().x());
    }
    QVERIFY(smallest < 1); // swings back a little too far
    motion.advance(5);
    QVERIFY(!motion.moving());
    QCOMPARE(motion.scale(), QPointF(1, 1));
    QCOMPARE(motion.translation(), QPointF(0, 0));
    QCOMPARE(motion.light().narrow, 0.0);
    QCOMPARE(motion.light().wide, 0.0);
}

void MotionTest::pulledGlass_followsThePointerALittle()
{
    PressMotion motion;
    motion.setSize({80, 30});
    motion.press({40, 15});
    motion.advance(5);
    const QPointF held = motion.scale();
    motion.move({400, 15});
    motion.advance(5);
    QVERIFY(motion.translation().x() > 0);
    QVERIFY(motion.translation().x() < 360);
    QCOMPARE(motion.translation().y(), 0.0);
    // Stretched along the pull, thinner across it.
    QVERIFY(motion.scale().x() > held.x());
    QVERIFY(motion.scale().y() < held.y());
}

void MotionTest::lightOfAPress_staysUnderThePointer()
{
    PressMotion motion;
    motion.setSize({200, 200});
    motion.press({20, 20});
    QCOMPARE(motion.light().position, QPointF(20, 20));
    motion.move({150, 90});
    motion.advance(5);
    QCOMPARE(motion.light().position, QPointF(150, 90));
    motion.release();
    motion.advance(5);
    // A new press lights up where it is, not on a way from the last one.
    motion.press({30, 30});
    QCOMPARE(motion.light().position, QPointF(30, 30));
}

// As a glass that is held down before it is laid out, or shrinks to nothing.
void MotionTest::pressWithoutASize_ends()
{
    PressMotion motion;
    motion.press({0, 0});
    motion.advance(5);
    QVERIFY(!motion.moving());
    QCOMPARE(motion.scale(), QPointF(1, 1));
    motion.setSize({80, 30});
    motion.advance(5);
    QVERIFY(!motion.moving());
    QVERIFY(motion.scale().x() > 1);
    motion.setSize({80, 0});
    motion.advance(5);
    QVERIFY(!motion.moving());
    QCOMPARE(motion.scale(), QPointF(1, 1));
}

void MotionTest::slidingKnob_stretchesOnItsWayAndHasItsShapeBackWhenItStops()
{
    SlideMotion motion;
    motion.setSize({26, 20});
    const double frame = 1.0 / 120;
    motion.advance(frame, {0, 10}, true);
    QVERIFY(motion.settled());
    double x = 0;
    double widest = 1;
    for (int count = 1; count <= 24; ++count) {
        x += count; // ever faster
        motion.advance(frame, {x, 10}, true);
        widest = std::max(widest, motion.scale().x());
    }
    QVERIFY(widest > 1.01);
    QVERIFY(!motion.settled());
    // Still held, but the pointer stands still.
    for (int count = 0; count < 600 && !motion.settled(); ++count)
        motion.advance(frame, {x, 10}, true);
    QVERIFY(motion.settled());
    QCOMPARE(motion.scale(), QPointF(1, 1));
    QCOMPARE(motion.translation(), QPointF(0, 0));
}

namespace {

const QRectF button(300, 0, 28, 28);
const QRectF rows(138, 0, 190, 260);

// Whether it came to rest within some seconds.
bool settles(MenuMotion& motion)
{
    for (int frame = 0; frame < 300 && !motion.settled(); ++frame)
        motion.advance(1 / 60.0);
    return motion.settled();
}

} // namespace

void MotionTest::menu_comesOutOfItsButtonAndGoesBack_data()
{
    QTest::addColumn<bool>("still");
    QTest::newRow("flowing") << false;
    QTest::newRow("fading") << true;
}

void MotionTest::menu_comesOutOfItsButtonAndGoesBack()
{
    QFETCH(bool, still);
    MenuMotion motion;
    motion.setStill(still);
    motion.setPlaces(button, rows, 24);

    motion.setOpen(true);
    motion.advance(1 / 60.0);
    QCOMPARE(button.adjusted(-20, -20, 20, 20).contains(motion.menu().rect), !still);
    QVERIFY(settles(motion));
    QCOMPARE(motion.menu().rect, rows);
    QCOMPARE(motion.menu().radius, 24.0);
    QCOMPARE(motion.menuShown(), 1.0);
    QCOMPARE(motion.buttonShown(), 0.0);
    QCOMPARE(motion.blur(), 0.0);

    motion.setOpen(false);
    QVERIFY(settles(motion));
    QCOMPARE(motion.button().rect, button);
    QCOMPARE(motion.menuShown(), 0.0);
    QCOMPARE(motion.buttonShown(), 1.0);
}

void MotionTest::menu_turnsBackOnItsWay()
{
    MenuMotion motion;
    motion.setPlaces(button, rows, 24);
    motion.setOpen(true);
    for (int frame = 0; frame < 8; ++frame)
        motion.advance(1 / 60.0);
    const QRectF before = motion.menu().rect;
    motion.setOpen(false);
    QCOMPARE(motion.menu().rect, before);
    QVERIFY(settles(motion));
    QCOMPARE(motion.button().rect, button);
}

QTEST_APPLESS_MAIN(MotionTest)
#include "motion_test.moc"
