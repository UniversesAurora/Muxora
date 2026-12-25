// XMODEM and YMODEM transfers between two ends within the test.
#include "terminal/file_transfer.hpp"
#include "terminal/terminal_session.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>
#include <mutex>

using namespace Qt::StringLiterals;
using namespace muxora;

Q_DECLARE_METATYPE(muxora::TransferProtocol)

namespace {

QByteArray everyByte(qsizetype size)
{
    QByteArray bytes(size, Qt::Uninitialized);
    for (qsizetype i = 0; i < size; ++i)
        bytes[i] = (i >= 16 && i < 24) ? '\x18' : char(i * 7 + i / 256); // 0x18 in a file is not a cancel.
    return bytes;
}

void write(const QString& path, const QByteArray& content)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("(cannot be read)");
}

struct End {
    std::atomic<bool> finished = false;
    std::mutex mutex;
    QStringList said;
    std::function<void()> progressed;
    std::unique_ptr<FileTransfer> transfer;

    explicit End(std::function<bool(QByteArrayView)> send)
        : transfer(std::make_unique<FileTransfer>(FileTransfer::Callbacks{
              std::move(send),
              [] { return qsizetype(0); },
              [](bool) {},
              [this](const QString& text, bool stays) {
                  if (!stays && progressed)
                      progressed();
                  const std::lock_guard lock(mutex);
                  if (stays)
                      said << text;
              },
              [this] { finished = true; }}))
    {
    }
};

class WireTransport final : public TerminalTransport {
public:
    explicit WireTransport(Callbacks callbacks, std::function<void(QByteArrayView)> onWriteData)
        : callbacks(std::move(callbacks))
        , onWriteData_(std::move(onWriteData))
    {
    }

    bool write(QByteArrayView) override { return true; }
    bool writeData(QByteArrayView bytes) override
    {
        onWriteData_(bytes);
        return true;
    }
    void resize(const terminal_core::Size&) override {}
    void close() override {}

    Callbacks callbacks;

private:
    std::function<void(QByteArrayView)> onWriteData_;
};

} // namespace

class XmodemTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        QVERIFY(QDir(directory_->path()).mkdir(u"from"_s) && QDir(directory_->path()).mkdir(u"to"_s));
    }

    void cleanup()
    {
        {
            const std::lock_guard lock(wireMutex_);
            connected_ = false;
        }
        sender_.reset();
        receiver_.reset();
    }

    void transfersWithXmodem_data()
    {
        QTest::addColumn<QByteArray>("content");
        QTest::addColumn<bool>("receiverCrc");
        QTest::addColumn<uchar>("firstHeader");
        QTest::addColumn<qsizetype>("paddedSize");

        QTest::newRow("checksum") << everyByte(1100) << false << uchar(0x01) << qsizetype(1152);
        QTest::newRow("CRC") << everyByte(300) << true << uchar(0x01) << qsizetype(384);
        QTest::newRow("1K") << everyByte(2500) << true << uchar(0x02) << qsizetype(2560);
    }

    void transfersWithXmodem()
    {
        QFETCH(const QByteArray, content);
        QFETCH(const bool, receiverCrc);
        QFETCH(const uchar, firstHeader);
        QFETCH(const qsizetype, paddedSize);

        write(from(u"firmware.bin"_s), content);
        std::atomic<uchar> header = 0;
        {
            const std::lock_guard lock(wireMutex_);
            connected_ = true;
        }
        sender_ = std::make_unique<End>([this, &header](QByteArrayView bytes) {
            uchar expected = 0;
            if (!bytes.isEmpty())
                header.compare_exchange_strong(expected, uchar(bytes.front()));
            deliver(receiver_, bytes);
            return true;
        });
        receiver_ = std::make_unique<End>([this, receiverCrc, &header](QByteArrayView bytes) {
            if (!receiverCrc && header == 0) {
                QByteArray filtered;
                for (const char byte : bytes) {
                    if (byte != 'C')
                        filtered += byte;
                }
                if (!filtered.isEmpty())
                    deliver(sender_, filtered);
                return true;
            }
            deliver(sender_, bytes);
            return true;
        });
        receiver_->transfer->receive(TransferProtocol::Xmodem, to(u"firmware.bin"_s));
        sender_->transfer->send(TransferProtocol::Xmodem, {from(u"firmware.bin"_s)});
        QTRY_VERIFY_WITH_TIMEOUT(sender_->finished && receiver_->finished, 30'000);
        QCOMPARE(header.load(), firstHeader);
        QCOMPARE(read(to(u"firmware.bin"_s)), content + QByteArray(paddedSize - content.size(), '\x1a'));
    }

    void keepsExistingFileInXmodem()
    {
        const QByteArray content = everyByte(128);
        write(from(u"firmware.bin"_s), content);
        write(to(u"firmware.bin"_s), "already there");
        connectEnds();
        receiver_->transfer->receive(TransferProtocol::Xmodem, to(u"firmware.bin"_s));
        sender_->transfer->send(TransferProtocol::Xmodem, {from(u"firmware.bin"_s)});
        QTRY_VERIFY_WITH_TIMEOUT(sender_->finished && receiver_->finished, 30'000);
        QCOMPARE(read(to(u"firmware.bin"_s)), "already there");
        QCOMPARE(read(to(u"firmware (2).bin"_s)), content);
    }

    void transfersYmodemBatch()
    {
        const QMap<QString, QByteArray> files{
            {u"empty"_s, {}},
            {u"small.txt"_s, "text\n"},
            {u"one block"_s, everyByte(1024)},
            {u"odd.bin"_s, everyByte(2504) + '\x1a'},
        };
        QStringList paths;
        for (const auto& [name, content] : files.asKeyValueRange()) {
            write(from(name), content);
            paths << from(name);
        }
        const QDateTime modified = QDateTime::fromSecsSinceEpoch(1'700'000'000);
        QFile old(from(u"small.txt"_s));
        QVERIFY(old.open(QIODevice::ReadWrite) && old.setFileTime(modified, QFileDevice::FileModificationTime));
        old.close();
        write(to(u"small.txt"_s), "another one");

        connectEnds();
        receiver_->transfer->receive(TransferProtocol::Ymodem, to({}));
        sender_->transfer->send(TransferProtocol::Ymodem, paths);
        QTRY_VERIFY_WITH_TIMEOUT(sender_->finished && receiver_->finished, 30'000);
        for (const auto& [name, content] : files.asKeyValueRange())
            QCOMPARE(read(name == u"small.txt" ? to(u"small (2).txt"_s) : to(name)), content);
        QCOMPARE(read(to(u"small.txt"_s)), "another one");
        QCOMPARE(QFileInfo(to(u"small (2).txt"_s)).lastModified(), modified);
        QCOMPARE(QDir(to({})).entryList(QDir::Files).size(), files.size() + 1);
    }

    void retransmitsCorruptedBlock_data()
    {
        QTest::addColumn<TransferProtocol>("protocol");
        QTest::addColumn<int>("corruptedPacket");

        QTest::newRow("XMODEM block") << TransferProtocol::Xmodem << 1;
        QTest::newRow("YMODEM header") << TransferProtocol::Ymodem << 1;
        QTest::newRow("YMODEM data") << TransferProtocol::Ymodem << 3;
    }

    void retransmitsCorruptedBlock()
    {
        QFETCH(const TransferProtocol, protocol);
        QFETCH(const int, corruptedPacket);

        const QByteArray content = everyByte(2048);
        write(from(u"file.bin"_s), content);
        int packets = 0;
        bool corrupted = false;
        {
            const std::lock_guard lock(wireMutex_);
            connected_ = true;
        }
        sender_ = std::make_unique<End>([this, corruptedPacket, &packets, &corrupted](QByteArrayView bytes) {
            QByteArray wire(bytes.data(), bytes.size());
            if (!wire.isEmpty() && (wire[0] == '\x01' || wire[0] == '\x02') && ++packets == corruptedPacket && !corrupted) {
                corrupted = true;
                wire[10] ^= '\xff';
            }
            deliver(receiver_, wire);
            return true;
        });
        receiver_ = std::make_unique<End>([this](QByteArrayView bytes) {
            deliver(sender_, bytes);
            return true;
        });
        receiver_->transfer->receive(protocol, protocol == TransferProtocol::Xmodem ? to(u"file.bin"_s) : to({}));
        sender_->transfer->send(protocol, {from(u"file.bin"_s)});
        QTRY_VERIFY_WITH_TIMEOUT(sender_->finished && receiver_->finished, 30'000);
        QVERIFY(corrupted);
        QCOMPARE(read(to(u"file.bin"_s)), content);
    }

    // As when the line has swallowed the answer to it.
    void acknowledgesARepeatedBlock()
    {
        QByteArray answers;
        End receiver([&](QByteArrayView bytes) {
            const std::lock_guard lock(wireMutex_);
            answers += bytes;
            return true;
        });
        const auto answered = [&](const QByteArray& expected) {
            const std::lock_guard lock(wireMutex_);
            return answers == expected;
        };
        receiver.transfer->receive(TransferProtocol::Xmodem, to(u"file.bin"_s));
        QTRY_VERIFY(answered("C"));
        const QByteArray block = "\x01\x01\xfe" + QByteArray(128 + 2, '\0'); // The CRC of zeros is zero.
        receiver.transfer->received(block);
        QTRY_VERIFY(answered("C\x06"));
        receiver.transfer->received(block);
        QTRY_VERIFY(answered("C\x06\x06"));
        receiver.transfer->received("\x04"); // The end, which it lets the other side repeat.
        QTRY_VERIFY(answered("C\x06\x06\x15"));
        receiver.transfer->received("\x04");
        QTRY_VERIFY(receiver.finished);
        QCOMPARE(read(to(u"file.bin"_s)), QByteArray(128, '\0'));
    }

    // The CRC of this block is what two missing bytes were taken for.
    void refusesABlockWithoutItsCheck()
    {
        QByteArray answers;
        End receiver([&](QByteArrayView bytes) {
            const std::lock_guard lock(wireMutex_);
            answers += bytes;
            return true;
        });
        const auto answered = [&](const QByteArray& expected) {
            const std::lock_guard lock(wireMutex_);
            return answers == expected;
        };
        receiver.transfer->receive(TransferProtocol::Xmodem, to(u"file.bin"_s));
        QTRY_VERIFY(answered("C"));
        const QByteArray content = QByteArray(126, '\0') + "\x84\xcf";
        receiver.transfer->received("\x01\x01\xfe" + content);
        QTRY_VERIFY_WITH_TIMEOUT(answered("CC"), 10'000);
        receiver.transfer->received("\x01\x01\xfe" + content + "\xff\xff");
        QTRY_VERIFY(answered("CC\x06"));
    }

    void sendsShorterBlocksOnlyToWhoRefusesLongOnes_data()
    {
        QTest::addColumn<QByteArray>("answer");
        QTest::addColumn<char>("fourth");
        QTest::newRow("refused") << QByteArray("\x15") << '\x01';
        QTest::newRow("damaged on the way, perhaps accepted") << QByteArray("x") << '\x02';
    }
    void sendsShorterBlocksOnlyToWhoRefusesLongOnes()
    {
        QFETCH(const QByteArray, answer);
        QFETCH(const char, fourth);
        write(from(u"file.bin"_s), everyByte(2048));
        QByteArray blocks; // How each begins.
        End sender([&](QByteArrayView bytes) {
            const std::lock_guard lock(wireMutex_);
            if (bytes.front() == '\x01' || bytes.front() == '\x02')
                blocks += bytes.front();
            return true;
        });
        const auto sent = [&] {
            const std::lock_guard lock(wireMutex_);
            return blocks.size();
        };
        sender.transfer->send(TransferProtocol::Xmodem, {from(u"file.bin"_s)});
        sender.transfer->received("C");
        for (int i = 1; i < 4; ++i) {
            QTRY_COMPARE(sent(), i);
            sender.transfer->received(answer);
        }
        QTRY_COMPARE(sent(), 4);
        QCOMPARE(blocks, QByteArray(3, '\x02') + fourth);
    }

    void refusesAnUnreadableSize()
    {
        QByteArray answers;
        End receiver([&](QByteArrayView bytes) {
            const std::lock_guard lock(wireMutex_);
            answers += bytes;
            return true;
        });
        receiver.transfer->receive(TransferProtocol::Ymodem, to({}));
        QTRY_VERIFY(([&] {
            const std::lock_guard lock(wireMutex_);
            return answers == "C";
        }()));
        QByteArray header("test.bin\0" "3x", 11);
        header.append(128 - header.size(), '\0');
        uint crc = 0;
        for (const char byte : std::as_const(header)) {
            crc ^= uint(uchar(byte)) << 8;
            for (int bit = 0; bit < 8; ++bit)
                crc = (crc << 1) ^ (crc & 0x8000 ? 0x11021 : 0);
        }
        receiver.transfer->received(QByteArray("\x01\x00\xff", 3) + header + char(crc >> 8) + char(crc));
        QTRY_VERIFY(receiver.finished);
        QVERIFY(QDir(to({})).isEmpty(QDir::Files));
    }

    void cancelsTransfer_data()
    {
        QTest::addColumn<TransferProtocol>("protocol");
        QTest::addColumn<bool>("receiverCancels");

        QTest::newRow("XMODEM by receiver") << TransferProtocol::Xmodem << true;
        QTest::newRow("XMODEM by sender") << TransferProtocol::Xmodem << false;
        QTest::newRow("YMODEM by receiver") << TransferProtocol::Ymodem << true;
        QTest::newRow("YMODEM by sender") << TransferProtocol::Ymodem << false;
    }

    void cancelsTransfer()
    {
        QFETCH(const TransferProtocol, protocol);
        QFETCH(const bool, receiverCancels);

        write(from(u"large.bin"_s), everyByte(512 * 1024));
        connectEnds();
        std::atomic<bool> canceled = false;
        End& canceling = receiverCancels ? *receiver_ : *sender_;
        End& other = receiverCancels ? *sender_ : *receiver_;
        canceling.progressed = [&] {
            if (!canceled.exchange(true))
                canceling.transfer->cancel();
        };
        receiver_->transfer->receive(protocol, protocol == TransferProtocol::Xmodem ? to(u"large.bin"_s) : to({}));
        sender_->transfer->send(protocol, {from(u"large.bin"_s)});
        QTRY_VERIFY_WITH_TIMEOUT(sender_->finished && receiver_->finished, 30'000);
        QVERIFY(QDir(to({})).isEmpty(QDir::Files));
        QCOMPARE(canceling.said, QStringList{u"The transfer was canceled."_s});
        QCOMPARE(other.said, QStringList{u"The program has canceled the transfer."_s});
    }

    // The rest of the block that is coming in does not reach the terminal, and
    // what the device writes after it does.
    void keepsWhatFollowsACanceledBlock()
    {
        QByteArray answers;
        End receiver([&](QByteArrayView bytes) {
            const std::lock_guard lock(wireMutex_);
            answers += bytes;
            return true;
        });
        const auto answered = [&](const QByteArray& expected) {
            const std::lock_guard lock(wireMutex_);
            return answers.startsWith(expected);
        };
        const QByteArray first = "\x01\x01\xfe" + QByteArray(128 + 2, '\0');
        const QByteArray second = "\x01\x02\xfd" + QByteArray(128 + 2, '\0');
        receiver.transfer->receive(TransferProtocol::Xmodem, to(u"file.bin"_s));
        QTRY_VERIFY(answered("C")); // It drops what came before.
        receiver.transfer->received(first);
        QTRY_VERIFY(answered("C\x06"));
        receiver.transfer->received(second.first(50));
        receiver.transfer->cancel();
        QTRY_VERIFY(answered("C\x06\x18\x18"));
        receiver.transfer->received(second.sliced(50) + "\r\nswitch> ");
        QTRY_VERIFY(receiver.finished);
        QCOMPARE(receiver.transfer->rest(), "\r\nswitch> ");
    }

    void sessionRunsAndCancelsTransfer()
    {
        write(from(u"note.txt"_s), "hello");
        WireTransport* transport = nullptr;
        std::mutex wireMutex;
        QByteArray sentBySession;
        std::function<void(QByteArrayView)> forward;
        TerminalSession session(
            {},
            [&](const terminal_core::Size&, TerminalTransport::Callbacks callbacks, QString*) {
                auto created = std::make_unique<WireTransport>(std::move(callbacks), [&](QByteArrayView bytes) {
                    std::function<void(QByteArrayView)> target;
                    {
                        const std::lock_guard lock(wireMutex);
                        sentBySession += bytes;
                        target = forward;
                    }
                    if (target)
                        target(bytes);
                });
                transport = created.get();
                return created;
            });
        session.start({});
        QVERIFY(transport);
        transport->callbacks.opened();

        End peer([&](QByteArrayView bytes) {
            transport->callbacks.received(bytes);
            return true;
        });
        {
            const std::lock_guard lock(wireMutex);
            forward = [&](QByteArrayView bytes) { peer.transfer->received(bytes); };
        }
        session.sendFiles(TransferProtocol::Ymodem, {from(u"note.txt"_s)});
        QCOMPARE(session.runningPrograms(), QStringList{u"YMODEM"_s});
        // Another start while one runs is ignored.
        session.receiveFiles(TransferProtocol::Xmodem, to(u"ignored.bin"_s));
        QCOMPARE(session.runningPrograms(), QStringList{u"YMODEM"_s});
        peer.transfer->receive(TransferProtocol::Ymodem, to({}));
        QTRY_VERIFY_WITH_TIMEOUT(peer.finished && session.runningPrograms().isEmpty(), 30'000);
        QCOMPARE(read(to(u"note.txt"_s)), "hello");
        QVERIFY(!QFileInfo::exists(to(u"ignored.bin"_s)));

        {
            const std::lock_guard lock(wireMutex);
            forward = {};
            sentBySession.clear();
        }
        session.receiveFiles(TransferProtocol::Xmodem, to(u"stopped.bin"_s));
        QCOMPARE(session.runningPrograms(), QStringList{u"XMODEM"_s});
        QTRY_VERIFY(([&] {
            const std::lock_guard lock(wireMutex);
            return sentBySession.contains('C');
        }()));
        session.terminal()->access([](terminal_core::Terminal& terminal) { terminal.sendText(u"\x03"_s); });
        QTRY_VERIFY(([&] {
            const std::lock_guard lock(wireMutex);
            return sentBySession.contains(QByteArray(8, '\x18'));
        }()));
        transport->callbacks.received(QByteArray(10, '\x18') + QByteArray(10, '\b') + "$ ");
        QTRY_VERIFY(session.runningPrograms().isEmpty());
        QVERIFY(!QFileInfo::exists(to(u"stopped.bin"_s)));
        QTRY_VERIFY(session.terminal()->access([](const terminal_core::Terminal& terminal) {
            return terminal.allText();
        }).trimmed().endsWith(u'$'));
    }

private:
    QString from(const QString& name) const { return directory_->filePath(u"from/"_s + name); }
    QString to(const QString& name) const { return directory_->filePath(u"to/"_s + name); }

    void deliver(std::unique_ptr<End>& to, QByteArrayView bytes)
    {
        const std::lock_guard lock(wireMutex_);
        if (connected_ && to)
            to->transfer->received(bytes);
    }

    void connectEnds()
    {
        {
            const std::lock_guard lock(wireMutex_);
            connected_ = true;
        }
        sender_ = std::make_unique<End>([this](QByteArrayView bytes) {
            deliver(receiver_, bytes);
            return true;
        });
        receiver_ = std::make_unique<End>([this](QByteArrayView bytes) {
            deliver(sender_, bytes);
            return true;
        });
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::mutex wireMutex_;
    bool connected_ = false;
    std::unique_ptr<End> sender_;
    std::unique_ptr<End> receiver_;
};

QTEST_GUILESS_MAIN(XmodemTest)
#include "xmodem_test.moc"
