#include "local_profiles.hpp"

#include "platform/windows/system_probe.hpp"
#include "terminal/connection_icons.hpp"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QPromise>
#include <QThreadPool>
#include <QVersionNumber>
#include <algorithm>
#include <atomic>
#include <memory>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

using Root = SystemProbe::Root;

QString nativePath(const QString& path)
{
    return QString(path).replace(u'/', u'\\');
}

QString quoted(const QString& path)
{
    return u'"' + nativePath(path) + u'"';
}

QString systemDrive(const SystemProbe& system)
{
    if (const QString drive = system.environment(u"SystemDrive"_s); !drive.isEmpty())
        return drive;
    const QString root = system.environment(u"SystemRoot"_s);
    return root.size() >= 2 && root.at(1) == u':' ? root.first(2) : u"C:"_s;
}

QString firstExistingIcon(const SystemProbe& system, const QStringList& candidates)
{
    for (const QString& candidate : candidates) {
        if (!candidate.isEmpty() && system.fileExists(candidate))
            return connection_icons::programIcon(nativePath(candidate));
    }
    return {};
}

QString programIconFor(const SystemProbe& system, const QString& path)
{
    const QString target = system.executionAliasTarget(path);
    return connection_icons::programIcon(nativePath(target.isEmpty() ? path : target));
}

QString findPowerShell(const SystemProbe& system, bool preview)
{
    const QString installed = system.environment(u"ProgramFiles"_s) + u"/PowerShell"_s;
    const QString aliases = system.environment(u"LOCALAPPDATA"_s) + u"/Microsoft/WindowsApps"_s;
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
    if (system.fileExists(store))
        return store;
    if (!preview) {
        // Installed by a package manager, as a tool or unpacked by hand.
        for (const QString& directory : system.environment(u"PATH"_s).split(u';', Qt::SkipEmptyParts)) {
            const QString path = directory + u"/pwsh.exe"_s;
            // Aliases stand for either of the Store's, which were tried.
            if (!directory.startsWith(nativePath(aliases), Qt::CaseInsensitive) && system.fileExists(path))
                return path;
        }
    }
    return {};
}

// The newest stable PowerShell and the newest preview, which install side by
// side in directories such as 7 and 7-preview, or come from the Store.
void addPowerShell(const SystemProbe& system, QList<TerminalProfile>& profiles)
{
    if (const QString stable = findPowerShell(system, false); !stable.isEmpty())
        profiles.append({.id = u"pwsh"_s, .name = u"PowerShell"_s, .commandLine = quoted(stable) + u" -NoLogo"_s,
                         .defaultIcon = programIconFor(system, stable)});
    if (const QString preview = findPowerShell(system, true); !preview.isEmpty())
        profiles.append({.id = u"pwsh-preview"_s, .name = u"PowerShell Preview"_s, .commandLine = quoted(preview) + u" -NoLogo"_s,
                         .defaultIcon = programIconFor(system, preview)});
}

void addWindowsShells(const SystemProbe& system, QList<TerminalProfile>& profiles)
{
    const QString directory = system.environment(u"SystemRoot"_s) + u"/System32/"_s;
    if (const QString path = directory + u"WindowsPowerShell/v1.0/powershell.exe"_s; system.fileExists(path))
        profiles.append({.id = u"powershell"_s, .name = u"Windows PowerShell"_s, .commandLine = quoted(path) + u" -NoLogo"_s,
                         .defaultIcon = connection_icons::programIcon(nativePath(path))});
    if (const QString path = directory + u"cmd.exe"_s; system.fileExists(path))
        profiles.append({.id = u"cmd"_s, .name = u"cmd"_s, .commandLine = quoted(path),
                         .defaultIcon = connection_icons::programIcon(nativePath(path))});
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
        profiles.append({.id = u"wsl:"_s + id, .name = name, .commandLine = program + u" -d "_s + name + u" --cd ~"_s,
                         .defaultIcon = u"os/"_s + connection_icons::wslOsId(name)});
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
            profiles.append({.id = u"git-bash"_s, .name = u"Git Bash"_s, .commandLine = quoted(path) + u" -i -l"_s,
                             .defaultIcon = firstExistingIcon(system, {directory + u"/mingw64/share/git/git-for-windows.ico"_s,
                                                                       directory + u"/git-bash.exe"_s})});
            return;
        }
    }
}

