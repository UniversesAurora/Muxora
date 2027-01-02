#include "files/file_masks.hpp"
#include "files/local_files.hpp"
#include "files/transfer_queue.hpp"
#include "folder_link.hpp"

#include <QDir>
#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <semaphore>

using namespace muxora;
using namespace Qt::StringLiterals;
using Result = FileCopy::Result;
using State = TransferQueue::State;
using Kind = FileError::Kind;

namespace {

constexpr qint64 aLongTimeAgo = 1'000'000'000;

// Files of this computer, where the test decides what goes wrong.
struct TroubledFiles : LocalFiles {
    std::function<bool(FileError*)> beforeRead = [](FileError*) { return true; };
    bool renamesOver = true;
    bool renames = true;

    std::unique_ptr<FileReader> read(const FilePath& file, quint64 from, FileError* error) override
    {
        struct Reader : FileReader {
            std::unique_ptr<FileReader> real;
            TroubledFiles& files;
            Reader(std::unique_ptr<FileReader> real, TroubledFiles& files) : real(std::move(real)), files(files) {}
            qint64 read(std::span<char> to, FileError* error) override { return files.beforeRead(error) ? real->read(to, error) : -1; }
            std::optional<FileInfo> info(FileError* error) override { return real->info(error); }
        };
        auto real = LocalFiles::read(file, from, error);
        return real ? std::make_unique<Reader>(std::move(real), *this) : nullptr;
    }
    bool rename(const FilePath& from, const FilePath& to, bool replace, FileError* error) override
    {
        if (replace && !renamesOver) {
            *error = {Kind::Unsupported, u"no"_s};
            return false;
        }
        if (!renames && from.name().endsWith(".filepart")) {
            *error = {Kind::Denied, u"no"_s};
            return false;
        }
        return LocalFiles::rename(from, to, replace, error);
    }
};

struct Place : FilePlace {
    QString name;
    std::function<std::shared_ptr<FileSystem>(FileError*)> files = [](FileError*) { return std::make_shared<LocalFiles>(); };

    explicit Place(QString name) : name(std::move(name)) {}
    QString id() const override { return name; }
    bool isServer() const override { return false; }
    std::shared_ptr<FileSystem> open(const std::stop_token&, FileError* error) override { return files(error); }
};

} // namespace

class TransferTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        QVERIFY(QDir(directory_->path()).mkpath(u"from"_s));
        QVERIFY(QDir(directory_->path()).mkpath(u"to"_s));
        for (int i = 0; content_.size() < 1'000'000; ++i)
            content_ += QByteArray::number(i) + ' ';
    }

    void goesOnWhereItWasStopped()
    {
        put(u"from/a"_s, content_);
        put(u"to/a"_s, "old");
        FileCopy copy = copyOf("a");
        copy.whenExists = WhenExists::Replace;
        std::stop_source stop;
        quint64 first = 0;
        FileCopy::Options options;
        options.progress = [&](quint64 done, quint64) {
            if (done > 300'000) {
                first = done;
                stop.request_stop();
            }
        };
        QCOMPARE(copy.run(files_, files_, options, stop.get_token(), &error_), Result::Stopped);
        QCOMPARE(get(u"to/a"_s), "old");

        std::optional<quint64> second;
        options.progress = [&](quint64 done, quint64) { second = second.value_or(done); };
        QCOMPARE(copy.run(files_, files_, options, {}, &error_), Result::Done);
        QCOMPARE(second.value_or(0), first);
        QVERIFY(get(u"to/a"_s) == content_);
        QCOMPARE(names(u"to"_s), QStringList{u"a"_s});
    }

    void stoppedSmallFileIsNotPublished()
    {
        put(u"from/a"_s, content_.first(90'000));
        FileCopy copy = copyOf("a");
        copy.sourceInfo = files_.stat(copy.from, true, &error_);
        QVERIFY(copy.sourceInfo);
        std::stop_source stop;
        FileCopy::Options options;
        options.listed = true;
        options.newDirectory = true;
        options.progress = [&](quint64 done, quint64 size) {
            if (done && done < size)
                stop.request_stop();
        };
        QCOMPARE(copy.run(files_, files_, options, stop.get_token(), &error_), Result::Stopped);
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"to/a"_s)));
    }

    void asksWhenAFileAppearsInANewFolder()
    {
        put(u"from/a"_s, "new");
        FileCopy copy = copyOf("a");
        copy.sourceInfo = files_.stat(copy.from, true, &error_);
        QVERIFY(copy.sourceInfo);
        FileCopy::Options options;
        options.listed = true;
        options.newDirectory = true;
        options.progress = [&](quint64 done, quint64) {
            if (!done)
                put(u"to/a"_s, "other");
        };
        QCOMPARE(copy.run(files_, files_, options, {}, &error_), Result::Exists);
        QVERIFY(copy.targetInfo);
        QCOMPARE(copy.targetInfo->size, 5);
        QCOMPARE(get(u"to/a"_s), "other");
        QCOMPARE(names(u"to"_s), QStringList{u"a"_s});
    }

    void startsOverWhenTheSourceIsAnother()
    {
        put(u"from/a"_s, content_);
        FileCopy copy = copyOf("a");
        std::stop_source stop;
        FileCopy::Options options;
        options.progress = [&](quint64 done, quint64) { done > 0 && stop.request_stop(); };
        QCOMPARE(copy.run(files_, files_, options, stop.get_token(), &error_), Result::Stopped);
        std::ranges::reverse(content_);
        put(u"from/a"_s, content_);
        QVERIFY(files_.setModified(path(u"from/a"_s), aLongTimeAgo, &error_));
        QCOMPARE(copy.run(files_, files_, {}, {}, &error_), Result::Done);
        QVERIFY(get(u"to/a"_s) == content_);
    }

    void existingFile_data()
    {
        QTest::addColumn<WhenExists>("what");
        QTest::addColumn<QByteArray>("target");
        QTest::addColumn<bool>("targetIsNewer");
        QTest::addColumn<Result>("result");
        QTest::addColumn<QByteArray>("after");
        QTest::newRow("ask") << WhenExists::Ask << "other"_ba << true << Result::Exists << "other"_ba;
        QTest::newRow("skip") << WhenExists::Skip << "other"_ba << true << Result::Skipped << "other"_ba;
        QTest::newRow("replace") << WhenExists::Replace << "other"_ba << true << Result::Done << "source"_ba;
        QTest::newRow("replace older, is") << WhenExists::ReplaceOlder << "other"_ba << false << Result::Done << "source"_ba;
        QTest::newRow("replace older, is not") << WhenExists::ReplaceOlder << "other"_ba << true << Result::Skipped << "other"_ba;
        QTest::newRow("other size, has") << WhenExists::ReplaceOtherSize << "other"_ba << true << Result::Done << "source"_ba;
        QTest::newRow("other size, has not") << WhenExists::ReplaceOtherSize << "SOURCE"_ba << true << Result::Skipped << "SOURCE"_ba;
        QTest::newRow("continue") << WhenExists::Continue << "SOU"_ba << true << Result::Done << "SOUrce"_ba;
        QTest::newRow("continue, whole") << WhenExists::Continue << "SOURCE"_ba << true << Result::Skipped << "SOURCE"_ba;
        QTest::newRow("continue, larger") << WhenExists::Continue << "another one"_ba << true << Result::Skipped << "another one"_ba;
        QTest::newRow("keep both") << WhenExists::KeepBoth << "other"_ba << true << Result::Done << "other"_ba;
    }
    void existingFile()
    {
        QFETCH(WhenExists, what);
        QFETCH(QByteArray, target);
        QFETCH(bool, targetIsNewer);
        QFETCH(Result, result);
        QFETCH(QByteArray, after);
        put(u"from/a.txt"_s, "source");
        put(u"to/a.txt"_s, target);
        QVERIFY(files_.setModified(path(targetIsNewer ? u"from/a.txt"_s : u"to/a.txt"_s), aLongTimeAgo, &error_));
        FileCopy copy = copyOf("a.txt");
        copy.whenExists = what;
        QCOMPARE(copy.run(files_, files_, {}, {}, &error_), result);
        QCOMPARE(get(u"to/a.txt"_s), after);
        QStringList expected{u"a.txt"_s};
        if (what == WhenExists::KeepBoth) {
            QCOMPARE(get(u"to/a (2).txt"_s), "source");
            expected.prepend(u"a (2).txt"_s);
        }
        QCOMPARE(names(u"to"_s), expected);
    }

    // Each has its own part, whatever is there already, and removes no other.
    void partsAreNotMixedUp()
    {
        put(u"to/a.filepart"_s, "of somebody else");
        put(u"from/a"_s, content_);
        FileCopy one = copyOf("a");
        std::ranges::reverse(content_);
        put(u"from/b"_s, content_);
        FileCopy other{path(u"from/b"_s), one.to};
        for (FileCopy* copy : {&one, &other})
            QCOMPARE(runHalf(*copy), Result::Stopped);
        QCOMPARE(one.run(files_, files_, {}, {}, &error_), Result::Done);
        QVERIFY(get(u"to/a"_s) == get(u"from/a"_s));
        QCOMPARE(other.run(files_, files_, {}, {}, &error_), Result::Exists);
        other.whenExists = WhenExists::Skip;
        QCOMPARE(other.run(files_, files_, {}, {}, &error_), Result::Skipped);
        QCOMPARE(get(u"to/a.filepart"_s), "of somebody else");
        QCOMPARE(names(u"to"_s), (QStringList{u"a"_s, u"a.filepart"_s}));
    }

    // The user goes on with a file that has appeared since.
    void goesOnWithTheTargetInsteadOfItsPart()
    {
        put(u"from/a"_s, content_);
        FileCopy copy = copyOf("a");
        QCOMPARE(runHalf(copy), Result::Stopped);
        put(u"to/a"_s, content_.first(1000));
        copy.whenExists = WhenExists::Continue;
        QCOMPARE(copy.run(files_, files_, {}, {}, &error_), Result::Done);
        QVERIFY(get(u"to/a"_s) == content_);
        QCOMPARE(names(u"to"_s), QStringList{u"a"_s});
    }

    // What the user has said is asked of the target there is when it goes on.
    void decidesAgainWhenItGoesOn()
    {
        put(u"from/a"_s, content_);
        put(u"to/a"_s, "old");
        QVERIFY(files_.setModified(path(u"to/a"_s), aLongTimeAgo, &error_));
        FileCopy copy = copyOf("a");
        copy.whenExists = WhenExists::ReplaceOlder;
        QCOMPARE(runHalf(copy), Result::Stopped);
        put(u"to/a"_s, "newer");
        QVERIFY(files_.setModified(path(u"to/a"_s), QDateTime::currentSecsSinceEpoch() + 100, &error_));
        QCOMPARE(copy.run(files_, files_, {}, {}, &error_), Result::Skipped);
        QCOMPARE(get(u"to/a"_s), "newer");
        QCOMPARE(names(u"to"_s), QStringList{u"a"_s});
    }

    void goesOnThroughALinkThatHasAppeared()
    {
        put(u"from/a"_s, content_);
        put(u"other"_s, QByteArray(content_.size(), 'x'));
        FileCopy copy = copyOf("a");
        copy.whenExists = WhenExists::Replace;
        QCOMPARE(runHalf(copy), Result::Stopped);
        if (!files_.makeLink(path(u"to/a"_s), path(u"other"_s), &error_))
            QSKIP("Links to files need a permission here");
        QCOMPARE(copy.run(files_, files_, {}, {}, &error_), Result::Done);
        QVERIFY(get(u"other"_s) == content_);
        QCOMPARE(names(u"to"_s), QStringList{u"a"_s});
    }

    void leavesAFileAloneThatIsItsOwnTarget()
    {
        put(u"from/a"_s, "text");
        FileCopy copy = copyOf("a");
        copy.to = copy.from;
        copy.whenExists = WhenExists::Replace;
        QCOMPARE(copy.run(files_, files_, {}, {}, &error_), Result::Failed);
        QCOMPARE(get(u"from/a"_s), "text");
    }

    void longNamesKeepTheOldFileToo()
    {
        const QString name(80, u'长'); // More than 230 bytes.
        put(u"from/"_s + name, content_);
        put(u"to/"_s + name, "old");
        FileCopy copy = copyOf(name.toUtf8());
        copy.whenExists = WhenExists::Replace;
        std::stop_source stop;
        FileCopy::Options options;
        options.progress = [&](quint64 done, quint64) { done > 0 && stop.request_stop(); };
        QCOMPARE(copy.run(files_, files_, options, stop.get_token(), &error_), Result::Stopped);
        QCOMPARE(get(u"to/"_s + name), "old");
        QCOMPARE(copy.run(files_, files_, {}, {}, &error_), Result::Done);
        QVERIFY(get(u"to/"_s + name) == content_);
        QCOMPARE(names(u"to"_s), QStringList{name});
    }

    void doesNotEmptyAFileThroughALinkToIt()
    {
        put(u"from/a"_s, "text");
        if (!files_.makeLink(path(u"to/a"_s), path(u"from/a"_s), &error_))
            QSKIP("Links to files need a permission here");
        FileCopy copy = copyOf("a");
        copy.whenExists = WhenExists::Replace;
        QCOMPARE(copy.run(files_, files_, {}, {}, &error_), Result::Failed);
        QCOMPARE(get(u"from/a"_s), "text");
    }

    void neverLosesTheOldFile_data()
    {
        QTest::addColumn<bool>("renamesOver");
        QTest::newRow("at once") << true;
        QTest::newRow("in steps") << false;
    }
    void neverLosesTheOldFile()
    {
        QFETCH(bool, renamesOver);
        put(u"from/a"_s, "new");
        put(u"to/a"_s, "old");
        FileCopy copy = copyOf("a");
        copy.whenExists = WhenExists::Replace;
        files_.renamesOver = renamesOver;
        files_.renames = false;
        QCOMPARE(copy.run(files_, files_, {}, {}, &error_), Result::Failed);
        QCOMPARE(get(u"to/a"_s), "old");
        files_.renames = true;
        QCOMPARE(copy.run(files_, files_, {}, {}, &error_), Result::Done);
        QCOMPARE(get(u"to/a"_s), "new");
        QCOMPARE(names(u"to"_s), QStringList{u"a"_s});
    }

    void refusesAFileThatChangesMeanwhile()
    {
        put(u"from/a"_s, content_);
        put(u"to/a"_s, "old");
        FileCopy copy = copyOf("a");
        copy.whenExists = WhenExists::Replace;
        files_.beforeRead = [this, done = false](FileError*) mutable {
            if (!std::exchange(done, true)) {
                QFile file(directory_->filePath(u"from/a"_s));
                return file.open(QIODevice::Append) && file.write("more") == 4;
            }
            return true;
        };
        QCOMPARE(copy.run(files_, files_, {}, {}, &error_), Result::Failed);
        QCOMPARE(get(u"to/a"_s), "old");
        QCOMPARE(names(u"to"_s), QStringList{u"a"_s});
    }

    void copiesFolders()
    {
        for (int i = 0; i < 40; ++i)
            put(u"from/tree/%1/deeper/%2"_s.arg(i % 7).arg(i), QByteArray::number(i));
        QVERIFY(QDir(directory_->path()).mkpath(u"from/tree/empty"_s));
        put(u"to/tree/there"_s, "kept");
        TransferQueue queue;
        queue.setThreads(4);
        const quint64 id = queue.add(request({u"from/tree"_s}));
        QTRY_COMPARE(state(queue, id), State::Done);
        for (int i = 0; i < 40; ++i)
            QCOMPARE(get(u"to/tree/%1/deeper/%2"_s.arg(i % 7).arg(i)), QByteArray::number(i));
        QVERIFY(QFileInfo(directory_->filePath(u"to/tree/empty"_s)).isDir());
        QCOMPARE(get(u"to/tree/there"_s), "kept");
        QCOMPARE(queue.list().first().files, 40);
        QCOMPARE(queue.list().first().allFiles, 40);
        queue.pause(id); // The user may click just when it ends.
        QCOMPARE(state(queue, id), State::Done);
    }

    void refusesAFolderIntoItself()
    {
        put(u"from/tree/a"_s, "a");
        TransferQueue queue;
        queue.setThreads(1);
        TransferQueue::Request itself = request({u"from"_s});
        itself.target = itself.source;
        itself.to = path(u"from/tree"_s);
        const quint64 id = queue.add(itself);
        QTRY_COMPARE(state(queue, id), State::Failed);
        QCOMPARE(names(u"from/tree"_s), QStringList{u"a"_s});
    }

    // The connection is lost in the middle, and there is another one later.
    void goesOnWhenTheConnectionIsLost_data()
    {
        QTest::addColumn<bool>("retries");
        QTest::newRow("by itself") << true;
        QTest::newRow("when told") << false;
    }
    void goesOnWhenTheConnectionIsLost()
    {
        QFETCH(bool, retries);
        put(u"from/a"_s, content_);
        std::atomic<int> connections = 0;
        const auto server = std::make_shared<Place>(u"server"_s);
        server->files = [&](FileError*) {
            auto files = std::make_shared<TroubledFiles>();
            if (++connections == 1) {
                files->beforeRead = [reads = 0](FileError* error) mutable {
                    if (++reads < 4)
                        return true;
                    *error = {Kind::Lost, u"lost"_s};
                    return false;
                };
            }
            return files;
        };
        TransferQueue queue;
        queue.setRetries([&](const FilePlace&, int) { return retries; });
        queue.setThreads(1);
        TransferQueue::Request request = this->request({u"from/a"_s});
        request.source = server;
        const quint64 id = queue.add(request);
        if (!retries) {
            QTRY_COMPARE(state(queue, id), State::Failed);
            QCOMPARE(queue.list().first().text, u"lost"_s);
            queue.resume(id);
        }
        QTRY_COMPARE(state(queue, id), State::Done);
        QVERIFY(get(u"to/a"_s) == content_);
        QCOMPARE(connections, 2);
    }

    // For that nobody has to be connected again.
    void cancelRemovesThePartHereWhenTheConnectionIsLost()
    {
        put(u"from/a"_s, content_);
        std::atomic<int> connections = 0;
        const auto server = std::make_shared<Place>(u"server"_s);
        server->files = [&](FileError*) {
            ++connections;
            auto files = std::make_shared<TroubledFiles>();
            files->beforeRead = [reads = 0](FileError* error) mutable {
                *error = {Kind::Lost, u"lost"_s};
                return ++reads < 4;
            };
            return files;
        };
        TransferQueue queue;
        queue.setThreads(1);
        TransferQueue::Request request = this->request({u"from/a"_s});
        request.source = server;
        const quint64 id = queue.add(request);
        QTRY_COMPARE(state(queue, id), State::Failed);
        QCOMPARE(names(u"to"_s), QStringList{u"a.filepart"_s});
        queue.cancel(id);
        QTRY_COMPARE(names(u"to"_s), QStringList());
        QCOMPARE(connections, 1);
    }

    void asksOnceForAll()
    {
        QStringList from;
        for (const QString& name : {u"a"_s, u"b"_s, u"c"_s, u"d"_s}) {
            put(u"from/"_s + name, "new");
            if (name != u"d")
                put(u"to/"_s + name, "old");
            from << u"from/"_s + name;
        }
        TransferQueue queue;
        queue.setThreads(1);
        const quint64 id = queue.add(request(from));
        QTRY_COMPARE(state(queue, id), State::Asking);
        QCOMPARE(get(u"to/d"_s), "new"); // Did not wait for the user.
        QCOMPARE(queue.question()->to, path(u"to/a"_s));
        queue.answer(*queue.question(), WhenExists::Skip, false);
        QTRY_COMPARE(queue.question()->to, path(u"to/b"_s));
        queue.answer(*queue.question(), WhenExists::Replace, true);
        QTRY_COMPARE(state(queue, id), State::Done);
        QCOMPARE(get(u"to/a"_s), "old");
        QCOMPARE(get(u"to/b"_s), "new");
        QCOMPARE(get(u"to/c"_s), "new");
    }

    void reportsWhatFailedAndTriesAgain()
    {
        put(u"from/b"_s, "b");
        TransferQueue queue;
        queue.setThreads(2);
        const quint64 id = queue.add(request({u"from/a"_s, u"from/b"_s}));
        QTRY_COMPARE(state(queue, id), State::Failed);
        QCOMPARE(get(u"to/b"_s), "b");
        QCOMPARE(queue.failures(id).size(), 1);
        QCOMPARE(queue.failures(id).first().file, path(u"from/a"_s).text());
        put(u"from/a"_s, "a");
        queue.resume(id);
        QTRY_COMPARE(state(queue, id), State::Done);
        QCOMPARE(get(u"to/a"_s), "a");
    }

    void pauseKeepsAndCancelRemovesThePart()
    {
        put(u"from/a"_s, content_);
        const auto slow = halfWay();
        TransferQueue queue;
        queue.setThreads(1);
        TransferQueue::Request request = this->request({u"from/a"_s});
        request.source = slow;
        const quint64 id = queue.add(request);
        half_.acquire();
        queue.pause(id);
        rest_.release();
        QTRY_COMPARE(state(queue, id), State::Paused);
        QTRY_VERIFY(queue.list().first().current.bytes.isEmpty());
        QCOMPARE(names(u"to"_s), QStringList{u"a.filepart"_s});
        queue.cancel(id);
        QVERIFY(queue.list().isEmpty());
        QTRY_COMPARE(names(u"to"_s), QStringList());
    }

    void goesOnAfterARestart()
    {
        put(u"from/a"_s, content_);
        put(u"from/b"_s, "b");
        const auto slow = halfWay();
        QJsonArray saved;
        {
            TransferQueue queue;
            queue.setThreads(1);
            TransferQueue::Request request = this->request({u"from/a"_s, u"from/b"_s});
            request.source = slow;
            queue.add(request);
            half_.acquire();
            rest_.release();
            queue.stop();
            saved = queue.save();
        }
        QCOMPARE(names(u"to"_s), QStringList{u"a.filepart"_s});
        TransferQueue queue;
        queue.setThreads(1);
        queue.restore(saved, [](const QString& id) { return std::make_shared<Place>(id); });
        QCOMPARE(queue.list().size(), 1);
        QCOMPARE(queue.list().first().state, State::Paused);
        const quint64 id = queue.list().first().id;
        queue.resume(id);
        QTRY_COMPARE(state(queue, id), State::Done);
        QVERIFY(get(u"to/a"_s) == content_);
        QCOMPARE(get(u"to/b"_s), "b");
        QCOMPARE(names(u"to"_s), (QStringList{u"a"_s, u"b"_s}));
    }

    void keepsToTheLimit()
    {
        SpeedLimit limit;
        limit.set(1000);
        limit.take(1000, {}); // At once; the next one has to wait a second.
        std::jthread changes([&] { limit.set(0); });
        limit.take(1000, {}); // Unless the limit is changed.
        limit.set(10'000);
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 3; ++i)
            limit.take(1000, {});
        QVERIFY(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(200));
    }

    // Deleting originals after transfer uses trash on local files (falling back to remove on
    // Unsupported), removes emptied folders deepest-first, keeps non-empty folders when any
    // file is skipped or failed, and removes those folders once a retry empties them.
    void deletesSourceAfterCopyAndRemovesEmptyFolders()
    {
        put(u"from/tree/sub/a.txt"_s, "alpha");
        put(u"from/tree/b.txt"_s, "beta");
        QVERIFY(QDir(directory_->path()).mkpath(u"from/tree/empty"_s));

        struct TrashTracker : LocalFiles {
            QList<FilePath> trashed;
            bool trashUnsupported = false;
            bool trash(const FilePath& path, FileError* error) override
            {
                if (trashUnsupported) {
                    *error = {Kind::Unsupported, u"no trash"_s};
                    return false;
                }
                trashed.append(path);
                return LocalFiles::remove(path, false, error);
            }
        };
        auto tracker = std::make_shared<TrashTracker>();
        const auto localSource = std::make_shared<Place>(u"local-src"_s);
        localSource->files = [tracker](FileError*) { return tracker; };

        TransferQueue queue;
        queue.setThreads(2);
        TransferQueue::Request moveTree = request({u"from/tree"_s});
        moveTree.source = localSource;
        moveTree.deleteSource = true;
        const quint64 id = queue.add(moveTree);
        QTRY_COMPARE(state(queue, id), State::Done);
        QCOMPARE(get(u"to/tree/sub/a.txt"_s), "alpha");
        QCOMPARE(get(u"to/tree/b.txt"_s), "beta");
        QVERIFY(QFileInfo(directory_->filePath(u"to/tree/empty"_s)).isDir());
        QCOMPARE(tracker->trashed.size(), 2);
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"from/tree"_s)));

        // When trash is Unsupported, falls back to remove and still empties the folder.
        tracker->trashUnsupported = true;
        put(u"from/fallback/one.txt"_s, "1");
        TransferQueue::Request fallback = request({u"from/fallback"_s});
        fallback.source = localSource;
        fallback.deleteSource = true;
        const quint64 fallbackId = queue.add(fallback);
        QTRY_COMPARE(state(queue, fallbackId), State::Done);
        QCOMPARE(get(u"to/fallback/one.txt"_s), "1");
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"from/fallback"_s)));

        // Skipped file stays on source and keeps its parent directory intact.
        put(u"from/partial/ok.txt"_s, "ok");
        put(u"from/partial/stay.txt"_s, "src");
        put(u"to/partial/stay.txt"_s, "dst");
        TransferQueue::Request partial = request({u"from/partial"_s});
        partial.source = localSource;
        partial.whenExists = WhenExists::Skip;
        partial.deleteSource = true;
        const quint64 partialId = queue.add(partial);
        QTRY_COMPARE(state(queue, partialId), State::Done);
        QCOMPARE(get(u"to/partial/ok.txt"_s), "ok");
        QCOMPARE(get(u"to/partial/stay.txt"_s), "dst");
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"from/partial/ok.txt"_s)));
        QCOMPARE(get(u"from/partial/stay.txt"_s), "src");
        QVERIFY(QFileInfo(directory_->filePath(u"from/partial"_s)).isDir());

        // Failed file keeps source and folder; retrying after fixing deletes both file and empty folder.
        put(u"from/retry/fail.txt"_s, "retry-data");
        struct FailOnceFiles : LocalFiles {
            std::atomic<bool> block = true;
            std::unique_ptr<FileReader> read(const FilePath& file, quint64 from, FileError* error) override
            {
                if (block && file.name() == "fail.txt") {
                    *error = {Kind::Denied, u"blocked"_s};
                    return {};
                }
                return LocalFiles::read(file, from, error);
            }
            bool trash(const FilePath& path, FileError* error) override { return LocalFiles::remove(path, false, error); }
        };
        auto failOnce = std::make_shared<FailOnceFiles>();
        const auto retrySource = std::make_shared<Place>(u"retry-src"_s);
        retrySource->files = [failOnce](FileError*) { return failOnce; };
        TransferQueue::Request retryReq = request({u"from/retry"_s});
        retryReq.source = retrySource;
        retryReq.deleteSource = true;
        const quint64 retryId = queue.add(retryReq);
        QTRY_COMPARE(state(queue, retryId), State::Failed);
        QCOMPARE(get(u"from/retry/fail.txt"_s), "retry-data");
        QVERIFY(QFileInfo(directory_->filePath(u"from/retry"_s)).isDir());

        failOnce->block = false;
        queue.resume(retryId);
        QTRY_COMPARE(state(queue, retryId), State::Done);
        QCOMPARE(get(u"to/retry/fail.txt"_s), "retry-data");
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"from/retry"_s)));
    }

    void deleteSourceKeepsAFileThatChanges()
    {
        put(u"from/changing.txt"_s, content_);
        const auto changingSource = std::make_shared<Place>(u"changing"_s);
        changingSource->files = [this](FileError*) {
            auto files = std::make_shared<TroubledFiles>();
            files->beforeRead = [this, appended = false](FileError*) mutable {
                if (!std::exchange(appended, true)) {
                    QFile f(directory_->filePath(u"from/changing.txt"_s));
                    return f.open(QIODevice::Append) && f.write("extra") == 5;
                }
                return true;
            };
            return files;
        };
        TransferQueue queue;
        queue.setThreads(1);
        TransferQueue::Request req = request({u"from/changing.txt"_s});
        req.source = changingSource;
        req.deleteSource = true;
        const quint64 id = queue.add(req);
        QTRY_COMPARE(state(queue, id), State::Failed);
        QVERIFY(QFileInfo::exists(directory_->filePath(u"from/changing.txt"_s)));
        QCOMPARE(get(u"from/changing.txt"_s).size(), content_.size() + 5);
    }

    // It would delete the files of a folder the user did not choose.
    void doesNotMoveWhatALinkLeadsTo()
    {
        put(u"other/file"_s, "kept");
        QVERIFY(linkFolder(directory_->filePath(u"from/link"_s), directory_->filePath(u"other"_s)));
        TransferQueue queue;
        queue.setThreads(1);
        TransferQueue::Request move = request({u"from/link"_s});
        move.deleteSource = true;
        const quint64 id = queue.add(move);
        QTRY_COMPARE(state(queue, id), State::Failed);
        QCOMPARE(get(u"other/file"_s), "kept");
    }

    // The original keeps its name to the end, and a copy that is there is
    // neither made nor asked about again.
    void deletesTheOriginalAfterTheConnectionWasLost()
    {
        struct Files : LocalFiles {
            int left = 1;
            bool rename(const FilePath&, const FilePath&, bool, FileError* error) override
            {
                *error = {Kind::Lost, u"gone"_s};
                return false;
            }
            bool trash(const FilePath& path, FileError* error) override
            {
                if (left-- > 0) {
                    *error = {Kind::Lost, u"gone"_s};
                    return false;
                }
                return remove(path, false, error);
            }
        };
        put(u"from/a"_s, content_);
        put(u"to/a"_s, "old");
        QVERIFY(files_.setModified(path(u"to/a"_s), aLongTimeAgo, &error_));
        TransferQueue queue;
        queue.setThreads(1);
        TransferQueue::Request move = request({u"from/a"_s});
        const auto source = std::make_shared<Place>(u"source"_s);
        source->files = [files = std::make_shared<Files>()](FileError*) { return files; };
        move.source = source;
        move.deleteSource = true;
        move.whenExists = WhenExists::ReplaceOlder;
        const quint64 id = queue.add(move);
        QTRY_COMPARE(state(queue, id), State::Failed);
        QCOMPARE(names(u"from"_s), QStringList{u"a"_s});
        queue.resume(id);
        QTRY_COMPARE(state(queue, id), State::Done);
        QVERIFY(get(u"to/a"_s) == content_);
        QCOMPARE(names(u"to"_s), QStringList{u"a"_s});
        QVERIFY(names(u"from"_s).isEmpty());
        QCOMPARE(queue.status(id)->skipped, 0);
    }

    // The same folder by way of two sessions: what is moved onto itself must not be lost.
    void movingOntoItselfKeepsTheFile()
    {
        put(u"from/one.txt"_s, content_);
        TransferQueue queue;
        queue.setThreads(1);
        TransferQueue::Request req = request({u"from/one.txt"_s});
        req.target = std::make_shared<Place>(u"again"_s);
        req.to = req.from.first().parent();
        req.whenExists = WhenExists::Replace;
        req.keepTimes = true; // Or it would be taken for changed.
        req.deleteSource = true;
        const quint64 id = queue.add(req);
        QTRY_COMPARE(state(queue, id), State::Failed);
        QCOMPARE(get(u"from/one.txt"_s), content_);
    }

    // deleteSource, mask, and already-entered sourceFolders survive save()/restore() across a restart.
    void deleteSourceAndMaskPersistAcrossRestart()
    {
        put(u"from/pack/a.bin"_s, content_);
        put(u"from/pack/sub/b.txt"_s, "keep-me");
        put(u"from/pack/ignore.tmp"_s, "skip-me");
        const auto slow = std::make_shared<Place>(u"slow-move"_s);
        slow->files = [this](FileError*) {
            struct SlowMoveFiles : TroubledFiles {
                bool trash(const FilePath& path, FileError* error) override { return LocalFiles::remove(path, false, error); }
            };
            auto files = std::make_shared<SlowMoveFiles>();
            files->beforeRead = [this, reads = 0](FileError*) mutable {
                if (++reads == 4) {
                    half_.release();
                    rest_.acquire();
                }
                return true;
            };
            return files;
        };
        QJsonArray saved;
        {
            TransferQueue queue;
            queue.setThreads(1);
            TransferQueue::Request req = request({u"from/pack"_s});
            req.source = slow;
            req.deleteSource = true;
            req.mask = u"| *.tmp"_s;
            queue.add(req);
            half_.acquire();
            rest_.release();
            queue.stop();
            saved = queue.save();
        }
        TransferQueue queue;
        queue.setThreads(1);
        queue.restore(saved, [](const QString& id) {
            auto place = std::make_shared<Place>(id);
            place->files = [](FileError*) {
                struct PlainRemove : LocalFiles {
                    bool trash(const FilePath& path, FileError* error) override { return LocalFiles::remove(path, false, error); }
                };
                return std::make_shared<PlainRemove>();
            };
            return place;
        });
        QCOMPARE(queue.list().size(), 1);
        QVERIFY(queue.list().first().deleteSource);
        const quint64 id = queue.list().first().id;
        queue.resume(id);
        QTRY_COMPARE(state(queue, id), State::Done);
        QVERIFY(get(u"to/pack/a.bin"_s) == content_);
        QCOMPARE(get(u"to/pack/sub/b.txt"_s), "keep-me");
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"to/pack/ignore.tmp"_s)));
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"from/pack/a.bin"_s)));
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"from/pack/sub"_s)));
        // Excluded file stays in source and keeps its parent folder alive.
        QCOMPARE(get(u"from/pack/ignore.tmp"_s), "skip-me");
    }

    // Per-transfer exclude mask skips matching files and whole excluded folders.
    void skipsFilesAndFoldersMatchingMask()
    {
        put(u"from/src/keep.txt"_s, "keep");
        put(u"from/src/drop.tmp"_s, "drop");
        put(u"from/src/ignored/inside.txt"_s, "ignored");
        put(u"from/src/sub/good.txt"_s, "good");
        put(u"from/src/sub/bad.tmp"_s, "bad");

        TransferQueue queue;
        queue.setThreads(2);
        TransferQueue::Request req = request({u"from/src"_s});
        req.mask = u"| *.tmp; ignored/"_s;
        const quint64 id = queue.add(req);
        QTRY_COMPARE(state(queue, id), State::Done);
        QCOMPARE(get(u"to/src/keep.txt"_s), "keep");
        QCOMPARE(get(u"to/src/sub/good.txt"_s), "good");
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"to/src/drop.tmp"_s)));
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"to/src/ignored"_s)));
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"to/src/sub/bad.tmp"_s)));
        QCOMPARE(queue.status(id)->skipped, 3);
    }

    // What the user wants to leave out must not go along.
    void copiesNoFolderWithAMaskThatIsWrong()
    {
        put(u"from/src/keep.txt"_s, "keep");
        TransferQueue queue;
        queue.setThreads(1);
        TransferQueue::Request req = request({u"from/src"_s});
        req.mask = u"| *.tmp >nonsense"_s;
        QString problem;
        QVERIFY(!FileMasks::parse(req.mask, &problem));
        const quint64 id = queue.add(req);
        QTRY_COMPARE(state(queue, id), State::Failed);
        QCOMPARE(queue.failures(id).value(0).text, problem);
        queue.resume(id);
        QTRY_COMPARE(state(queue, id), State::Failed);
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"to/src/keep.txt"_s)));
    }

    // Prevents a move interrupted between copy and source deletion from re-copying
    // or skipping source removal after the queue is saved and restored.
    void copiedFlagSurvivesRestartBeforeSourceDeletion()
    {
        put(u"from/a"_s, content_);
        put(u"to/a"_s, "old");
        QVERIFY(files_.setModified(path(u"to/a"_s), aLongTimeAgo, &error_));
        QJsonArray saved;
        {
            struct FailTrash : LocalFiles {
                bool trash(const FilePath&, FileError* error) override
                {
                    *error = {Kind::Lost, u"gone"_s};
                    return false;
                }
            };
            const auto source = std::make_shared<Place>(u"src"_s);
            source->files = [files = std::make_shared<FailTrash>()](FileError*) { return files; };
            TransferQueue queue;
            queue.setThreads(1);
            TransferQueue::Request move = request({u"from/a"_s});
            move.source = source;
            move.deleteSource = true;
            move.whenExists = WhenExists::ReplaceOlder;
            const quint64 id = queue.add(move);
            QTRY_COMPARE(state(queue, id), State::Failed);
            QCOMPARE(names(u"from"_s), QStringList{u"a"_s});
            QVERIFY(get(u"to/a"_s) == content_);
            queue.stop();
            saved = queue.save();
        }
        std::atomic<int> writes = 0;
        struct AfterRestart : LocalFiles {
            std::atomic<int>& writes;
            explicit AfterRestart(std::atomic<int>& writes) : writes(writes) {}
            std::unique_ptr<FileWriter> write(const FilePath& file, Open open, quint64 from, FileError* error) override
            {
                ++writes;
                return LocalFiles::write(file, open, from, error);
            }
            bool trash(const FilePath& path, FileError* error) override { return remove(path, false, error); }
        };
        TransferQueue queue;
        queue.setThreads(1);
        queue.restore(saved, [&](const QString& id) {
            auto place = std::make_shared<Place>(id);
            place->files = [&](FileError*) { return std::make_shared<AfterRestart>(writes); };
            return place;
        });
        QCOMPARE(queue.list().size(), 1);
        const quint64 id = queue.list().first().id;
        queue.resume(id);
        QTRY_COMPARE(state(queue, id), State::Done);
        QCOMPARE(writes.load(), 1); // Only the sameFile probe; the file itself was not re-copied.
        QVERIFY(names(u"from"_s).isEmpty());
        QCOMPARE(queue.status(id)->skipped, 0);
    }

    // Prevents deleting source files after restart when the target was replaced,
    // removed, turned into a directory, source changed, or timestamps are missing.
    void restoredMoveKeepsSourceWhenVerificationFails_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::newRow("equal-length target replacement") << u"targetReplaced"_s;
        QTest::newRow("target deleted") << u"targetDeleted"_s;
        QTest::newRow("target became directory") << u"targetDirectory"_s;
        QTest::newRow("source modified") << u"sourceModified"_s;
        QTest::newRow("missing timestamp") << u"missingTime"_s;
    }

    void restoredMoveKeepsSourceWhenVerificationFails()
    {
        QFETCH(QString, scenario);
        const QByteArray payload = "0123456789abcdef";
        put(u"from/a"_s, payload);
        QVERIFY(files_.setModified(path(u"from/a"_s), aLongTimeAgo, &error_));
        QJsonArray saved;
        {
            struct FailTrash : LocalFiles {
                bool trash(const FilePath&, FileError* error) override
                {
                    *error = {Kind::Lost, u"gone"_s};
                    return false;
                }
            };
            const auto source = std::make_shared<Place>(u"src"_s);
            source->files = [files = std::make_shared<FailTrash>()](FileError*) { return files; };
            TransferQueue queue;
            queue.setThreads(1);
            TransferQueue::Request move = request({u"from/a"_s});
            move.source = source;
            move.deleteSource = true;
            const quint64 id = queue.add(move);
            QTRY_COMPARE(state(queue, id), State::Failed);
            queue.stop();
            saved = queue.save();
        }
        if (scenario == u"targetReplaced") {
            put(u"to/a"_s, "fedcba9876543210"); // Same length, different mtime.
            QVERIFY(files_.setModified(path(u"to/a"_s), aLongTimeAgo + 60, &error_));
        } else if (scenario == u"targetDeleted") {
            QVERIFY(QFile::remove(directory_->filePath(u"to/a"_s)));
        } else if (scenario == u"targetDirectory") {
            QVERIFY(QFile::remove(directory_->filePath(u"to/a"_s)));
            QVERIFY(QDir(directory_->path()).mkpath(u"to/a"_s));
        } else if (scenario == u"sourceModified") {
            put(u"from/a"_s, "xxxxxxxxxxxxxxxx");
            QVERIFY(files_.setModified(path(u"from/a"_s), aLongTimeAgo + 60, &error_));
        }

        struct NoTimeFiles : LocalFiles {
            bool hideTime = false;
            std::optional<FileInfo> stat(const FilePath& p, bool follow, FileError* error) override
            {
                auto info = LocalFiles::stat(p, follow, error);
                if (info && hideTime)
                    info->modified.reset();
                return info;
            }
            bool trash(const FilePath& p, FileError* error) override { return remove(p, false, error); }
        };

        TransferQueue queue;
        queue.setThreads(1);
        queue.restore(saved, [&](const QString& id) {
            auto place = std::make_shared<Place>(id);
            place->files = [&](FileError*) {
                auto fs = std::make_shared<NoTimeFiles>();
                fs->hideTime = (scenario == u"missingTime");
                return fs;
            };
            return place;
        });
        const quint64 id = queue.list().first().id;
        queue.resume(id);
        QTRY_COMPARE(state(queue, id), State::Failed);
        QVERIFY(QFileInfo::exists(directory_->filePath(u"from/a"_s)));
        QVERIFY(!queue.failures(id).isEmpty());
        QVERIFY(!queue.failures(id).first().text.isEmpty());
    }

    // Prevents corrupt or contradictory queue records (including deleteSource=false)
    // from entering the source-deletion path after restore().
    void restoredQueueRejectsContradictoryCopiedState_data()
    {
        QTest::addColumn<QString>("corruption");
        QTest::newRow("deleteSource false") << u"noDelete"_s;
        QTest::newRow("copied with unfinished part") << u"withPart"_s;
        QTest::newRow("wrong field type for sourceSize") << u"badSizeType"_s;
        QTest::newRow("missing targetSize") << u"missingTargetSize"_s;
    }

    void restoredQueueRejectsContradictoryCopiedState()
    {
        QFETCH(QString, corruption);
        const QByteArray payload = "keep-source-safe";
        put(u"from/a"_s, payload);
        QVERIFY(files_.setModified(path(u"from/a"_s), aLongTimeAgo, &error_));
        QJsonArray saved;
        {
            struct FailTrash : LocalFiles {
                bool trash(const FilePath&, FileError* error) override
                {
                    *error = {Kind::Lost, u"gone"_s};
                    return false;
                }
            };
            const auto source = std::make_shared<Place>(u"src"_s);
            source->files = [files = std::make_shared<FailTrash>()](FileError*) { return files; };
            TransferQueue queue;
            queue.setThreads(1);
            TransferQueue::Request move = request({u"from/a"_s});
            move.source = source;
            move.deleteSource = true;
            move.whenExists = WhenExists::Replace;
            const quint64 id = queue.add(move);
            QTRY_COMPARE(state(queue, id), State::Failed);
            queue.stop();
            saved = queue.save();
        }
        QJsonObject item = saved[0].toObject();
        QJsonArray tasks = item[u"tasks"_s].toArray();
        QJsonObject task = tasks[0].toObject();
        if (corruption == u"noDelete") {
            item[u"deleteSource"_s] = false;
        } else if (corruption == u"withPart") {
            task[u"part"_s] = path(u"to/a.filepart"_s).encoded();
            task[u"partSize"_s] = 4;
        } else if (corruption == u"badSizeType") {
            task[u"sourceSize"_s] = u"not-a-number"_s;
        } else if (corruption == u"missingTargetSize") {
            task.remove(u"targetSize"_s);
        }
        tasks[0] = task;
        item[u"tasks"_s] = tasks;
        saved[0] = item;

        // Replace target with different content so we also verify contradictory
        // move records fall back to re-copying instead of blindly deleting source.
        put(u"to/a"_s, "different");
        std::atomic<int> writes = 0;
        struct TrackingFiles : LocalFiles {
            std::atomic<int>& writes;
            explicit TrackingFiles(std::atomic<int>& w) : writes(w) {}
            std::unique_ptr<FileWriter> write(const FilePath& file, Open open, quint64 from, FileError* error) override
            {
                ++writes;
                return LocalFiles::write(file, open, from, error);
            }
            bool trash(const FilePath& p, FileError* error) override { return remove(p, false, error); }
        };

        TransferQueue queue;
        queue.setThreads(1);
        queue.restore(saved, [&](const QString& id) {
            auto place = std::make_shared<Place>(id);
            place->files = [&](FileError*) { return std::make_shared<TrackingFiles>(writes); };
            return place;
        });
        const quint64 id = queue.list().first().id;
        queue.resume(id);
        QTRY_COMPARE(state(queue, id), State::Done);
        QVERIFY(writes.load() >= 1); // Re-copied because corrupt copied flag was discarded.
        QCOMPARE(get(u"to/a"_s), payload);
        if (corruption == u"noDelete")
            QCOMPARE(get(u"from/a"_s), payload); // Ordinary copy must NEVER delete source.
    }

    // Prevents skipped directory links inside a copied folder from being hidden in a plain count.
    void reportsSkippedFolderLinks()
    {
        put(u"outside/secret.txt"_s, "do-not-copy");
        put(u"from/tree/keep.txt"_s, "keep");
        QVERIFY(QDir(directory_->path()).mkpath(u"from/tree/sub"_s));
        QVERIFY(linkFolder(directory_->filePath(u"from/tree/top-link"_s), directory_->filePath(u"outside"_s)));
        QVERIFY(linkFolder(directory_->filePath(u"from/tree/sub/deep-link"_s), directory_->filePath(u"outside"_s)));

        TransferQueue queue;
        queue.setThreads(2);
        const quint64 id = queue.add(request({u"from/tree"_s}));
        QTRY_COMPARE(state(queue, id), State::Done);
        QCOMPARE(get(u"to/tree/keep.txt"_s), "keep");
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"to/tree/top-link"_s)));
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"to/tree/sub/deep-link"_s)));
        const auto status = queue.status(id);
        QVERIFY(status);
        QCOMPARE(status->skippedLinkCount, 2);
        QStringList links = status->skippedLinks;
        links.sort();
        QCOMPARE(links, (QStringList{u"sub/deep-link"_s, u"top-link"_s}));
    }

