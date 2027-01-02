// Transfers between FileTransfer/TerminalSession and an in-test peer speaking
// the trzsz wire protocol (tsz and trz, outside and inside tmux normal mode).
#include "files/local_files.hpp"
#include "terminal/file_transfer.hpp"
#include "terminal/terminal_session.hpp"
#include "terminal/trzsz.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

constexpr QByteArrayView tszTrigger = "$ tsz file\r\n\x1b[s::TRZSZ:TRANSFER:S:1.2.2:1704181234500:54321\r\n";
constexpr QByteArrayView trzTrigger = "$ trz\r\n\x1b"
                                      "7::TRZSZ:TRANSFER:R:1.1.8:1704181234500:54321\r\n";
constexpr QByteArrayView trzDirTrigger = "$ trz -d\r\n\x1b[s::TRZSZ:TRANSFER:D:1.2.2:1704181234500:54321\r\n";
constexpr QByteArrayView tmuxTszTrigger = "\n\x1b[1A\x1b[0J::TRZSZ:TRANSFER:S:1.2.2:1704181234520:54321\x1b[12;1H";
constexpr QByteArrayView winTszTrigger = "\x1b[s::TRZSZ:TRANSFER:S:1.2.2:1704181234510:0\r\n";

QByteArray everyByte(qsizetype size)
{
    QByteArray bytes(size, Qt::Uninitialized);
    for (qsizetype i = 0; i < size; ++i)
        bytes[i] = char(i * 13 + i / 251);
    return bytes;
}

void writeFile(const QString& path, const QByteArray& content)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("(cannot be read)");
}

QByteArray zlibEncode(const QByteArray& raw)
{
    return qCompress(raw).sliced(4).toBase64(); // Without the size that Qt puts before it.
}

std::optional<QByteArray> zlibDecode(const QByteArray& base64)
{
    return qUncompress(QByteArray(4, '\0') + QByteArray::fromBase64(base64));
}

QJsonArray fullEscapeCharsJson()
{
    const auto u1 = [](uchar c) { return QString(QChar(char16_t(c))); };
    const auto u2 = [](uchar a, uchar b) {
        QString s;
        s += QChar(char16_t(a));
        s += QChar(char16_t(b));
        return s;
    };
    QJsonArray list;
    list.append(QJsonArray{u1(0xEE), u2(0xEE, 0xEE)});
    list.append(QJsonArray{u1(0x7E), u2(0xEE, 0x31)});
    static constexpr std::array<uchar, 13> controls{
        0x02,
        0x0D,
        0x10,
        0x11,
        0x13,
        0x18,
        0x1B,
        0x1D,
        0x8D,
        0x90,
        0x91,
        0x93,
        0x9D,
    };
    uchar code = 'A';
    for (const uchar c : controls)
        list.append(QJsonArray{u1(c), u2(0xEE, code++)});
    return list;
}

QByteArray unescapeWithFullTable(QByteArrayView escaped)
{
    std::array<int, 256> map{};
    map.fill(-1);
    map[0xEE] = 0xEE;
    map[0x31] = 0x7E;
    static constexpr std::array<uchar, 13> controls{
        0x02,
        0x0D,
        0x10,
        0x11,
        0x13,
        0x18,
        0x1B,
        0x1D,
        0x8D,
        0x90,
        0x91,
        0x93,
        0x9D,
    };
    uchar code = 'A';
    for (const uchar c : controls)
        map[code++] = c;

    QByteArray out;
    out.reserve(escaped.size());
    for (qsizetype i = 0; i < escaped.size(); ++i) {
        if (uchar(escaped[i]) == 0xEE && i + 1 < escaped.size()) {
            const int raw = map[uchar(escaped[++i])];
            out += char(uchar(raw));
        } else {
            out += escaped[i];
        }
    }
    return out;
}

struct PeerFrame {
    QByteArray type;
    QByteArray payload;
};

// Speaks the server side (tsz or trz) over an in-memory byte stream.
class FakeTrzszServer {
public:
    class Worker {
    public:
        Worker(FakeTrzszServer& server, std::function<void()> run)
            : server_(server), thread_(std::move(run))
        {
        }
        Worker(const Worker&) = delete;
        Worker& operator=(const Worker&) = delete;
        ~Worker() { stop(); }

        void stop()
        {
            server_.stop();
            if (thread_.joinable())
                thread_.join();
        }

    private:
        FakeTrzszServer& server_;
        std::jthread thread_;
    };

    explicit FakeTrzszServer(QByteArray newline = "\n")
        : newline_(std::move(newline))
    {
    }

    explicit FakeTrzszServer(std::function<void(QByteArrayView)> sendToClient, QByteArray newline = "\n")
        : sendToClient_(std::move(sendToClient)), newline_(std::move(newline))
    {
    }

    ~FakeTrzszServer()
    {
        stop();
    }

    void setClient(std::function<void(QByteArrayView)> sendToClient)
    {
        sendToClient_ = std::move(sendToClient);
    }

    [[nodiscard]] Worker start(std::function<void()> run)
    {
        {
            const std::lock_guard lock(mutex_);
            stopped_ = false;
        }
        return {*this, std::move(run)};
    }

    void stop()
    {
        {
            const std::lock_guard lock(mutex_);
            stopped_ = true;
        }
        cv_.notify_all();
    }

    void receiveFromClient(QByteArrayView bytes)
    {
        const std::lock_guard lock(mutex_);
        buffer_.append(bytes.data(), bytes.size());
        rawReceived_.append(bytes.data(), bytes.size());
        cv_.notify_all();
    }

