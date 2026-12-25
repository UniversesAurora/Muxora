// SPDX-License-Identifier: MIT
// How a strip's labels move when its tabs change: a closed tab fades out
// where it was, and dropped tabs slide to their places. The test gives the
// frame times itself; the curves are covered by frame-motion.
#include "tab_strip_harness.hpp"
#include <QTest>
#include "support/test_main.hpp"
#include <memory>

using namespace window_system;

namespace {
constexpr qint64 second = 1'000'000'000; // Longer than any motion.

// A shown strip of two tabs beside its card, at rest at one second.
std::unique_ptr<TabStripController> shownStrip(TabBarPlacement placement)
{
    auto environment = stripEnvironment();
    environment.visible = true; environment.animations = true;
    environment.globalOrigin = QPoint(300, 200);
    auto strip = std::make_unique<TabStripController>(defaultTheme(), std::move(environment));
    strip->setAppearance({}, placement);
    for (const auto* title : {"First", "Second"}) strip->setTabData(strip->addTab({}, QLatin1String(title)), QUuid::createUuid());
    const QSize available = strip->vertical() ? QSize(220, 300) : QSize(500, 300);
    strip->setAvailableSize(available);
    const auto size = strip->displaySize(available);
    resize(*strip, size);
    strip->setSurfaceContext(strip->vertical() ? QRectF(size.width(), 0, 300, 300) : QRectF(0, size.height(), 500, 300), 1, 1);
    strip->advance(second);
    return strip;
}

// The label drawn in the strip's own plane, if any.
const TabStripLabelSample* drawn(const TabStripFrame& frame, const QUuid& id)
{
    for (const auto& lane : frame.lanes) for (const auto& label : lane.regular) if (label.id == id) return &label;
    return nullptr;
}

void placements()
{
    QTest::addColumn<TabBarPlacement>("placement");
    QTest::newRow("top") << TabBarPlacement::Top; QTest::newRow("left") << TabBarPlacement::Left;
}
} // namespace

class TabStripMotionTest final : public QObject {
    Q_OBJECT
private slots:
    // The label starts as the strip showed it, a selected tab with its own
    // anchor but no longer joined to the card, and is gone at the end. The
    // published frame keeps it after the strip itself is gone.
    void aClosedTabFadesOutWhereItWas_data() { placements(); }
    void aClosedTabFadesOutWhereItWas()
    {
        QFETCH(TabBarPlacement, placement);
        auto strip = shownStrip(placement);
        const auto closed = strip->tabData(0).toUuid();
        const auto area = strip->tabRect(0);
        const auto before = strip->captureStripFrame();
        QVERIFY(before->departures.isEmpty());
        const auto* selected = drawn(*before, closed);
        QVERIFY(selected && selected->label.surface && selected->label.surface->joined);

        auto previous = strip->captureVisualState();
        strip->removeTab(0);
        strip->transitionFrom(std::move(previous));
        const auto leaving = strip->captureStripFrame();
        QCOMPARE(leaving->departures.size(), 1); QCOMPARE(leaving->departures.first().id, closed);
        const auto& label = leaving->departures.first().label;
        QCOMPARE(label.parts.tab, area); QCOMPARE(label.presence.opacity, qreal(1));
        QVERIFY(label.surface); QVERIFY(!label.surface->joined); QVERIFY(label.surface->body.isEmpty());

        strip->advance(2 * second);
        QVERIFY(strip->captureStripFrame()->departures.isEmpty());
        strip.reset();
        QCOMPARE(label.state.title, QStringLiteral("First"));
    }

    // Until it lands, only the plane above the strip draws the tab.
    void aDroppedTabSlidesFromWhereItWasCarried_data() { placements(); }
    void aDroppedTabSlidesFromWhereItWasCarried()
    {
        QFETCH(TabBarPlacement, placement);
        const auto strip = shownStrip(placement);
        const auto dropped = strip->tabData(1).toUuid();
        const auto place = strip->tabRect(1);
        const auto carried = place.translated(strip->vertical() ? QPoint(0, 90) : QPoint(120, 0));
        strip->settleFrom({{dropped, carried.translated(strip->environment().globalOrigin)}});
        const auto start = strip->captureForegroundFrame();
        QCOMPARE(start->settling.size(), 1); QCOMPARE(start->settling.first().id, dropped);
        QCOMPARE(start->settling.first().label.parts.tab, carried);
        QVERIFY(!drawn(*strip->captureStripFrame(), dropped));

        strip->advance(2 * second);
        QVERIFY(strip->captureForegroundFrame()->settling.isEmpty());
        const auto landed = strip->captureStripFrame();
        const auto* label = drawn(*landed, dropped);
        QVERIFY(label); QCOMPARE(label->label.parts.tab, place);
    }
};

WINDOW_SYSTEM_TEST_MAIN(TabStripMotionTest, "tab-strip-motion", Gui)
#include "tab_strip_motion_test.moc"