void addMsys2(const SystemProbe& system, QList<TerminalProfile>& profiles)
{
    const QString drive = systemDrive(system);
    for (const QString& directory : {system.environment(u"MSYS2_ROOT"_s),
                                     QString(drive + u"/msys64"_s),
                                     QString(drive + u"/msys32"_s)}) {
        const QString path = directory + u"/usr/bin/bash.exe"_s;
        if (!directory.isEmpty() && system.fileExists(path)) {
            profiles.append({.id = u"msys2"_s, .name = u"MSYS2"_s, .commandLine = quoted(path) + u" --login -i"_s,
                             .environment = {{u"CHERE_INVOKING"_s, u"1"_s}},
                             .defaultIcon = firstExistingIcon(system, {directory + u"/msys2.ico"_s,
                                                                       directory + u"/msys2.exe"_s,
                                                                       directory + u"/ucrt64.exe"_s,
                                                                       path})});
            return;
        }
    }
}

void addCygwin(const SystemProbe& system, QList<TerminalProfile>& profiles)
{
    const QString drive = systemDrive(system);
    for (const QString& directory : {system.registryText(Root::LocalMachine, u"SOFTWARE\\Cygwin\\setup"_s, u"rootdir"_s),
                                     system.registryText(Root::CurrentUser, u"SOFTWARE\\Cygwin\\setup"_s, u"rootdir"_s),
                                     system.registryText(Root::LocalMachine, u"SOFTWARE\\WOW6432Node\\Cygwin\\setup"_s, u"rootdir"_s),
                                     QString(drive + u"/cygwin64"_s),
                                     QString(drive + u"/cygwin"_s)}) {
        const QString path = directory + u"/bin/bash.exe"_s;
        if (!directory.isEmpty() && system.fileExists(path)) {
            profiles.append({.id = u"cygwin"_s, .name = u"Cygwin"_s, .commandLine = quoted(path) + u" --login -i"_s,
                             .environment = {{u"CHERE_INVOKING"_s, u"1"_s}},
                             .defaultIcon = firstExistingIcon(system, {directory + u"/Cygwin-Terminal.ico"_s,
                                                                       directory + u"/Cygwin.ico"_s,
                                                                       directory + u"/bin/mintty.exe"_s,
                                                                       path})});
            return;
        }
    }
}

struct VsInstance {
    QString id;
    QString installPath;
    QString productPath;
    QString label;
    QVersionNumber version;
    QString installDate;
};

QString visualStudioLabel(const QJsonObject& entry)
{
    const QString productLine = entry.value("catalog"_L1).toObject().value("productLineVersion"_L1).toString().trimmed();
    if (productLine.isEmpty()) {
        const QString display = entry.value("displayName"_L1).toString().trimmed();
        return !display.isEmpty() ? display : entry.value("installationVersion"_L1).toString().trimmed();
    }
    QString label = u"VS "_s + productLine;
    const QString nickname = entry.value("properties"_L1).toObject().value("nickname"_L1).toString().trimmed();
    if (!nickname.isEmpty()) {
        label += u" ("_s + nickname + u')';
    } else {
        const QString channelId = entry.value("channelId"_L1).toString();
        const qsizetype dot = channelId.lastIndexOf(u'.');
        const QString channel = dot >= 0 ? channelId.sliced(dot + 1).trimmed() : QString();
        if (!channel.isEmpty() && channel.compare(u"Release"_s, Qt::CaseInsensitive) != 0)
            label += u" ["_s + channel + u']';
    }
    return label;
}

