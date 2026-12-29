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
    bool fileExists(const QString& path) const override
    {
        return path.compare(u"C:/cygwin64/bin/cygwin1.dll"_s, Qt::CaseInsensitive) == 0;
    }
};

const auto cmd = u"\"C:\\Windows\\System32\\cmd.exe\""_s;
const auto pwsh = u"\"C:\\Program Files\\PowerShell\\7\\pwsh.exe\" -NoLogo"_s;
const auto wsl = u"\"C:\\Windows\\System32\\wsl.exe\" -d My-Linux --cd ~"_s;
const auto git = u"\"C:\\Program Files\\Git\\bin\\bash.exe\" -i -l"_s;
const auto msys2 = u"\"C:\\msys64\\usr\\bin\\bash.exe\" --login -i"_s;
const auto cygwin = u"\"C:\\cygwin64\\bin\\bash.exe\" --login -i"_s;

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
        QTest::newRow("wsl") << wsl << u"file://BOX/home/u%25x"_s << u"\\\\wsl.localhost\\My-Linux\\home\\u%x"_s;
        QTest::newRow("wsl root") << wsl << u"file://localhost/"_s << u"\\\\wsl.localhost\\My-Linux\\"_s;
        QTest::newRow("wsl drive") << wsl << u"/mnt/c/a"_s << u"C:\\a"_s;
        QTest::newRow("wsl whole drive") << wsl << u"/mnt/d"_s << u"D:\\"_s;
        QTest::newRow("wsl not a drive") << wsl << u"/mnt/data/a"_s << u"\\\\wsl.localhost\\My-Linux\\mnt\\data\\a"_s;
        QTest::newRow("wsl as windows") << wsl << u"\\\\wsl.localhost\\My-Linux\\srv"_s << u"\\\\wsl.localhost\\My-Linux\\srv"_s;
        QTest::newRow("wsl names that Windows cannot have") << wsl << u"/home/a\\b:c"_s << u"\\\\wsl.localhost\\My-Linux\\home\\a\uf05cb\uf03ac"_s;
        QTest::newRow("wsl, long option") << u"wsl.exe --user u --distribution Arch"_s << u"/srv"_s << u"\\\\wsl.localhost\\Arch\\srv"_s;
        QTest::newRow("wsl by id") << u"wsl.exe --distribution-id {1}"_s << u"/srv"_s << u"\\\\wsl.localhost\\Debian\\srv"_s;
        QTest::newRow("wsl command with options") << u"wsl.exe -- ssh -d x"_s << u"/srv"_s << u"\\\\wsl.localhost\\Debian\\srv"_s;
        QTest::newRow("default wsl") << u"wsl.exe"_s << u"/srv"_s << u"\\\\wsl.localhost\\Debian\\srv"_s;
        QTest::newRow("git drive") << git << u"/c/Users/u"_s << u"C:\\Users\\u"_s;
        QTest::newRow("git own") << git << u"/etc"_s << u"C:\\Program Files\\Git\\etc"_s;
        QTest::newRow("git usr") << u"C:/Git/usr/bin/bash.exe"_s << u"/etc"_s << u"C:\\Git\\etc"_s;
        QTest::newRow("git temporary") << git << u"/tmp/a"_s << u"C:\\Temp\\a"_s;
        QTest::newRow("cygwin drive") << cygwin << u"/cygdrive/c/Users/u"_s << u"C:\\Users\\u"_s;
        QTest::newRow("cygwin whole drive") << cygwin << u"/cygdrive/d"_s << u"D:\\"_s;
        QTest::newRow("cygwin own") << cygwin << u"/home/u"_s << u"C:\\cygwin64\\home\\u"_s;
        QTest::newRow("cygwin temporary") << cygwin << u"/tmp/a"_s << u"C:\\cygwin64\\tmp\\a"_s;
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

    void knowsWhetherWslRunsACommand()
    {
        const auto hasCommand = [](const QString& command) {
            return WslArguments(QProcess::splitCommand(command).sliced(1)).hasCommand;
        };
        QVERIFY(!hasCommand(u"wsl.exe"_s));
        QVERIFY(!hasCommand(u"wsl.exe ~ -d Arch"_s));
        QVERIFY(!hasCommand(u"wsl.exe --cd ~ -u root --distribution Arch"_s));
        QVERIFY(hasCommand(u"wsl.exe -d Arch --exec sh -u x"_s));
        QVERIFY(hasCommand(u"wsl.exe -- top"_s));
        QVERIFY(hasCommand(u"wsl.exe -d Arch top"_s));
        QVERIFY(!ShellPaths(wsl, FakeSystem()).followsWorkingDirectory());
        QVERIFY(ShellPaths(cmd, FakeSystem()).followsWorkingDirectory());
    }

    void formatsDroppedPathsByShell_data()
    {
        QTest::addColumn<QString>("shell");
        QTest::addColumn<QStringList>("paths");
        QTest::addColumn<QString>("expected");

        QTest::newRow("pwsh plain") << pwsh << QStringList{u"C:/work/file.txt"_s} << u"C:\\work\\file.txt"_s;
        QTest::newRow("pwsh spaces and quotes")
            << pwsh << QStringList{u"C:/My Docs/it's $1.txt"_s, u"D:/a.log"_s}
            << u"'C:\\My Docs\\it''s $1.txt' D:\\a.log"_s;
        QTest::newRow("cmd plain") << cmd << QStringList{u"C:/work/file.txt"_s} << u"C:\\work\\file.txt"_s;
        QTest::newRow("cmd spaces and ampersand")
            << cmd << QStringList{u"C:/Program Files/a&b.txt"_s, u"D:/plain.txt"_s}
            << u"\"C:\\Program Files\\a&b.txt\" D:\\plain.txt"_s;
        QTest::newRow("git bash")
            << git << QStringList{u"C:/work/a.txt"_s, u"D:/My Docs/it's.txt"_s}
            << u"/c/work/a.txt '/d/My Docs/it'\\''s.txt'"_s;
        QTest::newRow("msys2")
            << msys2 << QStringList{u"C:\\Users\\Alice Smith\\doc.md"_s}
            << u"'/c/Users/Alice Smith/doc.md'"_s;
        QTest::newRow("git bash unc")
            << git << QStringList{u"\\\\server\\share\\my file.txt"_s}
            << u"'//server/share/my file.txt'"_s;
        QTest::newRow("cygwin")
            << cygwin << QStringList{u"C:/work/a.txt"_s, u"D:/a b/c.txt"_s}
            << u"/cygdrive/c/work/a.txt '/cygdrive/d/a b/c.txt'"_s;
        QTest::newRow("wsl drives")
            << wsl << QStringList{u"C:/work/a.txt"_s, u"D:/My Docs/b.txt"_s}
            << u"/mnt/c/work/a.txt '/mnt/d/My Docs/b.txt'"_s;
        QTest::newRow("wsl own share")
            << wsl << QStringList{u"\\\\wsl.localhost\\My-Linux\\home\\u\\a b.txt"_s,
                                  u"\\\\wsl$\\my-linux\\etc\\hosts"_s,
                                  u"\\\\wsl.localhost\\My-Linux"_s}
            << u"'/home/u/a b.txt' /etc/hosts /"_s;
        QTest::newRow("wsl private range")
            << wsl << QStringList{u"\\\\wsl.localhost\\My-Linux\\home\\a\uf03ab"_s}
            << u"/home/a:b"_s;
        QTest::newRow("wsl other distro stays unc")
            << wsl << QStringList{u"\\\\wsl.localhost\\Other\\etc\\hosts"_s}
            << u"//wsl.localhost/Other/etc/hosts"_s;
        QTest::newRow("pwsh unicode smart single quotes")
            << pwsh << QStringList{u"C:/work/\u2018a\u2019\u201Ab\u201Bc.txt"_s}
            << u"'C:\\work\\\u2018\u2018a\u2019\u2019\u201A\u201Ab\u201B\u201Bc.txt'"_s;
        QTest::newRow("pwsh unicode smart double quotes")
            << pwsh << QStringList{u"C:/work/\u201Ca\u201D\u201Eb.txt"_s}
            << u"'C:\\work\\\u201Ca\u201D\u201Eb.txt'"_s;
        QTest::newRow("control character rejects entire drop")
            << pwsh << QStringList{u"C:/work/good.txt"_s, u"C:/work/bad\x03.txt"_s}
            << QString();
    }

    void formatsDroppedPathsByShell()
    {
        QFETCH(QString, shell);
        QFETCH(QStringList, paths);
        QTEST(ShellPaths(shell, FakeSystem()).formatDroppedPaths(paths), "expected");
    }
};

QTEST_GUILESS_MAIN(ShellPathsTest)
#include "shell_paths_test.moc"
