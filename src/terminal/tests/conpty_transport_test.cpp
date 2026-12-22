#include "platform/windows/conpty_transport.hpp"
#include "platform/windows/handles.hpp"

#include <terminal_core/shared_terminal.hpp>

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>
#include <tlhelp32.h>

using namespace Qt::StringLiterals;
using namespace muxora;
using terminal_core::SharedTerminal;
using terminal_core::Size;
using terminal_core::Terminal;

namespace {

const QString child = QStringLiteral(TERMINAL_CHILD);

int threadCount()
{
    const auto snapshot = windows::ownFile(CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0));
    THREADENTRY32 entry{sizeof(entry)};
    int count = 0;
    for (BOOL more = Thread32First(snapshot.get(), &entry); more; more = Thread32Next(snapshot.get(), &entry))
        count += entry.th32OwnerProcessID == GetCurrentProcessId();
    return count;
}

int handleCount()
{
    DWORD count = 0;
    GetProcessHandleCount(GetCurrentProcess(), &count);
    return int(count);
}

windows::UniqueHandle openProcess(qint64 id)
{
    return windows::UniqueHandle(OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, DWORD(id)));
}

// A program with a terminal, as the application connects them.
class Session {
public:
    explicit Session(const LocalProgram& program, Size size = {80, 25, 8, 16})
    {
        terminal_core::Options options;
        options.size = size;
        options.resizeRevealsHistory = false;
        terminal_core::Events events;
        events.output = [this](QByteArrayView bytes) {
            if (transport)
                transport->write(bytes);
            else
                early += bytes; // An answer before start() returned.
        };
        terminal = std::make_unique<SharedTerminal>(options, events);
        TerminalTransport::Callbacks callbacks;
        callbacks.received = [this](QByteArrayView bytes) {
            const std::lock_guard wait(starting);
            terminal->write(bytes);
        };
        callbacks.ended = [this](const TransportEnd& value) {
            const std::lock_guard wait(starting);
            exitCode = value.exitCode;
            ended = true;
        };
        const std::lock_guard hold(starting);
        transport = ConptyTransport::start(program, size, callbacks, &error);
    }

    void type(const QString& text) { transport->write((text + u'\r').toUtf8()); }

    // Everything the terminal holds.
    QString text()
    {
        return terminal->access([](Terminal& shown) {
            shown.selectAll();
            const QString all = shown.selectedText();
            shown.clearSelection();
            return all;
        });
    }
    // What follows a word the program printed.
    QString answer(const QString& name)
    {
        const QRegularExpression pattern(u"^"_s + name + u"=(.*?);?$"_s, QRegularExpression::MultilineOption);
        QString last;
        for (const auto& match : pattern.globalMatch(text()))
            last = match.captured(1);
        return last;
    }

    std::mutex starting;
    QByteArray early;
    std::unique_ptr<SharedTerminal> terminal;
    std::atomic<bool> ended = false;
    std::optional<int> exitCode;
    QString error;
    std::unique_ptr<ConptyTransport> transport; // Ends before what it calls.
};

} // namespace

class ConptyTransportTest : public QObject {
    Q_OBJECT

private slots:
    void talksToProgram();
    void passesEnvironmentAndDirectory();
    void resizes();
    void reportsExitAfterLastOutput();
    void endsProgramsInTheConsole();
    void namesRunningPrograms();
    void reportsFailureToStart();
    void isDestroyedDuringOutput();
    void sharesThreads();
};

void ConptyTransportTest::talksToProgram()
{
    Session session({child});
    QVERIFY2(session.transport, qPrintable(session.error));
    QTRY_VERIFY(session.text().contains(u"ready"));
    session.type(u"héllo 中文"_s);
    QTRY_VERIFY(!session.answer(u"heard"_s).isEmpty());
    session.type(u"print 5000"_s);
    QTRY_VERIFY(session.text().contains(u"line 4999\nprinted"_s));
}

void ConptyTransportTest::passesEnvironmentAndDirectory()
{
    const QTemporaryDir directory;
    LocalProgram program{child, directory.path()};
    program.environment.insert(u"MUXORA_TEST"_s, u"a=b c"_s);
    Session session(program, {120, 25, 8, 16});
    session.type(u"variable MUXORA_TEST"_s);
    QTRY_COMPARE(session.answer(u"value"_s), u"a=b c"_s);
    session.type(u"directory"_s);
    QTRY_VERIFY(!session.answer(u"directory"_s).isEmpty());
    QCOMPARE(QFileInfo(session.answer(u"directory"_s)).canonicalFilePath(),
             QFileInfo(directory.path()).canonicalFilePath());
    session.transport->close();
    QTRY_VERIFY(session.ended); // Then the directory can be removed.
}

