#include "files/file_copy.hpp"
#include "files/local_files.hpp"
#include "ssh/server_files.hpp"
#include "ssh/sftp_files.hpp"
#include "ssh/ssh_config.hpp"
#include "ssh/ssh_connection.hpp"
#include "ssh_test_server.hpp"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>
#include <utility>

using namespace muxora;
using namespace Qt::StringLiterals;

class ShellFilesTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        if (SshTestServer::shellProgram().isEmpty())
            QSKIP("No sh found through Git or PATH");
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        SshTestServer::Accepts accepts{"secret"};
        accepts.shellDirectory = directory_->path();
        server_ = std::make_unique<SshTestServer>(directory_->filePath(u"host_key"_s), accepts);
        SshTarget target;
        target.host = u"127.0.0.1"_s;
        target.port = server_->port();
        target.directory = directory_->path();
        target.options = {u"IdentityAgent none"_s, u"StrictHostKeyChecking no"_s, u"PreferredAuthentications password"_s};
        const auto answer = [](const SshQuestion&, SshReply reply) { reply(QStringList{u"secret"_s}); };
        ServerFiles place(u"server"_s, {target, {}}, {answer, answer, [](const QString&) {}});
        files_ = place.open({}, &error_);
        QVERIFY2(files_, qPrintable(error_.text));
        QCOMPARE(place.open({}, &error_), files_);
        QCOMPARE(server_->logins(), 1);
    }

    void cleanup()
    {
        files_.reset();
        server_.reset();
        directory_.reset();
    }

    void namesAreLiteral()
    {
        FilePath path{"-a '$(touch injected)' $HOME b"};
#ifndef Q_OS_WIN
        path.bytes += "\n\"\n";
#endif
        QVERIFY2(files_->makeDirectory(path, &error_), qPrintable(error_.text));
        QByteArrayList names;
        QVERIFY2(files_->list({"."}, [&](const QList<FileInfo>& part) {
            for (const auto& item : std::as_const(part))
                names << item.name;
            return true;
        }, &error_), qPrintable(error_.text));
        QVERIFY(names.contains(path.bytes));
        QVERIFY(!names.contains("injected"));
        QVERIFY(files_->remove(path, true, &error_));
    }

    void resumesAndCopiesBack()
    {
        QByteArray data(5 * 1024 * 1024 + 11, Qt::Uninitialized);
        for (qsizetype i = 0; i < data.size(); ++i)
            data[i] = char((i ^ (i >> 13)) & 255);
        QFile source(directory_->filePath(u"source"_s));
        QVERIFY(source.open(QIODevice::WriteOnly));
        QCOMPARE(source.write(data), data.size());
        source.close();

        LocalFiles local;
        const auto home = files_->home(&error_);
        QVERIFY(home);
        FileCopy upload{LocalFiles::path(source.fileName()), home->child("-remote file")};
        std::stop_source stop;
        FileCopy::Options options;
        options.progress = [&](quint64 done, quint64) {
            if (done >= 12345)
                stop.request_stop();
        };
        QCOMPARE(upload.run(local, *files_, options, stop.get_token(), &error_), FileCopy::Result::Stopped);
        QVERIFY(upload.part && upload.part->size > 0 && upload.part->size < quint64(data.size()));
        const auto partial = files_->stat(upload.part->file, true, &error_);
        QVERIFY(partial);
        QCOMPARE(partial->size, upload.part->size);
        std::optional<quint64> resumed;
        options.progress = [&](quint64 done, quint64) {
            if (!resumed)
                resumed = done;
        };
        QCOMPARE(upload.run(local, *files_, options, {}, &error_), FileCopy::Result::Done);
        QCOMPARE(resumed.value(), partial->size);
        QFile copy(directory_->filePath(u"copy"_s));
        FileCopy download{upload.to, LocalFiles::path(copy.fileName())};
        QCOMPARE(download.run(*files_, local, {}, {}, &error_), FileCopy::Result::Done);
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QVERIFY(copy.readAll() == data);
    }

    void explainsFailure()
    {
        QVERIFY(files_->makeDirectory({"folder"}, &error_));
        QVERIFY(files_->makeDirectory({"folder/child"}, &error_));
        QVERIFY(!files_->remove({"folder"}, true, &error_));
        QCOMPARE(error_.kind, FileError::Kind::Other);
        QVERIFY2(error_.text.contains(u"folder"_s), qPrintable(error_.text));
    }

    void checksumAndOwnerWithSpecialNames()
    {
        FilePath path{"-a '$(touch injected)' $HOME b"};
#ifndef Q_OS_WIN
        path.bytes += "\n\"\n";
#endif
        auto writer = files_->write(path, FileSystem::Open::New, 0, &error_);
        QVERIFY2(writer, qPrintable(error_.text));
        const QByteArray body = "abc";
        QVERIFY(writer->write(body, &error_) && writer->finish(&error_));

        const std::pair<FileSystem::Checksum, QByteArray> expected[] = {
            {QCryptographicHash::Md5, "900150983cd24fb0d6963f7d28e17f72"_ba},
            {QCryptographicHash::Sha1, "a9993e364706816aba3e25717850c26c9cd0d89d"_ba},
            {QCryptographicHash::Sha256, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"_ba},
            {QCryptographicHash::Sha512, "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
                               "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"_ba},
        };
        for (const auto& [algorithm, digest] : expected) {
            const auto actual = files_->checksum(path, algorithm, {}, &error_);
            QVERIFY2(actual, qPrintable(error_.text));
            QCOMPARE(*actual, digest);
        }

        const auto info = files_->stat(path, false, &error_);
        QVERIFY2(info && info->user && info->group, qPrintable(error_.text));
        QVERIFY2(files_->setOwner(path, QString::number(*info->user), QString::number(*info->group), &error_), qPrintable(error_.text));
        QVERIFY2(files_->setOwner(path, {}, QString::number(*info->group), &error_), qPrintable(error_.text));
        QVERIFY(!files_->setOwner(path, u"a:b"_s, {}, &error_));
        QVERIFY(!files_->setOwner(path, u"$(touch injected)"_s, {}, &error_));

        QByteArrayList names;
        QVERIFY2(files_->list({"."}, [&](const QList<FileInfo>& part) {
            for (const FileInfo& item : part)
                names << item.name;
            return true;
        }, &error_), qPrintable(error_.text));
        QVERIFY(!names.contains("injected"));
        QVERIFY(files_->remove(path, false, &error_));
    }

    void sftpChecksumUsesExecWhenAvailableAndNeverDownloads()
    {
        QFile sample(directory_->filePath(u"hello.txt"_s));
        QVERIFY(sample.open(QIODevice::WriteOnly));
        QCOMPARE(sample.write("abc"), 3);
        sample.close();

        // Without exec: returns Unsupported and issues zero SFTP requests (never downloads).
        std::atomic<int> requests = 0;
        {
            SshTestServer::Accepts accepts{"secret"};
            accepts.files = directory_->path();
            accepts.requests = &requests;
            SshTestServer sftpOnly(directory_->filePath(u"host_key_sftp_only"_s), accepts);
            const auto sftp = openSftp(sftpOnly, {});
            QVERIFY(sftp);
            requests = 0;
            QVERIFY(!sftp->checksum({"hello.txt"}, QCryptographicHash::Sha256, {}, &error_));
            QCOMPARE(error_.kind, FileError::Kind::Unsupported);
            QCOMPARE(requests.load(), 0);

            // Custom sftp command runs in a different context: must also report Unsupported.
            const auto custom = openSftp(sftpOnly, u"sftp-server"_s);
            QVERIFY(custom);
            requests = 0;
            QVERIFY(!custom->checksum({"hello.txt"}, QCryptographicHash::Sha256, {}, &error_));
            QCOMPARE(error_.kind, FileError::Kind::Unsupported);
            QCOMPARE(requests.load(), 0);
        }

        // With exec available on the same connection: computes checksum remotely.
        {
            SshTestServer::Accepts accepts{"secret"};
            accepts.files = directory_->path();
            accepts.shellDirectory = directory_->path();
            SshTestServer withExec(directory_->filePath(u"host_key_sftp_exec"_s), accepts);
            const auto sftp = openSftp(withExec, {});
            QVERIFY(sftp);
            const auto digest = sftp->checksum({"hello.txt"}, QCryptographicHash::Sha256, {}, &error_);
            QVERIFY2(digest, qPrintable(error_.text));
            QCOMPARE(*digest, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"_ba);
        }
    }

    void validatesServerChecksumOutput_data()
    {
        QTest::addColumn<QByteArray>("reply");
        QTest::addColumn<bool>("valid");
        QTest::addColumn<QByteArray>("expected");
        const QByteArray sha256 = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"_ba;
        QTest::newRow("gnu") << (sha256 + "  -\n") << true << sha256;
        QTest::newRow("msys-binary") << (sha256 + " *-\n") << true << sha256;
        QTest::newRow("bsd-quiet") << (sha256 + "\n") << true << sha256;
        QTest::newRow("openssl-upper-crlf") << (sha256.toUpper() + " *stdin\r\n") << true << sha256;
        QTest::newRow("garbage") << "not a checksum\n"_ba << false << ""_ba;
        QTest::newRow("too-short") << (QByteArray(63, 'a') + "  -\n") << false << ""_ba;
        QTest::newRow("banner-multiline") << ("Welcome\n" + sha256 + "  -\n") << false << ""_ba;
        QTest::newRow("unexpected-filename") << (sha256 + "  other.txt\n") << false << ""_ba;
        QTest::newRow("missing-separator") << (sha256 + "-\n") << false << ""_ba;
    }

    void validatesServerChecksumOutput()
    {
        QFETCH(QByteArray, reply);
        QFETCH(bool, valid);
        QFETCH(QByteArray, expected);

        SshTestServer::Accepts accepts{"secret"};
        accepts.files = directory_->path();
        accepts.answerExec = [reply](const QByteArray&) { return std::optional(reply); };
        SshTestServer fake(directory_->filePath(u"host_key_checksum_format"_s), accepts);
        const auto sftp = openSftp(fake, {});
        QVERIFY(sftp);

        const auto digest = sftp->checksum({"hello.txt"}, QCryptographicHash::Sha256, {}, &error_);
        QCOMPARE(digest.has_value(), valid);
        if (valid)
            QCOMPARE(*digest, expected);
        else
            QCOMPARE(error_.kind, FileError::Kind::Unsupported);
    }

private:
    std::shared_ptr<SftpFiles> openSftp(SshTestServer& server, const QString& command)
    {
        SshTarget target;
        target.host = u"127.0.0.1"_s;
        target.port = server.port();
        target.directory = directory_->path();
        target.options = {u"IdentityAgent none"_s, u"StrictHostKeyChecking no"_s, u"PreferredAuthentications password"_s};
        SshConnection::Login login;
        login.ask = [](const SshQuestion&, SshReply reply) { reply(QStringList{u"secret"_s}); };
        login.progress = login.notice = [](const QString&) {};
        SshError problem;
        bool declined = false;
        auto connection = SshConnection::open(target, SshConfig::resolve(target), login, false, &problem, &declined);
        if (!connection)
            return nullptr;
        return SftpFiles::open(std::move(connection), command, &error_);
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<SshTestServer> server_;
    std::shared_ptr<FileSystem> files_;
    FileError error_;
};

QTEST_GUILESS_MAIN(ShellFilesTest)
#include "shell_files_test.moc"
