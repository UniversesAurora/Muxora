// SPDX-License-Identifier: MIT
#include "material/glass_recipe.hpp"
#include "motion/lens_motion.hpp"
#include "motion/menu_motion.hpp"
#include "motion/press_motion.hpp"
#include "motion/scroll_motion.hpp"
#include "motion/submenu_motion.hpp"

#include <QLineF>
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
    void turnedWheel_scrollsAllTheWay();
    void turnedWheel_losesNoTimeToTurnsWithinAFrame();
    void pressedGlass_growsAndComesBack();
    void glassPulledFarAway_keepsItsShape_data();
    void glassPulledFarAway_keepsItsShape();
    void pulledGlass_followsThePointerALittle();
    void pressedButton_movesAsInIpadOs_data();
    void pressedButton_movesAsInIpadOs();
    void lightOfAPress_staysUnderThePointer();
    void pressWithoutASize_ends();
    void heldKnob_hasItsShapeBackWhenItStops();
    void tappedSwitch_movesAsInIpadOs();
    void liftedKnob_turnsToGlassAsInIpadOs();
    void menu_comesOutOfItsButtonAndGoesBack_data();
    void menu_comesOutOfItsButtonAndGoesBack();
    void menu_turnsBackOnItsWay();
    void menu_movesAsInIos_data();
    void menu_movesAsInIos();
    void menu_comesOutOfItsButtonThoughItsSizeIsKnownLater();
    void pulledMenu_givesWayAsInIpadOs_data();
    void pulledMenu_givesWayAsInIpadOs();
    void submenu_movesAsInIpadOs_data();
    void submenu_movesAsInIpadOs();
    void submenu_goesBackToItsRow_data();
    void submenu_goesBackToItsRow();
    void menu_closeEndsCleanlyWithoutLeftoverDroplet_data();
    void menu_closeEndsCleanlyWithoutLeftoverDroplet();
    void menu_quickReversalKeepsPositionAndClearsButtonKick_data();
    void menu_quickReversalKeepsPositionAndClearsButtonKick();
    void menuAndSubmenu_stillEndsImmediately();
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

void MotionTest::turnedWheel_scrollsAllTheWay()
{
    ScrollMotion motion;
    double at = 0;
    for (int i = 0; i < 5; ++i) {
        motion.scrollBy(100, at, 0, 10000);
        const double next = motion.advance(0.02);
        QVERIFY(next > at);
        at = next;
    }
    while (motion.running())
        at = motion.advance(0.02);
    QCOMPARE(at, 500.0);
    motion.scrollBy(-800, at, 0, 10000);
    while (motion.running())
        at = motion.advance(0.02);
    QCOMPARE(at, 0.0);
}

