#include "shell_paths.hpp"

#include "platform/windows/system_probe.hpp"
#include "terminal/shell_integration/unix_shell.hpp"

#include <QDir>
#include <QProcess>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

const auto wslShare = u"\\\\wsl.localhost\\"_s;

bool isDrivePath(const QString& path)
{
    return path.size() >= 3 && path.at(0).toUpper() >= u'A' && path.at(0).toUpper() <= u'Z' && path.at(1) == u':'
        && (path.at(2) == u'\\' || path.at(2) == u'/');
}

// "/c/work" below "/" is C:\work, and so is "/mnt/c/work" below "/mnt/".
QString fromDrive(const QString& path, const QString& drives)
{
    const QString rest = path.startsWith(drives) ? path.sliced(drives.size()) : QString();
    if (rest.isEmpty() || (rest.size() > 1 && rest.at(1) != u'/'))
        return {};
    const QString drive = rest.first(1).toUpper() + u":/"_s + rest.sliced(std::min<qsizetype>(rest.size(), 2));
    return isDrivePath(drive) ? drive : QString();
}

} // namespace

WslArguments::WslArguments(const QStringList& arguments)
{
    // What follows the options is a command with its own.
    for (qsizetype i = 0; i < arguments.size() && !hasCommand; ++i) {
        const QString& option = arguments.at(i);
        if (option == u"-d"_s || option == u"--distribution"_s)
            distribution = arguments.value(++i);
        else if (option == u"--distribution-id"_s)
            distributionId = arguments.value(++i);
        else if (option == u"-u"_s || option == u"--user"_s)
            user = arguments.value(++i);
        else if (option == u"--cd"_s)
            ++i;
        else
            hasCommand = option != u"~" && option != u"--system";
    }
}

ShellPaths::ShellPaths(const QString& commandLine, const SystemProbe& system)
    : computer_(system.environment(u"COMPUTERNAME"_s))
    , temporary_(system.environment(u"TEMP"_s))
{
    const QStringList arguments = QProcess::splitCommand(commandLine);
    const QString program = QDir::fromNativeSeparators(arguments.value(0));
    const QString name = program.section(u'/', -1).toLower();
    if (name == u"wsl.exe" || name == u"wsl") {
        const WslArguments wsl(arguments.sliced(1));
        distribution_ = wsl.distribution;
        user_ = wsl.user;
        if (distribution_.isEmpty()) {
            const QString key = u"Software\\Microsoft\\Windows\\CurrentVersion\\Lxss"_s;
            const QString id = !wsl.distributionId.isEmpty()
                ? wsl.distributionId
                : system.registryText(SystemProbe::Root::CurrentUser, key, u"DefaultDistribution"_s);
            distribution_ =
                system.registryText(SystemProbe::Root::CurrentUser, key + u'\\' + id, u"DistributionName"_s);
        }
    } else if (program.endsWith(u"/bin/bash.exe"_s, Qt::CaseInsensitive)) {
        root_ = program.chopped(QLatin1StringView("/bin/bash.exe").size());
        if (root_.endsWith(u"/usr"_s, Qt::CaseInsensitive))
            root_.chop(4);
    }
}

QString ShellPaths::toWindows(const QString& reported) const
{
    QString path = reported;
    if (const auto directory = ReportedDirectory::parse(reported)) {
        const QString& host = directory->host;
        if (!host.isEmpty() && host.compare(u"localhost"_s, Qt::CaseInsensitive) != 0
            && host.compare(computer_, Qt::CaseInsensitive) != 0
            && host.compare(QSysInfo::machineHostName(), Qt::CaseInsensitive) != 0)
            return {};
        path = directory->path;
        if (isDrivePath(path.sliced(1)))
            path.remove(0, 1);
    } else if (path.size() > 1 && path.startsWith(u'"') && path.endsWith(u'"')) {
        path = path.sliced(1, path.size() - 2);
    }
    // Other shares are never opened because a program said so: Windows would
    // log in to them.
    const bool share = path.startsWith(wslShare, Qt::CaseInsensitive);
    if (!isDrivePath(path) && !share)
        path = path.startsWith(u'/') && !path.startsWith(u"//"_s) ? fromUnix(path) : QString();
    const qsizetype names = path.startsWith(u"\\\\"_s) ? 0 : 2; // After the drive.
    const bool usable = std::none_of(path.begin() + std::min(names, path.size()), path.end(), [](QChar c) {
        return c.category() == QChar::Other_Control || u"\"*:<>?|"_s.contains(c);
    });
    return usable ? QDir::toNativeSeparators(path) : QString();
}

QString ShellPaths::fromUnix(const QString& path) const
{
    if (!distribution_.isEmpty()) {
        const QString drive = fromDrive(path, u"/mnt/"_s);
        if (!drive.isEmpty())
            return drive;
        // What no name can have here is moved to a private range, as WSL does.
        QString there = path;
        for (QChar& c : there) {
            if (u"\\\"*:<>?|"_s.contains(c))
                c = QChar(0xF000 + c.unicode());
        }
        return wslShare + distribution_ + there;
    }
    if (!root_.isEmpty()) {
        if (path == u"/tmp" || path.startsWith(u"/tmp/"_s))
            return temporary_ + path.sliced(4); // As its /etc/fstab says.
        const QString drive = fromDrive(path, u"/"_s);
        return !drive.isEmpty() ? drive : root_ + path;
    }
    return {};
}

} // namespace muxora
