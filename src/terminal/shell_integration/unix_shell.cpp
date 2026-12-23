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

} // namespace

QString unixShellScript()
{
    return file(u"start.sh"_s)
        .replace(u"@bashrc@\n"_s, file(u"bashrc"_s))
        .replace(u"@zshenv@\n"_s, file(u"zshenv"_s));
}

RemoteShell remoteShell(const QString& directory, const QStringList& environment)
{
    // Terminals ignore it, as it is no command they know.
    const auto mark = u"\\033]muxora\\033\\\\"_s;
    const auto quoted = [](QString text) {
        // Those cannot be in the script, see below.
        const bool usable = std::ranges::none_of(text, [](QChar c) { return c.category() == QChar::Other_Control; });
        return u'\'' + (usable ? text.replace(u'\'', u"'\\''"_s) : QString()) + u'\'';
    };
    QString exports;
    for (const QString& variable : environment)
        exports += u"export "_s + quoted(variable) + u'\n';
    QString script = file(u"remote.sh"_s).replace(u"@mark@"_s, mark).replace(u"@environment@\n"_s, exports)
                         .replace(u"@directory@"_s, quoted(directory)) + unixShellScript();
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
