// SPDX-License-Identifier: MIT
// Where a wanted window rectangle ends up among the screens: kept if it is
// all visible, otherwise moved into the nearest one and made to fit it.
#include "platform/window_placement.hpp"

#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;

class WindowNormalizationTest final : public QObject {
    Q_OBJECT
private slots:
    void normalizationUsesAllLogicalScreenAreas_data()
    {
        QTest::addColumn<QRect>("desired");
        QTest::addColumn<QList<QRect>>("screens");
        QTest::addColumn<QSize>("minimum");
        QTest::addColumn<QRect>("expected");
        const QList<QRect> adjacent{{-1600, 0, 1600, 1000}, {0, 0, 1920, 1080}};
        const QSize minimum(480, 320);
        QTest::newRow("visible-negative-monitor") << QRect(-1500, 50, 900, 650) << adjacent << minimum
            << QRect(-1500, 50, 900, 650);
        QTest::newRow("visible-across-contiguous-monitors") << QRect(-300, 100, 900, 650) << adjacent << minimum
            << QRect(-300, 100, 900, 650);
        QTest::newRow("partly-outside-left-screen") << QRect(-1750, 100, 900, 650) << adjacent << minimum
            << QRect(-1600, 100, 900, 650);
        QTest::newRow("lost-screen-nearest-negative-monitor") << QRect(-5000, 100, 900, 650) << adjacent << minimum
            << QRect(-1600, 100, 900, 650);
        QTest::newRow("oversized-fits-selected-screen") << QRect(100, 100, 8000, 6000) << adjacent << minimum
            << QRect(0, 0, 1920, 1080);
        QTest::newRow("taskbar-area-is-unavailable") << QRect(100, 700, 900, 650)
            << QList<QRect>{{0, 0, 1920, 1040}} << minimum << QRect(100, 390, 900, 650);
        QTest::newRow("gap-is-not-a-monitor") << QRect(1400, 100, 800, 650)
            << QList<QRect>{{0, 0, 1600, 1000}, {2000, 0, 1920, 1080}} << minimum
            << QRect(800, 100, 800, 650);
        QTest::newRow("small-screen-keeps-caption-reachable") << QRect(1200, 900, 800, 650)
            << QList<QRect>{{0, 0, 400, 250}} << minimum << QRect(0, 0, 480, 320);
        QTest::newRow("missing-screen-information-keeps-geometry") << QRect(-1200, 80, 800, 650)
            << QList<QRect>{} << minimum << QRect(-1200, 80, 800, 650);
    }

    void normalizationUsesAllLogicalScreenAreas()
    {
        QFETCH(QRect, desired); QFETCH(QList<QRect>, screens); QFETCH(QSize, minimum); QFETCH(QRect, expected);
        QCOMPARE(normalizeWindowPlacement(desired, screens, minimum), expected);
    }
};

WINDOW_SYSTEM_TEST_MAIN(WindowNormalizationTest, "window-normalization", None)
#include "window_normalization_test.moc"
