// SPDX-License-Identifier: MIT
#include "terminal/profiles/profile_catalog.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

const TerminalProfile shell{u"cmd"_s, u"cmd"_s, u"\"C:\\Windows\\System32\\cmd.exe\""_s};
const TerminalProfile other{u"pwsh"_s, u"PowerShell"_s, u"\"C:\\pwsh.exe\" -NoLogo"_s};

} // namespace

class ProfileCatalogTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
    }

    void takesTheProfilesOfWindowsTerminal()
    {
        write(u"wt.json"_s, "{\n"
              "// As Windows Terminal writes it.\n"
              "'profiles': {\n"
              "'defaults': {'startingDirectory': '~/work', 'environment': {'A': '1', 'B': '2'}},\n"
              "'list': [\n"
              "{'guid': '{1}', 'name': 'Tool', 'commandline': '%SystemRoot%\\\\tool.exe', 'environment': {'B': null}},\n"
              "{'guid': '{2}', 'name': 'Hidden', 'commandline': 'x', 'hidden': true},\n"
              "{'guid': '{3}', 'name': 'Found by itself', 'source': 'Windows.Terminal.Wsl'},\n"
              "{'guid': '{4}', 'name': 'Administrator', 'commandline': 'x', 'elevate': true},\n"
              "{'guid': '{5}', 'commandline': '%NoSuchVariable%', 'startingDirectory': 'C:\\\\'},\n"
              "]\n"
              "}\n"
              "}\n");
        const ProfileCatalog catalog({{shell}, {path(u"wt.json"_s), path(u"missing.json"_s)}, {}, {}});
        QCOMPARE(catalog.problem(), QString());
        QCOMPARE(ids(catalog), (QStringList{u"cmd"_s, u"windows-terminal:{1}"_s, u"windows-terminal:{5}"_s}));
        const TerminalProfile& tool = catalog.profiles().at(1);
        QCOMPARE(tool.name, u"Tool"_s);
        QCOMPARE(tool.commandLine, qEnvironmentVariable("SystemRoot") + u"\\tool.exe"_s);
        QCOMPARE(tool.directory, QDir::homePath() + u"/work"_s);
        QCOMPARE(tool.environment, (QMap<QString, QString>{{u"A"_s, u"1"_s}, {u"B"_s, QString()}}));
        QCOMPARE(catalog.profiles().at(2).commandLine, u"%NoSuchVariable%"_s);
        QCOMPARE(catalog.profiles().at(2).directory, u"C:\\"_s);
    }

    void showsTheSameProgramOnce()
    {
        write(u"wt.json"_s, "{'profiles': [{'guid': '{1}', 'name': 'Mine', 'commandline': 'c:/WINDOWS/System32/cmd.exe'}]}");
        write(u"terminals/elsewhere.json"_s, "{'commandLine': 'C:\\\\pwsh.exe', 'startingDirectory': 'C:\\\\'}");
        const ProfileCatalog catalog({{shell, other}, {path(u"wt.json"_s)}, directory_->path(), {}});
        QCOMPARE(catalog.profiles().first().source, TerminalProfile::Source::Detected);
        // In the old place. One that starts elsewhere is not the same.
        QCOMPARE(ids(catalog), (QStringList{u"windows-terminal:{1}"_s, u"pwsh"_s, u"own:elsewhere"_s}));
        QCOMPARE(catalog.profiles().last().name, u"elsewhere"_s);
        QVERIFY(catalog.find(u"cmd"_s)); // A saved tab may have it.
    }

    void tellsArgumentsApart()
    {
        write(u"terminals/slash.json"_s, "{'commandLine': 'C:/PWSH.exe -NoLogo -Command a/b'}");
        write(u"terminals/backslash.json"_s, "{'commandLine': 'C:/pwsh.exe -Command a\\\\b'}");
        write(u"terminals/capital.json"_s, "{'commandLine': 'C:/pwsh.exe -Command A/b'}");
        write(u"terminals/spaces.json"_s, "{'commandLine': 'C:/pwsh.exe -Command a/b  c'}");
        write(u"terminals/space.json"_s, "{'commandLine': 'C:/pwsh.exe -Command a/b c'}");
        write(u"terminals/one.json"_s, "{'commandLine': 'C:/pwsh.exe -Command \\'a/b c\\''}");
        write(u"terminals/same.json"_s, "{'commandLine': 'c:\\\\pwsh.exe -Command a/b'}");
        const ProfileCatalog catalog({{}, {}, directory_->path(), {}});
        QCOMPARE(catalog.profiles().size(), 6);
    }

    void obeysChangesToOthers()
    {
        write(u"terminal-profile-overrides.json"_s, "{'cmd': {'hidden': true}, 'pwsh': {'name': 'Work'}, 'gone': {'name': 'x'}}");
        const ProfileCatalog catalog({{shell, other}, {}, directory_->path(), {}});
        QCOMPARE(ids(catalog), QStringList{u"pwsh"_s});
        QCOMPARE(catalog.profiles().first().name, u"Work"_s);
        QCOMPARE(catalog.preferred()->id, u"pwsh"_s);
        QVERIFY(catalog.find(u"cmd"_s));
    }

    void forgetsChangesToMissingProfiles()
    {
        const QByteArray before = "{\n  // Mine\n  'cmd': {'name': 'x'},\n  'gone': {'name': 'y'},\n  'windows-terminal:{1}': {'name': 'z'}\n}\n";
        write(u"terminal-profile-overrides.json"_s, before);
        write(u"terminals/broken.json"_s, "{");
        const auto overrides = [this] {
            QFile file(path(u"terminal-profile-overrides.json"_s));
            return file.open(QIODevice::ReadOnly) ? file.readAll().replace('"', '\'') : QByteArray();
        };
        // Not while something cannot be read.
        QVERIFY(!ProfileCatalog({{shell}, {}, directory_->path(), {}}).problem().isEmpty());
        QCOMPARE(overrides(), before);
        QVERIFY(QFile::remove(path(u"terminals/broken.json"_s)));
        // Windows Terminal is not asked here, so nothing is known about it.
        QCOMPARE(ProfileCatalog({{shell}, {}, directory_->path(), {}}).problem(), QString());
        QVERIFY(!overrides().contains("gone"));
        QVERIFY(overrides().contains("// Mine"));
        QVERIFY(overrides().contains("windows-terminal"));
        QCOMPARE(ProfileCatalog({{shell}, {path(u"wt.json"_s)}, directory_->path(), {}}).profiles().first().name, u"x"_s);
        QVERIFY(!overrides().contains("windows-terminal"));
    }

    void keepsPendingAsyncOverridesUntilDetectionCompletes()
    {
        write(u"terminal-profile-overrides.json"_s,
              "{'vs-cmd:keep': {'name': 'My VS'}, 'vs-cmd:gone': {'name': 'Old VS'}, 'stale': {'name': 'x'}}\n");
        const auto overrides = [this] {
            QFile file(path(u"terminal-profile-overrides.json"_s));
            return file.open(QIODevice::ReadOnly) ? file.readAll().replace('"', '\'') : QByteArray();
        };
        ProfileCatalog catalog({{shell}, {}, directory_->path(), {}, {}, {u"vs-"_s}});
        // Stale non-pending overrides are removed, while pending vs-* overrides survive.
        QVERIFY(!overrides().contains("stale"));
        QVERIFY(overrides().contains("vs-cmd:keep"));
        QVERIFY(overrides().contains("vs-cmd:gone"));

        QSignalSpy changed(&catalog, &ProfileCatalog::changed);
        const TerminalProfile vs{u"vs-cmd:keep"_s, u"Developer Command Prompt for VS 2022"_s, u"cmd.exe /k VsDevCmd.bat"_s};
        catalog.setExtraDetected({vs});
        QCOMPARE(changed.count(), 1);
        QVERIFY(catalog.find(u"vs-cmd:keep"_s));
        QCOMPARE(catalog.find(u"vs-cmd:keep"_s)->name, u"My VS"_s);
        QVERIFY(overrides().contains("vs-cmd:keep"));
        QVERIFY(!overrides().contains("vs-cmd:gone"));
    }

    void keepsPendingOverridesWhenAsyncDetectionFails()
    {
        write(u"terminal-profile-overrides.json"_s,
              "{'vs-cmd:keep': {'name': 'My VS'}, 'stale': {'name': 'x'}}\n");
        const auto overrides = [this] {
            QFile file(path(u"terminal-profile-overrides.json"_s));
            return file.open(QIODevice::ReadOnly) ? file.readAll().replace('"', '\'') : QByteArray();
        };
        ProfileCatalog catalog({{shell}, {}, directory_->path(), {}, {}, {u"vs-"_s}});
        QVERIFY(catalog.isPending(u"vs-cmd:keep"_s));
        QVERIFY(!catalog.isPending(u"cmd"_s));

        QSignalSpy finished(&catalog, &ProfileCatalog::extraDetectionFinished);
        catalog.setExtraDetected({}, false);
        QCOMPARE(finished.count(), 1);
        QVERIFY(!catalog.isPending(u"vs-cmd:keep"_s));
        QVERIFY(overrides().contains("vs-cmd:keep"));
        QVERIFY(!overrides().contains("stale"));
    }

    void readsSettingsOfOneProfile()
    {
        write(u"terminals/mine.json"_s, "{'commandLine': 'x', 'settings': {'a': 1, 'b': 1}}");
        write(u"terminal-profile-overrides.json"_s, "{'cmd': {'settings': {'a': 2}}, 'own:mine': {'settings': {'b': 2}}}");
        ProfileCatalog catalog({{shell}, {}, directory_->path(), {}});
        QCOMPARE(catalog.find(u"cmd"_s)->settings, (QJsonObject{{u"a"_s, 2}}));
        QCOMPARE(catalog.find(u"own:mine"_s)->settings, (QJsonObject{{u"a"_s, 1}, {u"b"_s, 2}}));
        // A copy looks like what it was made from.
        TerminalProfile copy = *catalog.find(u"cmd"_s);
        copy.name = u"Copy"_s;
        QString error;
        QVERIFY2(catalog.add(copy, &error), qPrintable(error));
        QCOMPARE(catalog.find(u"own:copy"_s)->settings, copy.settings);
    }

    void prefersWhatWasChosen()
    {
        QCOMPARE(ProfileCatalog({{shell, other}, {}, {}, u"pwsh"_s}).preferred()->id, u"pwsh"_s);
        QCOMPARE(ProfileCatalog({{shell, other}, {}, {}, u"gone"_s}).preferred()->id, u"cmd"_s);
        QVERIFY(!ProfileCatalog({}).preferred());
    }

    void addsProfiles()
    {
        ProfileCatalog catalog({{shell}, {}, directory_->path(), {}});
        QString error;
        QVERIFY(catalog.add({{}, u"My: Tool"_s, u"tool.exe -x"_s, u"C:\\"_s, {{u"A"_s, u"1"_s}, {u"B"_s, {}}}}, &error));
        QVERIFY(catalog.add({{}, u"My: Tool"_s, u"tool.exe -y"_s}, &error));
        QCOMPARE(ids(catalog), (QStringList{u"cmd"_s, u"own:my-tool-2"_s, u"own:my-tool"_s}));
        const ProfileCatalog again({{shell}, {}, directory_->path(), {}});
        QCOMPARE(again.profiles(), catalog.profiles());
        QCOMPARE(again.find(u"own:my-tool"_s)->directory, u"C:\\"_s);
    }

    void followsChanges()
    {
        write(u"wt.json"_s, windowsTerminal("one"));
        ProfileCatalog catalog({{shell}, {path(u"wt.json"_s)}, directory_->path(), {}});
        QSignalSpy changed(&catalog, &ProfileCatalog::changed);
        write(u"wt.json"_s, windowsTerminal("two"));
        QTRY_COMPARE(catalog.profiles().last().name, u"two"_s);
        // The directory was not there before.
        write(u"terminals/mine.json"_s, "{'commandLine': 'mine.exe'}");
        QTRY_VERIFY(ids(catalog).contains(u"own:mine"_s));
        QVERIFY(QFile::remove(path(u"terminals/mine.json"_s)));
        QTRY_COMPARE(catalog.profiles().size(), 2);

        // Of a file that is not valid, what it had before stays.
        write(u"wt.json"_s, "{\n");
        QTRY_VERIFY(catalog.problem().contains(u"wt.json"_s));
        QCOMPARE(catalog.profiles().last().name, u"two"_s);
        write(u"wt.json"_s, windowsTerminal("three"));
        QTRY_COMPARE(catalog.profiles().last().name, u"three"_s);
        QCOMPARE(catalog.problem(), QString());
    }

    void neverWritesToWindowsTerminal()
    {
        write(u"wt.json"_s, windowsTerminal("one"));
        const QFileInfo before(path(u"wt.json"_s));
        const auto modified = before.lastModified();
        ProfileCatalog catalog({{shell}, {path(u"wt.json"_s)}, directory_->path(), {}});
        QString error;
        QVERIFY(catalog.add({{}, u"one"_s, u"x"_s}, &error));
        write(u"terminal-profile-overrides.json"_s, "{'windows-terminal:{1}': {'hidden': true}}");
        QTRY_VERIFY(!ids(catalog).contains(u"windows-terminal:{1}"_s));
        QCOMPARE(QFileInfo(path(u"wt.json"_s)).lastModified(), modified);
        QFile file(path(u"wt.json"_s));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), windowsTerminal("one").replace('\'', '"'));
    }

    void obeysTheOrderOfTheUser()
    {
        write(u"terminals/own.json"_s, "{'commandLine': 'own'}");
        ProfileCatalog catalog({{shell, other}, {}, directory_->path(), {}, {u"own:own"_s, u"gone"_s, u"pwsh"_s}});
        QCOMPARE(ids(catalog), (QStringList{u"own:own"_s, u"pwsh"_s, u"cmd"_s}));
        QCOMPARE(catalog.ordered(), 2);
        QCOMPARE(catalog.preferred()->id, u"own:own"_s);
        QSignalSpy changed(&catalog, &ProfileCatalog::changed);
        catalog.setOrder({});
        QCOMPARE(ids(catalog), (QStringList{u"cmd"_s, u"pwsh"_s, u"own:own"_s}));
        QCOMPARE(catalog.ordered(), 0);
        QCOMPARE(changed.count(), 1);
    }

    void groupsBySource()
    {
        write(u"wt.json"_s, windowsTerminal("one"));
        write(u"terminals/mine.json"_s, "{'commandLine': 'mine.exe'}");
        const ProfileCatalog catalog({{shell, other}, {path(u"wt.json"_s)}, directory_->path(), {}});
        QCOMPARE(ids(catalog), (QStringList{u"cmd"_s, u"pwsh"_s, u"own:mine"_s, u"windows-terminal:{1}"_s}));
    }

    void userIconOverridesAutomaticAndCanBeCleared()
    {
        TerminalProfile detectedCmd = shell;
        detectedCmd.defaultIcon = u"program/C%3A%5CWindows%5CSystem32%5Ccmd.exe"_s;
        TerminalProfile detectedWsl{u"wsl:{1}"_s, u"Ubuntu-24.04"_s, u"wsl.exe -d Ubuntu-24.04"_s};
        detectedWsl.defaultIcon = u"os/ubuntu"_s;
        write(u"wt.json"_s, "{\n"
              "'profiles': {'list': [\n"
              "  {'guid': '{same}', 'name': 'Cmd WT', 'commandline': 'C:\\\\Windows\\\\System32\\\\cmd.exe'},\n"
              "  {'guid': '{wt}', 'name': 'Custom WT', 'commandline': 'x.exe', 'icon': 'C:\\\\icons\\\\wt.png'},\n"
              "  {'guid': '{unc}', 'name': 'Unc WT', 'commandline': 'y.exe', 'icon': '\\\\\\\\server\\\\share\\\\x.png'}\n"
              "]}\n"
              "}\n");
        write(u"terminals/mine.json"_s, "{\n  // Keep my comment.\n  'commandLine': 'mine.exe'\n}\n");
        write(u"terminal-profile-overrides.json"_s, "{\n  // Keep override comment.\n  'wsl:{1}': {'name': 'Work Linux'}\n}\n");

        ProfileCatalog catalog({{detectedCmd, detectedWsl}, {path(u"wt.json"_s)}, directory_->path(), {}});
        QCOMPARE(catalog.find(u"windows-terminal:{same}"_s)->effectiveIcon(), detectedCmd.defaultIcon);
        QCOMPARE(catalog.find(u"windows-terminal:{wt}"_s)->effectiveIcon(), u"C:\\icons\\wt.png"_s);
        QCOMPARE(catalog.find(u"windows-terminal:{unc}"_s)->effectiveIcon(), QString());
        QCOMPARE(catalog.find(u"wsl:{1}"_s)->effectiveIcon(), u"os/ubuntu"_s);
        QCOMPARE(catalog.find(u"own:mine"_s)->effectiveIcon(), QString());

        QString error;
        QVERIFY2(catalog.setIcon(u"wsl:{1}"_s, u"os/debian"_s, &error), qPrintable(error));
        QVERIFY2(catalog.setIcon(u"own:mine"_s, u"rocket"_s, &error), qPrintable(error));
        QCOMPARE(catalog.find(u"wsl:{1}"_s)->effectiveIcon(), u"os/debian"_s);
        QCOMPARE(catalog.find(u"own:mine"_s)->effectiveIcon(), u"rocket"_s);

        const auto readText = [this](const QString& name) {
            QFile file(path(name));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QVERIFY(readText(u"terminal-profile-overrides.json"_s).contains("// Keep override comment."));
        QVERIFY(readText(u"terminals/mine.json"_s).contains("// Keep my comment."));

        const ProfileCatalog reopened({{detectedCmd, detectedWsl}, {path(u"wt.json"_s)}, directory_->path(), {}});
        QCOMPARE(reopened.find(u"wsl:{1}"_s)->effectiveIcon(), u"os/debian"_s);
        QCOMPARE(reopened.find(u"own:mine"_s)->effectiveIcon(), u"rocket"_s);

        QVERIFY2(catalog.setIcon(u"wsl:{1}"_s, {}, &error), qPrintable(error));
        QVERIFY2(catalog.setIcon(u"own:mine"_s, {}, &error), qPrintable(error));
        QCOMPARE(catalog.find(u"wsl:{1}"_s)->effectiveIcon(), u"os/ubuntu"_s);
        QCOMPARE(catalog.find(u"own:mine"_s)->effectiveIcon(), QString());
        QVERIFY(!readText(u"terminal-profile-overrides.json"_s).contains("\"icon\""));
        QVERIFY(!readText(u"terminals/mine.json"_s).contains("\"icon\""));
    }

    // Prevents per-profile single-setting edits, tag colors, and hiding from
    // overwriting concurrent external edits, losing comments inside "settings",
    // or writing to external sources.
    void savesAndClearsSettingsColorAndHidden()
    {
        write(u"wt.json"_s, windowsTerminal("wt"));
        write(u"terminals/mine.json"_s,
              "{\n  // Keep own comment.\n  'commandLine': 'mine.exe',\n  'settings': {\n    // Own inner.\n    'keep': 1\n  }\n}\n");
        write(u"terminal-profile-overrides.json"_s,
              "{\n  // Keep override comment.\n  'cmd': {\n    'name': 'Command',\n    'settings': {\n      // Override inner.\n      'keep': 2\n    }\n  }\n}\n");
        const QByteArray wtBefore = [&] {
            QFile file(path(u"wt.json"_s));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        }();
        const auto readText = [this](const QString& name) {
            QFile file(path(name));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };

        ProfileCatalog catalog({{shell, other}, {path(u"wt.json"_s)}, directory_->path(), {}});

        // Simulate external edits to other keys before the watcher refreshes.
        write(u"terminals/mine.json"_s,
              "{\n  // Keep own comment.\n  'commandLine': 'mine.exe',\n  'settings': {\n    // Own inner.\n    'keep': 1,\n    'external': 9\n  }\n}\n");
        write(u"terminal-profile-overrides.json"_s,
              "{\n  // Keep override comment.\n  'cmd': {\n    'name': 'Command',\n    'settings': {\n      // Override inner.\n      'keep': 2,\n      'external': 8\n    }\n  }\n}\n");

        QString error;
        QVERIFY2(catalog.setSetting(u"own:mine"_s, u"terminal.fontSize"_s, 16.0, &error), qPrintable(error));
        QVERIFY2(catalog.setSetting(u"cmd"_s, u"terminal.closeOnExit"_s, u"never"_s, &error), qPrintable(error));
        QVERIFY2(catalog.setSetting(u"windows-terminal:{1}"_s, u"terminal.bell"_s, u"sound"_s, &error), qPrintable(error));
        QVERIFY2(catalog.setColor(u"own:mine"_s, u"blue"_s, &error), qPrintable(error));
        QVERIFY2(catalog.setColor(u"cmd"_s, u"red"_s, &error), qPrintable(error));

        QCOMPARE(catalog.find(u"own:mine"_s)->settings,
                 (QJsonObject{{u"keep"_s, 1}, {u"external"_s, 9}, {u"terminal.fontSize"_s, 16.0}}));
        QCOMPARE(catalog.find(u"cmd"_s)->settings,
                 (QJsonObject{{u"keep"_s, 2}, {u"external"_s, 8}, {u"terminal.closeOnExit"_s, u"never"_s}}));
        QCOMPARE(catalog.find(u"windows-terminal:{1}"_s)->settings.value(u"terminal.bell"_s).toString(), u"sound"_s);
        QCOMPARE(catalog.find(u"own:mine"_s)->color, u"blue"_s);
        QCOMPARE(catalog.find(u"cmd"_s)->color, u"red"_s);
        QVERIFY(readText(u"terminals/mine.json"_s).contains("// Keep own comment."));
        QVERIFY(readText(u"terminals/mine.json"_s).contains("// Own inner."));
        QVERIFY(readText(u"terminal-profile-overrides.json"_s).contains("// Keep override comment."));
        QVERIFY(readText(u"terminal-profile-overrides.json"_s).contains("// Override inner."));
        QCOMPARE(readText(u"wt.json"_s), wtBefore);

        // Clearing edited keys removes only those keys and keeps inner comments and external keys.
        QVERIFY2(catalog.setSetting(u"own:mine"_s, u"terminal.fontSize"_s, QJsonValue::Undefined, &error), qPrintable(error));
        QVERIFY2(catalog.setSetting(u"cmd"_s, u"terminal.closeOnExit"_s, QJsonValue::Undefined, &error), qPrintable(error));
        QVERIFY2(catalog.setColor(u"cmd"_s, {}, &error), qPrintable(error));
        QCOMPARE(catalog.find(u"own:mine"_s)->settings, (QJsonObject{{u"keep"_s, 1}, {u"external"_s, 9}}));
        QCOMPARE(catalog.find(u"cmd"_s)->settings, (QJsonObject{{u"keep"_s, 2}, {u"external"_s, 8}}));
        QVERIFY(readText(u"terminals/mine.json"_s).contains("// Own inner."));
        QVERIFY(readText(u"terminal-profile-overrides.json"_s).contains("// Override inner."));
        QCOMPARE(catalog.find(u"cmd"_s)->color, QString());

        // Hiding removes a profile from visible profiles without touching Windows Terminal.
        QVERIFY2(catalog.setHidden(u"windows-terminal:{1}"_s, true, &error), qPrintable(error));
        QVERIFY(!ids(catalog).contains(u"windows-terminal:{1}"_s));
        QVERIFY(catalog.find(u"windows-terminal:{1}"_s) != nullptr);
        QCOMPARE(readText(u"wt.json"_s), wtBefore);
    }

    // Prevents editing a single setting on an own profile from migrating or
    // deleting unrelated override settings in terminal-profile-overrides.json.
    void ownProfileEditsRespectOverridesWithoutMigratingUnrelatedKeys()
    {
        write(u"terminals/mine.json"_s, "{'commandLine': 'mine.exe', 'settings': {'ownOnly': 1}}\n");
        write(u"terminal-profile-overrides.json"_s,
              "{'own:mine': {'settings': {'overrideKey': 'old', 'otherOverride': 7}}}\n");
        const auto readText = [this](const QString& name) {
            QFile file(path(name));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };

        ProfileCatalog catalog({{shell}, {}, directory_->path(), {}});
        QString error;

        // Editing an own-file key leaves overrides untouched.
        QVERIFY2(catalog.setSetting(u"own:mine"_s, u"ownOnly"_s, 2, &error), qPrintable(error));
        QCOMPARE(catalog.find(u"own:mine"_s)->settings,
                 (QJsonObject{{u"ownOnly"_s, 2}, {u"overrideKey"_s, u"old"_s}, {u"otherOverride"_s, 7}}));
        QVERIFY(!readText(u"terminals/mine.json"_s).contains("otherOverride"));
        QVERIFY(readText(u"terminal-profile-overrides.json"_s).contains("otherOverride"));

        // Editing an override key updates it in overrides without migrating otherOverride into mine.json.
        QVERIFY2(catalog.setSetting(u"own:mine"_s, u"overrideKey"_s, u"new"_s, &error), qPrintable(error));
        QCOMPARE(catalog.find(u"own:mine"_s)->settings,
                 (QJsonObject{{u"ownOnly"_s, 2}, {u"overrideKey"_s, u"new"_s}, {u"otherOverride"_s, 7}}));
        QVERIFY(!readText(u"terminals/mine.json"_s).contains("overrideKey"));
        QVERIFY(!readText(u"terminals/mine.json"_s).contains("otherOverride"));
        QVERIFY(readText(u"terminal-profile-overrides.json"_s).contains("\"overrideKey\": \"new\""));
        QVERIFY(readText(u"terminal-profile-overrides.json"_s).contains("otherOverride"));

        // Clearing an override key removes only that key and keeps otherOverride and ownOnly intact.
        QVERIFY2(catalog.setSetting(u"own:mine"_s, u"overrideKey"_s, QJsonValue::Undefined, &error), qPrintable(error));
        QCOMPARE(catalog.find(u"own:mine"_s)->settings, (QJsonObject{{u"ownOnly"_s, 2}, {u"otherOverride"_s, 7}}));
        QVERIFY(!readText(u"terminal-profile-overrides.json"_s).contains("overrideKey"));
        QVERIFY(readText(u"terminal-profile-overrides.json"_s).contains("otherOverride"));
    }

    // Prevents settings edits on a hidden profile from failing to emit changed()
    // for already-open terminals using that profile.
    void changingSettingsOfHiddenProfileEmitsChanged()
    {
        ProfileCatalog catalog({{shell, other}, {}, directory_->path(), {}});
        QString error;
        QVERIFY2(catalog.setHidden(u"cmd"_s, true, &error), qPrintable(error));
        QVERIFY(!ids(catalog).contains(u"cmd"_s));

        QSignalSpy changed(&catalog, &ProfileCatalog::changed);
        QVERIFY2(catalog.setSetting(u"cmd"_s, u"terminal.tabTitle"_s, u"Hidden ${profile}"_s, &error), qPrintable(error));
        QVERIFY(changed.count() >= 1);
        QCOMPARE(catalog.find(u"cmd"_s)->settings.value(u"terminal.tabTitle"_s).toString(), u"Hidden ${profile}"_s);
    }

private:
    QString path(const QString& name) const { return directory_->filePath(name); }
    // Quotes are ' in the text, which moc can read, and " in the file.
    void write(const QString& name, QByteArray text)
    {
        text.replace('\'', '"');
        QVERIFY(QDir().mkpath(QFileInfo(path(name)).absolutePath()));
        QFile file(path(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(text), text.size());
    }
    static QByteArray windowsTerminal(const QByteArray& name)
    {
        return "{'profiles': {'list': [{'guid': '{1}', 'commandline': 'x.exe', 'name': '" + name + "'}]}}";
    }
    static QStringList ids(const ProfileCatalog& catalog)
    {
        QStringList result;
        for (const TerminalProfile& profile : catalog.profiles())
            result << profile.id;
        return result;
    }

    std::unique_ptr<QTemporaryDir> directory_;
};

QTEST_GUILESS_MAIN(ProfileCatalogTest)
#include "profile_catalog_test.moc"
