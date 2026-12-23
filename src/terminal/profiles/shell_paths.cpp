#include "shell_paths.hpp"

#include "platform/windows/system_probe.hpp"

#include <QDir>
#include <QProcess>
#include <QUrl>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

const auto wslShare = u"\\\\wsl.localhost\\"_s;
const auto wslHome = u" --cd ~"_s;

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

QStringList wslTarget(const QStringList& arguments)
{
    static const QStringList choosing{u"-d"_s, u"--distribution"_s, u"--distribution-id"_s, u"-u"_s, u"--user"_s};
    static const QStringList others{u"--cd"_s, u"--shell-type"_s};
    QStringList target;
    // What follows the options is a command with its own.
    for (qsizetype i = 0; i < arguments.size(); ++i) {
        const QString& option = arguments.at(i);
        if (option == u"--system")
            target << option;
        else if (choosing.contains(option) && i + 1 < arguments.size())
            target << option << arguments.at(++i);
        else if (others.contains(option))
            ++i;
        else if (option != u"~")
            break;
    }
    return target;
}

ShellPaths::ShellPaths(const QString& commandLine, const SystemProbe& system)
    : commandLine_(commandLine)
    , computer_(system.environment(u"COMPUTERNAME"_s))
    , temporary_(system.environment(u"TEMP"_s))
{
    const QStringList arguments = QProcess::splitCommand(commandLine);
    const QString program = QDir::fromNativeSeparators(arguments.value(0));
    const QString name = program.section(u'/', -1).toLower();
    if (name == u"wsl.exe" || name == u"wsl") {
        const QStringList target = wslTarget(arguments.sliced(1));
        const auto value = [&target](const QString& option) { return target.value(target.indexOf(option) + 1); };
        if (target.contains(u"-d"_s) || target.contains(u"--distribution"_s)) {
            distribution_ = value(target.contains(u"-d"_s) ? u"-d"_s : u"--distribution"_s);
        } else {
            const QString key = u"Software\\Microsoft\\Windows\\CurrentVersion\\Lxss"_s;
            const QString id = target.contains(u"--distribution-id"_s)
                ? value(u"--distribution-id"_s)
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
    if (path.startsWith(u"file://"_s, Qt::CaseInsensitive)) {
        const qsizetype start = path.indexOf(u'/', 7);
        if (start < 0)
            return {};
        const QString host = path.sliced(7, start - 7);
        if (!host.isEmpty() && host.compare(u"localhost"_s, Qt::CaseInsensitive) != 0
            && host.compare(computer_, Qt::CaseInsensitive) != 0
            && host.compare(QSysInfo::machineHostName(), Qt::CaseInsensitive) != 0)
            return {};
        path = QUrl::fromPercentEncoding(path.sliced(start).toUtf8());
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
        // A backslash in a name there would be a separator here.
        return !drive.isEmpty() ? drive : path.contains(u'\\') ? QString() : wslShare + distribution_ + path;
    }
    if (!root_.isEmpty()) {
        if (path == u"/tmp" || path.startsWith(u"/tmp/"_s))
            return temporary_ + path.sliced(4); // As its /etc/fstab says.
        const QString drive = fromDrive(path, u"/"_s);
        return !drive.isEmpty() ? drive : root_ + path;
    }
    return {};
}

QString ShellPaths::startingIn(const QString& variable) const
{
    if (followsWorkingDirectory() || !commandLine_.endsWith(wslHome))
        return commandLine_;
    // Not with --cd: nothing would start in a directory that is gone. The name
    // of the directory comes from a program, so it is never part of a command.
    return commandLine_
        + uR"( --exec sh -c "cd \"$%1\" 2>/dev/null; unset %1; exec \"${SHELL:-sh}\" -l")"_s.arg(variable);
}

} // namespace muxora
