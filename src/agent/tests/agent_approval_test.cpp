// SPDX-License-Identifier: MIT
#include "agent/agent.hpp"
#include "common/json_file.hpp"

#include <QDataStream>
#include <QLocalSocket>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <windows.h>
#include <commctrl.h>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

const QByteArray refused = QByteArray::fromHex("0000000105");

QByteArray frame(const QByteArray& bytes)
{
    QByteArray result;
    QDataStream output(&result, QIODevice::WriteOnly);
    output << bytes;
    return result;
}

} // namespace

// The agent itself, and the user in front of its dialogs.
class AgentApprovalTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        QString error;
        const auto key = SshKey::generate(SshKey::Algorithm::Ed25519, {}, {});
        id_ = KeyVault(directory_->path()).add(u"work"_s, key, &error);
        QVERIFY2(!id_.isNull(), qPrintable(error));
        QByteArray request;
        QDataStream(&request, QIODevice::WriteOnly) << quint8(13) << QByteArray::fromBase64(key.publicKey.text.section(u' ', 1).toLatin1())
                                                    << "message"_ba << 0u;
        request_ = frame(request);
        QVERIFY2(JsonFile::write(directory_->filePath(u"settings.json"_s), R"({"ssh.agent.enabled": true})", &error), qPrintable(error));
        name_ = u"muxora-test-"_s + QUuid::createUuid().toString(QUuid::WithoutBraces);
        agent_.start(QString::fromUtf8(MUXORA_AGENT_PATH), {u"--pipe-name"_s, name_, u"--user-directory"_s, directory_->path()});
        QVERIFY(agent_.waitForStarted());
        QTRY_VERIFY(connected());
    }
    void cleanup()
    {
        QProcess::execute(QString::fromUtf8(MUXORA_AGENT_PATH), {u"--quit"_s, u"--pipe-name"_s, name_});
        QVERIFY(agent_.waitForFinished());
        QCOMPARE(agent_.exitCode(), 0);
    }

    void asksOnce()
    {
        const auto first = connected(), second = connected();
        first->write(request_);
        second->write(request_);
        QTRY_VERIFY(dialog());
        QCOMPARE(first->bytesAvailable() + second->bytesAvailable(), 0);
        answer(true);
        QTRY_VERIFY(signedFor(*first));
        QTRY_VERIFY(signedFor(*second)); // It waited too.
        const auto third = connected();
        third->write(request_);
        QTRY_VERIFY(signedFor(*third));
        QVERIFY(!dialog());
        QCOMPARE(KeyVault(directory_->path()).uses().value(id_).program, u"muxora-agent-approval-test"_s);
    }

    void refuses()
    {
        const auto socket = connected();
        socket->write(request_ + request_);
        QTRY_VERIFY(dialog());
        const HWND first = dialog();
        answer(false);
        QTRY_COMPARE(socket->bytesAvailable(), refused.size());
        QCOMPARE(socket->readAll(), refused);
        QTRY_VERIFY(dialog() && dialog() != first); // That was for one time only.
        answer(true);
        QTRY_VERIFY(signedFor(*socket));
    }

    void asksForEachProgram_data()
    {
        QTest::addColumn<bool>("ticked");
        QTest::newRow("this program") << false;
        QTest::newRow("all programs") << true;
    }
    void asksForEachProgram()
    {
        QFETCH(bool, ticked);
        QProcess other;
        other.start(QString::fromUtf8(OTHER_PROGRAM_PATH), {name_, QString::fromLatin1(request_.toHex())});
        QTRY_VERIFY(dialog());
        if (ticked)
            SendMessageW(dialog(), TDM_CLICK_VERIFICATION, TRUE, FALSE);
        answer(true);
        QVERIFY(other.waitForFinished());
        QCOMPARE(other.exitCode(), 14);
        const auto socket = connected();
        socket->write(request_);
        QTRY_VERIFY(dialog() || signedFor(*socket));
        QCOMPARE(signedFor(*socket), ticked);
    }

    // Else the user answers a question that nobody has any more.
    void withdrawsTheQuestion()
    {
        auto socket = connected();
        socket->write(request_);
        QTRY_VERIFY(dialog());
        socket.reset();
        QTRY_VERIFY(!dialog());
        socket = connected();
        socket->write(request_);
        QTRY_VERIFY(dialog());
        answer(true);
        QTRY_VERIFY(signedFor(*socket));
    }

    void asksByTheRulesOfNow()
    {
        const auto socket = connected();
        socket->write(request_);
        QTRY_VERIFY(dialog());
        const HWND first = dialog();
        QString error;
        QVERIFY2(JsonFile::write(directory_->filePath(u"settings.json"_s), R"({"ssh.agent.enabled": true, "ssh.agent.approval": "always"})", &error), qPrintable(error));
        QTRY_VERIFY(dialog() && dialog() != first);
        answer(true);
        QTRY_VERIFY(signedFor(*socket));
        socket->readAll();
        socket->write(request_);
        QTRY_VERIFY(dialog());
    }

    void asksAgainOnceLocked()
    {
        const auto socket = connected();
        socket->write(request_);
        QTRY_VERIFY(dialog());
        answer(true);
        QTRY_VERIFY(signedFor(*socket));
        // As Windows tells it.
        HWND window = nullptr;
        DWORD process = 0;
        while (process != agent_.processId()) {
            window = FindWindowExW(HWND_MESSAGE, window, L"MuxoraAgentSession", nullptr);
            QVERIFY(window);
            GetWindowThreadProcessId(window, &process);
        }
        SendMessageW(window, WM_WTSSESSION_CHANGE, WTS_SESSION_LOCK, 0);
        socket->write(request_);
        QTRY_VERIFY(dialog());
    }

private:
    std::unique_ptr<QLocalSocket> connected()
    {
        auto socket = std::make_unique<QLocalSocket>();
        socket->connectToServer(name_);
        return socket->waitForConnected() ? std::move(socket) : nullptr;
    }
    HWND dialog()
    {
        std::pair<DWORD, HWND> search{DWORD(agent_.processId()), nullptr};
        EnumWindows([](HWND window, LPARAM data) -> BOOL {
            auto& [wanted, found] = *reinterpret_cast<std::pair<DWORD, HWND>*>(data);
            DWORD process = 0;
            GetWindowThreadProcessId(window, &process);
            wchar_t type[8];
            if (process == wanted && IsWindowVisible(window) && GetClassNameW(window, type, 8) && std::wstring_view(type) == L"#32770")
                found = window;
            return !found;
        }, LPARAM(&search));
        return search.second;
    }
    void answer(bool allow) { SendMessageW(dialog(), TDM_CLICK_BUTTON, allow ? IDYES : IDCANCEL, 0); }
    static bool signedFor(QLocalSocket& socket)
    {
        const QByteArray reply = socket.peek(5);
        return reply.size() == 5 && reply.back() == 14;
    }

    std::unique_ptr<QTemporaryDir> directory_;
    QUuid id_;
    QByteArray request_;
    QString name_;
    QProcess agent_;
};

QTEST_GUILESS_MAIN(AgentApprovalTest)
#include "agent_approval_test.moc"
