// SPDX-License-Identifier: MIT
#include "terminal/connection_icons.hpp"

#include <QDir>
#include <QSet>
#include <QTest>
#include <QUrl>

using namespace Qt::StringLiterals;
using namespace muxora::connection_icons;

class ConnectionIconsTest final : public QObject {
    Q_OBJECT

private slots:
    void mapsWslDistributionNamesToOsIds_data()
    {
        QTest::addColumn<QString>("distribution");
        QTest::addColumn<QString>("expected");
        QTest::newRow("Ubuntu versioned") << u"Ubuntu-24.04"_s << u"ubuntu"_s;
        QTest::newRow("Ubuntu compact") << u"Ubuntu24.04"_s << u"ubuntu"_s;
        QTest::newRow("Ubuntu plain") << u"Ubuntu"_s << u"ubuntu"_s;
        QTest::newRow("Kubuntu") << u"Kubuntu-24.04"_s << u"kubuntu"_s;
        QTest::newRow("Debian") << u"Debian"_s << u"debian"_s;
        QTest::newRow("Linux Mint") << u"LinuxMint-22"_s << u"linuxmint"_s;
        QTest::newRow("Arch") << u"Arch"_s << u"arch"_s;
        QTest::newRow("ArchLinux") << u"ArchLinux"_s << u"arch"_s;
        QTest::newRow("FedoraLinux") << u"FedoraLinux-42"_s << u"fedora"_s;
        QTest::newRow("Alpine") << u"Alpine-3.20"_s << u"alpine"_s;
        QTest::newRow("openSUSE Tumbleweed") << u"openSUSE-Tumbleweed"_s << u"opensuse"_s;
        QTest::newRow("SUSE Enterprise") << u"SUSE-Linux-Enterprise-15-SP6"_s << u"opensuse"_s;
        QTest::newRow("Kali") << u"kali-linux"_s << u"kali"_s;
        QTest::newRow("Rocky") << u"RockyLinux-9"_s << u"rocky"_s;
        QTest::newRow("AlmaLinux") << u"AlmaLinux-9"_s << u"almalinux"_s;
        QTest::newRow("Docker user distro") << u"docker-desktop-mine"_s << u"linux"_s;
        QTest::newRow("Word boundary") << u"archivist"_s << u"linux"_s;
        QTest::newRow("Unknown distro") << u"MyCustomDistro"_s << u"linux"_s;
        QTest::newRow("Empty") << QString() << u"linux"_s;
    }

    void mapsWslDistributionNamesToOsIds()
    {
        QFETCH(QString, distribution);
        QFETCH(QString, expected);
        QCOMPARE(wslOsId(distribution), expected);
    }

    void encodesAndDecodesProgramPaths_data()
    {
        QTest::addColumn<QString>("path");
        QTest::newRow("plain") << u"C:\\Windows\\System32\\cmd.exe"_s;
        QTest::newRow("spaces") << u"C:\\Program Files\\PowerShell\\7\\pwsh.exe"_s;
        QTest::newRow("unicode") << u"D:\\工具\\终端\\my shell.exe"_s;
        QTest::newRow("percent") << u"C:\\Users\\100% Real\\a%20b\\tool.exe"_s;
        QTest::newRow("url punctuation") << u"C:\\dir#1\\a?b&c=d\\app.exe"_s;
    }

    void encodesAndDecodesProgramPaths()
    {
        QFETCH(QString, path);
        const QString encoded = programIcon(path);
        QVERIFY(encoded.startsWith(u"program/"_s));
        QCOMPARE(programIconPath(encoded), path);
    }

    void refusesNonProgramInputs()
    {
        QCOMPARE(programIcon({}), QString());
        QCOMPARE(programIcon(u"   "_s), QString());
        QCOMPARE(programIconPath({}), QString());
        QCOMPARE(programIconPath(u"os/ubuntu"_s), QString());
        QCOMPARE(programIconPath(u"terminal"_s), QString());
    }

    void offersOnlyIconsThatThereAre()
    {
        QCOMPARE(osSymbol(u"debian"_s, u"server"_s), u"os/debian"_s);
        QCOMPARE(osSymbol(u"synology"_s, u"server"_s), u"server"_s);

        QSet<QString> seen;
        const auto systems = osEntries();
        QVERIFY(!systems.isEmpty());
        for (const Entry& entry : systems) {
            QVERIFY(entry.id.startsWith(u"os/"_s));
            QVERIFY(!entry.label.isEmpty());
            QVERIFY(!seen.contains(entry.id));
            seen.insert(entry.id);
            QCOMPARE(resolveSymbol(entry.id, u"server"_s), entry.id);
        }
        const auto common = commonEntries();
        QVERIFY(!common.isEmpty());
        for (const Entry& entry : common) {
            QVERIFY(!entry.id.isEmpty() && !entry.label.isEmpty());
            QVERIFY(!seen.contains(entry.id));
            seen.insert(entry.id);
            QCOMPARE(resolveSymbol(entry.id, u"server"_s), entry.id);
        }
    }

    void resolvesStoredIconsAndRefusesUnsafeValues()
    {
        const QString program = QDir::toNativeSeparators(QDir::rootPath() + u"Program Files/PowerShell/7/pwsh.exe"_s);
        const QString resolvedProgram = resolveSymbol(programIcon(program), u"terminal"_s);
        QVERIFY(resolvedProgram.startsWith(u"image://file-icons/file/"_s));
        QCOMPARE(QUrl::fromPercentEncoding(resolvedProgram.sliced(24).toUtf8()), program);

        QCOMPARE(resolveSymbol(u"os/ubuntu"_s, u"terminal"_s), u"os/ubuntu"_s);
        QCOMPARE(resolveSymbol(u"os/synology"_s, u"server"_s), u"server"_s);
        QCOMPARE(resolveSymbol(u"rocket"_s, u"terminal"_s), u"rocket"_s);

        const QString picture = QDir::rootPath() + u"icons/box.png"_s;
        const QString resolvedPicture = resolveSymbol(picture, u"server"_s);
        QVERIFY(resolvedPicture.startsWith(u"file:///"_s));
        QCOMPARE(QUrl(resolvedPicture).toLocalFile(), picture);

        for (const QString& unsafe : {QString(), u"https://example.com/a.png"_s, u"http://example.com/a.png"_s,
                                      u"file://other/share/a.png"_s, u"\\\\server\\share\\a.png"_s,
                                      u"//server/share/a.png"_s, u"relative/icon.png"_s,
                                      programIcon(u"\\\\server\\share\\a.exe"_s), programIcon(u"relative/a.exe"_s),
                                      u"bad/name"_s})
            QCOMPARE(resolveSymbol(unsafe, u"terminal"_s), u"terminal"_s);
    }
};

QTEST_GUILESS_MAIN(ConnectionIconsTest)
#include "connection_icons_test.moc"
