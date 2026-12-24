#include "local_profiles.hpp"

#include "platform/windows/system_probe.hpp"

#include <QVersionNumber>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

using Root = SystemProbe::Root;

QString quoted(const QString& path)
{
    return u'"' + QString(path).replace(u'/', u'\\') + u'"';
}

// The newest stable PowerShell and the newest preview, which install side by
// side in directories such as 7 and 7-preview, or come from the Store.
void addPowerShell(const SystemProbe& system, QList<TerminalProfile>& profiles)
{
    const QString installed = system.environment(u"ProgramFiles"_s) + u"/PowerShell"_s;
    const QString aliases = system.environment(u"LOCALAPPDATA"_s) + u"/Microsoft/WindowsApps"_s;
    const auto find = [&](bool preview) {
        QString newest;
        QVersionNumber newestVersion;
        for (const QString& name : system.directories(installed)) {
            const QString path = installed + u'/' + name + u"/pwsh.exe"_s;
            const auto version = QVersionNumber::fromString(name);
            if (name.contains(u"preview"_s) == preview && version > newestVersion && system.fileExists(path)) {
                newest = path;
                newestVersion = version;
            }
        }
        if (!newest.isEmpty())
            return newest;
        const QString store = aliases
            + (preview ? u"/Microsoft.PowerShellPreview_8wekyb3d8bbwe/pwsh.exe"_s
                       : u"/Microsoft.PowerShell_8wekyb3d8bbwe/pwsh.exe"_s);
        return system.fileExists(store) ? store : QString();
    };
    QString stable = find(false);
    if (stable.isEmpty()) {
        // Installed by a package manager, as a tool or unpacked by hand.
        for (const QString& directory : system.environment(u"PATH"_s).split(u';', Qt::SkipEmptyParts)) {
            const QString path = directory + u"/pwsh.exe"_s;
            // Aliases stand for either of the Store's, which were tried.
            if (!directory.startsWith(QString(aliases).replace(u'/', u'\\'), Qt::CaseInsensitive)
                && system.fileExists(path)) {
                stable = path;
                break;
            }
        }
    }
    if (!stable.isEmpty())
        profiles.append({u"pwsh"_s, u"PowerShell"_s, quoted(stable) + u" -NoLogo"_s});
    if (const QString preview = find(true); !preview.isEmpty())
        profiles.append({u"pwsh-preview"_s, u"PowerShell Preview"_s, quoted(preview) + u" -NoLogo"_s});
}

void addWindowsShells(const SystemProbe& system, QList<TerminalProfile>& profiles)
{
    const QString directory = system.environment(u"SystemRoot"_s) + u"/System32/"_s;
    if (const QString path = directory + u"WindowsPowerShell/v1.0/powershell.exe"_s; system.fileExists(path))
        profiles.append({u"powershell"_s, u"Windows PowerShell"_s, quoted(path) + u" -NoLogo"_s});
    if (const QString path = directory + u"cmd.exe"_s; system.fileExists(path))
        profiles.append({u"cmd"_s, u"cmd"_s, quoted(path)});
}

// From the registry, since asking wsl.exe would start its virtual machine.
void addWsl(const SystemProbe& system, QList<TerminalProfile>& profiles)
{
    const QString key = u"Software\\Microsoft\\Windows\\CurrentVersion\\Lxss"_s;
    QStringList distributions = system.registryKeys(Root::CurrentUser, key);
    const QString preferred = system.registryText(Root::CurrentUser, key, u"DefaultDistribution"_s);
    std::stable_partition(distributions.begin(), distributions.end(),
                          [&](const QString& id) { return id == preferred; });
    for (const QString& id : std::as_const(distributions)) {
        const QString name = system.registryText(Root::CurrentUser, key + u'\\' + id, u"DistributionName"_s);
        // Docker's own are not meant for people.
        if (name.isEmpty() || name == u"docker-desktop"_s || name == u"docker-desktop-data"_s)
            continue;
        const QString program = quoted(system.environment(u"SystemRoot"_s) + u"/System32/wsl.exe"_s);
        // Without quotes: wsl.exe would look for a name that has them. There are
        // no spaces in one, as WSL only takes letters, digits and "._-".
        profiles.append({u"wsl:"_s + id, name, program + u" -d "_s + name + u" --cd ~"_s});
    }
}

void addGitBash(const SystemProbe& system, QList<TerminalProfile>& profiles)
{
    const QString key = u"SOFTWARE\\GitForWindows"_s;
    for (const QString& directory : {system.registryText(Root::LocalMachine, key, u"InstallPath"_s),
                                     system.registryText(Root::CurrentUser, key, u"InstallPath"_s),
                                     QString(system.environment(u"ProgramFiles"_s) + u"/Git"_s)}) {
        // Not git-bash.exe, which opens a window of its own.
        const QString path = directory + u"/bin/bash.exe"_s;
        if (!directory.isEmpty() && system.fileExists(path)) {
            profiles.append({u"git-bash"_s, u"Git Bash"_s, quoted(path) + u" -i -l"_s});
            return;
        }
    }
}

} // namespace

QList<TerminalProfile> detectProfiles(const SystemProbe& system)
{
    QList<TerminalProfile> profiles;
    addPowerShell(system, profiles);
    addWindowsShells(system, profiles);
    addWsl(system, profiles);
    addGitBash(system, profiles);
    return profiles;
}

} // namespace muxora
