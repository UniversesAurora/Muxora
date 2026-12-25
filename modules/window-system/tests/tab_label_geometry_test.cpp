// SPDX-License-Identifier: MIT
// Slot geometry is a Qt Core contract, independent of font or paint devices.
#include "style/tab_label_geometry.hpp"
#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;

class TabLabelGeometryTest final : public QObject {
    Q_OBJECT
private slots:
    void ordinaryPartsFollowTextDirectionAndReserveOnlyRequestedActions()
    {
        const QRect tab(10, 20, 180, 28);
        for (const auto shape : {TabShape::Top, TabShape::Bottom, TabShape::Row}) {
            const auto regular = layoutTabParts(tab, shape, {12, 16, 120}, false, true, false, Qt::LeftToRight);
            const auto reserved = layoutTabParts(tab, shape, {12, 16, 120}, false, true, true, Qt::LeftToRight);
            QVERIFY(tab.left() < regular.number.left() && regular.number.right() < regular.icon.left());
            QVERIFY(regular.icon.right() < regular.title.left() && regular.title.right() < tab.right());
            QCOMPARE(regular.icon.size(), QSize(16, 16)); QCOMPARE(regular.title.width(), 120);
            QVERIFY(regular.title.intersects(regular.action));
            QVERIFY(reserved.title.right() < reserved.action.left());
            QCOMPARE(reserved.number, regular.number); QCOMPARE(reserved.icon, regular.icon);
            const auto mirrored = layoutTabParts(tab, shape, {12, 16, 120}, false, true, false, Qt::RightToLeft);
            for (const auto& pair : {qMakePair(regular.number, mirrored.number), qMakePair(regular.icon, mirrored.icon),
                                     qMakePair(regular.title, mirrored.title), qMakePair(regular.action, mirrored.action)}) {
                QCOMPARE(pair.first.size(), pair.second.size());
                QCOMPARE(pair.first.left() + pair.second.right(), tab.left() + tab.right());
            }
            const auto folded = layoutTabParts(tab, shape, {12, 16, 120}, true, true, true, Qt::LeftToRight);
            QCOMPARE(folded.icon.center(), tab.center()); QVERIFY(folded.action.isNull()); QVERIFY(folded.title.isNull());
        }
    }

    void columnRailsRemainFixedAndMirrorTheirActionsAndTitles()
    {
        const QRect tab(4, 50, 212, 28);
        const TabColumnLabelMetrics metrics{220, 40, 16, 28};
        const TabLabelParts label{14, 16, 100};
        const auto left = layoutColumnTabParts(tab, label, false, true, true, false, metrics);
        const auto right = layoutColumnTabParts(tab, label, false, true, true, true, metrics);
        QVERIFY(left.icon.right() < left.number.left() && left.number.right() < left.title.left());
        QVERIFY(left.title.right() < left.action.left());
        QCOMPARE(left.icon.size(), right.icon.size()); QCOMPARE(left.icon.top(), right.icon.top());
        QCOMPARE(left.icon.left() + right.icon.right(), metrics.width - 1);
        QCOMPARE(left.title.width(), right.title.width());
        QCOMPARE(left.title.left() + right.title.right(), metrics.width - 1);
        QCOMPARE(left.action.left() + right.action.right(), metrics.width - 1);
        QCOMPARE(left.number.left() + right.number.right(), metrics.width - 1);
        for (bool outerRight : {false, true}) {
            const auto folded = layoutColumnTabParts(tab, label, true, true, true, outerRight, metrics);
            QCOMPARE(folded.icon, outerRight ? right.icon : left.icon);
            QVERIFY(folded.action.isNull()); QVERIFY(folded.title.isNull());
            const auto narrow = layoutColumnTabParts({4, 50, 72, 28}, label, false, true, true, outerRight, {80, 40, 16, 28});
            QVERIFY(narrow.number.isNull()); QVERIFY(!narrow.icon.isEmpty());
        }
    }
};

WINDOW_SYSTEM_TEST_MAIN(TabLabelGeometryTest, "tab-label-geometry", None)
#include "tab_label_geometry_test.moc"