void ConptyTransportTest::resizes()
{
    Session session({child});
    session.type(u"size"_s);
    QTRY_COMPARE(session.answer(u"size"_s), u"80x25"_s);
    session.terminal->access([](Terminal& terminal) { terminal.resize({100, 40, 8, 16}); });
    session.transport->resize({100, 40, 8, 16});
    session.type(u"size"_s);
    QTRY_COMPARE(session.answer(u"size"_s), u"100x40"_s);
}

void ConptyTransportTest::reportsExitAfterLastOutput()
{
    Session session({child});
    session.type(u"print 300"_s);
    session.type(u"exit 7"_s);
    QTRY_VERIFY(session.ended);
    QCOMPARE(session.exitCode, 7);
    QVERIFY(session.text().contains(u"line 299\nprinted"_s));
}

void ConptyTransportTest::endsProgramsInTheConsole()
{
    Session session({child});
    session.type(u"child "_s + child + u" wait"_s);
    QTRY_VERIFY(!session.answer(u"child"_s).isEmpty());
    const auto shell = openProcess(session.transport->processId());
    const auto started = openProcess(session.answer(u"child"_s).toLongLong());
    QVERIFY(shell && started);
    session.transport->close();
    QTRY_VERIFY(session.ended);
    QTRY_COMPARE(WaitForSingleObject(shell.get(), 0), WAIT_OBJECT_0);
    QTRY_COMPARE(WaitForSingleObject(started.get(), 0), WAIT_OBJECT_0);
}

void ConptyTransportTest::namesRunningPrograms()
{
    const QTemporaryDir directory;
    const QString other = directory.filePath(u"other.exe"_s);
    QVERIFY(QFile::copy(child, other));
    Session session({child});
    QTRY_VERIFY(session.text().contains(u"ready"));
    QCOMPARE(session.transport->runningPrograms(), QStringList());
    // The same program again counts as the shell.
    session.type(u"child "_s + child + u" wait"_s);
    QTRY_VERIFY(!session.answer(u"child"_s).isEmpty());
    QCOMPARE(session.transport->runningPrograms(), QStringList());
    session.type(u"child "_s + QDir::toNativeSeparators(other) + u" wait"_s);
    QTRY_COMPARE(session.transport->runningPrograms(), QStringList(u"other.exe"_s));
    session.transport->close();
    QTRY_VERIFY(session.ended);
    QTRY_VERIFY(QFile::remove(other) || !QFile::exists(other)); // Once it has really ended.
}

void ConptyTransportTest::reportsFailureToStart()
{
    Session session({u"no-such-program-here.exe"_s});
    QVERIFY(!session.transport);
    QVERIFY(!session.error.isEmpty());
}

void ConptyTransportTest::isDestroyedDuringOutput()
{
    for (int i = 0; i < 5; ++i) {
        Session session({child});
        session.type(u"print 100000"_s);
        QTRY_VERIFY(session.text().contains(u"line "_s));
        session.transport.reset();
        const qint64 rows = session.terminal->takeFrame().totalRows;
        QTest::qWait(20);
        QCOMPARE(session.terminal->takeFrame().totalRows, rows);
    }
}

void ConptyTransportTest::sharesThreads()
{
    constexpr int count = 40;
    const int handlesBefore = handleCount();
    std::vector<std::unique_ptr<Session>> sessions;
    for (int i = 0; i < count; ++i)
        sessions.push_back(std::make_unique<Session>(LocalProgram{child}));
    for (const auto& session : sessions) {
        session->type(u"hello"_s);
        QTRY_COMPARE(session->answer(u"heard"_s), u"hello"_s);
    }
    QVERIFY2(threadCount() < count / 2, qPrintable(QString::number(threadCount())));
    for (const auto& session : sessions)
        session->type(u"exit 0"_s);
    for (const auto& session : sessions)
        QTRY_VERIFY(session->ended);
    sessions.clear();
    // The pool keeps a few for itself.
    QTRY_VERIFY2(handleCount() < handlesBefore + count, qPrintable(QString::number(handleCount() - handlesBefore)));
}

QTEST_GUILESS_MAIN(ConptyTransportTest)
#include "conpty_transport_test.moc"
