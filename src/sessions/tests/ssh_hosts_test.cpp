// SPDX-License-Identifier: MIT
#include "sessions/ssh_hosts.hpp"

#include <QDir>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace Qt::StringLiterals;
using namespace muxora;

class SshHostsTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
    }

    void findsHosts_data()
    {
        QTest::addColumn<QByteArray>("config");
        QTest::addColumn<QStringList>("hosts");
        QTest::newRow("several names") << QByteArray("Host dev build\n  HostName 10.0.0.1\n") << QStringList{u"dev"_s, u"build"_s};
        QTest::newRow("patterns") << QByteArray("Host *\nHost *.example.com web?\nHost !bad good\n") << QStringList{u"good"_s};
        QTest::newRow("named twice") << QByteArray("Host a\nHost b\nHost a\n") << QStringList{u"a"_s, u"b"_s};
        QTest::newRow("spelling") << QByteArray("  HOST = one\r\nhost=two\r\nHost \"with blank\" # Host three\r\n#Host four\r\n")
                                  << QStringList{u"one"_s, u"two"_s, u"with blank"_s};
        QTest::newRow("byte order mark") << QByteArray("\xef\xbb\xbfHost a\n") << QStringList{u"a"_s};
        QTest::newRow("other keywords") << QByteArray("HostName a\nHostKeyAlias b\nHost\n") << QStringList();
        QTest::newRow("no newline at the end") << QByteArray("Host a") << QStringList{u"a"_s};
    }
    void findsHosts()
    {
        QFETCH(QByteArray, config);
        write(u"config"_s, config);
        QTEST(SshConfigIndex::read(path(u"config"_s)).hosts, "hosts");
    }

    void followsIncludes()
    {
        QVERIFY(QDir(directory_->path()).mkpath(u"conf.d/deep"_s));
        write(u"config"_s, "Include conf.d/*.conf missing\nHost last\n");
        write(u"conf.d/2.conf"_s, "Host second\n");
        // Relative to the first file, not to this one.
        write(u"conf.d/1.conf"_s, "Host first\nInclude conf.d/deep/x\n");
        write(u"conf.d/other"_s, "Host no\n");
        write(u"conf.d/deep/x"_s, "Host deep\nInclude config\n");
        const auto index = SshConfigIndex::read(path(u"config"_s));
        const QStringList expected{u"first"_s, u"deep"_s, u"second"_s, u"last"_s};
        QCOMPARE(QSet<QString>(index.hosts.begin(), index.hosts.end()), QSet<QString>(expected.begin(), expected.end()));
        QCOMPARE(index.hosts.size(), expected.size());
        QVERIFY(index.files.contains(path(u"missing"_s)));
    }

    // Each on the way to the other, more ways than could ever be gone.
    void readsEachFileOnce()
    {
        QByteArray all;
        for (int i = 0; i < 30; ++i)
            all += "Include ../" + QFileInfo(directory_->path()).fileName().toUtf8() + "/f" + QByteArray::number(i) + "\n";
        for (int i = 0; i < 30; ++i)
            write(u"f%1"_s.arg(i), "Host h" + QByteArray::number(i) + "\n" + all);
        const auto index = SshConfigIndex::read(path(u"f0"_s));
        QCOMPARE(index.hosts.size(), 30);
        QCOMPARE(index.files.size(), 30);
    }

    // Those that the user has anyway, as sessions.
    void leavesOutTheHostsOfOneFile()
    {
        write(u"config"_s, "Include managed\nHost box both\n");
        write(u"managed"_s, "Host dev\nHost both\n");
        QCOMPARE(SshConfigIndex::read(path(u"config"_s), path(u"managed"_s)).hosts, (QStringList{u"both"_s, u"box"_s}));
    }

    // A command in the configuration would leave a file behind.
    void runsNothing()
    {
        write(u"config"_s, "Match exec \"cmd /c echo x > " + path(u"ran"_s).toUtf8() + "\"\nHost a\n");
        QCOMPARE(SshConfigIndex::read(path(u"config"_s)).hosts, QStringList{u"a"_s});
        QVERIFY(!QFile::exists(path(u"ran"_s)));
    }

    void noticesChanges()
    {
        SshHosts hosts(path(u"config"_s));
        QSignalSpy changed(&hosts, &SshHosts::changed);
        QVERIFY(hosts.names().isEmpty());
        write(u"config"_s, "Host a\nInclude more\n");
        QTRY_COMPARE(hosts.names(), QStringList{u"a"_s});
        write(u"more"_s, "Host b\n");
        QTRY_COMPARE(hosts.names(), (QStringList{u"a"_s, u"b"_s}));
        // As editors save: a new file takes the place of the old one, twice.
        for (const char* name : {"c", "d"}) {
            write(u"new"_s, QByteArray("Host ") + name + "\n");
            QVERIFY(QFile::remove(path(u"config"_s)));
            QVERIFY(QFile::rename(path(u"new"_s), path(u"config"_s)));
            QTRY_COMPARE(hosts.names(), QStringList{QString::fromLatin1(name)});
        }
        changed.clear();
        write(u"config"_s, "Host d\n  Port 1\n");
        QTest::qWait(400);
        QCOMPARE(changed.size(), 0);
    }

    void noticesItsFirstDirectory()
    {
        SshHosts hosts(path(u"home/.ssh/config"_s));
        QVERIFY(QDir().mkpath(path(u"home"_s)));
        // Time for the change to be taken in, so that the next step is seen by itself.
        QTest::qWait(400);
        QVERIFY(QDir().mkpath(path(u"home/.ssh"_s)));
        QTest::qWait(400);
        write(u"home/.ssh/config"_s, "Host a\n");
        QTRY_COMPARE(hosts.names(), QStringList{u"a"_s});
    }