private:
    [[nodiscard]] FilePath path(const QString& name) const { return LocalFiles::path(directory_->filePath(name)); }
    Result runHalf(FileCopy& copy)
    {
        std::stop_source stop;
        FileCopy::Options options;
        options.progress = [&](quint64 done, quint64) { done > 300'000 && stop.request_stop(); };
        return copy.run(files_, files_, options, stop.get_token(), &error_);
    }
    [[nodiscard]] FileCopy copyOf(const QByteArray& name) const
    {
        return {path(u"from"_s).child(name), path(u"to"_s).child(name)};
    }
    [[nodiscard]] TransferQueue::Request request(const QStringList& from) const
    {
        TransferQueue::Request request{std::make_shared<Place>(u"here"_s), std::make_shared<Place>(u"there"_s)};
        for (const QString& name : from)
            request.from << path(name);
        request.to = path(u"to"_s);
        return request;
    }
    static State state(const TransferQueue& queue, quint64 id)
    {
        for (const auto& status : queue.list()) {
            if (status.id == id)
                return status.state;
        }
        return {};
    }
    // Reads a part, tells `half_`, and waits for `rest_`.
    std::shared_ptr<Place> halfWay()
    {
        auto place = std::make_shared<Place>(u"slow"_s);
        place->files = [this](FileError*) {
            auto files = std::make_shared<TroubledFiles>();
            files->beforeRead = [this, reads = 0](FileError*) mutable {
                if (++reads == 4) {
                    half_.release();
                    rest_.acquire();
                }
                return true;
            };
            return files;
        };
        return place;
    }
    void put(const QString& name, const QByteArray& content) const
    {
        QFile file(directory_->filePath(name));
        QVERIFY(QDir().mkpath(QFileInfo(file).path()));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(content), content.size());
    }
    [[nodiscard]] QByteArray get(const QString& name) const
    {
        QFile file(directory_->filePath(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    [[nodiscard]] QStringList names(const QString& folder) const
    {
        return QDir(directory_->filePath(folder)).entryList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name);
    }

    std::unique_ptr<QTemporaryDir> directory_;
    QByteArray content_;
    TroubledFiles files_;
    FileError error_;
    std::binary_semaphore half_{0};
    std::binary_semaphore rest_{0};
};

QTEST_GUILESS_MAIN(TransferTest)
#include "transfer_test.moc"
