// Transfers between two ends within the test. What rz and sz themselves write
// at the start is as lrzsz has it.
#include "terminal/file_transfer.hpp"
#include "terminal/zmodem.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

constexpr QByteArrayView szStarts = "rz\r**\x18" "B00000000000000\r\x8a\x11";
constexpr QByteArrayView rzStarts = "rz waiting to receive.**\x18" "B0100000023be50\r\x8a\x11";

QByteArray everyByte(qsizetype size)
{
    QByteArray bytes(size, Qt::Uninitialized);
    for (qsizetype i = 0; i < size; ++i)
        bytes[i] = char(i * 7 + i / 256);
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

// One end, and what it says.
struct End {
    std::atomic<bool> finished = false;
    std::atomic<bool> held = false;
    std::mutex mutex;
    QStringList said;
    std::function<void()> progressed;
    std::function<void()> ended;
    std::unique_ptr<FileTransfer> transfer;

    explicit End(std::function<bool(QByteArrayView)> send)
        : transfer(std::make_unique<FileTransfer>(FileTransfer::Callbacks{
              std::move(send),
              [] { return qsizetype(0); },
              [this](bool hold) { held = hold; },
              [this](const QString& text, bool stays) {
                  if (!stays && progressed)
                      progressed();
                  const std::lock_guard lock(mutex);
                  if (stays)
                      said << text;
              },
              [this] {
                  if (ended)
                      ended();
                  finished = true;
              }}))
    {
    }
};

} // namespace

