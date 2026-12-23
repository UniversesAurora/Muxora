#include "shell_integration.hpp"

#include "platform/windows/conpty_transport.hpp"
#include "terminal/profiles/shell_paths.hpp"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

const auto startVariable = u"MUXORA_START"_s;
const auto directoryVariable = u"MUXORA_DIRECTORY"_s;
// Goes through several programs that each take quotes in their own way, so
// the script itself is in the variable.
const auto runStart = uR"( -c "eval \"$MUXORA_START\"")"_s;

QString script(const QString& name)
{
    QFile file(u":/muxora/shell_integration/"_s + name);
    const bool open = file.open(QIODevice::ReadOnly);
    Q_ASSERT(open);
    return QString::fromUtf8(file.readAll());
}

QString startScript()
{
    return script(u"start.sh"_s)
        .replace(u"@bashrc@\n"_s, script(u"bashrc"_s))
        .replace(u"@zshenv@\n"_s, script(u"zshenv"_s));
}

void prepareWsl(LocalProgram& program, const QString& directory, bool integrated)
{
    if (directory.isEmpty() && !integrated)
        return;
    // Not with --cd: nothing would start in a directory that is gone. Its name
    // comes from a program, so it is never part of a command.
    program.commandLine += u" --exec sh"_s + runStart + (integrated ? QString() : u" - plain"_s);
    program.environment.insert(startVariable, startScript());
    program.environment.insert(directoryVariable, directory);
    // The names of variables that WSL takes over: only on the way there, and
    // one of them as a path.
    QStringList shared = program.environment.value(u"WSLENV"_s).split(u':', Qt::SkipEmptyParts);
    shared << startVariable + u"/u"_s << directoryVariable + u"/up"_s;
    program.environment.insert(u"WSLENV"_s, shared.join(u':'));
}

} // namespace

void prepareShell(LocalProgram& program, const QString& directory, bool integrated)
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
            prepareWsl(program, directory, integrated);
    } else if (!integrated) {
        return;
    } else if (name == u"cmd") {
        // The prompt is all that cmd can be told to do, and it looks as before.
        program.environment.insert(u"PROMPT"_s, u"$e]9;9;$P$e\\$e]133;A$e\\"_s
            + program.environment.value(u"PROMPT"_s, u"$P$G"_s) + u"$e]133;B$e\\"_s);
    } else if ((name == u"pwsh" || name == u"powershell")
               && only({u"-NoLogo"_s, u"-NoProfile"_s, u"-NoExit"_s, u"-Login"_s})) {
        // As a command and not as a file: many computers allow no script files.
        const QString report = script(u"report.ps1"_s);
        Q_ASSERT(!report.contains(u'"'));
        program.commandLine += u" -NoExit -Command \""_s + report + u'"';
    } else if (path.endsWith(u"/bin/bash.exe"_s) && only({u"-i"_s, u"-l"_s, u"--login"_s})
               && (arguments.contains(u"-l"_s) || arguments.contains(u"--login"_s))) {
        program.commandLine = u'"' + command.first() + u'"' + runStart;
        program.environment.insert(startVariable, startScript());
        program.environment.insert(u"SHELL"_s, u"/usr/bin/bash"_s);
    }
}

} // namespace muxora
