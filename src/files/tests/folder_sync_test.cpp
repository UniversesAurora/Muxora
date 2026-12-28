#include "files/file_masks.hpp"
#include "files/folder_sync.hpp"
#include "files/local_files.hpp"

#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>
#include <semaphore>

using namespace muxora;
using namespace Qt::StringLiterals;
using Action = CompareStep::Action;

namespace {

// Has no recycle bin, and takes any name, like most servers.
class ServerPlace final : public FilePlace {
public:
    QString id() const override { return u"server"_s; }
    bool isServer() const override { return true; }
    std::shared_ptr<FileSystem> open(const std::stop_token&, FileError*) override { return std::make_shared<LocalFiles>(); }
};

} // namespace

class FolderSyncTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(QDir(directory_->path()).mkpath(u"here/sub"_s) && QDir(directory_->path()).mkpath(u"there/sub"_s));
        queue_ = std::make_unique<TransferQueue>();
        queue_->setThreads(2);
        sync_ = std::make_unique<FolderSync>(FolderSync::Side{std::make_shared<LocalPlace>(), path(u"here"_s)}, FolderSync::Side{std::make_shared<ServerPlace>(), path(u"there"_s)},
                                             *queue_, [this](TransferQueue::Request request) {
                                                 request.mask = mask_;
                                                 return queue_->add(request);
                                             });
    }
    void cleanup()
    {
        sync_.reset();
        queue_.reset();
        directory_.reset();
    }

    void doesWhatIsChosen()
    {
        put(u"here/sub/new"_s, "1");
        put(u"here/folder/deep/file"_s, "2");
        put(u"there/sub/old"_s, "3");
        put(u"there/other"_s, "4");
        QSignalSpy compared(sync_.get(), &FolderSync::compared);
        sync_->compare({.removeExtra = true});
        QTRY_COMPARE(compared.size(), 1);
        auto steps = compared.first().first().value<QList<CompareStep>>();
        QCOMPARE(steps.size(), 4); // folder, other, sub/new, sub/old
        steps[1].action = Action::CopyLeft; // The user wants to keep that one.
        sync_->apply(steps);
        QTRY_COMPARE(read(u"there/sub/new"_s), "1");
        QTRY_COMPARE(read(u"there/folder/deep/file"_s), "2");
        QTRY_VERIFY(!QFile::exists(name(u"there/sub/old"_s)));
        QTRY_COMPARE(read(u"here/other"_s), "4");
    }

    void keepsUp()
    {
        put(u"here/first"_s, "1");
        put(u"there/sub/extra"_s, "x");
        QVERIFY(sync_->keep({.by = CompareOptions::By::Either}));
        QTRY_COMPARE(read(u"there/first"_s), "1");
        put(u"here/sub/second"_s, "22");
        QTRY_COMPARE(read(u"there/sub/second"_s), "22");
        put(u"here/new/below/third"_s, "333");
        QTRY_COMPARE(read(u"there/new/below/third"_s), "333");
        put(u"here/first"_s, "again");
        QTRY_COMPARE(read(u"there/first"_s), "again");
        QVERIFY(QFile::exists(name(u"there/sub/extra"_s))); // Only when the user wants that.

        QVERIFY(sync_->keep({.by = CompareOptions::By::Either, .removeExtra = true}));
        QTRY_VERIFY(!QFile::exists(name(u"there/sub/extra"_s)));
        QVERIFY(QFile::remove(name(u"here/sub/second"_s)));
        QTRY_VERIFY(!QFile::exists(name(u"there/sub/second"_s)));
        QVERIFY(QDir(name(u"here/new"_s)).removeRecursively());
        QTRY_VERIFY(!QFile::exists(name(u"there/new"_s)));
    }

    // It must not seem as if everything had been deleted.
    void endsWithTheFolder()
    {
        put(u"there/sub/kept"_s, "x");
        put(u"here/sub/kept"_s, "x");
        put(u"here/new"_s, "y");
        QVERIFY(sync_->keep({.removeExtra = true}));
        // Windows renames no folder while something below it is being read.
        QTRY_VERIFY(!queue_->list().isEmpty() && queue_->list().first().state == TransferQueue::State::Done);
        QSignalSpy stopped(sync_.get(), &FolderSync::keepingStopped);
        QVERIFY(QDir(directory_->path()).rename(u"here"_s, u"elsewhere"_s));
        QVERIFY(QDir(name(u"elsewhere"_s)).removeRecursively());
        QTRY_COMPARE(stopped.size(), 1);
        QVERIFY(QFile::exists(name(u"there/sub/kept"_s)));
        QVERIFY(!sync_->keeping());
    }

    // Path-scoped exclude masks (such as sub/*.o) stay anchored to the sync root
    // even when keeping-up only compares a changed subfolder.
    void keepsUpWithPathScopedExcludeMasks()
    {
        put(u"here/other.o"_s, "keep-root-o");
        put(u"here/sub/a.o"_s, "skip-sub-o");
        put(u"here/sub/a.txt"_s, "keep-sub-txt");
        put(u"here/sub/skip/ignored.txt"_s, "skip-dir");
        put(u"here/new/c.o"_s, "skip-in-a-folder-that-is-missing-there");
        put(u"here/new/c.txt"_s, "keep-new-txt");
        const QString exclude = u"sub/*.o; sub/skip/; new/*.o"_s;
        mask_ = FileMasks::asExclude(exclude);
        QVERIFY(sync_->keep({.by = CompareOptions::By::Either, .exclude = exclude}));
        QTRY_COMPARE(read(u"there/other.o"_s), "keep-root-o");
        QTRY_COMPARE(read(u"there/new/c.txt"_s), "keep-new-txt");
        QVERIFY(!QFile::exists(name(u"there/new/c.o"_s)));
        QTRY_COMPARE(read(u"there/sub/a.txt"_s), "keep-sub-txt");
        QVERIFY(!QFile::exists(name(u"there/sub/a.o"_s)));
        QVERIFY(!QFile::exists(name(u"there/sub/skip"_s)));

        // Incremental subfolder change must still match sub/*.o relative to root.
        put(u"here/sub/b.o"_s, "still-skip");
        put(u"here/sub/b.txt"_s, "incremental");
        QTRY_COMPARE(read(u"there/sub/b.txt"_s), "incremental");
        QVERIFY(!QFile::exists(name(u"there/sub/b.o"_s)));
    }

    // Manually flipping a folder copy to delete still preserves files matched by
    // files.exclude, and a directory read error aborts deleting that folder.
    void applyRespectsExcludeOnChangedFolderDeleteAndAbortsOnReadError()
    {
        put(u"there/project/main.cpp"_s, "code");
        put(u"there/project/important.bak"_s, "keep");
        put(u"there/project/sub/a.txt"_s, "sub");
        put(u"there/project/pathonly.o"_s, "keep-path");
        const QString exclude = u"*.bak; project/*.o"_s;
        QSignalSpy compared(sync_.get(), &FolderSync::compared);
        sync_->compare({.direction = CompareOptions::Direction::ToLeft, .exclude = exclude});
        QTRY_COMPARE(compared.size(), 1);
        auto steps = compared.first().first().value<QList<CompareStep>>();
        QCOMPARE(steps.size(), 1);
        QCOMPARE(steps[0].action, Action::CopyLeft);
        steps[0].action = Action::RemoveRight;

        QSignalSpy removed(sync_.get(), &FolderSync::removed);
        sync_->apply(steps, exclude);
        QTRY_COMPARE(removed.size(), 1);
        QVERIFY(!QFile::exists(name(u"there/project/main.cpp"_s)));
        QVERIFY(!QFile::exists(name(u"there/project/sub"_s)));
        QCOMPARE(read(u"there/project/important.bak"_s), "keep");
        QCOMPARE(read(u"there/project/pathonly.o"_s), "keep-path");

        // A read error in a subdirectory prevents deleting anything in that folder.
        put(u"there/broken/ok.txt"_s, "safe");
        put(u"there/broken/bad/inner.txt"_s, "inner");
        struct FailingFiles final : LocalFiles {
            bool list(const FilePath& directory, const std::function<bool(QList<FileInfo>)>& take, FileError* error) override
            {
                if (directory.name() == "bad") {
                    *error = {FileError::Kind::Denied, u"denied"_s};
                    return false;
                }
                return LocalFiles::list(directory, take, error);
            }
        };
        struct FailingPlace final : FilePlace {
            QString id() const override { return u"failing"_s; }
            bool isServer() const override { return true; }
            std::shared_ptr<FileSystem> open(const std::stop_token&, FileError*) override { return std::make_shared<FailingFiles>(); }
        };
        FolderSync guarded({std::make_shared<LocalPlace>(), path(u"here"_s)}, {std::make_shared<FailingPlace>(), path(u"there"_s)},
                           *queue_, [this](const TransferQueue::Request& req) { return queue_->add(req); });
        QSignalSpy failed(&guarded, &FolderSync::failed);
        QSignalSpy done(&guarded, &FolderSync::removed);
        guarded.apply({{.action = Action::RemoveRight, .path = "broken", .leftPath = path(u"here/broken"_s), .rightPath = path(u"there/broken"_s)}},
                      u"*.bak"_s);
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(failed.size(), 1);
        QCOMPARE(read(u"there/broken/ok.txt"_s), "safe");
        QCOMPARE(read(u"there/broken/bad/inner.txt"_s), "inner");
    }

    // Stopping keeping cancels and discards an in-flight comparison round even
    // if keeping is restarted immediately with different options.
    void stopKeepingDropsInFlightComparisonEvenWhenRestarted()
    {
        put(u"here/from_left.txt"_s, "left");
        put(u"there/only_right.txt"_s, "right");
        struct Gate {
            std::atomic<bool> blockNext{true};
            std::atomic<bool> stoppedByCancel{false};
            std::atomic<bool> firstDone{false};
            std::binary_semaphore entered{0};
            std::binary_semaphore proceed{0};
        };
        auto gate = std::make_shared<Gate>();
        struct BlockingFiles final : LocalFiles {
            std::shared_ptr<Gate> gate;
            bool list(const FilePath& directory, const std::function<bool(QList<FileInfo>)>& take, FileError* error) override
            {
                if (gate->blockNext.exchange(false)) {
                    gate->entered.release();
                    gate->proceed.acquire();
                    const bool cont = take({});
                    gate->stoppedByCancel = !cont;
                    gate->firstDone = true;
                    if (!cont)
                        return false;
                }
                return LocalFiles::list(directory, take, error);
            }
        };
        struct BlockingPlace final : FilePlace {
            std::shared_ptr<Gate> gate;
            QString id() const override { return u"blocking"_s; }
            bool isServer() const override { return true; }
            std::shared_ptr<FileSystem> open(const std::stop_token&, FileError*) override
            {
                auto files = std::make_shared<BlockingFiles>();
                files->gate = gate;
                return files;
            }
        };
        auto rightPlace = std::make_shared<BlockingPlace>();
        rightPlace->gate = gate;
        FolderSync watched({std::make_shared<LocalPlace>(), path(u"here"_s)}, {rightPlace, path(u"there"_s)},
                           *queue_, [this](const TransferQueue::Request& req) { return queue_->add(req); });
        bool released = false;
        const auto release = qScopeGuard([&] {
            if (!std::exchange(released, true))
                gate->proceed.release();
        });

        QVERIFY(watched.keep({.direction = CompareOptions::Direction::ToRight, .by = CompareOptions::By::Either, .removeExtra = true}));
        gate->entered.acquire();
        watched.stopKeeping();
        QVERIFY(watched.keep({.direction = CompareOptions::Direction::ToLeft, .by = CompareOptions::By::Either, .removeExtra = false}));
        released = true;
        gate->proceed.release();

        QTRY_COMPARE(read(u"here/only_right.txt"_s), "right");
        QTRY_VERIFY(gate->firstDone.load());
        QCoreApplication::processEvents();
        QVERIFY(gate->stoppedByCancel.load());
        QCOMPARE(read(u"there/only_right.txt"_s), "right");
        QVERIFY(!QFile::exists(name(u"there/from_left.txt"_s)));
    }

private:
    QString name(const QString& relative) const { return directory_->filePath(relative); }
    FilePath path(const QString& relative) const { return LocalFiles::path(name(relative)); }
    void put(const QString& relative, const QByteArray& content)
    {
        QVERIFY(QDir().mkpath(QFileInfo(name(relative)).path()));
        QFile file(name(relative));
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(content) == content.size());
    }
    QByteArray read(const QString& relative) const
    {
        QFile file(name(relative));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    QString mask_; // As the program adds it to each transfer.
    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<TransferQueue> queue_;
    std::unique_ptr<FolderSync> sync_;
};

QTEST_GUILESS_MAIN(FolderSyncTest)
#include "folder_sync_test.moc"
