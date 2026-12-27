#include "platform/windows/system_probe.hpp"
#include "terminal/connection_icons.hpp"
#include "terminal/profiles/local_profiles.hpp"

#include <QHash>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

const auto wslKey = u"Software\\Microsoft\\Windows\\CurrentVersion\\Lxss"_s;

// A computer with nothing but Windows, and what a test adds to it.
class FakeSystem final : public SystemProbe {
public:
    FakeSystem()
    {
        add(u"C:/Windows/System32/cmd.exe"_s);
        add(u"C:/Windows/System32/WindowsPowerShell/v1.0/powershell.exe"_s);
    }
    void add(const QString& path) { files_ << path; }
    void addAlias(const QString& alias, const QString& target)
    {
        aliases_[QString(alias).replace(u'\\', u'/').toLower()] = target;
    }
    void addDistribution(const QString& id, const QString& name)
    {
        distributions_ << id;
        registry[wslKey + u'\\' + id + u"|DistributionName"_s] = name;
    }

    QString path;
    QHash<QString, QString> registry; // "key|value"; machine keys start with "HKLM\".

    QString environment(const QString& name) const override
    {
        return QHash<QString, QString>{{u"ProgramFiles"_s, u"C:/Program Files"_s},
                                       {u"LOCALAPPDATA"_s, u"C:/Users/me/AppData/Local"_s},
                                       {u"SystemRoot"_s, u"C:/Windows"_s},
                                       {u"PATH"_s, path}}
            .value(name);
    }
    bool fileExists(const QString& file) const override
    {
        return files_.contains(QString(file).replace(u'\\', u'/'), Qt::CaseInsensitive);
    }
    QStringList directories(const QString& directory) const override
    {
        QStringList names;
        for (const QString& file : files_) {
            if (file.startsWith(directory + u'/'))
                names << file.mid(directory.size() + 1).section(u'/', 0, 0);
        }
        return names;
    }
    QString registryText(Root root, const QString& key, const QString& value) const override
    {
        return registry.value((root == Root::LocalMachine ? u"HKLM\\"_s : QString()) + key + u'|' + value);
    }
    QStringList registryKeys(Root, const QString& key) const override
    {
        return key == wslKey ? distributions_ : QStringList();
    }
    QString executionAliasTarget(const QString& file) const override
    {
        return aliases_.value(QString(file).replace(u'\\', u'/').toLower());
    }

private:
    QStringList files_;
    QHash<QString, QString> aliases_;
    QStringList distributions_;
};

QStringList ids(const QList<TerminalProfile>& profiles)
{
    QStringList result;
    for (const TerminalProfile& profile : profiles)
        result << profile.id;
    return result;
}

QString commandOf(const QList<TerminalProfile>& profiles, const QString& id)
{
    for (const TerminalProfile& profile : profiles) {
        if (profile.id == id)
            return profile.commandLine;
    }
    return {};
}

QString defaultIconOf(const QList<TerminalProfile>& profiles, const QString& id)
{
    for (const TerminalProfile& profile : profiles) {
        if (profile.id == id)
            return profile.defaultIcon;
    }
    return {};
}

} // namespace

class LocalProfilesTest : public QObject {
    Q_OBJECT

private slots:
    void plainWindowsHasItsOwnShells()
    {
        const auto profiles = detectProfiles(FakeSystem());
        QCOMPARE(ids(profiles), (QStringList{u"powershell"_s, u"cmd"_s}));
        QCOMPARE(commandOf(profiles, u"cmd"_s), u"\"C:\\Windows\\System32\\cmd.exe\""_s);
    }

    void takesNewestPowerShellAndPreview()
    {
        FakeSystem system;
        for (const char* version : {"6", "7", "10", "7-preview", "8-preview"})
            system.add(u"C:/Program Files/PowerShell/%1/pwsh.exe"_s.arg(QLatin1String(version)));
        const auto profiles = detectProfiles(system);
        QCOMPARE(ids(profiles).first(2), (QStringList{u"pwsh"_s, u"pwsh-preview"_s}));
        QVERIFY(commandOf(profiles, u"pwsh"_s).startsWith(u"\"C:\\Program Files\\PowerShell\\10\\pwsh.exe\""_s));
        QVERIFY(commandOf(profiles, u"pwsh-preview"_s).contains(u"8-preview"_s));
    }

    void findsPowerShellElsewhere_data()
    {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QString>("id");
        const QString aliases = u"C:/Users/me/AppData/Local/Microsoft/WindowsApps/"_s;
        QTest::newRow("store") << aliases + u"Microsoft.PowerShell_8wekyb3d8bbwe/pwsh.exe"_s << u"pwsh"_s;
        QTest::newRow("store preview")
            << aliases + u"Microsoft.PowerShellPreview_8wekyb3d8bbwe/pwsh.exe"_s << u"pwsh-preview"_s;
        QTest::newRow("path") << u"D:/tools/pwsh.exe"_s << u"pwsh"_s;
    }
    void findsPowerShellElsewhere()
    {
        QFETCH(QString, file);
        QFETCH(QString, id);
        FakeSystem system;
        // The alias stands for the preview when only that is installed.
        system.path = u"C:\\Windows;C:\\Users\\me\\AppData\\Local\\Microsoft\\WindowsApps;D:\\tools"_s;
        system.add(u"C:/Users/me/AppData/Local/Microsoft/WindowsApps/pwsh.exe"_s);
        system.add(file);
        const auto profiles = detectProfiles(system);
        QCOMPARE(ids(profiles).filter(u"pwsh"_s), QStringList{id});
        QVERIFY(commandOf(profiles, id).contains(QString(file).replace(u'/', u'\\')));
    }