    QByteArray rawReceived() const
    {
        const std::lock_guard lock(mutex_);
        return rawReceived_;
    }

    void sendRaw(QByteArrayView bytes)
    {
        sendToClient_(bytes);
    }

    void sendFrame(QByteArrayView type, QByteArrayView payload)
    {
        QByteArray frame = "#" + QByteArray(type) + ":" + QByteArray(payload) + newline_;
        if (injectTmuxJunk_) {
            const QByteArray status = "\x1bP=1s\x1b\\\x1b[?25l\x1bP=2s\x1b\\";
            if (frame.size() > 10)
                frame = "junk\r\n" + frame.first(6) + status + "\r\n" + frame.sliced(6);
            else
                frame = status + frame;
        }
        if (windowsConPtyNoise_ && newline_ == "!\n" && frame.size() > 8)
            frame.insert(6, "\r\n\x1b[10;1H" + QByteArray(1, frame[5]));
        sendToClient_(frame);
    }

    void sendEncoded(QByteArrayView type, const QByteArray& raw)
    {
        sendFrame(type, zlibEncode(raw));
    }

    void sendInt(QByteArrayView type, qint64 value)
    {
        sendFrame(type, QByteArray::number(value));
    }

    std::optional<PeerFrame> recvFrame(int timeoutMs = 10'000)
    {
        const QDeadlineTimer deadline(timeoutMs);
        std::unique_lock lock(mutex_);
        for (;;) {
            const qsizetype end = buffer_.indexOf(newline_);
            if (end >= 0) {
                const QByteArray line = buffer_.first(end);
                buffer_.remove(0, end + newline_.size());
                const qsizetype colon = line.indexOf(':');
                if (colon < 1 || line.front() != '#')
                    return {};
                return PeerFrame{line.sliced(1, colon - 1), line.sliced(colon + 1)};
            }
            if (stopped_ || deadline.hasExpired())
                return {};
            cv_.wait_for(lock, std::chrono::milliseconds(std::min<qint64>(deadline.remainingTime(), 100)));
        }
    }

    std::optional<QByteArray> recvRawBytes(qsizetype count, int timeoutMs = 10'000)
    {
        const QDeadlineTimer deadline(timeoutMs);
        std::unique_lock lock(mutex_);
        while (buffer_.size() < count) {
            if (stopped_ || deadline.hasExpired())
                return {};
            cv_.wait_for(lock, std::chrono::milliseconds(std::min<qint64>(deadline.remainingTime(), 100)));
        }
        const QByteArray out = buffer_.first(count);
        buffer_.remove(0, count);
        return out;
    }

    void setInjectTmuxJunk(bool inject) { injectTmuxJunk_ = inject; }
    void setWindowsConPtyNoise(bool noise) { windowsConPtyNoise_ = noise; }
    void setNewline(QByteArray nl) { newline_ = std::move(nl); }

private:
    std::function<void(QByteArrayView)> sendToClient_;
    QByteArray newline_;
    bool injectTmuxJunk_ = false;
    bool windowsConPtyNoise_ = false;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    QByteArray buffer_;
    QByteArray rawReceived_;
    bool stopped_ = false;
};

struct End {
    std::atomic<bool> finished = false;
    std::mutex mutex;
    QStringList said;
    std::function<void()> progressed;
    std::unique_ptr<FileTransfer> transfer;

    End(FakeTrzszServer& server, TrzszTrigger trigger)
        : transfer(std::make_unique<FileTransfer>(
              FileTransfer::Callbacks{
                  [&server](QByteArrayView bytes) {
                      server.receiveFromClient(bytes);
                      return true;
                  },
                  [] { return qsizetype(0); },
                  [](bool) {},
                  [this](const QString& text, bool stays) {
                      if (!stays && progressed)
                          progressed();
                      const std::lock_guard lock(mutex);
                      if (stays)
                          said << text;
                  },
                  [this] { finished = true; }},
              std::move(trigger)))
    {
        server.setClient([this](QByteArrayView bytes) { transfer->received(bytes); });
    }
};

struct OfferedEntry {
    int pathId = 0;
    QStringList pathName;
    bool isDir = false;
    QByteArray content;
};

struct ReceivedByPeer {
    QString name;
    bool isDir = false;
    QByteArray content;
};

struct FakeProgram {
    TerminalTransport::Callbacks callbacks;
    std::function<void(QByteArrayView)> onWrite;
};

class FakeTransport final : public TerminalTransport {
public:
    explicit FakeTransport(std::shared_ptr<FakeProgram> program)
        : program_(std::move(program))
    {
    }

    bool write(QByteArrayView bytes) override
    {
        if (program_->onWrite)
            program_->onWrite(bytes);
        return true;
    }
    void resize(const terminal_core::Size&) override {}
    void close() override {}

private:
    std::shared_ptr<FakeProgram> program_;
};

} // namespace

class TrzszTest final : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        QVERIFY(QDir(directory_->path()).mkdir(u"from"_s) && QDir(directory_->path()).mkdir(u"to"_s));
    }

    void findsTheStart_data()
    {
        QTest::addColumn<QByteArray>("output");
        QTest::addColumn<bool>("programSends");
        QTest::addColumn<bool>("directory");
        QTest::addColumn<bool>("windowsServer");
        QTest::addColumn<qsizetype>("start");
        QTest::addColumn<QByteArray>("expectedRest");

        QTest::newRow("tsz") << tszTrigger.toByteArray() << true << false << false << qsizetype(15) << QByteArray();
        QTest::newRow("trz") << trzTrigger.toByteArray() << false << false << false << qsizetype(9) << QByteArray();
        QTest::newRow("trz directory") << trzDirTrigger.toByteArray() << false << true << false << qsizetype(13) << QByteArray();
        QTest::newRow("tmux normal mode") << tmuxTszTrigger.toByteArray() << true << false << false << qsizetype(9) << QByteArray("\x1b[12;1H");
        QTest::newRow("windows server") << winTszTrigger.toByteArray() << true << false << true << qsizetype(3) << QByteArray();
        QTest::newRow("relay suffix") << QByteArray("pre::TRZSZ:TRANSFER:R:1.0.0:1#R\r\nafter") << false << false << true << qsizetype(3) << QByteArray("after");
    }

    void findsTheStart()
    {
        QFETCH(const QByteArray, output);
        QFETCH(const bool, programSends);
        QFETCH(const bool, directory);
        QFETCH(const bool, windowsServer);
        QFETCH(const qsizetype, start);
        QFETCH(const QByteArray, expectedRest);

        for (qsizetype cut = 0; cut <= output.size(); ++cut) {
            TrzszStart finder;
            auto found = finder.find(QByteArrayView(output).first(cut));
            const qsizetype before = found ? 0 : cut;
            if (!found)
                found = finder.find(QByteArrayView(output).sliced(cut));
            QVERIFY2(found, qPrintable(u"cut at %1"_s.arg(cut)));
            QCOMPARE(found->trigger.programSends, programSends);
            QCOMPARE(found->trigger.directory, directory);
            QCOMPARE(found->trigger.windowsServer, windowsServer);
            QCOMPARE(before + found->before, std::max(before, start));
            QVERIFY(expectedRest.startsWith(found->rest));
        }

        // Byte-by-byte streaming across every character boundary.
        TrzszStart byteFinder;
        std::optional<TrzszStart::Found> streamFound;
        QByteArray tailAfter;
        for (qsizetype i = 0; i < output.size(); ++i) {
            const QByteArrayView one(output.constData() + i, 1);
            if (!streamFound)
                streamFound = byteFinder.find(one);
            else
                tailAfter.append(one.data(), one.size());
        }
        QVERIFY(streamFound);
        QCOMPARE(streamFound->trigger.programSends, programSends);
        QCOMPARE(streamFound->trigger.directory, directory);
        QCOMPARE(streamFound->trigger.windowsServer, windowsServer);
        QCOMPARE(streamFound->rest + tailAfter, expectedRest);
    }

    void leavesOtherOutputAlone_data()
    {
        QTest::addColumn<QByteArray>("output");

        QTest::newRow("missing double colon") << QByteArray(":TRZSZ:TRANSFER:S:1.2.2:0\r\n");
        QTest::newRow("unknown mode") << QByteArray("::TRZSZ:TRANSFER:X:1.2.2:0\r\n");
        QTest::newRow("auto upload mode F") << QByteArray("::TRZSZ:TRANSFER:F:1.2.2:0\r\n");
        QTest::newRow("two-part version") << QByteArray("::TRZSZ:TRANSFER:S:1.2:0\r\n");
        QTest::newRow("four-part version") << QByteArray("::TRZSZ:TRANSFER:S:1.2.2.1:0\r\n");
        QTest::newRow("non-numeric version") << QByteArray("::TRZSZ:TRANSFER:S:1.2.x:0\r\n");
        QTest::newRow("empty trailing field") << QByteArray("::TRZSZ:TRANSFER:R:1.0.0:\r\n");
        QTest::newRow("quoted in echo") << QByteArray("echo \"::TRZSZ:TRANSFER:S:1.2.2:0\"\r\n");
        QTest::newRow("prose sentence") << QByteArray("::TRZSZ:TRANSFER:S:1.2.2:0 is how trzsz starts\r\n");
        QTest::newRow("historical log dump") << QByteArray("::TRZSZ:TRANSFER:S:1.2.2:0\r\n#CFG:eJwDAAAAAAE=\n");
    }

    void leavesOtherOutputAlone()
    {
        QFETCH(const QByteArray, output);
        TrzszStart finder;
        QVERIFY(!finder.find(output));
        QVERIFY(!finder.find("plain line\r\n"));

        // A tmux screen redraw repeating the same unique ID must not re-trigger.
        TrzszStart dedup;
        QVERIFY(dedup.find(tmuxTszTrigger));
        dedup.reset();
        QVERIFY(!dedup.find(tmuxTszTrigger));
    }

    void receivesSingleMultipleAndEmptyFiles_data()
    {
        QTest::addColumn<bool>("several");
        QTest::addColumn<bool>("binary");
        QTest::addColumn<bool>("tmuxJunk");
        QTest::addColumn<bool>("windowsServer");
        QTest::addColumn<bool>("console");

        QTest::newRow("single file base64") << false << false << false << false << false;
        QTest::newRow("several and empty base64") << true << false << false << false << false;
        QTest::newRow("several and empty binary") << true << true << false << false << false;
        QTest::newRow("tmux normal mode junk") << true << false << true << false << false;
        QTest::newRow("windows server mode") << false << false << false << true << false;
        QTest::newRow("console of this computer") << true << false << false << false << true;
    }

    void receivesSingleMultipleAndEmptyFiles()
    {
        QFETCH(const bool, several);
        QFETCH(const bool, binary);
        QFETCH(const bool, tmuxJunk);
        QFETCH(const bool, windowsServer);
        QFETCH(const bool, console);

        const QList<QPair<QString, QByteArray>> expected = several
                                                               ? QList<QPair<QString, QByteArray>>{
                                                                     {u"empty.dat"_s, {}},
                                                                     {u"note.txt"_s, "hello trzsz\n"},
                                                                     {u"binary.bin"_s, everyByte(150'003)},
                                                                 }
                                                               : QList<QPair<QString, QByteArray>>{{u"single.txt"_s, "one file content\n"}};

        FakeTrzszServer server(windowsServer ? QByteArray("!\n") : QByteArray("\n"));
        server.setInjectTmuxJunk(tmuxJunk);
        server.setWindowsConPtyNoise(windowsServer || console);
        End client(server, TrzszTrigger{true, false, windowsServer, console});

        std::atomic<bool> handshakeChecked = false;
        std::atomic<bool> serverCompleted = false;
        FakeTrzszServer::Worker worker = server.start([&] {
            const auto act = server.recvFrame();
            if (!act || act->type != "ACT")
                return;
            const auto actJson = zlibDecode(act->payload);
            if (!actJson)
                return;
            const QJsonObject actObj = QJsonDocument::fromJson(*actJson).object();
            if (!actObj.value(u"confirm"_s).toBool()
                || actObj.value(u"protocol"_s).toInt() != 1
                || !actObj.value(u"support_dir"_s).toBool()
                || actObj.value(u"fork"_s).toBool()
                || actObj.value(u"tunnel"_s).toBool()
                || actObj.value(u"tmuxcc"_s).toBool()
                || actObj.value(u"binary"_s).toBool() == (windowsServer || console)) {
                return;
            }
            server.setNewline(actObj.value(u"newline"_s).toString().toLatin1());
            handshakeChecked = true;

            QJsonObject cfg{
                {u"binary"_s, binary},
                {u"directory"_s, false},
                {u"tmux_output_junk"_s, tmuxJunk},
                {u"protocol"_s, 1},
                {u"newline"_s, actObj.value(u"newline"_s)},
            };
            server.sendEncoded("CFG", QJsonDocument(cfg).toJson(QJsonDocument::Compact));
            server.sendInt("NUM", expected.size());
            const auto numAck = server.recvFrame();
            if (!numAck || numAck->type != "SUCC" || numAck->payload.toLongLong() != expected.size())
                return;

            for (const auto& [name, content] : expected) {
                server.sendEncoded("NAME", name.toUtf8());
                const auto nameAck = server.recvFrame();
                if (!nameAck || nameAck->type != "SUCC" || !zlibDecode(nameAck->payload))
                    return;

                server.sendInt("SIZE", content.size());
                const auto sizeAck = server.recvFrame();
                if (!sizeAck || sizeAck->type != "SUCC" || sizeAck->payload.toLongLong() != content.size())
                    return;

                for (qsizetype pos = 0; pos < content.size();) {
                    const qsizetype step = std::min<qsizetype>(32 * 1024, content.size() - pos);
                    const QByteArrayView chunk = QByteArrayView(content).sliced(pos, step);
                    if (binary) {
                        server.sendRaw("#DATA:" + QByteArray::number(chunk.size()) + '\n');
                        server.sendRaw(chunk);
                    } else {
                        server.sendEncoded("DATA", chunk.toByteArray());
                    }
                    const auto dataAck = server.recvFrame();
                    if (!dataAck || dataAck->type != "SUCC" || dataAck->payload.toLongLong() != step)
                        return;
                    pos += step;
                }

                const QByteArray digest = QCryptographicHash::hash(content, QCryptographicHash::Md5);
                server.sendEncoded("MD5", digest);
                const auto md5Ack = server.recvFrame();
                if (!md5Ack || md5Ack->type != "SUCC" || zlibDecode(md5Ack->payload) != digest)
                    return;
            }

            const auto exitFrame = server.recvFrame();
            if (exitFrame && exitFrame->type == "EXIT" && zlibDecode(exitFrame->payload).has_value())
                serverCompleted = true;
        });

        client.transfer->receive(to({}));
        QTRY_VERIFY_WITH_TIMEOUT(client.finished && serverCompleted, 30'000);
        worker.stop();
        QVERIFY(handshakeChecked);
        for (const auto& [name, content] : expected)
            QCOMPARE(readFile(to(name)), content);
        QCOMPARE(QDir(to({})).entryList(QDir::Files).size(), expected.size());
    }

    void receivesDirectoryTree()
    {
        const QList<OfferedEntry> tree{
            {0, {u"project"_s}, true, {}},
            {0, {u"project"_s, u"README.md"_s}, false, "# Project\n"},
            {0, {u"project"_s, u"empty_dir"_s}, true, {}},
            {0, {u"project"_s, u"src"_s}, true, {}},
            {0, {u"project"_s, u"a:b?.txt"_s}, false, "named"},
            {0, {u"project"_s, u"src"_s, u"empty.txt"_s}, false, {}},
            {0, {u"project"_s, u"src"_s, u"main.bin"_s}, false, everyByte(40'000)},
        };

        FakeTrzszServer server;
        End client(server, TrzszTrigger{.programSends = true});

        std::atomic<bool> serverCompleted = false;
        FakeTrzszServer::Worker worker = server.start([&] {
            if (!runTszDirectoryOffer(server, tree, false))
                return;
            serverCompleted = true;
        });

        client.transfer->receive(to({}));
        QTRY_VERIFY_WITH_TIMEOUT(client.finished && serverCompleted, 30'000);
        worker.stop();

        QVERIFY(QFileInfo(to(u"project/empty_dir"_s)).isDir());
        QCOMPARE(readFile(to(u"project/README.md"_s)), "# Project\n");
        QCOMPARE(readFile(to(u"project/"_s + QString::fromUtf8(LocalFiles().nameFor("a:b?.txt")))), "named");
        QCOMPARE(readFile(to(u"project/src/empty.txt"_s)), QByteArray());
        QVERIFY(QFileInfo::exists(to(u"project/src/empty.txt"_s)));
        QCOMPARE(readFile(to(u"project/src/main.bin"_s)), everyByte(40'000));
    }

    void numbersDuplicatesWithoutOverwriting()
    {
        writeFile(to(u"report.txt"_s), "original file");
        writeFile(to(u"bundle/keep.txt"_s), "original folder content");

        const QList<OfferedEntry> offered{
            {0, {u"bundle"_s}, true, {}},
            {0, {u"bundle"_s, u"keep.txt"_s}, false, "new folder content"},
            {1, {u"report.txt"_s}, false, "new file"},
        };

        FakeTrzszServer server;
        End client(server, TrzszTrigger{.programSends = true});

        std::atomic<bool> serverCompleted = false;
        FakeTrzszServer::Worker worker = server.start([&] {
            // Even if the remote side asks for overwrite (-y), local files are kept.
            if (runTszDirectoryOffer(server, offered, true))
                serverCompleted = true;
        });

        client.transfer->receive(to({}));
        QTRY_VERIFY_WITH_TIMEOUT(client.finished && serverCompleted, 30'000);
        worker.stop();

        QCOMPARE(readFile(to(u"report.txt"_s)), "original file");
        QCOMPARE(readFile(to(u"report (2).txt"_s)), "new file");
        QCOMPARE(readFile(to(u"bundle/keep.txt"_s)), "original folder content");
        QCOMPARE(readFile(to(u"bundle (2)/keep.txt"_s)), "new folder content");
    }

    void keepsCollidingRemoteFoldersApart()
    {
        const QList<OfferedEntry> offered{
            {0, {u"project"_s}, true, {}},
            {0, {u"project"_s, u"sub"_s}, true, {}},
            {0, {u"project"_s, u"sub"_s, u"only_lower.txt"_s}, false, "lower"},
            {0, {u"project"_s, u"Sub"_s}, true, {}},
            {0, {u"project"_s, u"Sub"_s, u"only_upper.txt"_s}, false, "upper"},
            {0, {u"project"_s, u"a:b"_s}, true, {}},
            {0, {u"project"_s, u"a:b"_s, u"file.txt"_s}, false, "colon"},
            {0, {u"project"_s, u"a%3Ab"_s}, true, {}},
            {0, {u"project"_s, u"a%3Ab"_s, u"file.txt"_s}, false, "escaped"},
        };

        FakeTrzszServer server;
        End client(server, TrzszTrigger{.programSends = true});

        std::atomic<bool> serverCompleted = false;
        FakeTrzszServer::Worker worker = server.start([&] {
            if (runTszDirectoryOffer(server, offered, false))
                serverCompleted = true;
        });

        client.transfer->receive(to({}));
        QTRY_VERIFY_WITH_TIMEOUT(client.finished && serverCompleted, 30'000);
        worker.stop();

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
        QCOMPARE(readFile(to(u"project/sub/only_lower.txt"_s)), "lower");
        QVERIFY(!QFileInfo::exists(to(u"project/sub/only_upper.txt"_s)));
        QCOMPARE(readFile(to(u"project/Sub (2)/only_upper.txt"_s)), "upper");
#endif
#ifdef Q_OS_WIN
        QCOMPARE(readFile(to(u"project/a%3Ab/file.txt"_s)), "colon");
        QCOMPARE(readFile(to(u"project/a%3Ab (2)/file.txt"_s)), "escaped");
#endif
    }

    void rejectsBadFileNames_data()
    {
        QTest::addColumn<bool>("directoryMode");
        QTest::addColumn<QStringList>("pathComponents");

        QTest::newRow("empty") << false << QStringList{QString()};
        QTest::newRow("dot") << false << QStringList{u"."_s};
        QTest::newRow("dotdot") << false << QStringList{u".."_s};
        QTest::newRow("parent slash") << false << QStringList{u"../outside.txt"_s};
        QTest::newRow("nested slash") << false << QStringList{u"sub/file.txt"_s};
        QTest::newRow("posix absolute") << false << QStringList{u"/etc/passwd"_s};
        QTest::newRow("directory traversal component") << true << QStringList{u"safe"_s, u".."_s, u"outside.txt"_s};
        QTest::newRow("directory separator in component") << true << QStringList{u"safe"_s, u"a/b"_s};
    }

    void rejectsBadFileNames()
    {
        QFETCH(const bool, directoryMode);
        QFETCH(const QStringList, pathComponents);

        FakeTrzszServer server;
        End client(server, TrzszTrigger{.programSends = true});

        std::atomic<bool> peerGotFail = false;
        FakeTrzszServer::Worker worker = server.start([&] {
            const auto act = server.recvFrame();
            if (!act || act->type != "ACT")
                return;
            QJsonObject cfg{{u"directory"_s, directoryMode}, {u"protocol"_s, 1}};
            server.sendEncoded("CFG", QJsonDocument(cfg).toJson(QJsonDocument::Compact));
            server.sendInt("NUM", 1);
            if (!server.recvFrame())
                return;
            if (!directoryMode) {
                server.sendEncoded("NAME", pathComponents.constFirst().toUtf8());
            } else {
                QJsonArray arr;
                for (const QString& p : pathComponents)
                    arr.append(p);
                QJsonObject meta{{u"path_id"_s, 0}, {u"path_name"_s, arr}, {u"is_dir"_s, false}};
                server.sendEncoded("NAME", QJsonDocument(meta).toJson(QJsonDocument::Compact));
            }
            const auto reply = server.recvFrame();
            if (reply && (reply->type == "fail" || reply->type == "FAIL"))
                peerGotFail = true;
        });

        client.transfer->receive(to({}));
        QTRY_VERIFY_WITH_TIMEOUT(client.finished && peerGotFail, 15'000);
        worker.stop();

        QVERIFY(!QFileInfo::exists(directory_->filePath(u"outside.txt"_s)));
        QVERIFY(QDir(to({})).isEmpty(QDir::Files));
        QVERIFY(client.said.contains(u"The transfer failed."_s));
    }

    void sendsFilesAndFolders_data()
    {
        QTest::addColumn<bool>("directoryMode");
        QTest::addColumn<bool>("binaryMode");

        QTest::newRow("files base64") << false << false;
        QTest::newRow("files binary escaped") << false << true;
        QTest::newRow("directory tree") << true << false;
    }

    void sendsFilesAndFolders()
    {
        QFETCH(const bool, directoryMode);
        QFETCH(const bool, binaryMode);

        QStringList toSend;
        if (!directoryMode) {
            writeFile(from(u"empty.txt"_s), {});
            writeFile(from(u"tricky.bin"_s), everyByte(90'123) + QByteArray("\xee~\x02\r\x10\x11\x13\x18\x1b\x1d\x8d\x90\x91\x93\x9d", 15));
            toSend = {from(u"empty.txt"_s), from(u"tricky.bin"_s)};
        } else {
            QVERIFY(QDir().mkpath(from(u"pkg/empty_sub"_s)));
            writeFile(from(u"pkg/top.txt"_s), "top level\n");
            writeFile(from(u"pkg/sub/data.bin"_s), everyByte(50'000));
            toSend = {from(u"pkg"_s)};
        }

        FakeTrzszServer server;
        End client(server, TrzszTrigger{.directory = directoryMode});

        QList<ReceivedByPeer> receivedByServer;
        std::atomic<bool> serverCompleted = false;
        FakeTrzszServer::Worker worker = server.start([&] {
            const auto act = server.recvFrame();
            if (!act || act->type != "ACT")
                return;
            QJsonObject cfg{
                {u"binary"_s, binaryMode},
                {u"directory"_s, directoryMode},
                {u"protocol"_s, 1},
                {u"bufsize"_s, 16 * 1024},
            };
            if (binaryMode)
                cfg.insert(u"escape_chars"_s, fullEscapeCharsJson());
            server.sendEncoded("CFG", QJsonDocument(cfg).toJson(QJsonDocument::Compact));

            const auto num = server.recvFrame();
            if (!num || num->type != "NUM")
                return;
            const qint64 count = num->payload.toLongLong();
            server.sendInt("SUCC", count);

            for (qint64 i = 0; i < count; ++i) {
                const auto nameFrame = server.recvFrame();
                if (!nameFrame || nameFrame->type != "NAME")
                    return;
                const auto decodedName = zlibDecode(nameFrame->payload);
                if (!decodedName)
                    return;

                ReceivedByPeer item;
                QString remoteRoot;
                if (!directoryMode) {
                    item.name = QString::fromUtf8(*decodedName);
                    remoteRoot = item.name;
                } else {
                    const QJsonObject meta = QJsonDocument::fromJson(*decodedName).object();
                    QStringList parts;
                    for (const QJsonValue& v : meta.value(u"path_name"_s).toArray())
                        parts.append(v.toString());
                    item.name = parts.join(u'/');
                    item.isDir = meta.value(u"is_dir"_s).toBool();
                    remoteRoot = parts.value(0);
                }
                server.sendEncoded("SUCC", remoteRoot.toUtf8());

                if (!item.isDir) {
                    const auto sizeFrame = server.recvFrame();
                    if (!sizeFrame || sizeFrame->type != "SIZE")
                        return;
                    const qint64 total = sizeFrame->payload.toLongLong();
                    server.sendInt("SUCC", total);

                    while (item.content.size() < total) {
                        const auto dataFrame = server.recvFrame();
                        if (!dataFrame || dataFrame->type != "DATA")
                            return;
                        QByteArray chunk;
                        if (binaryMode) {
                            const auto raw = server.recvRawBytes(qsizetype(dataFrame->payload.toLongLong()));
                            if (!raw)
                                return;
                            chunk = unescapeWithFullTable(*raw);
                        } else {
                            const auto dec = zlibDecode(dataFrame->payload);
                            if (!dec)
                                return;
                            chunk = *dec;
                        }
                        item.content.append(chunk);
                        server.sendInt("SUCC", chunk.size());
                    }

                    const auto md5Frame = server.recvFrame();
                    if (!md5Frame || md5Frame->type != "MD5")
                        return;
                    const auto digest = zlibDecode(md5Frame->payload);
                    const QByteArray actual = QCryptographicHash::hash(item.content, QCryptographicHash::Md5);
                    if (!digest || *digest != actual)
                        return;
                    server.sendEncoded("SUCC", actual);
                }
                receivedByServer.append(std::move(item));
            }

            const auto exitFrame = server.recvFrame();
            if (exitFrame && exitFrame->type == "EXIT" && !exitFrame->payload.isEmpty())
                serverCompleted = true;
        });

        client.transfer->send(toSend);
        QTRY_VERIFY_WITH_TIMEOUT(client.finished && serverCompleted, 30'000);
        worker.stop();

        if (!directoryMode) {
            QCOMPARE(receivedByServer.size(), 2);
            QCOMPARE(receivedByServer[0].name, u"empty.txt"_s);
            QCOMPARE(receivedByServer[0].content, QByteArray());
            QCOMPARE(receivedByServer[1].name, u"tricky.bin"_s);
            QCOMPARE(receivedByServer[1].content, readFile(from(u"tricky.bin"_s)));
        } else {
            QMap<QString, ReceivedByPeer> byPath;
            for (const ReceivedByPeer& entry : std::as_const(receivedByServer))
                byPath.insert(entry.name, entry);
            QVERIFY(byPath.contains(u"pkg"_s) && byPath[u"pkg"_s].isDir);
            QVERIFY(byPath.contains(u"pkg/empty_sub"_s) && byPath[u"pkg/empty_sub"_s].isDir);
            QVERIFY(byPath.contains(u"pkg/sub"_s) && byPath[u"pkg/sub"_s].isDir);
            QCOMPARE(byPath[u"pkg/top.txt"_s].content, QByteArray("top level\n"));
            QCOMPARE(byPath[u"pkg/sub/data.bin"_s].content, everyByte(50'000));
        }
    }

    void tellsPeerWhenUserCancels()
    {
        // 1. Canceling at file selection sends #ACT with confirm=false (never 0x18 CAN).
        {
            FakeTrzszServer server;
            End client(server, TrzszTrigger{.programSends = true});

            std::atomic<bool> declinedCleanly = false;
            FakeTrzszServer::Worker worker = server.start([&] {
                const auto act = server.recvFrame();
                if (!act || act->type != "ACT")
                    return;
                const auto json = zlibDecode(act->payload);
                if (!json)
                    return;
                if (!QJsonDocument::fromJson(*json).object().value(u"confirm"_s).toBool()) {
                    declinedCleanly = true;
                    server.sendRaw("$ ");
                }
            });

            client.transfer->cancel();
            QTRY_VERIFY(client.finished && declinedCleanly);
            worker.stop();
            QVERIFY(!server.rawReceived().contains('\x18'));
            QCOMPARE(client.said, QStringList{u"The transfer was canceled."_s});
            QCOMPARE(client.transfer->rest(), QByteArray("$ "));
        }

        // 2. Canceling mid-transfer removes partial .filepart, sends #fail, and preserves prompt.
        {
            FakeTrzszServer server;
            End client(server, TrzszTrigger{.programSends = true});
            client.progressed = [&] {
                client.progressed = {};
                client.transfer->cancel();
            };

            std::atomic<bool> serverGotCancel = false;
            FakeTrzszServer::Worker worker = server.start([&] {
                const auto act = server.recvFrame();
                if (!act || act->type != "ACT")
                    return;
                server.sendEncoded("CFG", R"({"protocol":1})");
                server.sendInt("NUM", 1);
                if (!server.recvFrame())
                    return;
                server.sendEncoded("NAME", "big.bin");
                if (!server.recvFrame())
                    return;
                server.sendInt("SIZE", 2'000'000);
                if (!server.recvFrame())
                    return;

                const QByteArray chunk = everyByte(32 * 1024);
                for (int i = 0; i < 40; ++i) {
                    server.sendEncoded("DATA", chunk);
                    const auto reply = server.recvFrame();
                    if (!reply)
                        return;
                    if (reply->type == "fail" || reply->type == "FAIL") {
                        serverGotCancel = true;
                        server.sendRaw("$ ");
                        return;
                    }
                }
            });

            client.transfer->receive(to({}));
            QTRY_VERIFY_WITH_TIMEOUT(client.finished && serverGotCancel, 15'000);
            worker.stop();
            QVERIFY(!server.rawReceived().contains('\x18'));
            QVERIFY(QDir(to({})).isEmpty(QDir::Files));
            QCOMPARE(client.said, QStringList{u"The transfer was canceled."_s});
            QCOMPARE(client.transfer->rest(), QByteArray("$ "));
        }
    }

    void stopsCleanlyWhenPeerFailsMidTransfer()
    {
        FakeTrzszServer server;
        End client(server, TrzszTrigger{.programSends = true});

        FakeTrzszServer::Worker worker = server.start([&] {
            if (!server.recvFrame())
                return;
            server.sendEncoded("CFG", R"({"protocol":1})");
            server.sendInt("NUM", 1);
            if (!server.recvFrame())
                return;
            server.sendEncoded("NAME", "broken.bin");
            if (!server.recvFrame())
                return;
            server.sendInt("SIZE", 100'000);
            if (!server.recvFrame())
                return;
            server.sendEncoded("DATA", everyByte(4096));
            if (!server.recvFrame())
                return;
            server.sendEncoded("FAIL", "Remote disk read error");
            server.sendRaw("$ ");
        });

        client.transfer->receive(to({}));
        QTRY_VERIFY_WITH_TIMEOUT(client.finished, 15'000);
        worker.stop();

        QVERIFY(QDir(to({})).isEmpty(QDir::Files));
        QVERIFY(!server.rawReceived().contains("#fail:"));
        QVERIFY(!server.rawReceived().contains("#FAIL:"));
        QVERIFY(client.said.contains(u"Remote disk read error"_s));
        QVERIFY(client.said.contains(u"The transfer failed."_s));
        QCOMPARE(client.transfer->rest(), QByteArray("$ "));
    }

    void integratesWithTerminalSession()
    {
        std::shared_ptr<FakeProgram> program;
        FakeTrzszServer server([&](QByteArrayView bytes) { program->callbacks.received(bytes); });
        FakeTrzszServer dirServer([&](QByteArrayView bytes) { program->callbacks.received(bytes); });
        TerminalSession session(
            terminal_core::Options{.size = {80, 24, 8, 16}},
            [&](const terminal_core::Size&, TerminalTransport::Callbacks callbacks, QString*) {
                program = std::make_shared<FakeProgram>(FakeProgram{std::move(callbacks), {}});
                return std::make_unique<FakeTransport>(program);
            });
        session.start({80, 24, 8, 16});
        program->callbacks.opened();

        QSignalSpy offered(&session, &TerminalSession::filesOffered);
        QSignalSpy requested(&session, &TerminalSession::filesRequested);

        program->onWrite = [&](QByteArrayView bytes) { server.receiveFromClient(bytes); };

        // 1. tsz offer -> receive -> serverExit \x1b[u\x1b[0J must not erase "Received ...".
        std::atomic<bool> tszDone = false;
        FakeTrzszServer::Worker tszWorker = server.start([&] {
            if (!runTszDirectoryOffer(server, {{0, {u"hello.txt"_s}, false, "world"}}, false))
                return;
            server.sendRaw("\x1b[u\x1b[0J\r\n\x1b[?25h$ ");
            tszDone = true;
        });

        program->callbacks.received(tszTrigger);
        QVERIFY(!session.acceptsInput());
        QCOMPARE(session.runningPrograms(), QStringList{u"trz/tsz"_s});
        QTRY_COMPARE(offered.count(), 1);

        session.receiveFiles(offered.takeFirst().constFirst().toInt(), to({}));
        QTRY_VERIFY_WITH_TIMEOUT(tszDone && session.acceptsInput(), 15'000);
        tszWorker.stop();
        QCOMPARE(readFile(to(u"hello.txt"_s)), QByteArray("world"));

        const QString screenAfterTsz = session.terminal()->access([](const terminal_core::Terminal& t) {
            return t.allText();
        });
        QVERIFY(screenAfterTsz.contains(u"Received"_s));
        QVERIFY(screenAfterTsz.trimmed().endsWith(u'$'));

        // 2. trz -d emits filesRequested(transfer, true); user canceling restores prompt.
        program->onWrite = [&](QByteArrayView bytes) { dirServer.receiveFromClient(bytes); };
        std::atomic<bool> canceledOnServer = false;
        FakeTrzszServer::Worker dirWorker = dirServer.start([&] {
            const auto act = dirServer.recvFrame();
            if (!act || act->type != "ACT")
                return;
            const auto json = zlibDecode(act->payload);
            if (json && !QJsonDocument::fromJson(*json).object().value(u"confirm"_s).toBool()) {
                dirServer.sendRaw("\x1b[u\x1b[0JCancelled\r\n\x1b[?25h$ ");
                canceledOnServer = true;
            }
        });

        program->callbacks.received(trzDirTrigger);
        QTRY_COMPARE(requested.count(), 1);
        const QList<QVariant> args = requested.takeFirst();
        QCOMPARE(args.at(1).toBool(), true);

        session.sendFiles(args.at(0).toInt(), {});
        QTRY_VERIFY_WITH_TIMEOUT(canceledOnServer && session.acceptsInput(), 15'000);
        dirWorker.stop();
    }

private:
    QString from(const QString& name) const { return directory_->filePath(u"from/"_s + name); }
    QString to(const QString& name) const { return directory_->filePath(u"to/"_s + name); }

    static bool runTszDirectoryOffer(FakeTrzszServer& server, const QList<OfferedEntry>& entries, bool overwrite)
    {
        const auto act = server.recvFrame();
        if (!act || act->type != "ACT")
            return false;
        QJsonObject cfg{{u"directory"_s, true}, {u"overwrite"_s, overwrite}, {u"protocol"_s, 1}};
        server.sendEncoded("CFG", QJsonDocument(cfg).toJson(QJsonDocument::Compact));
        server.sendInt("NUM", entries.size());
        if (const auto ack = server.recvFrame(); !ack || ack->type != "SUCC")
            return false;

        for (const OfferedEntry& entry : entries) {
            QJsonArray parts;
            for (const QString& p : entry.pathName)
                parts.append(p);
            QJsonObject meta{
                {u"path_id"_s, entry.pathId},
                {u"path_name"_s, parts},
                {u"is_dir"_s, entry.isDir},
                {u"size"_s, entry.content.size()},
            };
            server.sendEncoded("NAME", QJsonDocument(meta).toJson(QJsonDocument::Compact));
            if (const auto ack = server.recvFrame(); !ack || ack->type != "SUCC")
                return false;
            if (entry.isDir)
                continue;

            server.sendInt("SIZE", entry.content.size());
            if (const auto ack = server.recvFrame(); !ack || ack->type != "SUCC")
                return false;
            if (!entry.content.isEmpty()) {
                server.sendEncoded("DATA", entry.content);
                if (const auto ack = server.recvFrame(); !ack || ack->type != "SUCC")
                    return false;
            }
            const QByteArray digest = QCryptographicHash::hash(entry.content, QCryptographicHash::Md5);
            server.sendEncoded("MD5", digest);
            const auto md5Ack = server.recvFrame();
            if (!md5Ack || md5Ack->type != "SUCC" || zlibDecode(md5Ack->payload) != digest)
                return false;
        }
        const auto exitFrame = server.recvFrame();
        return exitFrame && exitFrame->type == "EXIT" && !exitFrame->payload.isEmpty();
    }

    std::unique_ptr<QTemporaryDir> directory_;
};

QTEST_GUILESS_MAIN(TrzszTest)
#include "trzsz_test.moc"
