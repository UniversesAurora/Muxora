#include "files/local_files.hpp"
#include "files/remote_edits.hpp"

#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>
#include <utility>

using namespace muxora;
using namespace Qt::StringLiterals;
using State = RemoteEdits::State;

namespace {

bool save(const QString& path, const QByteArray& content)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(content) == content.size() && file.commit();
}

QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

struct Server : FilePlace {
    std::atomic<bool> offline = false;
    std::shared_ptr<LocalFiles> files = std::make_shared<LocalFiles>();

    QString id() const override { return u"server"_s; }
    bool isServer() const override { return true; }
    std::shared_ptr<FileSystem> open(const std::stop_token&, FileError* error) override
    {
        if (!offline)
            return files;
        *error = {FileError::Kind::Lost, u"offline"_s};
        return {};
    }
};

} // namespace

class RemoteEditsTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        root_ = std::make_unique<QTemporaryDir>();
        QVERIFY(root_->isValid());
        remote_ = root_->filePath(u"example.cpp"_s);
        QVERIFY(save(remote_, "original"));
        server_ = std::make_shared<Server>();
        edits_ = std::make_unique<RemoteEdits>(root_->filePath(u"edits"_s));
        QSignalSpy ready(edits_.get(), &RemoteEdits::ready);
        id_ = edits_->open(server_, LocalFiles::path(remote_));
        QTRY_VERIFY(!ready.isEmpty());
        QCOMPARE(ready.first().first().toULongLong(), id_);
        local_ = ready.first().last().toString();
        QCOMPARE(QFileInfo(local_).fileName(), u"example.cpp"_s);
        QCOMPARE(readFile(local_), "original");
    }

    void cleanup()
    {
        edits_.reset();
        root_.reset();
    }

    void savesAndCloses()
    {
        QVERIFY(save(local_, "edited"));
        QVERIFY(!edits_->close(id_));
        QTRY_COMPARE(readFile(remote_), "edited");
        QTRY_COMPARE(state(), State::Watching);
        QVERIFY(save(local_, "another save"));
        QTRY_COMPARE(readFile(remote_), "another save");
        QTRY_COMPARE(state(), State::Watching);
        QVERIFY(edits_->close(id_));
        QVERIFY(edits_->list().isEmpty());
        QVERIFY(!QFileInfo::exists(QFileInfo(local_).absolutePath()));
    }

    void reopensTheSameCopyUntilRemoved()
    {
        QVERIFY(save(remote_, "changed elsewhere"));
        QSignalSpy ready(edits_.get(), &RemoteEdits::ready);
        QCOMPARE(edits_->open(server_, LocalFiles::path(remote_)), id_);
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(readFile(ready.last().last().toString()), "original");
        QVERIFY(QFile::remove(local_));
        QCOMPARE(edits_->open(server_, LocalFiles::path(remote_)), id_);
        QTRY_COMPARE(ready.size(), 2);
        QCOMPARE(readFile(ready.last().last().toString()), "changed elsewhere");
    }

    void decidesWhichChangesToKeep()
    {
        QVERIFY(save(remote_, "theirs"));
        QVERIFY(save(local_, "mine"));
        QTRY_COMPARE(state(), State::Conflict);
        QVERIFY(!edits_->close(id_));
        QCOMPARE(readFile(remote_), "theirs");
        QSignalSpy changed(edits_.get(), &RemoteEdits::changed);
        QVERIFY(save(local_, "still mine")); // Asks again.
        QTRY_VERIFY(!changed.isEmpty());
        QTRY_COMPARE(state(), State::Conflict);
        edits_->overwrite(id_);
        QTRY_COMPARE(state(), State::Watching);
        QCOMPARE(readFile(remote_), "still mine");

        QVERIFY(save(remote_, "new on server"));
        QVERIFY(save(local_, "new here"));
        QTRY_COMPARE(state(), State::Conflict);
        edits_->reload(id_);
        QTRY_COMPARE(state(), State::Watching);
        QCOMPARE(readFile(local_), "new on server");
        QVERIFY(edits_->close(id_));
    }

    void retriesAfterFailure()
    {
        server_->offline = true;
        QVERIFY(save(local_, "keep me"));
        QTRY_COMPARE(state(), State::Failed);
        QCOMPARE(edits_->list().first().text, u"offline"_s);
        QVERIFY(!edits_->close(id_));
        QCOMPARE(readFile(local_), "keep me");
        server_->offline = false;
        edits_->retry(id_);
        QTRY_COMPARE(state(), State::Watching);
        QCOMPARE(readFile(remote_), "keep me");
    }

    void savesAgainDuringUpload()
    {
        struct SaveAgain : LocalFiles {
            QString local;
            bool rename(const FilePath& from, const FilePath& to, bool replace, FileError* error) override
            {
                if (!LocalFiles::rename(from, to, replace, error))
                    return false;
                return local.isEmpty() || save(std::exchange(local, QString()), "second save");
            }
        };
        auto files = std::make_shared<SaveAgain>();
        files->local = local_;
        server_->files = files;
        QVERIFY(save(local_, "first"));
        QTRY_COMPARE(readFile(remote_), "second save");
        QTRY_COMPARE(state(), State::Watching);
    }

    void keepsUnsentEditsAtExit()
    {
        QVERIFY(save(local_, "still here"));
        edits_.reset();
        RemoteEdits next(root_->filePath(u"edits"_s));
        QCOMPARE(readFile(local_), "still here");
    }

    // Read-only view strips write permissions, never uploads edits back,
    // cleans up on close/destruction, and drops stale view-* folders on startup
    // while keeping unsent edit-* folders.
    void readOnlyViewNeverUploadsAndCleansUp()
    {
        QSignalSpy ready(edits_.get(), &RemoteEdits::ready);
        const quint64 viewId = edits_->open(server_, LocalFiles::path(remote_), true);
        QVERIFY(viewId != id_);
        QTRY_VERIFY(!ready.isEmpty());
        QCOMPARE(ready.first().first().toULongLong(), viewId);
        const QString viewFile = ready.first().last().toString();
        const QString viewDir = QFileInfo(viewFile).absolutePath();
        QVERIFY(QFileInfo(viewDir).fileName().startsWith(u"view-"_s));
        QCOMPARE(readFile(viewFile), "original");
        QCOMPARE(edits_->status(viewId).state, State::Viewing);
        QVERIFY(edits_->status(viewId).readOnly);
        QVERIFY(!(QFile::permissions(viewFile) & (QFileDevice::WriteOwner | QFileDevice::WriteUser)));

        // Even if permissions are restored and the copy is modified, it is never watched or uploaded.
        QVERIFY(QFile::setPermissions(viewFile, QFile::permissions(viewFile) | QFileDevice::WriteOwner | QFileDevice::WriteUser));
        QVERIFY(save(viewFile, "should not upload"));
        QTest::qWait(150);
        QCOMPARE(readFile(remote_), "original");
        QCOMPARE(edits_->status(viewId).state, State::Viewing);

        QVERIFY(edits_->close(viewId));
        QVERIFY(!QFileInfo::exists(viewDir));

        // Destructor removes open read-only copies; constructor cleans stale view-* folders while keeping edit-*.
        ready.clear();
        const quint64 secondId = edits_->open(server_, LocalFiles::path(remote_), true);
        QTRY_VERIFY(!ready.isEmpty());
        const QString secondDir = QFileInfo(ready.first().last().toString()).absolutePath();
        QVERIFY(QFileInfo::exists(secondDir));

        const QString staleDir = root_->filePath(u"edits/view-stale"_s);
        QVERIFY(QDir().mkpath(staleDir));
        const QString staleFile = staleDir + u"/old.txt"_s;
        QVERIFY(save(staleFile, "stale"));
        QVERIFY(QFile::setPermissions(staleFile, QFile::permissions(staleFile) & ~(QFileDevice::WriteOwner | QFileDevice::WriteUser)));
        QVERIFY(save(local_, "unsent edit"));

        edits_.reset();
        QVERIFY(!QFileInfo::exists(secondDir));
        RemoteEdits next(root_->filePath(u"edits"_s));
        QVERIFY(!QFileInfo::exists(staleDir));
        QCOMPARE(readFile(local_), "unsent edit");
    }

private:
    State state() const { return edits_->list().first().state; }

    std::unique_ptr<QTemporaryDir> root_;
    QString remote_;
    QString local_;
    std::shared_ptr<Server> server_;
    std::unique_ptr<RemoteEdits> edits_;
    quint64 id_ = 0;
};

QTEST_GUILESS_MAIN(RemoteEditsTest)
#include "remote_edits_test.moc"
