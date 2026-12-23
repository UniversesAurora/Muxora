// SPDX-License-Identifier: MIT
#include "platform/windows/system_probe.hpp"
#include "terminal/profiles/shell_paths.hpp"

#include <QHash>
#include <QProcess>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

class FakeSystem final : public SystemProbe {
public:
    QString environment(const QString& name) const override { return QHash<QString, QString>{{u"COMPUTERNAME"_s, u"BOX"_s}, {u"TEMP"_s, u"C:\\Temp"_s}}.value(name); }
    QString registryText(Root, const QString& key, const QString& value) const override
    {
        if (value == u"DefaultDistribution")
            return u"{1}"_s;
        return key.endsWith(u"\\{1}"_s) ? u"Debian"_s : QString();
    }
};

const auto cmd = u"\"C:\\Windows\\System32\\cmd.exe\""_s;
const auto wsl = u"\"C:\\Windows\\System32\\wsl.exe\" -d \"My Linux\" --cd ~"_s;
const auto git = u"\"C:\\Program Files\\Git\\bin\\bash.exe\" -i -l"_s;

} // namespace

class ShellPathsTest : public QObject {
    Q_OBJECT

private slots:
    void namesDirectoriesAsWindows_data()
    {
        QTest::addColumn<QString>("shell");
        QTest::addColumn<QString>("reported");
        QTest::addColumn<QString>("directory");
        QTest::newRow("path") << cmd << u"C:\\a b\\\u4e2d"_s << u"C:\\a b\\\u4e2d"_s;
        QTest::newRow("quoted") << cmd << u"\"D:\\work\""_s << u"D:\\work"_s;
        QTest::newRow("url") << cmd << u"file://box/C:/a%20b/%E4%B8%AD"_s << u"C:\\a b\\\u4e2d"_s;
        QTest::newRow("url without a host") << cmd << u"file:///C:/"_s << u"C:\\"_s;
        QTest::newRow("unix path elsewhere") << cmd << u"/home/u"_s << QString();
        QTest::newRow("another computer") << wsl << u"file://server/home/u"_s << QString();
        QTest::newRow("wsl") << wsl << u"file://BOX/home/u%25x"_s << u"\\\\wsl.localhost\\My Linux\\home\\u%x"_s;
        QTest::newRow("wsl root") << wsl << u"file://localhost/"_s << u"\\\\wsl.localhost\\My Linux\\"_s;
        QTest::newRow("wsl drive") << wsl << u"/mnt/c/a"_s << u"C:\\a"_s;
        QTest::newRow("wsl whole drive") << wsl << u"/mnt/d"_s << u"D:\\"_s;
        QTest::newRow("wsl not a drive") << wsl << u"/mnt/data/a"_s << u"\\\\wsl.localhost\\My Linux\\mnt\\data\\a"_s;
        QTest::newRow("wsl as windows") << wsl << u"\\\\wsl.localhost\\My Linux\\srv"_s << u"\\\\wsl.localhost\\My Linux\\srv"_s;
        QTest::newRow("wsl backslash") << wsl << u"/home/a\\b"_s << QString();
        QTest::newRow("wsl, long option") << u"wsl.exe --user u --distribution Arch"_s << u"/srv"_s << u"\\\\wsl.localhost\\Arch\\srv"_s;
        QTest::newRow("wsl by id") << u"wsl.exe --distribution-id {1}"_s << u"/srv"_s << u"\\\\wsl.localhost\\Debian\\srv"_s;
        QTest::newRow("wsl command with options") << u"wsl.exe -- ssh -d x"_s << u"/srv"_s << u"\\\\wsl.localhost\\Debian\\srv"_s;
        QTest::newRow("default wsl") << u"wsl.exe"_s << u"/srv"_s << u"\\\\wsl.localhost\\Debian\\srv"_s;
        QTest::newRow("git drive") << git << u"/c/Users/u"_s << u"C:\\Users\\u"_s;
        QTest::newRow("git own") << git << u"/etc"_s << u"C:\\Program Files\\Git\\etc"_s;
        QTest::newRow("git usr") << u"C:/Git/usr/bin/bash.exe"_s << u"/etc"_s << u"C:\\Git\\etc"_s;
        QTest::newRow("git temporary") << git << u"/tmp/a"_s << u"C:\\Temp\\a"_s;
        // Opening it would log in to that server.
        QTest::newRow("share") << cmd << u"\\\\server\\share"_s << QString();
        QTest::newRow("share as url") << wsl << u"file:////server/share"_s << QString();
        QTest::newRow("share by slashes") << git << u"//server/share"_s << QString();
        QTest::newRow("control character") << cmd << u"C:\\a\nb"_s << QString();
        QTest::newRow("stream") << cmd << u"C:\\a:b"_s << QString();
        QTest::newRow("relative") << cmd << u"work"_s << QString();
        QTest::newRow("empty") << cmd << QString() << QString();
        QTest::newRow("empty url") << cmd << u"file://"_s << QString();
    }
    void namesDirectoriesAsWindows()
    {
        QFETCH(QString, shell);
        QFETCH(QString, reported);
        QTEST(ShellPaths(shell, FakeSystem()).toWindows(reported), "directory");
    }

    void keepsTheUserOfWsl()
    {
        const auto target = [](const QString& command) { return wslTarget(QProcess::splitCommand(command).sliced(1)); };
        QCOMPARE(target(u"wsl.exe --cd ~ -u root --distribution Arch"_s),
                 (QStringList{u"-u"_s, u"root"_s, u"--distribution"_s, u"Arch"_s}));
        QCOMPARE(target(u"wsl.exe ~ -d Arch --exec sh -u x"_s), (QStringList{u"-d"_s, u"Arch"_s}));
        QCOMPARE(target(u"wsl.exe"_s), QStringList());
    }

    void startsWslInADirectory()
    {
        const ShellPaths paths(wsl, FakeSystem());
        QVERIFY(!paths.followsWorkingDirectory());
        const QString command = paths.startingIn(u"WHERE"_s);
        QVERIFY(command.startsWith(wsl + u" --exec sh -c "_s));
        QCOMPARE(QProcess::splitCommand(command).size(), 9); // The script is one argument.
        QVERIFY(command.contains(u"$WHERE"_s));
        // Whoever wrote another command knows where it is to start.
        QCOMPARE(ShellPaths(u"wsl.exe -- top"_s, FakeSystem()).startingIn(u"WHERE"_s), u"wsl.exe -- top"_s);
        QVERIFY(ShellPaths(cmd, FakeSystem()).followsWorkingDirectory());
    }
};

QTEST_GUILESS_MAIN(ShellPathsTest)
#include "shell_paths_test.moc"