QString visualStudioArchArgs(const QVersionNumber& version)
{
#if defined(_M_ARM64)
    const QString host = version >= QVersionNumber(17, 4) ? u"arm64"_s : u"x64"_s;
    return u"-arch=arm64 -host_arch="_s + host;
#elif defined(_M_AMD64)
    Q_UNUSED(version)
    return u"-arch=x64 -host_arch=x64"_s;
#else
    Q_UNUSED(version)
    return {};
#endif
}

} // namespace

QList<TerminalProfile> detectProfiles(const SystemProbe& system)
{
    QList<TerminalProfile> profiles;
    addPowerShell(system, profiles);
    addWindowsShells(system, profiles);
    addWsl(system, profiles);
    addGitBash(system, profiles);
    addMsys2(system, profiles);
    addCygwin(system, profiles);
    return profiles;
}

QString vswherePath(const SystemProbe& system)
{
    QString base = system.environment(u"ProgramFiles(x86)"_s);
    if (base.isEmpty())
        base = system.environment(u"ProgramFiles"_s);
    if (base.isEmpty())
        return {};
    const QString path = base + u"/Microsoft Visual Studio/Installer/vswhere.exe"_s;
    return system.fileExists(path) ? nativePath(path) : QString();
}

QList<TerminalProfile> parseVisualStudioProfiles(QByteArrayView json, const SystemProbe& system, bool* ok)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(QByteArray::fromRawData(json.data(), json.size()), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isArray()) {
        if (ok)
            *ok = false;
        return {};
    }
    if (ok)
        *ok = true;

    QList<VsInstance> instances;
    for (const QJsonValue& value : document.array()) {
        const QJsonObject entry = value.toObject();
        const QString id = entry.value("instanceId"_L1).toString().trimmed();
        const QString installPath = entry.value("installationPath"_L1).toString().trimmed();
        if (id.isEmpty() || installPath.isEmpty())
            continue;
        if (!entry.value("isComplete"_L1).toBool(true) || !entry.value("isLaunchable"_L1).toBool(true))
            continue;
        instances.append({
            .id = id,
            .installPath = installPath,
            .productPath = entry.value("productPath"_L1).toString().trimmed(),
            .label = visualStudioLabel(entry),
            .version = QVersionNumber::fromString(entry.value("installationVersion"_L1).toString()),
            .installDate = entry.value("installDate"_L1).toString(),
        });
    }
    std::ranges::stable_sort(instances, [](const VsInstance& left, const VsInstance& right) {
        if (left.version != right.version)
            return left.version > right.version;
        return left.installDate > right.installDate;
    });

    const QString system32 = system.environment(u"SystemRoot"_s) + u"/System32/"_s;
    const QString cmd = system32 + u"cmd.exe"_s;
    const bool hasCmd = system.fileExists(cmd);
    QString powerShell = findPowerShell(system, false);
    if (powerShell.isEmpty()) {
        if (const QString winPs = system32 + u"WindowsPowerShell/v1.0/powershell.exe"_s; system.fileExists(winPs))
            powerShell = winPs;
    }

    QList<TerminalProfile> profiles;
    for (const VsInstance& instance : instances) {
        const QString archArgs = visualStudioArchArgs(instance.version);
        const QString vsIcon = firstExistingIcon(system, {instance.productPath,
                                                          instance.installPath + u"/Common7/IDE/devenv.exe"_s});
        if (hasCmd) {
            const QString bat = instance.installPath + u"/Common7/Tools/VsDevCmd.bat"_s;
            if (system.fileExists(bat)) {
                QString commandLine = quoted(cmd) + u" /k "_s + quoted(bat) + u" -startdir=none"_s;
                if (!archArgs.isEmpty())
                    commandLine += u' ' + archArgs;
                profiles.append({.id = u"vs-cmd:"_s + instance.id,
                                 .name = u"Developer Command Prompt for "_s + instance.label,
                                 .commandLine = commandLine,
                                 .defaultIcon = !vsIcon.isEmpty() ? vsIcon : connection_icons::programIcon(nativePath(cmd))});
            }
        }
        if (!powerShell.isEmpty()) {
            QString dll = instance.installPath + u"/Common7/Tools/Microsoft.VisualStudio.DevShell.dll"_s;
            if (!system.fileExists(dll))
                dll = instance.installPath + u"/Common7/Tools/vsdevshell/Microsoft.VisualStudio.DevShell.dll"_s;
            if (system.fileExists(dll)) {
                const QString escapedDll = nativePath(dll).replace(u'\'', u"''"_s);
                QString commandLine = quoted(powerShell) + u" -NoExit -Command \"&{Import-Module '"_s + escapedDll
                    + u"'; Enter-VsDevShell "_s + instance.id + u" -SkipAutomaticLocation"_s;
                if (!archArgs.isEmpty())
                    commandLine += u" -DevCmdArguments '"_s + archArgs + u'\'';
                commandLine += u"}\""_s;
                profiles.append({.id = u"vs-pwsh:"_s + instance.id,
                                 .name = u"Developer PowerShell for "_s + instance.label,
                                 .commandLine = commandLine,
                                 .defaultIcon = !vsIcon.isEmpty() ? vsIcon : programIconFor(system, powerShell)});
            }
        }
    }
    return profiles;
}

