#include "unix_shell.hpp"

#include <QFile>
#include <QUrl>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

QString file(const QString& name)
{
    QFile file(u":/muxora/shell_integration/"_s + name);
    const bool open = file.open(QIODevice::ReadOnly);
    Q_ASSERT(open);
    return QString::fromUtf8(file.readAll());
}

QString unixShellScript(bool withTransfer)
{
    return file(u"start.sh"_s)
        .replace(u"@bashrc@\n"_s, file(u"bashrc"_s))
        .replace(u"@zshenv@\n"_s, file(u"zshenv"_s))
        .replace(u"@fish@\n"_s, file(u"fish"_s))
        .replace(u"@transfer@\n"_s, withTransfer ? file(u"transfer"_s) : QString());
}

} // namespace

QString unixShellScript()
{
    return unixShellScript(true);
}

RemoteShell remoteShell(const RemoteShellOptions& options)
{
    // Terminals ignore it, as it is no command they know.
    const auto mark = u"\\033]muxora\\033\\\\"_s;
    const auto quoted = [](QString text) {
        // Those cannot be in the script, see below.
        const bool usable = std::ranges::none_of(text, [](QChar c) { return c.category() == QChar::Other_Control; });
        return u'\'' + (usable ? text.replace(u'\'', u"'\\''"_s) : QString()) + u'\'';
    };
    // The directory last, as it can have any name, also one of these.
    // SSH sessions do not use the WSL file-transfer shim (`MUXORA_FILES`), and
    // non-reporting sessions exec the login shell directly from remote.sh.
    QString script = file(u"remote.sh"_s).replace(u"@mark@"_s, mark).replace(u"@asks@"_s, options.asksForVariables ? u"1"_s : QString())
                         .replace(u"@session@"_s, quoted(options.tmuxSession)).replace(u"@missing@"_s, quoted(options.withoutTmux))
                         .replace(u"@reports@"_s, options.reports ? u"1"_s : QString()).replace(u"@directory@"_s, quoted(options.directory));
    if (options.reports)
        script += unixShellScript(false);
    // The server hands the command to the user's shell, whichever that is. So
    // it has nothing that shells read differently: as in kitty, characters
    // that are special in quotes are replaced by others until sh has it. Not
    // by a carriage return, which Bash on Windows drops.
    script.replace(u'\'', u'\v').replace(u'\\', u'\f').replace(u'\n', u'\a').replace(u'!', u'\b');
    // It also takes along the variables that the shell was started with, where
    // the system tells.
    const QString command = file(u"remote_command.sh"_s).trimmed().replace(u"@script@"_s, script);
    return {command.toUtf8(), "\x1b]muxora\x1b\\"};
}

QByteArray remoteVariables(const QStringList& variables)
{
    QByteArray lines;
    for (const QString& variable : variables) {
        if (std::ranges::none_of(variable, [](QChar c) { return c.category() == QChar::Other_Control; }))
            lines += variable.toUtf8() + '\r';
    }
    return lines + '\r';
}

std::optional<ReportedDirectory> ReportedDirectory::parse(const QString& report)
{
    const auto scheme = "file://"_L1;
    const qsizetype start = report.indexOf(u'/', scheme.size());
    if (!report.startsWith(scheme, Qt::CaseInsensitive) || start < 0)
        return {};
    return ReportedDirectory{report.sliced(scheme.size(), start - scheme.size()),
                             QUrl::fromPercentEncoding(report.sliced(start).toUtf8())};
}

} // namespace muxora
