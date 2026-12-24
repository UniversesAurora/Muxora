#include "files/file_copy.hpp"
#include "ssh/server_files.hpp"
#include "ssh_test_server.hpp"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <thread>

using namespace muxora;
using namespace Qt::StringLiterals;

class ServerFilesTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        asked_ = 0;
        remembers_ = true;
    }
    void cleanup()
    {
        place_.reset();
        server_.reset();
    }

    void viewsShareAndTransfersDoNot()
    {
        start({"secret"});
        const auto one = place_->open({}, &error_);
        QVERIFY2(one, qPrintable(error_.text));
        QCOMPARE(place_->open({}, &error_), one);
        const auto transfer = place_->openForTransfer({}, &error_);
        QVERIFY(transfer && transfer != one);
        QVERIFY(transfer->home(&error_));
        QCOMPARE(server_->connections(), 2);
        QCOMPARE(asked_, 1);
    }

    // A code that is only good once: nobody wants to type it for each file.
    void sharesWhenTheUserWouldHaveToAnswerAgain()
    {
        start({"secret"});
        remembers_ = false;
        const auto one = place_->open({}, &error_);
        QVERIFY2(one, qPrintable(error_.text));
        QCOMPARE(place_->openForTransfer({}, &error_), one);
        QCOMPARE(place_->openForTransfer({}, &error_), one);
        QCOMPARE(asked_, 1);
    }

    void copiesSmallFileWithItsModeAndTime()
    {
        SshTestServer::Accepts accepts{"secret"};
        accepts.requests = &requests_;
        start(accepts);
        const auto files = place_->openForTransfer({}, &error_);
        QVERIFY2(files, qPrintable(error_.text));
        FileCopy copy{{"/source"}, {"/copy"}};
        QFile source(directory_->filePath(u"source"_s));
        QVERIFY(source.open(QIODevice::WriteOnly));
        QCOMPARE(source.write("abc"), 3);
        source.close();
        constexpr qint64 time = 1'600'000'000;
        QVERIFY(files->setPermissions(copy.from, 0750, &error_));
        QVERIFY(files->setModified(copy.from, time, &error_));
        requests_ = 0;
        QCOMPARE(copy.run(*files, *files, {}, {}, &error_), FileCopy::Result::Done);
        // STAT, LSTAT, two OPENs, READ, WRITE, FSTAT, two CLOSEs, SETSTAT, and
        // LSTAT before the RENAME, as not every server refuses to replace.
        QVERIFY(requests_.load() <= 12);
        const auto info = files->stat(copy.to, true, &error_);
        QVERIFY(info);
        QCOMPARE(info->permissions.value_or(0), 0750u);
        QCOMPARE(info->modified.value_or(0), time);
        QFile target(directory_->filePath(u"copy"_s));
        QVERIFY(target.open(QIODevice::ReadOnly));
        QCOMPARE(target.readAll(), "abc");
    }

    void asksOnceForAllWhoWait()
    {
        start({"secret"});
        std::vector<std::shared_ptr<FileSystem>> opened(4);
        {
            std::vector<std::jthread> threads;
            for (auto& files : opened)
                threads.emplace_back([&] {
                    FileError error;
                    files = place_->open({}, &error);
                });
        }
        QVERIFY(opened[0]);
        for (const auto& files : opened)
            QCOMPARE(files, opened[0]);
        QCOMPARE(asked_, 1);
    }

    void connectsAgainAfterALoss()
    {
        start({"secret"});
        auto files = place_->open({}, &error_);
        QVERIFY2(files, qPrintable(error_.text));
        server_->stopAnswering();
        files->abort();
        QVERIFY(!files->home(&error_));
        QCOMPARE(error_.kind, FileError::Kind::Lost);
        server_.reset();
        QVERIFY(!place_->open({}, &error_));
        QCOMPARE(error_.kind, FileError::Kind::Lost); // To be tried again.
        listen({"secret"});
        files = place_->open({}, &error_);
        QVERIFY2(files, qPrintable(error_.text));
        QVERIFY(files->home(&error_));
    }

    void saysWhenThereAreNoFiles()
    {
        SshTestServer::Accepts accepts{"secret"};
        server_ = std::make_unique<SshTestServer>(directory_->filePath(u"host_key"_s), accepts);
        makePlace();
        QVERIFY(!place_->open({}, &error_));
        QCOMPARE(error_.kind, FileError::Kind::Unsupported);
        QVERIFY(!error_.text.isEmpty());
    }

private:
    void listen(SshTestServer::Accepts accepts)
    {
        accepts.files = directory_->path();
        server_ = std::make_unique<SshTestServer>(directory_->filePath(u"host_key"_s), accepts);
        if (place_)
            place_->setServer({target(), {}});
    }
    void start(const SshTestServer::Accepts& accepts)
    {
        listen(accepts);
        makePlace();
    }
    void makePlace()
    {
        const auto answer = [](const SshReply& reply) { reply(QStringList{u"secret"_s}); };
        place_ = std::make_unique<ServerFiles>(u"server"_s, ServerFiles::Server{target(), {}}, ServerFiles::Questions{
            [this, answer](const SshQuestion&, SshReply reply) { ++asked_; answer(reply); },
            [this, answer](const SshQuestion&, SshReply reply) { remembers_ ? answer(reply) : reply({}); },
            [](const QString&) {},
            [] {}});
    }
    [[nodiscard]] SshTarget target() const
    {
        SshTarget target;
        target.host = u"127.0.0.1"_s;
        target.port = server_->port();
        target.directory = directory_->path();
        target.options = {u"IdentityAgent none"_s, u"StrictHostKeyChecking no"_s, u"PreferredAuthentications password"_s};
        return target;
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::atomic<int> requests_ = 0;
    std::unique_ptr<SshTestServer> server_;
    std::unique_ptr<ServerFiles> place_;
    FileError error_;
    std::atomic<int> asked_ = 0;
    bool remembers_ = true;
};

QTEST_GUILESS_MAIN(ServerFilesTest)
#include "server_files_test.moc"
