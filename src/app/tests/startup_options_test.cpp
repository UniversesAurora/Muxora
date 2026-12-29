#include "startup_options.hpp"

#include <QDir>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using Request = StartupOptions::Request;
using Kind = Request::Kind;

class StartupOptionsTest : public QObject {
    Q_OBJECT

private slots:
    void keepsTheOrderOfWhatToOpen()
    {
        QTemporaryDir directory;
        const QString sub = directory.filePath(u"数据 目录"_s);
        QVERIFY(QDir().mkpath(sub));
        QString error;
        const auto options = readStartupOptions({u"muxora"_s, u"--ssh"_s, u"me@[::1]:22"_s, u"--profile"_s, u"PowerShell 7"_s, u"--ssh=服务器"_s,
                                                 u"--run-script"_s, u"a b.lua"_s, u"-d"_s, u"数据 目录"_s, u"--ssh"_s, u"web"_s},
                                                directory.path(), &error);
        QVERIFY2(options, qPrintable(error));
        const QList<Request> wanted{{Kind::Server, u"me@[::1]:22"_s}, {Kind::Terminal, u"PowerShell 7"_s}, {Kind::Server, u"服务器"_s},
                                    {Kind::Script, directory.filePath(u"a b.lua"_s)}, {Kind::Server, u"web"_s}};
        QCOMPARE(options->requests, wanted);
        QCOMPARE(options->directory, sub);
        QCOMPARE(options->remoteDirectory, u"数据 目录"_s);
        QVERIFY(!options->restore);
    }

    void opensTheUsualProfileInADirectory()
    {
        QTemporaryDir directory;
        QString error;
        const auto options = readStartupOptions({u"muxora"_s, u"-d"_s, u"."_s}, directory.path(), &error);
        QVERIFY2(options, qPrintable(error));
        QCOMPARE(options->requests, QList<Request>({{Kind::Terminal, {}}}));
        QCOMPARE(options->directory, directory.path());
    }

    void keepsRemoteDirectoryForSshWithoutOpeningLocalTerminal()
    {
        QTemporaryDir directory;
        QString error;
        const auto options = readStartupOptions({u"muxora"_s, u"--ssh"_s, u"prod"_s, u"-d"_s, u"/srv/www"_s}, directory.path(), &error);
        QVERIFY2(options, qPrintable(error));
        QCOMPARE(options->requests, QList<Request>({{Kind::Server, u"prod"_s}}));
        QVERIFY(options->directory.isEmpty());
        QCOMPARE(options->remoteDirectory, u"/srv/www"_s);
    }

    void readsWhetherToRestore_data()
    {
        QTest::addColumn<QStringList>("arguments");
        QTest::addColumn<std::optional<bool>>("restore");
        QTest::newRow("restore") << QStringList{u"--restore"_s} << std::optional(true);
        QTest::newRow("fresh") << QStringList{u"--fresh"_s} << std::optional(false);
        QTest::newRow("true") << QStringList{u"--restore-sessions"_s, u"true"_s} << std::optional(true);
        QTest::newRow("false") << QStringList{u"--restore-sessions"_s, u"false"_s} << std::optional(false);
        QTest::newRow("the same twice") << QStringList{u"--fresh"_s, u"--restore-sessions=false"_s} << std::optional(false);
    }
    void readsWhetherToRestore()
    {
        QFETCH(QStringList, arguments);
        QString error;
        const auto options = readStartupOptions(QStringList{u"muxora"_s} + arguments, {}, &error);
        QVERIFY2(options, qPrintable(error));
        QTEST(options->restore, "restore");
    }

    void refusesWhatItCannotUnderstand_data()
    {
        QTest::addColumn<QStringList>("arguments");
        QTest::newRow("contradiction") << QStringList{u"--restore"_s, u"--fresh"_s};
        QTest::newRow("contradicting values") << QStringList{u"--restore-sessions=true"_s, u"--restore-sessions=false"_s};
        QTest::newRow("no such value") << QStringList{u"--restore-sessions"_s, u"yes"_s};
        QTest::newRow("value missing") << QStringList{u"--ssh"_s};
        QTest::newRow("unknown") << QStringList{u"--nothing"_s};
        QTest::newRow("without an option") << QStringList{u"web"_s};
        QTest::newRow("no such directory") << QStringList{u"-d"_s, u"missing"_s};
        QTest::newRow("empty directory for ssh") << QStringList{u"--ssh"_s, u"prod"_s, u"-d"_s, QString()};
    }
    void refusesWhatItCannotUnderstand()
    {
        QFETCH(QStringList, arguments);
        QTemporaryDir directory;
        QString error;
        QVERIFY(!readStartupOptions(QStringList{u"muxora"_s} + arguments, directory.path(), &error));
        QVERIFY(!error.isEmpty());
    }
};

QTEST_GUILESS_MAIN(StartupOptionsTest)
#include "startup_options_test.moc"
