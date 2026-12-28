#include "files/file_masks.hpp"
#include "files/folder_sync.hpp"
#include "files/local_files.hpp"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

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
