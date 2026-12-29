// SPDX-License-Identifier: MIT
#include "platform/taskbar_progress.hpp"
#include "support/test_main.hpp"

#include <QTest>
#include <QVector>

using namespace window_system;
using Progress = PaneActivity::Progress;

class TaskbarProgressTest final : public QObject {
    Q_OBJECT

private slots:
    void combinesProgressByWindowsTerminalPrecedence_data()
    {
        QTest::addColumn<QVector<PaneActivity>>("activities");
        QTest::addColumn<Progress>("state");
        QTest::addColumn<int>("percent");

        const auto of = [](Progress p, int pct = -1) { return PaneActivity{.progress = p, .percent = pct}; };

        QTest::newRow("empty") << QVector<PaneActivity>{} << Progress::None << -1;
        QTest::newRow("all none") << QVector<PaneActivity>{of(Progress::None), of(Progress::None)} << Progress::None << -1;
        QTest::newRow("single indeterminate") << QVector<PaneActivity>{of(Progress::Unknown)} << Progress::Unknown << -1;
        QTest::newRow("known beats indeterminate")
            << QVector<PaneActivity>{of(Progress::Unknown), of(Progress::Known, 42)} << Progress::Known << 42;
        QTest::newRow("paused beats known")
            << QVector<PaneActivity>{of(Progress::Known, 80), of(Progress::Paused, 35)} << Progress::Paused << 35;
        QTest::newRow("failed beats paused and known")
            << QVector<PaneActivity>{of(Progress::Known, 80), of(Progress::Paused, 50), of(Progress::Failed, 25)}
            << Progress::Failed << 25;
        QTest::newRow("failed without percent keeps -1")
            << QVector<PaneActivity>{of(Progress::Known, 80), of(Progress::Failed, -1)} << Progress::Failed << -1;
        QTest::newRow("equal priority keeps first in window order")
            << QVector<PaneActivity>{of(Progress::None), of(Progress::Known, 30), of(Progress::Known, 90)}
            << Progress::Known << 30;
        QTest::newRow("clamps out of range percent")
            << QVector<PaneActivity>{of(Progress::Known, 150)} << Progress::Known << 100;
    }

    void combinesProgressByWindowsTerminalPrecedence()
    {
        QFETCH(QVector<PaneActivity>, activities);
        QFETCH(Progress, state);
        QFETCH(int, percent);

        const TaskbarProgress combined = combineTaskbarProgress(activities);
        QCOMPARE(combined.state, state);
        QCOMPARE(combined.percent, percent);
    }
};

WINDOW_SYSTEM_TEST_MAIN(TaskbarProgressTest, "taskbar-progress", Core)
#include "taskbar_progress_test.moc"