// A wheel that spins freely turns several times between two frames.
void MotionTest::turnedWheel_losesNoTimeToTurnsWithinAFrame()
{
    ScrollMotion once, often;
    double a = 0, b = 0;
    for (int frame = 0; frame < 30; ++frame) {
        once.scrollBy(400, a, 0, 1e6);
        for (int i = 0; i < 4; ++i)
            often.scrollBy(100, b, 0, 1e6);
        a = once.advance(0.008);
        b = often.advance(0.008);
    }
    QVERIFY(a > 3000);
    QVERIFY(std::abs(a - b) < a / 20);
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
    QVERIFY(motion.light().glares[0].opacity > 0);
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
    QCOMPARE(motion.light().glares[0].opacity, 0.0);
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

// A mouse goes much further than the finger that all this is made for.
void MotionTest::glassPulledFarAway_keepsItsShape_data()
{
    QTest::addColumn<PressMotion::Kind>("kind");
    QTest::addColumn<QSizeF>("size");
    QTest::newRow("round button") << PressMotion::Kind::Button << QSizeF(28, 28);
    QTest::newRow("long button") << PressMotion::Kind::Button << QSizeF(200, 36);
    QTest::newRow("menu") << PressMotion::Kind::Menu << QSizeF(236, 316);
}

void MotionTest::glassPulledFarAway_keepsItsShape()
{
    QFETCH(PressMotion::Kind, kind);
    QFETCH(QSizeF, size);
    PressMotion motion;
    motion.setKind(kind);
    motion.setSize(size);
    const QPointF middle(size.width() / 2, size.height() / 2);
    motion.press(middle);
    motion.advance(5);
    const QPointF held = motion.scale();
    for (const QPointF& way : {QPointF(3000, 0), QPointF(0, -3000)}) {
        motion.move(middle + way);
        motion.advance(5);
        const QPointF change = motion.scale() - held;
        QVERIFY2(std::max(std::abs(change.x()), std::abs(change.y())) < 0.1, qPrintable(QDebug::toString(motion.scale())));
        QVERIFY2(std::hypot(motion.translation().x() / size.width(), motion.translation().y() / size.height()) < 0.15,
                 qPrintable(QDebug::toString(motion.translation())));
    }
}

// Pressed in the middle, pulled out of the glass and past it, and released.
struct Pull {
    double from, till; // seconds
    QPointF to;
};
struct Seen {
    double time;
    QPointF scale, translation;
};

void MotionTest::pressedButton_movesAsInIpadOs_data()
{
    QTest::addColumn<QSizeF>("size");
    QTest::addColumn<QList<Pull>>("pulls");
    QTest::addColumn<double>("released");
    QTest::addColumn<QList<Seen>>("seen");
    QTest::newRow("round") << QSizeF(44, 44) << QList<Pull>{{0.5905, 0.6905, {130, 22}}, {1.2265, 1.3465, {-40, 22}}} << 1.892
                           << QList<Seen>{{0.0760, {1.256, 1.256}, {0, 0}},
                                          {0.1761, {1.392, 1.392}, {0, 0}},
                                          {0.3760, {1.362, 1.362}, {0, 0}},
                                          {0.7260, {1.393, 1.334}, {1.79, 0}},
                                          {0.8260, {1.414, 1.314}, {3.00, 0}},
                                          {1.3761, {1.374, 1.353}, {-0.25, 0}},
                                          {1.7761, {1.386, 1.341}, {-1.39, 0}},
                                          {1.9761, {1.172, 1.152}, {-0.52, 0}},
                                          {2.1261, {0.895, 0.908}, {0.24, 0}},
                                          {2.3260, {1.030, 1.027}, {-0.08, 0}}};
    QTest::newRow("long") << QSizeF(200, 44) << QList<Pull>{{0.6475, 0.7475, {100, 150}}, {1.2575, 1.3575, {280, 22}}} << 1.901
                          << QList<Seen>{{0.1341, {1.077, 1.077}, {0, 0}},
                                         {0.8341, {1.064, 1.097}, {0, 0.79}},
                                         {1.2346, {1.061, 1.099}, {0, 0.90}},
                                         {1.4341, {1.092, 1.068}, {2.97, 0.09}},
                                         {1.8341, {1.097, 1.063}, {3.84, 0}},
                                         {2.0341, {1.010, 1.007}, {0.38, 0}},
                                         {2.1340, {0.991, 0.994}, {-0.33, 0}}};
}

void MotionTest::pressedButton_movesAsInIpadOs()
{
    QFETCH(QSizeF, size);
    QFETCH(QList<Pull>, pulls);
    QFETCH(double, released);
    QFETCH(QList<Seen>, seen);
    PressMotion motion;
    motion.setSize(size);
    const QPointF middle(size.width() / 2, size.height() / 2);
    motion.press(middle);
    constexpr double step = 0.001;
    double time = 0;
    for (const Seen& expected : seen) {
        for (; time < expected.time; time += step) {
            QPointF from = middle;
            for (const Pull& pull : pulls) {
                if (time >= pull.from && time < pull.till + step)
                    motion.move(from + (pull.to - from) * std::min(1.0, (time - pull.from) / (pull.till - pull.from)));
                from = pull.to;
            }
            if (time < released && time + step >= released)
                motion.release();
            motion.advance(step);
        }
        const QPointF scale = motion.scale() - expected.scale;
        const QPointF translation = motion.translation() - expected.translation;
        if (std::max(std::abs(scale.x()), std::abs(scale.y())) > 0.015
            || std::max(std::abs(translation.x()), std::abs(translation.y())) > 0.2)
            QFAIL(qPrintable(QStringLiteral("after %1 s: scale %2, %3, moved by %4, %5")
                                 .arg(expected.time).arg(motion.scale().x()).arg(motion.scale().y()).arg(motion.translation().x()).arg(motion.translation().y())));
    }
}

void MotionTest::lightOfAPress_staysUnderThePointer()
{
    PressMotion motion;
    motion.setSize({200, 200});
    motion.press({20, 20});
    QCOMPARE(motion.light().glares[0].position, QPointF(20, 20));
    QCOMPARE(motion.glareAt({20, 20}), 0.0); // not yet
    motion.move({150, 90});
    motion.advance(5);
    QCOMPARE(motion.light().glares[0].position, QPointF(150, 90));
    motion.move({-40, 90}); // outside it goes no further than the edge
    motion.advance(5);
    QCOMPARE(motion.light().glares[0].position, QPointF(0, 90));
    // What the glass carries is lit most where the light is.
    QVERIFY(motion.glareAt({0, 90}) > motion.glareAt({100, 90}));
    QVERIFY(motion.glareAt({100, 90}) > 0);
    motion.release();
    motion.advance(5);
    motion.press({30, 30});
    QCOMPARE(motion.light().glares[0].position, QPointF(30, 30));
    motion.advance(0.1);
    motion.release();
    motion.advance(0.1);
    // A new press lights up where it is, while the light of the last one goes on fading.
    const auto last = motion.light().glares[0];
    motion.press({90, 60});
    QCOMPARE(motion.light().glares[0].position, QPointF(90, 60));
    QCOMPARE(motion.light().glares[1].position, QPointF(30, 30));
    QCOMPARE(motion.light().glares[1].opacity, last.opacity);
    motion.advance(0.1);
    QVERIFY(motion.light().glares[1].opacity < last.opacity);
    QVERIFY(motion.light().glares[1].radius > last.radius);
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

    PressMotion menu; // which is still swinging then
    menu.setKind(PressMotion::Kind::Menu);
    menu.setSize({200, 300});
    menu.press({100, 100});
    menu.move({100, 250});
    menu.advance(0.05);
    menu.setSize({200, 0});
    menu.move({100, 200});
    menu.advance(5);
    QVERIFY(!menu.moving());
}

void MotionTest::heldKnob_hasItsShapeBackWhenItStops()
{
    LensMotion motion;
    motion.setSizes({20, 16}, {26, 20});
    motion.hold();
    const double frame = 1.0 / 120;
    double x = 0;
    double widest = 1;
    for (int count = 0; count <= 24; ++count) {
        x += count; // ever faster
        motion.advance(frame, {x, 10});
        widest = std::max(widest, motion.scale().x());
    }
    QVERIFY(widest > 1.01);
    QVERIFY(!motion.settled());
    // Still held, but the pointer stands still.
    for (int count = 0; count < 600 && !motion.settled(); ++count)
        motion.advance(frame, {x, 10});
    QVERIFY(motion.settled());
    QCOMPARE(motion.scale(), QPointF(1, 1));
    QCOMPARE(motion.translation(), QPointF(0, 0));
    QCOMPARE(motion.growth(), 1.0);
}

// A finger on a switch for 60 ms. The numbers are those of its layers on an
// iPad, in points: how wide and high the knob is drawn, and where its middle is.
void MotionTest::tappedSwitch_movesAsInIpadOs()
{
    const QSizeF atRest(37, 24);
    const QSizeF held(58, 38.33);
    LensMotion motion;
    motion.setSizes(atRest, held);
    SpringState way{20.5, 0, 20.5};
    motion.hold();
    struct Seen {
        int milliseconds;
        double width, height, middle;
    };
    const Seen seen[]{{170, 60.9, 39.5, 35.7}, {270, 54.8, 34.1, 40.4}, {370, 41.7, 27.1, 42.4}, {470, 35.9, 24.2, 42.9}, {570, 35.4, 23.7, 42.8}, {720, 36.9, 24.1, 42.5}};
    int time = 0;
    for (const auto& expected : seen) {
        for (; time < expected.milliseconds; time += 10) {
            if (time == 60) {
                motion.release();
                way.target = 42.5;
            }
            way.advance({0.3, 1}, 0.01);
            motion.advance(0.01, {way.value, 14});
        }
        const QSizeF size = atRest + (held - atRest) * motion.growth();
        const double width = size.width() * motion.scale().x();
        const double height = size.height() * motion.scale().y();
        const double middle = way.value + motion.translation().x();
        const auto differs = [](double ours, double theirs) { return std::abs(ours - theirs) > 2; };
        if (differs(width, expected.width) || differs(height, expected.height) || differs(middle, expected.middle))
            QFAIL(qPrintable(QStringLiteral("after %1 ms: %2 x %3 at %4").arg(time).arg(width).arg(height).arg(middle)));
    }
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

// How far the lens has formed, how high it is by then, how much it bends and
// blurs what is behind it.
void MotionTest::liftedKnob_turnsToGlassAsInIpadOs()
{
    struct Seen {
        double formed, height, bend, blur;
    };
    const Seen seen[]{{0.280, 28.0, 38.5, 4.32}, {0.756, 34.8, 19.0, 1.46}, {1.026, 38.7, 7.9, 0}, {1.111, 39.9, 4.5, 0}};
    for (const auto& expected : seen) {
        GlassTraits traits;
        traits.material = GlassMaterial::SwitchLens;
        traits.shortSide = expected.height;
        const GlassRecipe glass = glassRecipe(traits).formed(expected.formed);
        if (std::abs(glass.lensAmount - expected.bend) > 1 || std::abs(glass.blurRadius - expected.blur) > 0.1)
            QFAIL(qPrintable(QStringLiteral("at %1: bends %2, blurs %3").arg(expected.formed).arg(glass.lensAmount).arg(glass.blurRadius)));
    }
}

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
    QCOMPARE(motion.menu().shown, 1.0);
    QCOMPARE(motion.menu().blur, 0.0);
    QCOMPARE(motion.button().shown, 0.0);

    motion.setOpen(false);
    QVERIFY(settles(motion));
    QCOMPARE(motion.button().rect, button);
    QCOMPARE(motion.menu().shown, 0.0);
    QCOMPARE(motion.button().shown, 1.0);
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

// Where the two are in the layers of iOS 27.3 during the animation.
void MotionTest::menu_movesAsInIos_data()
{
    QTest::addColumn<bool>("opening");
    QTest::addColumn<double>("milliseconds");
    QTest::addColumn<QPointF>("menuMiddle");
    QTest::addColumn<QSizeF>("menuSize");
    QTest::addColumn<QPointF>("buttonMiddle");
    QTest::newRow("a drop at the button") << true << 49.5 << QPointF(333.6, 167.0) << QSizeF(74.9, 83.0) << QPointF(354.9, 121.9);
    QTest::newRow("thrown away") << true << 82.9 << QPointF(304.6, 229.8) << QSizeF(135.7, 165.2) << QPointF(347.6, 132);
    QTest::newRow("an egg") << true << 116.1 << QPointF(280.2, 275.9) << QSizeF(186.7, 244.4) << QPointF(341.6, 140.5);
    QTest::newRow("swinging back") << true << 182.8 << QPointF(253.4, 293.8) << QSizeF(242.8, 342.6) << QPointF(334.9, 149.8);
    QTest::newRow("a little too large") << true << 249.5 << QPointF(246.9, 278.5) << QSizeF(256.4, 368.1) << QPointF();
    QTest::newRow("leaving") << false << 50.7 << QPointF(266.8, 289.2) << QSizeF(214.7, 292.1) << QPointF();
    QTest::newRow("shrinking") << false << 133.9 << QPointF(315.2, 206.8) << QSizeF(113.4, 133.5) << QPointF(350.3, 112.9);
    QTest::newRow("nearly a button") << false << 233.9 << QPointF(351.2, 131.5) << QSizeF(38.1, 39.6) << QPointF(359.3, 100.7);
}

void MotionTest::menu_movesAsInIos()
{
    QFETCH(bool, opening);
    QFETCH(double, milliseconds);
    QFETCH(QPointF, menuMiddle);
    QFETCH(QSizeF, menuSize);
    QFETCH(QPointF, buttonMiddle);
    MenuMotion motion;
    motion.setPressedScale(1.06);
    motion.setPlaces({340, 90, 44, 44}, {125, 88.67, 250, 356}, 32);
    motion.setOpen(true);
    if (!opening) {
        QVERIFY(settles(motion));
        motion.setOpen(false);
    }
    motion.advance(milliseconds / 1000.0);

    const auto near = [](QPointF is, QPointF should) { return QLineF(is, should).length() < 1.5; };
    const QRectF menu = motion.menu().rect;
    QVERIFY2(near(menu.center(), menuMiddle), qPrintable(QDebug::toString(menu)));
    QVERIFY2(near({menu.width(), menu.height()}, {menuSize.width(), menuSize.height()}), qPrintable(QDebug::toString(menu)));
    const QPointF middle = motion.button().rect.center();
    QVERIFY2(buttonMiddle.isNull() || near(middle, buttonMiddle), qPrintable(QDebug::toString(middle)));
}

// The rows are laid out only once the menu is open.
void MotionTest::menu_comesOutOfItsButtonThoughItsSizeIsKnownLater()
{
    MenuMotion motion;
    motion.setPlaces(button, QRectF(rows.topLeft(), QSizeF(20, 10)), 24);
    motion.setOpen(true);
    motion.setPlaces(button, rows, 24);
    MenuMotion known;
    known.setPlaces(button, rows, 24);
    known.setOpen(true);
    for (MenuMotion* each : {&motion, &known})
        each->advance(0.05);
    QCOMPARE(motion.menu().rect, known.menu().rect);
    QCOMPARE(motion.menu().radius, known.menu().radius);
    QCOMPARE(motion.button().rect, known.button().rect);
}

// A menu of 236 x 316 points in the layers of iPadOS 27.3, pressed at (103, 35).
void MotionTest::pulledMenu_givesWayAsInIpadOs_data()
{
    QTest::addColumn<QPointF>("to");
    QTest::addColumn<double>("seconds"); // that the way there takes
    QTest::addColumn<double>("at");
    QTest::addColumn<QPointF>("scale");
    QTest::addColumn<QPointF>("translation");
    QTest::newRow("on its way to the right") << QPointF(503, 35) << 0.5 << 0.306 << QPointF(1.0224, 0.9776) << QPointF(5.42, 0);
    QTest::newRow("held at the right") << QPointF(503, 35) << 0.5 << 0.889 << QPointF(1.0482, 0.9518) << QPointF(11.94, 0);
    QTest::newRow("swinging along with a way down") << QPointF(103, 119) << 0.4 << 0.312 << QPointF(0.9933, 1.0040) << QPointF(0, 0.94);
}

void MotionTest::pulledMenu_givesWayAsInIpadOs()
{
    QFETCH(QPointF, to);
    QFETCH(double, seconds);
    QFETCH(double, at);
    QFETCH(QPointF, scale);
    QFETCH(QPointF, translation);
    const QPointF from(103, 35);
    PressMotion motion;
    motion.setKind(PressMotion::Kind::Menu);
    motion.setSize({236, 316});
    motion.press(from);
    motion.advance(1);
    const double frame = 1 / 120.0;
    for (double time = frame; time <= at; time += frame) {
        motion.move(from + (to - from) * std::min(1.0, time / seconds));
        motion.advance(frame);
    }
    const QPointF off = motion.scale() - scale;
    QVERIFY2(std::hypot(off.x() * 236, off.y() * 316) < 0.7, qPrintable(QDebug::toString(motion.scale())));
    QVERIFY2(QLineF(motion.translation(), translation).length() < 0.7, qPrintable(QDebug::toString(motion.translation())));
}

// The frame of a submenu in the layers of iPadOS 27.3, and of iOS 27.3 where
// it lies over its menu.
void MotionTest::submenu_movesAsInIpadOs_data()
{
    QTest::addColumn<bool>("over");
    QTest::addColumn<double>("milliseconds");
    QTest::addColumn<QRectF>("frame");
    QTest::newRow("beside, a flat drop") << false << 33.1 << QRectF(226.69, 144.93, 103.70, 40.91);
    QTest::newRow("beside, halfway") << false << 66.5 << QRectF(225.20, 138.26, 174.20, 113.93);
    QTest::newRow("beside, nearly there") << false << 99.8 << QRectF(224.36, 133.03, 213.97, 171.28);
    QTest::newRow("beside, at rest") << false << 2000.0 << QRectF(223.94, 130.04, 233.64, 203.94);
    QTest::newRow("over, leaving its row") << true << 33.0 << QRectF(8.8, 153.8, 232.0, 67.5);
    QTest::newRow("over, halfway") << true << 100.0 << QRectF(4.4, 144.4, 240.2, 169.3);
    QTest::newRow("over, nearly there") << true << 166.0 << QRectF(1.6, 141.0, 246.2, 244.1);
}

void MotionTest::submenu_movesAsInIpadOs()
{
    QFETCH(bool, over);
    QFETCH(double, milliseconds);
    QFETCH(QRectF, frame);
    SubmenuMotion motion;
    motion.setOver(over);
    if (over)
        motion.setPlaces({0, 140.3, 250, 292}, {10, 157, 230, 42});
    else
        motion.setPlaces({223.89, 129.67, 236, 206}, {8, 137.67, 218, 38});
    motion.setOpen(true);
    motion.advance(milliseconds / 1000);
    const QRectF rect = motion.rect();
    QVERIFY2(QLineF(rect.topLeft(), frame.topLeft()).length() < 1, qPrintable(QDebug::toString(rect)));
    QVERIFY2(QLineF(rect.bottomRight(), frame.bottomRight()).length() < 1.5, qPrintable(QDebug::toString(rect)));
}

void MotionTest::submenu_goesBackToItsRow_data()
{
    QTest::addColumn<bool>("over");
    QTest::newRow("beside") << false;
    QTest::newRow("over") << true;
}

void MotionTest::submenu_goesBackToItsRow()
{
    QFETCH(bool, over);
    const QRectF row(8, 100, 218, 38);
    const auto settles = [](SubmenuMotion& motion) {
        for (int frame = 0; frame < 300 && !motion.settled(); ++frame)
            motion.advance(1 / 60.0);
        return motion.settled();
    };
    SubmenuMotion motion;
    motion.setOver(over);
    motion.setPlaces(over ? QRectF(0, 90, 236, 260) : QRectF(224, 92, 236, 260), row);
    motion.setOpen(true);
    QVERIFY(settles(motion));
    QCOMPARE(motion.shown(), 1.0);
    motion.setOpen(false);
    QVERIFY(settles(motion));
    QCOMPARE(motion.shown(), 0.0);
    if (over)
        QCOMPARE(motion.rect(), row);
    else
        QVERIFY(motion.scale() < 0.5);
}

void MotionTest::menu_closeEndsCleanlyWithoutLeftoverDroplet_data()
{
    QTest::addColumn<QRectF>("origin");
    QTest::addColumn<QRectF>("menuRect");
    QTest::addColumn<bool>("replacesButton");
    QTest::newRow("replaces long capsule") << QRectF(100, 300, 200, 28) << QRectF(100, 20, 280, 260) << true;
    QTest::newRow("replaces round button") << button << rows << true;
    QTest::newRow("keeps button or vanished") << QRectF(100, 300, 200, 28) << QRectF(100, 20, 280, 260) << false;
}

void MotionTest::menu_closeEndsCleanlyWithoutLeftoverDroplet()
{
    QFETCH(QRectF, origin);
    QFETCH(QRectF, menuRect);
    QFETCH(bool, replacesButton);
    MenuMotion motion;
    motion.setReplacesButton(replacesButton);
    motion.setPlaces(origin, menuRect, 20);
    motion.setOpen(true);
    QVERIFY(settles(motion));

    motion.setOpen(false);
    MenuMotion::Drop prevButton = motion.button();
    MenuMotion::Drop prevMenu = motion.menu();
    int frames = 0;
    for (; frames < 300 && !motion.settled(); ++frames) {
        prevButton = motion.button();
        prevMenu = motion.menu();
        if (!replacesButton)
            QCOMPARE(prevButton.shown, 0.0);
        motion.advance(1 / 60.0);
    }
    QVERIFY(motion.settled());
    if (replacesButton) {
        // Right before handoff, the recovered silhouette matches the real control
        // and the shrinking menu drop no longer sticks out past it.
        const QRectF b = prevButton.rect;
        QVERIFY(std::abs(b.left() - origin.left()) < 0.25);
        QVERIFY(std::abs(b.right() - origin.right()) < 0.25);
        QVERIFY(std::abs(b.top() - origin.top()) < 0.25);
        QVERIFY(std::abs(b.bottom() - origin.bottom()) < 0.25);
        QVERIFY(b.adjusted(-0.5, -0.5, 0.5, 0.5).contains(prevMenu.rect));
        QVERIFY(prevMenu.glass <= 0.02);
        QVERIFY(prevMenu.shown <= 0.01);
        QCOMPARE(motion.button().rect, origin);
        QCOMPARE(motion.button().shown, 1.0);
        QCOMPARE(motion.menu().shown, 0.0);
    } else {
        // Without a hidden glass control to hand back to, all glass fades to zero
        // quickly instead of lingering as a small droplet at the origin.
        QVERIFY(frames < 30);
        QVERIFY(prevMenu.glass <= 0.05);
        QVERIFY(prevButton.glass <= 0.05);
        QCOMPARE(motion.menu().glass, 0.0);
        QCOMPARE(motion.button().glass, 0.0);
        QCOMPARE(motion.menu().shown, 0.0);
        QCOMPARE(motion.button().shown, 0.0);
    }
}

void MotionTest::menu_quickReversalKeepsPositionAndClearsButtonKick_data()
{
    QTest::addColumn<bool>("replacesButton");
    QTest::newRow("replaces button") << true;
    QTest::newRow("fades away") << false;
}

void MotionTest::menu_quickReversalKeepsPositionAndClearsButtonKick()
{
    QFETCH(bool, replacesButton);
    MenuMotion reference;
    reference.setReplacesButton(replacesButton);
    reference.setPlaces(button, rows, 24);
    reference.setOpen(true);
    QVERIFY(settles(reference));

    MenuMotion motion;
    motion.setReplacesButton(replacesButton);
    motion.setPlaces(button, rows, 24);
    motion.setOpen(true);
    QVERIFY(settles(motion));

    // Close briefly (before buttonTurns at 117.5 ms while button kick is active),
    // then reverse back open without jumping or leaving button kick stuck non-zero.
    motion.setOpen(false);
    motion.advance(0.05);
    const MenuMotion::Drop menuBefore = motion.menu();
    const MenuMotion::Drop buttonBefore = motion.button();
    motion.setOpen(true);
    QCOMPARE(motion.menu().rect, menuBefore.rect);
    QCOMPARE(motion.menu().glass, menuBefore.glass);
    QCOMPARE(motion.button().rect, buttonBefore.rect);
    QCOMPARE(motion.button().glass, buttonBefore.glass);

    QVERIFY(settles(motion));
    QCOMPARE(motion.menu().rect, reference.menu().rect);
    QCOMPARE(motion.menu().glass, 1.0);
    QCOMPARE(motion.menu().shown, 1.0);
    QVERIFY(QLineF(motion.button().rect.center(), reference.button().rect.center()).length() < 0.01);
}

void MotionTest::menuAndSubmenu_stillEndsImmediately()
{
    for (const bool replacesButton : {true, false}) {
        MenuMotion motion;
        motion.setReplacesButton(replacesButton);
        motion.setStill(true);
        motion.setPlaces(button, rows, 24);
        motion.setOpen(true);
        QVERIFY(motion.settled());
        QCOMPARE(motion.menu().rect, rows);
        QCOMPARE(motion.menu().shown, 1.0);
        motion.setOpen(false);
        QVERIFY(motion.settled());
        QCOMPARE(motion.menu().shown, 0.0);
        QCOMPARE(motion.button().shown, replacesButton ? 1.0 : 0.0);
        QCOMPARE(motion.menu().glass, 0.0);
        QCOMPARE(motion.button().glass, replacesButton ? 1.0 : 0.0);
    }

    SubmenuMotion submenu;
    submenu.setStill(true);
    submenu.setPlaces(QRectF(224, 92, 236, 260), QRectF(8, 100, 218, 38));
    submenu.setOpen(true);
    QVERIFY(submenu.settled());
    QCOMPARE(submenu.shown(), 1.0);
    submenu.setOpen(false);
    QVERIFY(submenu.settled());
    QCOMPARE(submenu.shown(), 0.0);
}

QTEST_APPLESS_MAIN(MotionTest)
#include "motion_test.moc"
