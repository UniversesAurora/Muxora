// SPDX-License-Identifier: MIT
#include "files/file_copy.hpp"
#include "files/local_files.hpp"
#include "ssh/shell_files.hpp"
#include "ssh/tests/ssh_test_server.hpp"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>
#include <barrier>
#include <thread>
#include <utility>

using namespace muxora;
using namespace Qt::StringLiterals;
using Open = FileSystem::Open;
using Error = FileError::Kind;
using Kind = FileInfo::Kind;

class FileSystemTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        QFETCH(bool, remote);
        QFETCH(bool, posix);
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        const auto folder = directory_->filePath(u"files"_s);
        QVERIFY(QDir().mkdir(folder));
        error_ = {};
        if (!remote) {
            files_ = std::make_shared<LocalFiles>();
            root_ = LocalFiles::path(folder);
            return;
        }
        SshTestServer::Accepts accepts{"secret"};
        QFETCH(bool, shell);
        if (shell) {
            if (SshTestServer::shellProgram().isEmpty())
                QSKIP("No sh found through Git or PATH");
            accepts.shellDirectory = folder;
        } else {
            accepts.files = folder;
        }
        accepts.posixRename = posix;
        server_ = std::make_unique<SshTestServer>(directory_->filePath(u"host_key"_s), accepts);
        SshTarget target;
        target.host = u"127.0.0.1"_s;
        target.port = server_->port();
        target.directory = directory_->path();
        target.options = {u"IdentityAgent none"_s, u"StrictHostKeyChecking no"_s, u"PreferredAuthentications password"_s};
        SshConnection::Login login;
        login.ask = [](const SshQuestion&, SshReply reply) { reply(QStringList{u"secret"_s}); };
        login.progress = login.notice = [](const QString&) {};
        SshError problem;
        bool declined = false;
        auto connection = SshConnection::open(target, SshConfig::resolve(target), login, false, &problem, &declined);
        QVERIFY2(connection, qPrintable(problem.text));
        if (shell)
            files_ = ShellFiles::open(std::move(connection), &error_);
        else
            files_ = SftpFiles::open(std::move(connection), posix ? QString() : u"sftp-server"_s, &error_);
        QVERIFY2(files_, qPrintable(error_.text));
        root_ = {"/"};
        if (shell) {
            const auto home = files_->home(&error_);
            QVERIFY2(home, qPrintable(error_.text));
            root_ = *home;
        }
    }

    void cleanup()
    {
        files_.reset();
        server_.reset();
        directory_.reset();
    }

    void listsNames_data()
    {
        QTest::addColumn<bool>("remote");
        QTest::addColumn<bool>("posix");
        QTest::addColumn<bool>("shell");
        QTest::newRow("local") << false << false << false;
        QTest::newRow("sftp") << true << true << false;
        QTest::newRow("shell") << true << true << true;
    }

    void listsNames()
    {
        if (server_) {
            const auto home = files_->home(&error_);
            QVERIFY2(home, qPrintable(error_.text));
            QCOMPARE(home->bytes, root_.bytes);
        }
        QByteArrayList names;
        const auto collect = [&](QList<FileInfo> entries) {
            for (const auto& entry : std::as_const(entries))
                names << entry.name;
            return true;
        };
        QVERIFY(files_->list(root_, collect, &error_));
        QVERIFY(names.isEmpty());
        QByteArrayList expected{"two words", "中文", ".hidden"};
        QFETCH(bool, shell);
        if (server_ && !shell) // QProcess takes a Unicode command.
            expected << QByteArray("raw\xff");
        for (int i = 0; i < 20; ++i)
            expected << QByteArray::number(i);
        for (const auto& name : std::as_const(expected))
            QVERIFY(files_->makeDirectory(root_.child(name), &error_));
        QVERIFY(files_->list(root_, collect, &error_));
        std::ranges::sort(names);
        std::ranges::sort(expected);
        QCOMPARE(names, expected);
        int calls = 0;
        QVERIFY(files_->list(root_, [&](QList<FileInfo>) { ++calls; return false; }, &error_));
        QCOMPARE(calls, 1);
        if (server_)
            QCOMPARE(server_->filesOpen(), 0);
    }

    void readsFromOffset_data() { listsNames_data(); }
    void readsFromOffset()
    {
        QByteArray data;
        for (int i = 0; data.size() < 4'000'000; ++i)
            data += QByteArray::number(i) + '\0';
        const auto path = root_.child("large");
        QVERIFY(put(path, data));
        QVERIFY(contents(path) == data);
        QVERIFY(contents(path, 12345) == data.mid(12345));
        QCOMPARE(contents(path, data.size()), QByteArray());
        if (server_)
            QCOMPARE(server_->filesOpen(), 0);
    }

    // The server does it by itself, or it goes through here.
    void copiesInOnePlace_data() { listsNames_data(); }
    void copiesInOnePlace()
    {
        QByteArray data;
        for (int i = 0; data.size() < 5'000'000; ++i) // A server does 4 MB at a time.
            data += QByteArray::number(i) + '\0';
        const auto from = root_.child("it's");
        const auto to = root_.child("-copy");
        QFile file(directory_->filePath(u"files/it's"_s)); // The shell takes its time for so much.
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(data) == data.size());
        file.close();
        QVERIFY(put(to, data.first(100)));
        QFETCH(bool, shell);
        QList<quint64> reached;
        QCOMPARE(files_->copy(from, to, 100, quint64(data.size()), [&](quint64 done) { reached << done; return true; }), shell);
        QCOMPARE(reached.isEmpty(), !shell);
        QVERIFY(contents(to) == (shell ? data : data.first(100)));
        QVERIFY(files_->remove(to, false, &error_));

        FileCopy copy{from, to};
        std::stop_source stop;
        FileCopy::Options options;
        options.progress = [&](quint64 done, quint64) { done > 0 && stop.request_stop(); };
        QCOMPARE(copy.run(*files_, *files_, options, stop.get_token(), &error_), FileCopy::Result::Stopped);
        QCOMPARE(copy.run(*files_, *files_, {}, {}, &error_), FileCopy::Result::Done);
        QVERIFY(contents(to) == data);
    }

    void longPaths_data() { listsNames_data(); }
    void longPaths()
    {
        auto folder = root_;
        for (int i = 0; i < 4; ++i) {
            const auto child = folder.child(QByteArray(80, 'x'));
            QCOMPARE(child.parent().bytes, folder.bytes);
            QVERIFY2(files_->makeDirectory(child, &error_), qPrintable(error_.text));
            folder = child;
        }
        const auto path = folder.child("file");
        QVERIFY(put(path, "abc"));
        auto reader = files_->read(path, 1, &error_);
        QVERIFY(reader);
        const auto info = reader->info(&error_);
        QVERIFY(info);
        QCOMPARE(info->size, 3u);
        reader.reset();
        const auto to = folder.child("destination");
        QVERIFY(put(to, "old"));
        QVERIFY(files_->rename(path, to, true, &error_));
        QCOMPARE(contents(to), "abc");
        QVERIFY(files_->remove(to, false, &error_));
    }

    void writes_data() { listsNames_data(); }
    void writes()
    {
        const auto path = root_.child("data");
        QVERIFY(put(path, "abcdef"));
        QVERIFY(!files_->write(path, Open::New, 0, &error_));
        QCOMPARE(error_.kind, Error::Exists);
        QCOMPARE(contents(path), "abcdef");
        auto writer = files_->write(path, Open::Continue, 2, &error_);
        QVERIFY2(writer, qPrintable(error_.text));
        const auto before = writer->info(&error_);
        QVERIFY(before);
        QCOMPARE(before->size, 2u);
        const QByteArray tail = "X";
        QVERIFY(writer->write(tail, &error_));
        QVERIFY(writer->finish(&error_));
        QCOMPARE(writer->written(), 3u);
        QCOMPARE(contents(path), "abX");
        writer = files_->write(path, Open::Replace, 0, &error_);
        QVERIFY(writer);
        QVERIFY(writer->finish(&error_));
        QCOMPARE(writer->written(), 0u);
        QCOMPARE(contents(path), QByteArray());
    }

    void renames_data()
    {
        listsNames_data();
        QTest::newRow("sftp-without-extension") << true << false << false;
    }
    void renames()
    {
        QFETCH(bool, posix);
        const auto from = root_.child("a");
        const auto to = root_.child("b");
        QVERIFY(put(from, "old"));
        QVERIFY(files_->rename(from, to, false, &error_));
        QVERIFY(put(from, "new"));
        QVERIFY(!files_->rename(from, to, false, &error_));
        QCOMPARE(error_.kind, Error::Exists);
        QCOMPARE(contents(to), "old");
        if (server_ && !posix) {
            QVERIFY(!files_->rename(from, to, true, &error_));
            QCOMPARE(error_.kind, Error::Unsupported);
            QCOMPARE(contents(from), "new");
            QCOMPARE(contents(to), "old");
            return;
        }
        QVERIFY(files_->rename(from, to, true, &error_));
        QCOMPARE(contents(to), "new");
        QVERIFY(!files_->stat(from, false, &error_));
        QCOMPARE(error_.kind, Error::NotFound);
    }

    void removesOnlyEmptyDirectories_data() { listsNames_data(); }
    void removesOnlyEmptyDirectories()
    {
        const auto folder = root_.child("folder");
        const auto file = folder.child("file");
        QVERIFY(files_->makeDirectory(folder, &error_));
        QVERIFY(!files_->makeDirectory(folder, &error_));
        QCOMPARE(error_.kind, Error::Exists);
        QVERIFY(put(file, "keep"));
        QVERIFY(!files_->remove(folder, true, &error_));
        QCOMPARE(contents(file), "keep");
        QVERIFY(files_->remove(file, false, &error_));
        QVERIFY(files_->remove(folder, true, &error_));
        QVERIFY(!files_->read(file, 0, &error_));
        QCOMPARE(error_.kind, Error::NotFound);
        QVERIFY(!error_.text.isEmpty());
        QVERIFY(!files_->write(file, Open::Continue, 0, &error_));
        QCOMPARE(error_.kind, Error::NotFound);
    }

    void attributes_data() { listsNames_data(); }
    void attributes()
    {
        const auto file = root_.child("data");
        const auto dot = root_.child(".hidden");
        QVERIFY(put(file, "abc"));
        QVERIFY(put(dot, "h"));
        for (const auto& path : {file, root_}) {
            constexpr qint64 time = 1'600'000'000;
            QVERIFY2(files_->setModified(path, time, &error_), qPrintable(error_.text));
            const auto info = files_->stat(path, true, &error_);
            QVERIFY(info);
            QCOMPARE(info->modified.value_or(-1), time);
        }
        QFETCH(bool, shell);
        if (server_) {
            QByteArrayList hidden;
            QVERIFY(files_->list(root_, [&](const QList<FileInfo>& entries) {
                for (const FileInfo& entry : entries) {
                    if (entry.hidden)
                        hidden << entry.name;
                }
                return true;
            }, &error_));
            QCOMPARE(hidden, QByteArrayList{".hidden"});
        }
#ifdef Q_OS_WIN
        if (shell)
            return; // Git for Windows synthesizes Unix modes.
        if (!server_) {
            const auto info = files_->stat(file, false, &error_);
            QVERIFY(info && !info->permissions);
            QVERIFY(!files_->setPermissions(file, 0600, &error_));
            QCOMPARE(error_.kind, Error::Unsupported);
            QVERIFY(!files_->setOwner(file, u"1000"_s, u"1000"_s, &error_));
            QCOMPARE(error_.kind, Error::Unsupported);
            return;
        }
#endif
        QVERIFY(files_->setPermissions(file, 0600, &error_));
        const auto info = files_->stat(file, false, &error_);
        QVERIFY(info);
        QCOMPARE(info->permissions.value_or(0), 0600u);
        if (server_ && !shell) {
            QVERIFY2(files_->setOwner(file, u"1234"_s, u"5678"_s, &error_), qPrintable(error_.text));
            auto owned = files_->stat(file, false, &error_);
            QVERIFY(owned);
            QCOMPARE(owned->user.value_or(0), 1234u);
            QCOMPARE(owned->group.value_or(0), 5678u);

            QVERIFY2(files_->setOwner(file, u"2000"_s, {}, &error_), qPrintable(error_.text));
            owned = files_->stat(file, false, &error_);
            QVERIFY(owned);
            QCOMPARE(owned->user.value_or(0), 2000u);
            QCOMPARE(owned->group.value_or(0), 5678u);

            QVERIFY2(files_->setOwner(file, {}, u"3000"_s, &error_), qPrintable(error_.text));
            owned = files_->stat(file, false, &error_);
            QVERIFY(owned);
            QCOMPARE(owned->user.value_or(0), 2000u);
            QCOMPARE(owned->group.value_or(0), 3000u);

            QVERIFY(!files_->setOwner(file, u"alice"_s, {}, &error_));
            QCOMPARE(error_.kind, Error::Unsupported);
        }
    }

    void checksums_data() { listsNames_data(); }
    void checksums()
    {
        const auto file = root_.child("data");
        const auto empty = root_.child("empty");
        const auto folder = root_.child("folder");
        QVERIFY(put(file, "a\r\nb"));
        QVERIFY(put(empty, {}));
        QVERIFY(files_->makeDirectory(folder, &error_));

        QFETCH(bool, shell);
        if (server_ && !shell) {
            // SFTP without exec must report Unsupported rather than downloading.
            QVERIFY(!files_->checksum(file, QCryptographicHash::Sha256, {}, &error_));
            QCOMPARE(error_.kind, Error::Unsupported);
            return;
        }
        const std::pair<FileSystem::Checksum, QByteArray> crlf[] = {
            {QCryptographicHash::Md5, "65d5f03c46e62e3f2babbe712d2ce464"_ba},
            {QCryptographicHash::Sha1, "ec6cb5b8c69f8b476a380c9b6e38e18c2733ae7b"_ba},
            {QCryptographicHash::Sha256, "18745f36a05e29072709042d6062ce54f1b08ff36c27ba80c39f81fb010c8ce2"_ba},
            {QCryptographicHash::Sha512, "28812982bf1a0b46a2900c05b800808c3268b41e90b06fba3ad4711aa12e30be"
                               "4e040e35f918ceb5ecd4cc6b8bf9d5955d47d2904ae59753f319455805bb346d"_ba},
        };
        for (const auto& [algorithm, expected] : crlf) {
            const auto digest = files_->checksum(file, algorithm, {}, &error_);
            QVERIFY2(digest, qPrintable(error_.text));
            QCOMPARE(*digest, expected);
        }
        const auto emptySha256 = files_->checksum(empty, QCryptographicHash::Sha256, {}, &error_);
        QVERIFY2(emptySha256, qPrintable(error_.text));
        QCOMPARE(*emptySha256, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"_ba);

        QVERIFY(!files_->checksum(folder, QCryptographicHash::Sha256, {}, &error_));
        QVERIFY(!files_->checksum(root_.child("missing"), QCryptographicHash::Sha256, {}, &error_));
        QCOMPARE(error_.kind, Error::NotFound);
    }

    void links_data() { listsNames_data(); }
    void links()
    {
#ifdef Q_OS_WIN
        QFETCH(bool, shell);
        if (shell)
            QSKIP("Git for Windows can copy the target instead of creating a symbolic link");
#endif
        const auto target = root_.child("target");
        const auto link = root_.child("link");
        QVERIFY(files_->makeDirectory(target, &error_));
        if (!files_->makeLink(link, target, &error_)) {
            if (error_.kind == Error::Denied || error_.kind == Error::Unsupported)
                QSKIP(qPrintable(error_.text));
            QFAIL(qPrintable(error_.text));
        }
        const auto itself = files_->stat(link, false, &error_);
        QVERIFY(itself);
        QCOMPARE(itself->kind, Kind::Link);
        const auto followed = files_->stat(link, true, &error_);
        QVERIFY(followed);
        QCOMPARE(followed->kind, Kind::Directory);
        const auto destination = files_->linkTarget(link, &error_);
        QVERIFY(destination);
        QCOMPARE(destination->bytes, target.bytes);
        const auto resolved = files_->resolve(link, &error_);
        const auto canonical = files_->resolve(target, &error_);
        QVERIFY(resolved && canonical);
        QCOMPARE(resolved->bytes, canonical->bytes);
        bool listed = false;
        QVERIFY(files_->list(root_, [&](QList<FileInfo> entries) {
            for (const auto& entry : std::as_const(entries))
                if (entry.name == "link")
                    listed = entry.kind == Kind::Link;
            return true;
        }, &error_));
        QVERIFY(listed);
        QVERIFY(files_->remove(link, false, &error_));
        QVERIFY(files_->stat(target, true, &error_));
        const auto file = target.child("file");
        QVERIFY(put(file, "text"));
        QVERIFY(files_->makeLink(link, file, &error_));
        const auto linked = files_->stat(link, true, &error_);
        QVERIFY(linked);
        QCOMPARE(linked->kind, Kind::File);
        QCOMPARE(linked->size, 4u);
    }

    void simultaneousReaders_data() { listsNames_data(); }
    void simultaneousReaders()
    {
        const QByteArray first(300'000, 'a');
        const QByteArray second(400'000, 'b');
        const auto a = root_.child("a");
        const auto b = root_.child("b");
        QVERIFY(put(a, first));
        QVERIFY(put(b, second));
        std::barrier start(2);
        QByteArray one, two;
        std::jthread worker([&] {
            start.arrive_and_wait();
            one = contents(a);
        });
        start.arrive_and_wait();
        two = contents(b);
        worker.join();
        QVERIFY(one == first);
        QVERIFY(two == second);
    }

    // One that waits for a server without an answer can be given up.
    void abort_data()
    {
        QTest::addColumn<bool>("remote");
        QTest::addColumn<bool>("posix");
        QTest::addColumn<bool>("shell");
        QTest::newRow("sftp") << true << true << false;
        QTest::newRow("shell") << true << true << true;
    }
    void abort()
    {
        server_->stopAnswering();
        std::jthread gives([files = files_] {
            std::this_thread::sleep_for(std::chrono::milliseconds(50)); // It mostly waits by then; before is as good.
            files->abort();
        });
        QElapsedTimer waited;
        waited.start();
        QVERIFY(!files_->stat(root_, false, &error_));
        QCOMPARE(error_.kind, Error::Lost);
        QVERIFY(!files_->list(root_, [](const QList<FileInfo>&) { return true; }, &error_));
        QCOMPARE(error_.kind, Error::Lost);
        QVERIFY(waited.elapsed() < 10'000); // Did not wait until it gives up by itself.
    }

private:
    bool put(const FilePath& file, const QByteArray& bytes)
    {
        auto writer = files_->write(file, Open::New, 0, &error_);
        return writer && writer->write(bytes, &error_) && writer->finish(&error_) && writer->written() == quint64(bytes.size());
    }

    QByteArray contents(const FilePath& file, quint64 from = 0)
    {
        FileError error;
        auto reader = files_->read(file, from, &error);
        if (!reader)
            return "open failed";
        QByteArray bytes;
        char buffer[32768];
        for (;;) {
            const auto n = reader->read(buffer, &error);
            if (n < 0)
                return "read failed";
            if (!n)
                return bytes;
            bytes.append(buffer, n);
        }
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<SshTestServer> server_;
    std::shared_ptr<FileSystem> files_;
    FilePath root_;
    FileError error_;
};

QTEST_GUILESS_MAIN(FileSystemTest)
#include "file_system_test.moc"
