#include "shell_integration.hpp"

#include "platform/windows/conpty_transport.hpp"
#include "terminal/profiles/shell_paths.hpp"
#include "unix_shell.hpp"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QUrl>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

const auto startVariable = u"MUXORA_START"_s;
const auto directoryVariable = u"MUXORA_DIRECTORY"_s;
const auto transferVariable = u"MUXORA_FILES"_s;
// Goes through several programs that each take quotes in their own way, so
// the script itself is in the variable.
const auto runStart = uR"( -c "eval \"$MUXORA_START\"")"_s;

QString powerShellScript()
{
    QFile file(u":/muxora/shell_integration/report.ps1"_s);
    const bool open = file.open(QIODevice::ReadOnly);
    Q_ASSERT(open);
    return QString::fromUtf8(file.readAll());
}

void prepareWsl(LocalProgram& program, const QString& directory, bool integrated, const QString& transferKey)
{
    if (directory.isEmpty() && !integrated)
        return;
    // Not with --cd: nothing would start in a directory that is gone. Its name
    // comes from a program, so it is never part of a command.
    program.commandLine += u" --exec sh"_s + runStart + (integrated ? QString() : u" - plain"_s);
    program.environment.insert(startVariable, unixShellScript());
    program.environment.insert(directoryVariable, directory);
    if (integrated)
        program.environment.insert(transferVariable, transferKey);
    // The names of variables that WSL takes over: only on the way there, and
    // one of them as a path.
    QStringList shared = program.environment.value(u"WSLENV"_s).split(u':', Qt::SkipEmptyParts);
    shared << startVariable + u"/u"_s << directoryVariable + u"/up"_s << transferVariable + u"/u"_s;
    program.environment.insert(u"WSLENV"_s, shared.join(u':'));
}

} // namespace

void prepareShell(LocalProgram& program, const QString& directory, bool integrated, const QString& transferKey)
{
    const QStringList command = QProcess::splitCommand(program.commandLine);
    const QString path = QDir::fromNativeSeparators(command.value(0)).toLower();
    const QString name = path.section(u'/', -1).remove(u".exe"_s);
    const QStringList arguments = command.sliced(std::min<qsizetype>(1, command.size()));
    const auto only = [&arguments](const QStringList& known) {
        return std::ranges::all_of(arguments, [&known](const QString& argument) {
            return known.contains(argument, Qt::CaseInsensitive);
        });
    };
    if (name == u"wsl") {
        if (!WslArguments(arguments).hasCommand)
            prepareWsl(program, directory, integrated, transferKey);
    } else if (!integrated) {
        return;
    } else if (name == u"cmd") {
        // The prompt is all that cmd can be told to do, and it looks as before.
        program.environment.insert(u"PROMPT"_s, u"$e]9;9;$P$e\\$e_$e\\$e]133;A$e\\"_s
            + program.environment.value(u"PROMPT"_s, u"$P$G"_s) + u"$e]133;B$e\\"_s);
    } else if ((name == u"pwsh" || name == u"powershell")
               && only({u"-NoLogo"_s, u"-NoProfile"_s, u"-NoExit"_s, u"-Login"_s})) {
        // As a command and not as a file: many computers allow no script files.
        const QString report = powerShellScript();
        Q_ASSERT(!report.contains(u'"'));
        program.commandLine += u" -NoExit -Command \""_s + report + u'"';
    } else if (path.endsWith(u"/bin/bash.exe"_s) && only({u"-i"_s, u"-l"_s, u"--login"_s})
               && (arguments.contains(u"-l"_s) || arguments.contains(u"--login"_s))) {
        program.commandLine = u'"' + command.first() + u'"' + runStart;
        program.environment.insert(startVariable, unixShellScript());
        program.environment.insert(u"SHELL"_s, u"/usr/bin/bash"_s);
    }
}

std::optional<ShellTransfer> ShellTransfer::parse(const QString& command, const QString& key)
{
    QStringList parts = command.split(u';');
    if (parts.size() < 4 || parts.at(0) != u"7879" || parts.at(1) != key || (parts.at(2) != u"sz" && parts.at(2) != u"rz"))
        return {};
    ShellTransfer transfer{.toUser = parts.at(2) == u"sz"};
    for (const QString& path : parts.sliced(3))
        transfer.paths << QUrl::fromPercentEncoding(path.toUtf8());
    return transfer;
}

} // namespace muxora