bool detectVisualStudioProfiles(QObject* context, std::function<void(VisualStudioDetection)> done)
{
    const QString program = vswherePath(SystemProbe());
    if (program.isEmpty())
        return false;
    auto cancelled = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<VisualStudioDetection>(context);
    QObject::connect(watcher, &QObject::destroyed, [cancelled] {
        cancelled->store(true, std::memory_order_relaxed);
    });
    QObject::connect(watcher, &QFutureWatcher<VisualStudioDetection>::finished, watcher,
                     [watcher, done = std::move(done)] {
                         const VisualStudioDetection result = watcher->result();
                         watcher->deleteLater();
                         done(result);
                     });
    QPromise<VisualStudioDetection> promise;
    watcher->setFuture(promise.future());
    promise.start();
    // Worker never touches GUI objects; QFutureWatcher delivers the result on `context`'s thread
    // and disconnects automatically if `context` is destroyed first.
    QThreadPool::globalInstance()->start([program, cancelled, promise = std::move(promise)]() mutable {
        VisualStudioDetection result;
        if (!cancelled->load(std::memory_order_relaxed)) {
            QProcess process;
            process.start(program, {u"-products"_s, u"*"_s, u"-format"_s, u"json"_s, u"-utf8"_s});
            if (!process.waitForStarted(2000)) {
                result.error = process.errorString();
            } else {
                QDeadlineTimer deadline(5000);
                while (process.state() != QProcess::NotRunning && !deadline.hasExpired()
                       && !cancelled->load(std::memory_order_relaxed)) {
                    process.waitForFinished(50);
                }
                if (cancelled->load(std::memory_order_relaxed)) {
                    if (process.state() != QProcess::NotRunning) {
                        process.kill();
                        process.waitForFinished(500);
                    }
                } else if (process.state() != QProcess::NotRunning) {
                    process.kill();
                    process.waitForFinished(500);
                    result.error = QCoreApplication::translate("Muxora", "vswhere timed out.");
                } else if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
                    result.error = QCoreApplication::translate("Muxora", "vswhere exited with code %1.").arg(process.exitCode());
                } else {
                    bool parsed = false;
                    result.profiles = parseVisualStudioProfiles(process.readAllStandardOutput(), SystemProbe(), &parsed);
                    if (parsed)
                        result.ok = true;
                    else
                        result.error = QCoreApplication::translate("Muxora", "vswhere output could not be read.");
                }
            }
        }
        promise.addResult(std::move(result));
        promise.finish();
    });
    return true;
}

} // namespace muxora
