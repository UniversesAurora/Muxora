// What a terminal reports to a user who looks elsewhere.
#include "terminal/terminal_activity.hpp"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace std::chrono_literals;
using terminal_core::CommandMark;
using terminal_core::ProgramStatus;
using terminal_core::Progress;
using State = TerminalActivity::State;
using Reported = ProgramStatus::State;

namespace {

TerminalActivity::Time at(std::chrono::seconds time) { return TerminalActivity::Time(time); }

ProgramStatus status(Reported state, const QString& id = {}, const QString& message = {})
{
    return {.state = state, .id = id, .message = message};
}

} // namespace

class TerminalActivityTest final : public QObject {
    Q_OBJECT

private slots:
    void onlyLongCommandsAreWorthANotice()
    {
        TerminalActivity activity;
        activity.setOptions({.longCommand = 10s});
        const auto run = [&](std::chrono::seconds start, std::chrono::seconds end, std::optional<int> code) {
            activity.commandMark({CommandMark::Kind::OutputStart, {}, u"make all"_s}, at(start));
            activity.commandMark({CommandMark::Kind::CommandEnd, code, {}}, at(end));
            activity.commandMark({CommandMark::Kind::PromptStart, {}, {}}, at(end + 60s));
        };
        run(0s, 9s, 0);
        QCOMPARE(activity.unread(), 0);
        run(100s, 292s, 0);
        QCOMPARE(activity.unread(), 1);
        QVERIFY2(activity.notice().contains(u"3 min 12 s"_s) && activity.notice().endsWith(u"make all"_s), qPrintable(activity.notice()));
        run(400s, 410s, 2);
        QCOMPARE(activity.unread(), 2);
        QVERIFY2(activity.notice().contains(u"exit code 2"_s), qPrintable(activity.notice()));
        activity.setOptions({});
        run(500s, 900s, 0);
        QCOMPARE(activity.unread(), 2);
    }

    void showsTheProgramThatNeedsTheUserMost()
    {
        TerminalActivity activity;
        activity.programStatus(status(Reported::Working, u"build"_s, u"compiling"_s));
        activity.programStatus(status(Reported::Done, u"build/docs"_s));
        QCOMPARE(activity.state(), State::Working);
        activity.programStatus(status(Reported::Blocked, u"deploy"_s, u"Apply?"_s));
        QCOMPARE(activity.state(), State::Waiting);
        QCOMPARE(activity.message(), u"Apply?"_s);
        activity.programStatus(status(Reported::Error, u"deploy"_s));
        QCOMPARE(activity.state(), State::Error);
        activity.programStatus(status(Reported::Clear, u"deploy"_s));
        QCOMPARE(activity.message(), u"compiling"_s);
        activity.programStatus(status(Reported::Clear, u"build"_s));
        QCOMPARE(activity.state(), State::Idle);
    }

    void showsTheProgressOfAnyThatWorks()
    {
        TerminalActivity activity;
        activity.progressChanged({Progress::State::Normal, 40});
        activity.programStatus(status(Reported::Working, u"other"_s));
        QCOMPARE(activity.progress().percent, 40);
    }

    void aProgramThatHasEndedDoesNotWorkAnyMore()
    {
        TerminalActivity activity;
        activity.programStatus(status(Reported::Working, u"a"_s));
        activity.programStatus(status(Reported::Done, u"b"_s));
        activity.progressChanged({Progress::State::Normal, 40});
        QCOMPARE(activity.progress().percent, 40);
        activity.commandMark({CommandMark::Kind::PromptStart, {}, {}}, at(0s));
        QCOMPARE(activity.state(), State::Done);
        QCOMPARE(activity.progress().state, Progress::State::None);
        activity.ended(u"Connection lost"_s, true);
        QCOMPARE(activity.state(), State::Error);
        QCOMPARE(activity.message(), u"Connection lost"_s);
    }

    void disconnectingClearsRunningProgressWhileKeepingFinishedNotices()
    {
        TerminalActivity activity;
        activity.programStatus(status(Reported::Done, u"step1"_s, u"Built"_s));
        activity.programStatus(status(Reported::Working, u"step2"_s, u"Uploading"_s));
        activity.progressChanged({Progress::State::Normal, 55});
        QCOMPARE(activity.progress().percent, 55);
        QCOMPARE(activity.state(), State::Working);

        activity.disconnected();
        QCOMPARE(activity.progress().state, Progress::State::None);
        QCOMPARE(activity.state(), State::Done);
        QCOMPARE(activity.message(), u"Built"_s);
    }

    void seeingItEndsOnlyWhatIsOver()
    {
        TerminalActivity activity;
        activity.programStatus(status(Reported::Blocked, u"a"_s));
        activity.programStatus(status(Reported::Error, u"b"_s));
        activity.notified(u"Mail"_s, u"from Bob"_s);
        QCOMPARE(activity.notice(), u"Mail: from Bob"_s);
        activity.seen();
        QCOMPARE(activity.unread(), 0);
        QCOMPARE(activity.state(), State::Waiting);
        activity.programStatus(status(Reported::Clear, u"a"_s));
        QCOMPARE(activity.state(), State::Idle);
    }

    // Not for what still waits from before.
    void saysWhatItCallsFor()
    {
        TerminalActivity activity;
        activity.programStatus(status(Reported::Blocked, u"a"_s, u"Apply?"_s));
        QCOMPARE(activity.reason(), u"Apply?"_s);
        activity.notified({}, u"Mail"_s);
        QCOMPARE(activity.message(), u"Apply?"_s);
        QCOMPARE(activity.reason(), u"Mail"_s);
        activity.programStatus(status(Reported::Error, u"b"_s));
        QCOMPARE(activity.reason(), u"Failed"_s);
    }

    void doesNotTrustTheText()
    {
        TerminalActivity activity;
        activity.notified({}, u"safe\n\u202Eexe.txt "_s + QString(5000, u'x'));
        QVERIFY(activity.notice().startsWith(u"safe exe.txt x"_s));
        QVERIFY(activity.notice().size() < 1000);
        activity.setOptions({.programsReport = false});
        activity.notified({}, u"more"_s);
        activity.programStatus(status(Reported::Blocked));
        QCOMPARE(activity.unread(), 1);
        QCOMPARE(activity.state(), State::Idle);
    }
};

QTEST_GUILESS_MAIN(TerminalActivityTest)
#include "terminal_activity_test.moc"
