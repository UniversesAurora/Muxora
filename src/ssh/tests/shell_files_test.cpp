#include "files/file_copy.hpp"
#include "files/local_files.hpp"
#include "ssh/server_files.hpp"
#include "ssh_test_server.hpp"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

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
        ServerFiles place(u"server"_s, {target, {}}, {answer, answer, [](const QString&) {}, [] {}});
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
        QVERIFY2(files_->list({"."}, [&](QList<FileInfo> part) {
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

private:
    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<SshTestServer> server_;
    std::shared_ptr<FileSystem> files_;
    FileError error_;
};

QTEST_GUILESS_MAIN(ShellFilesTest)
#include "shell_files_test.moc"
