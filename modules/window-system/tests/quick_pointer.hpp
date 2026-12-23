// SPDX-License-Identifier: MIT
// Mouse input for the Quick drag suites: everything goes through one Quick
// window, which keeps the mouse for the whole drag as a real press does,
// in global coordinates. Qt warns about points off that window, but only to
// the right and below.
#pragma once

#include <QCoreApplication>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTest>
#include <QWheelEvent>

namespace window_system::test {

struct QuickPointer {
    explicit QuickPointer(QQuickWindow* window) : window(window) {}
    void allow(QPoint global) const
    {
        const auto local = window->mapFromGlobal(global);
        if (local.x() >= window->width() || local.y() >= window->height())
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("occurs outside target window")));
    }
    void press(QPoint global) { last = global; QTest::mousePress(window, Qt::LeftButton, {}, window->mapFromGlobal(global)); }
    // In steps, as a hand moves.
    void move(QPoint global)
    {
        const auto from = last;
        for (int step = 1; step <= 8; ++step) {
            const auto point = from + (global - from) * step / 8;
            allow(point);
            QTest::mouseMove(window, window->mapFromGlobal(point));
        }
        last = global;
    }
    // At once, as a quick flick.
    void jump(QPoint global) { allow(global); QTest::mouseMove(window, window->mapFromGlobal(global)); last = global; }
    void release(QPoint global) { allow(global); QTest::mouseRelease(window, Qt::LeftButton, {}, window->mapFromGlobal(global)); last = global; }
    // The release after Escape only ends the press.
    void escape()
    {
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::mouseRelease(window, Qt::LeftButton, {}, QPoint(window->width() / 2, window->height() / 2));
    }
    void wheel(QPoint pixel, QPoint angle)
    {
        const QPointF local(window->mapFromGlobal(last));
        QWheelEvent event(local, QPointF(last), pixel, angle, Qt::LeftButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        event.ignore();
        QCoreApplication::sendEvent(window, &event);
        QVERIFY(event.isAccepted());
    }

    QQuickWindow* window;
    QPoint last;
};

} // namespace window_system::test
