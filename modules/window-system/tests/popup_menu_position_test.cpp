// SPDX-License-Identifier: MIT
// Where a menu dropped from a trigger goes on the trigger's screen: below it
// by their left edges, else by their right edges or above, and inside the
// work area.
#include <glass_ui/context_menu.hpp>

#include <QTest>
#include "support/test_main.hpp"

class PopupMenuPositionTest final : public QObject {
    Q_OBJECT
private slots:
    void positionPrefersLeftBelowAndFallsBackRightAbove_data()
    {
        QTest::addColumn<QRect>("anchor"); QTest::addColumn<QSize>("size");
        QTest::addColumn<QRect>("available"); QTest::addColumn<QPoint>("expected");
        const QRect screen(0, 0, 1000, 800);
        QTest::newRow("left-below") << QRect(120, 90, 80, 24) << QSize(240, 170) << screen << QPoint(120, 114);
        QTest::newRow("right-below") << QRect(950, 90, 40, 24) << QSize(240, 170) << screen << QPoint(750, 114);
        QTest::newRow("left-above") << QRect(120, 740, 80, 24) << QSize(240, 170) << screen << QPoint(120, 570);
        QTest::newRow("right-above") << QRect(950, 740, 40, 24) << QSize(240, 170) << screen << QPoint(750, 570);
        QTest::newRow("negative-monitor") << QRect(-1900, -720, 80, 24) << QSize(240, 170)
            << QRect(-1920, -800, 1920, 800) << QPoint(-1900, -696);
        QTest::newRow("oversize-clamp") << QRect(120, 90, 80, 24) << QSize(1240, 1170) << screen << QPoint(0, 0);
        QTest::newRow("trigger-outside-workarea") << QRect(-10, -10, 5, 5) << QSize(240, 170) << screen << QPoint(0, 0);
    }
    void positionPrefersLeftBelowAndFallsBackRightAbove()
    {
        QFETCH(QRect, anchor); QFETCH(QSize, size); QFETCH(QRect, available); QFETCH(QPoint, expected);
        QCOMPARE(glass_ui::placeMenuAtRect(QRectF(anchor), QSizeF(size), QRectF(available)).toPoint(), expected);
    }
};

WINDOW_SYSTEM_TEST_MAIN(PopupMenuPositionTest, "popup-menu-position", None)
#include "popup_menu_position_test.moc"
