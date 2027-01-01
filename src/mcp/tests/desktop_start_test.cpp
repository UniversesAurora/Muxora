#include "platform/windows/desktop_start.hpp"
#include "platform/windows/handles.hpp"

#include "process_tree.hpp"

#include <QProcess>
#include <QScopeGuard>
#include <QTest>
#include <QUuid>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

constexpr DWORD longEnough = 10'000;

windows::UniqueHandle eventOf(const QString& name)
{
    return windows::UniqueHandle(CreateEventW(nullptr, TRUE, FALSE, name.toStdWString().c_str()));
}

// What the AI program runs: starts another program and stays.
int startOther(const QString& name)
{
    QProcess other;
    other.setProgram(QCoreApplication::applicationDirPath() + "/muxora-desktop-start-other.exe"_L1);
    other.setArguments({name});
    if (!startFromDesktop(other))
        return 1;
    Sleep(INFINITE);
    return 0;
}

} // namespace

class DesktopStartTest : public QObject {
    Q_OBJECT

private slots:
    void outlivesTheProgramsThatLedToIt()
    {
        if (!GetShellWindow())
            QSKIP("No desktop shell runs here.");
        const QString name = QUuid::createUuid().toString();
        const auto runs = eventOf(name + "-runs"_L1), asked = eventOf(name + "-asked"_L1), answered = eventOf(name + "-answered"_L1);

        QProcess starter;
        QString error;
        const auto job = attachProcessTree(starter, &error);
        QVERIFY2(job, qPrintable(error));
        const auto stopStarter = qScopeGuard([&] {
            job->terminate();
            starter.waitForFinished();
        });
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(u"MUXORA_TEST_OF_AI_PROGRAM"_s, u"1"_s);
        starter.setProcessEnvironment(environment);
        starter.start(QCoreApplication::applicationFilePath(), {u"--start"_s, name});
        QCOMPARE(WaitForSingleObject(runs.get(), longEnough), DWORD(WAIT_OBJECT_0));

        job->terminate();
        QVERIFY(starter.waitForFinished());
        SetEvent(asked.get());
        QCOMPARE(WaitForSingleObject(answered.get(), longEnough), DWORD(WAIT_OBJECT_0));
    }
};

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QStringList arguments = app.arguments();
    if (arguments.value(1) == "--start"_L1)
        return startOther(arguments.value(2));
    DesktopStartTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "desktop_start_test.moc"
