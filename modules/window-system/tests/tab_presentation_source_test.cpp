// SPDX-License-Identifier: MIT
// Tab-plane captures (Quick rendering design sections 2 and 4): a frame handed
// to the renderer never changes, and a lifted label belongs to the same
// capture as the strip it leaves. Checks owned data, never rendered appearance.
#include "tab_strip_harness.hpp"
#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;

namespace {
void arrange(TabStripController& strip)
{
    strip.setAppearance({}, TabBarPlacement::Left);
    for (int index = 0; index < 3; ++index) {
        const int added = strip.addTab({}, QStringLiteral("Workspace %1").arg(index));
        strip.setTabData(added, QUuid::createUuid());
    }
    strip.setAvailableSize({200, 400});
    resize(strip, strip.displaySize({200, 400}));
    strip.setCurrentIndex(0);
}

const TabStripLabelSample& sample(const TabPresentationFrame& frame, QUuid id)
{
    for (const auto& lane : frame.base->lanes) {
        for (const auto& label : lane.regular) if (label.id == id) return label;
        for (const auto& label : lane.frozen) if (label.id == id) return label;
    }
    Q_UNREACHABLE();
}
}

class TabPresentationSourceTest final : public QObject {
    Q_OBJECT
private slots:
    void readsShareAnImmutableCapture()
    {
        TabStripController strip(defaultTheme(), stripEnvironment());
        arrange(strip);
        strip.setTabText(0, QStringLiteral("First title"));
        strip.setGroupFocused(true);
        const auto first = strip.presentationFrame();
        QCOMPARE(first->size, strip.environment().size);
        QVERIFY(first->base);
        QVERIFY(first->foreground);
        const auto id = strip.tabData(0).toUuid();
        QCOMPARE(sample(*first, id).label.state.title, QStringLiteral("First title"));
        for (int read = 0; read < 100; ++read) QCOMPARE(strip.presentationFrame().get(), first.get());
        strip.setTabText(0, QStringLiteral("Second title"));
        const auto next = strip.presentationFrame();
        QVERIFY(next != first);
        QCOMPARE(sample(*first, id).label.state.title, QStringLiteral("First title"));
        QCOMPARE(sample(*next, id).label.state.title, QStringLiteral("Second title"));
    }

    void liftedLabelsAndBaseBelongToTheSameCapture()
    {
        TabStripController strip(defaultTheme(), stripEnvironment());
        arrange(strip);
        strip.setSurfaceContext(QRectF(200, 0, 400, 400), 1);
        const auto id = strip.tabData(0).toUuid();
        const auto before = strip.presentationFrame();
        QVERIFY(before->foreground->carried.isEmpty());
        strip.setDraggedTab(id);
        strip.setLiftedWithAnchor(QPoint(80, 100), DragAnchor{{10, 8}, strip.tabRect(0).size()});
        const auto lifted = strip.presentationFrame();
        QCOMPARE(lifted->foreground->carried.size(), 1);
        QCOMPARE(lifted->foreground->carried.first().id, id);
        QVERIFY(!lifted->foreground->shadows.isEmpty());
        QVERIFY(before->foreground->carried.isEmpty());
    }
};

WINDOW_SYSTEM_TEST_MAIN(TabPresentationSourceTest, "tab-presentation-source", Gui)
#include "tab_presentation_source_test.moc"