class ZmodemTest : public QObject {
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
        QTest::addColumn<qsizetype>("start");
        QTest::newRow("sz") << szStarts.toByteArray() << true << qsizetype(3);
        QTest::newRow("rz") << rzStarts.toByteArray() << false << qsizetype(22);
        QTest::newRow("after stars") << "***" + rzStarts.sliced(22).toByteArray() << false << qsizetype(3);
    }

    // However the output is cut into pieces.
    void findsTheStart()
    {
        QFETCH(const QByteArray, output);
        QFETCH(const bool, programSends);
        QFETCH(const qsizetype, start);
        for (qsizetype cut = 0; cut <= output.size(); ++cut) {
            ZmodemStart finder;
            auto found = finder.find(QByteArrayView(output).first(cut));
            const qsizetype before = found ? 0 : cut;
            if (!found)
                found = finder.find(QByteArrayView(output).sliced(cut));
            QVERIFY2(found, qPrintable(u"cut at %1"_s.arg(cut)));
            QCOMPARE(found->programSends, programSends);
            QCOMPARE(before + found->before, std::max(before, start));
            QVERIFY(output.sliced(start).startsWith(found->rest));
        }
    }

    void leavesOtherOutputAlone_data()
    {
        QTest::addColumn<QByteArray>("output");
        QTest::newRow("text") << QByteArray("** B00000000000000");
        QTest::newRow("another header") << QByteArray("**\x18" "B0800000000022d");
        QTest::newRow("no digits") << QByteArray("**\x18" "B00 is how it starts");
        QTest::newRow("only a beginning") << QByteArray("**\x18" "B0100");
    }

    void leavesOtherOutputAlone()
    {
        QFETCH(const QByteArray, output);
        ZmodemStart finder;
        QVERIFY(!finder.find(output));
        QVERIFY(!finder.find("\r\nnext line"));
    }

    void transfersFiles()
    {
        const QMap<QString, QByteArray> files{{u"empty"_s, {}}, {u"small.txt"_s, "text\n"}, {u"one block"_s, everyByte(1024)}, {u"large.bin"_s, everyByte(700'001)}};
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
        receiver_->transfer->receive(to({}));
        sender_->transfer->send(paths);
        QTRY_VERIFY_WITH_TIMEOUT(sender_->finished && receiver_->finished, 30'000);
        for (const auto& [name, content] : files.asKeyValueRange())
            QCOMPARE(read(name == u"small.txt" ? to(u"small (2).txt"_s) : to(name)), content);
        QCOMPARE(read(to(u"small.txt"_s)), "another one"); // Nothing is written over.
        QCOMPARE(QFileInfo(to(u"small (2).txt"_s)).lastModified(), modified);
        QCOMPARE(QDir(to({})).entryList(QDir::Files).size(), files.size() + 1);
    }

    void leavesNothingOfACanceledFile()
    {
        write(from(u"large.bin"_s), everyByte(3'000'000));
        connectEnds();
        receiver_->progressed = [this] { receiver_->transfer->cancel(); };
        receiver_->transfer->receive(to({}));
        sender_->transfer->send({from(u"large.bin"_s)});
        QTRY_VERIFY_WITH_TIMEOUT(sender_->finished && receiver_->finished, 30'000);
        QVERIFY(QDir(to({})).isEmpty(QDir::Files));
        QCOMPARE(receiver_->said, QStringList{u"The transfer was canceled."_s});
        QCOMPARE(sender_->said, QStringList{u"The program has canceled the transfer."_s});
    }

    // The rest of the file is not for the terminal, but the prompt is.
    void keepsWhatFollowsACanceledTransfer()
    {
        QByteArray sent;
        std::mutex mutex;
        End end([&](QByteArrayView bytes) {
            const std::lock_guard lock(mutex);
            sent += bytes;
            return true;
        });
        end.transfer->received(szStarts);
        end.transfer->cancel();
        QTRY_VERIFY(([&] {
            const std::lock_guard lock(mutex);
            return sent.contains(QByteArray(8, 0x18));
        }()));
        end.transfer->received("still on its way" + QByteArray(10, 0x18) + QByteArray(10, '\b') + "$ ");
        QTRY_VERIFY(end.finished);
        QCOMPARE(end.transfer->rest(), "$ ");
    }

    // rz repeats that it is done.
    void keepsWhatFollowsTheLastFile()
    {
        write(from(u"file"_s), "text");
        connectEnds();
        receiver_->ended = [this] {
            const QByteArray done = "**\x18" "B0800000000022d\r\x8a";
            sender_->transfer->received(done + done.first(5));
            sender_->transfer->received(done.sliced(5) + "** $ ");
        };
        receiver_->transfer->receive(to({}));
        sender_->transfer->send({from(u"file"_s)});
        QTRY_VERIFY(sender_->finished && receiver_->finished);
        QCOMPARE(sender_->transfer->rest(), "** $ ");
    }

    // While the user chooses, the program may write without an end.
    void holdsWhatItCannotTakeYet()
    {
        End end([](QByteArrayView) { return true; });
        const QByteArray block(1024 * 1024, 'x');
        int blocks = 0;
        for (; !end.held && blocks < 100; ++blocks)
            end.transfer->received(block);
        QVERIFY(end.held);
        end.transfer->cancel();
        end.transfer->received(QByteArray(10, 0x18) + "$ ");
        QTRY_VERIFY(end.finished);
        QVERIFY(!end.held);
        QCOMPARE(end.transfer->rest(), "$ ");
    }

    void endsWithTheConnection()
    {
        std::atomic<bool> asked = false;
        End end([&](QByteArrayView) { return asked = true; });
        end.transfer->received(szStarts);
        end.transfer->receive(to({}));
        QTRY_VERIFY(asked);
        end.transfer.reset(); // Does not wait for an answer.
        QVERIFY(!end.finished);
    }

private:
    QString from(const QString& name) const { return directory_->filePath(u"from/"_s + name); }
    QString to(const QString& name) const { return directory_->filePath(u"to/"_s + name); }

    void connectEnds()
    {
        sender_ = std::make_unique<End>([this](QByteArrayView bytes) { receiver_->transfer->received(bytes); return true; });
        receiver_ = std::make_unique<End>([this](QByteArrayView bytes) { sender_->transfer->received(bytes); return true; });
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<End> sender_;
    std::unique_ptr<End> receiver_;
};

QTEST_GUILESS_MAIN(ZmodemTest)
#include "zmodem_test.moc"