    void listsWslDistributions()
    {
        FakeSystem system;
        system.addDistribution(u"{1}"_s, u"Debian"_s);
        system.addDistribution(u"{2}"_s, u"docker-desktop"_s);
        system.addDistribution(u"{3}"_s, u"docker-desktop-data"_s);
        system.addDistribution(u"{4}"_s, u"Ubuntu-24.04"_s);
        system.addDistribution(u"{5}"_s, u"docker-desktop-mine"_s);
        system.registry[wslKey + u"|DefaultDistribution"_s] = u"{4}"_s;
        const auto profiles = detectProfiles(system);
        QCOMPARE(ids(profiles).filter(u"wsl"_s), (QStringList{u"wsl:{4}"_s, u"wsl:{1}"_s, u"wsl:{5}"_s}));
        QCOMPARE(commandOf(profiles, u"wsl:{4}"_s),
                 u"\"C:\\Windows\\System32\\wsl.exe\" -d Ubuntu-24.04 --cd ~"_s);
    }

    void findsGitBash_data()
    {
        QTest::addColumn<QString>("registryKey");
        QTest::addColumn<QString>("directory");
        QTest::newRow("for everybody") << u"HKLM\\SOFTWARE\\GitForWindows"_s << u"D:/My Tools/Git"_s;
        QTest::newRow("for one user") << u"SOFTWARE\\GitForWindows"_s << u"D:/Git"_s;
        QTest::newRow("unregistered") << QString() << u"C:/Program Files/Git"_s;
    }
    void findsGitBash()
    {
        QFETCH(QString, registryKey);
        QFETCH(QString, directory);
        FakeSystem system;
        if (!registryKey.isEmpty())
            system.registry[registryKey + u"|InstallPath"_s] = directory;
        system.add(directory + u"/bin/bash.exe"_s);
        QCOMPARE(commandOf(detectProfiles(system), u"git-bash"_s),
                 u'"' + QString(directory).replace(u'/', u'\\') + u"\\bin\\bash.exe\" -i -l"_s);
    }

    void assignsProgramAndWslDefaultIcons()
    {
        FakeSystem system;
        const QString alias = u"C:/Users/me/AppData/Local/Microsoft/WindowsApps/Microsoft.PowerShell_8wekyb3d8bbwe/pwsh.exe"_s;
        const QString resolved = u"C:\\Program Files\\WindowsApps\\Microsoft.PowerShell_7\\pwsh.exe"_s;
        system.add(alias);
        system.addAlias(alias, resolved);
        system.addDistribution(u"{1}"_s, u"Ubuntu-24.04"_s);
        system.addDistribution(u"{2}"_s, u"MyCustomDistro"_s);
        system.add(u"C:/Program Files/Git/bin/bash.exe"_s);
        system.add(u"C:/Program Files/Git/git-bash.exe"_s);

        const auto profiles = detectProfiles(system);
        QCOMPARE(defaultIconOf(profiles, u"pwsh"_s), connection_icons::programIcon(resolved));
        QVERIFY(commandOf(profiles, u"pwsh"_s).contains(u"WindowsApps\\Microsoft.PowerShell_8wekyb3d8bbwe\\pwsh.exe"_s));
        QCOMPARE(defaultIconOf(profiles, u"powershell"_s),
                 connection_icons::programIcon(u"C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe"_s));
        QCOMPARE(defaultIconOf(profiles, u"cmd"_s),
                 connection_icons::programIcon(u"C:\\Windows\\System32\\cmd.exe"_s));
        QCOMPARE(defaultIconOf(profiles, u"wsl:{1}"_s), u"os/ubuntu"_s);
        QCOMPARE(defaultIconOf(profiles, u"wsl:{2}"_s), u"os/linux"_s);
        QCOMPARE(defaultIconOf(profiles, u"git-bash"_s),
                 connection_icons::programIcon(u"C:\\Program Files\\Git\\git-bash.exe"_s));

        // Prefers git-for-windows.ico over git-bash.exe when both are present.
        system.add(u"C:/Program Files/Git/mingw64/share/git/git-for-windows.ico"_s);
        QCOMPARE(defaultIconOf(detectProfiles(system), u"git-bash"_s),
                 connection_icons::programIcon(u"C:\\Program Files\\Git\\mingw64\\share\\git\\git-for-windows.ico"_s));
    }
};

QTEST_GUILESS_MAIN(LocalProfilesTest)
#include "local_profiles_test.moc"