#ifdef Q_OS_WIN
    // Another program has the file for itself for a while.
    void saysWhatCannotBeRead()
    {
        write(u"config"_s, "Host a\nInclude more\n");
        write(u"more"_s, "Host b\n");
        SshHosts hosts(path(u"config"_s));
        QCOMPARE(hosts.names(), (QStringList{u"a"_s, u"b"_s}));
        QVERIFY(hosts.unreadable().isEmpty());
        const HANDLE held = CreateFileW(reinterpret_cast<LPCWSTR>(path(u"more"_s).utf16()), GENERIC_READ, 0, nullptr,
                                        OPEN_EXISTING, 0, nullptr);
        QVERIFY(held != INVALID_HANDLE_VALUE);
        const auto release = qScopeGuard([held] { CloseHandle(held); });
        write(u"config"_s, "Host c\nInclude more\n");
        QTRY_COMPARE(hosts.unreadable(), QStringList{path(u"more"_s)});
        // What the file had is unknown, so nothing is taken away.
        QCOMPARE(hosts.names(), (QStringList{u"c"_s, u"a"_s, u"b"_s}));
    }
    void readsAgainOnceItCan()
    {
        write(u"config"_s, "Host a\n");
        HANDLE held = CreateFileW(reinterpret_cast<LPCWSTR>(path(u"config"_s).utf16()), GENERIC_READ, 0, nullptr,
                                  OPEN_EXISTING, 0, nullptr);
        QVERIFY(held != INVALID_HANDLE_VALUE);
        SshHosts hosts(path(u"config"_s));
        const bool blamed = hosts.unreadable() == QStringList{path(u"config"_s)};
        CloseHandle(held);
        QVERIFY(blamed);
        QTRY_COMPARE(hosts.names(), QStringList{u"a"_s});
        QVERIFY(hosts.unreadable().isEmpty());
    }
#endif

private:
    QString path(const QString& name) const { return directory_->filePath(name); }
    void write(const QString& name, const QByteArray& text)
    {
        QFile file(path(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(text);
    }

    std::unique_ptr<QTemporaryDir> directory_;
};

QTEST_GUILESS_MAIN(SshHostsTest)
#include "ssh_hosts_test.moc"
