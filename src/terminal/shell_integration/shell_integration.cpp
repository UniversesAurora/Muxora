#include "shell_integration.hpp"

#include "platform/windows/system_probe.hpp"
#include "terminal/profiles/shell_paths.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

const QByteArray beginning = "# >>> Muxora shell integration >>>\n";
const QByteArray ending = "# <<< Muxora shell integration <<<\n";

QByteArray script(const QString& name)
{
    QFile file(u":/muxora/shell_integration/"_s + name);
    const bool open = file.open(QIODevice::ReadOnly);
    Q_ASSERT(open);
    return file.readAll();
}

// Where the lines that consist of this mark start.
QList<qsizetype> linesOf(const QByteArray& text, const QByteArray& mark)
{
    const QByteArray line = mark.chopped(1); // The line break may be of either kind.
    QList<qsizetype> found;
    for (qsizetype at = text.indexOf(line); at >= 0; at = text.indexOf(line, at + 1)) {
        const QByteArrayView after = QByteArrayView(text).sliced(at + line.size());
        if ((at == 0 || text.at(at - 1) == '\n') && (after.isEmpty() || after.startsWith('\n') || after.startsWith("\r\n")))
            found << at;
    }
    return found;
}

// Where the block is, with the line break before it.
struct Block {
    qsizetype start = -1;
    qsizetype end = -1;
};

Block blockIn(const QByteArray& text)
{
    const QList<qsizetype> starts = linesOf(text, beginning);
    if (starts.isEmpty())
        return {};
    Block block{starts.first(), linesOf(text, ending).first() + ending.size() - 1};
    const bool windows = text.at(block.start + beginning.size() - 1) == '\r';
    if (block.end < text.size())
        block.end += text.at(block.end) == '\r' ? 2 : 1;
    if (block.start > 0)
        --block.start;
    // Of the same kind as the others of the block: a lone '\r' is not ours.
    if (windows && block.start > 0 && text.at(block.start - 1) == '\r')
        --block.start;
    return block;
}

} // namespace

bool ShellIntegration::intact(const QByteArray& text)
{
    const QList<qsizetype> starts = linesOf(text, beginning);
    const QList<qsizetype> ends = linesOf(text, ending);
    return starts.size() == ends.size() && (starts.isEmpty() || (starts.size() == 1 && starts.first() < ends.first()));
}

QByteArray ShellIntegration::without(const QByteArray& text)
{
    Q_ASSERT(intact(text));
    const Block block = blockIn(text);
    return block.start < 0 ? text : text.first(block.start) + text.sliced(block.end);
}

QByteArray ShellIntegration::with(const QByteArray& text, const QByteArray& lines)
{
    const Block old = blockIn(text);
    const qsizetype at = old.start < 0 ? text.size() : old.start;
    const QByteArray rest = without(text);
    QByteArray block = beginning + lines + ending;
    if (at > 0)
        block.prepend('\n');
    if (rest.contains("\r\n"))
        block.replace("\n", "\r\n");
    return rest.first(at) + block + rest.sliced(at);
}

ShellIntegration::ShellIntegration(Shell shell, QStringList command)
    : shell_(shell)
    , program_(command.takeFirst())
{
    if (shell == Shell::Wsl)
        target_ = wslTarget(command);
    else
        lines_ = script(shell == Shell::PowerShell ? u"report.ps1"_s : u"report.bash"_s);
}

std::unique_ptr<ShellIntegration> ShellIntegration::create(const QString& commandLine, const SystemProbe& system)
{
    const QStringList command = QProcess::splitCommand(commandLine);
    const QString program = QDir::fromNativeSeparators(command.value(0)).toLower();
    const QString name = program.section(u'/', -1).remove(u".exe"_s);
    std::unique_ptr<ShellIntegration> result;
    if (name == u"pwsh" || name == u"powershell") {
        result.reset(new ShellIntegration(Shell::PowerShell, command));
    } else if (name == u"wsl") {
        result.reset(new ShellIntegration(Shell::Wsl, command));
    } else if (program.endsWith(u"/bin/bash.exe"_s)) {
        result.reset(new ShellIntegration(Shell::GitBash, command));
        const QString home = system.environment(u"HOME"_s);
        result->file_ = (home.isEmpty() ? system.environment(u"USERPROFILE"_s) : home) + u"/.bashrc"_s;
    }
    return result;
}

QString ShellIntegration::lines() const
{
    return QString::fromUtf8(lines_).trimmed();
}

bool ShellIntegration::installed() const
{
    return blockIn(text_).start >= 0;
}

void ShellIntegration::ask(const QStringList& arguments, const QByteArray& input,
                           std::function<void(const QByteArray& output, const QString& error)> answered)
{
    auto* process = new QProcess(this);
    const auto finish = [process, answered = std::move(answered)] {
        const bool well = process->error() == QProcess::UnknownError && process->exitStatus() == QProcess::NormalExit
            && process->exitCode() == 0;
        const QByteArray said = process->readAllStandardError().trimmed();
        process->deleteLater();
        answered(process->readAllStandardOutput(),
                 well ? QString() : said.isEmpty() ? process->errorString() : QString::fromUtf8(said));
    };
    connect(process, &QProcess::finished, this, finish);
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish();
    });
    process->start(program_, arguments);
    process->write(input);
    process->closeWriteChannel();
}

void ShellIntegration::load(Done done)
{
    if (shell_ == Shell::GitBash) {
        QMetaObject::invokeMethod(this, [this, done] { readFile(done); }, Qt::QueuedConnection);
        return;
    }
    if (shell_ == Shell::PowerShell) {
        const auto question = u"[Console]::OutputEncoding = [Text.Encoding]::UTF8; $PROFILE; Get-ExecutionPolicy"_s;
        ask({u"-NoLogo"_s, u"-NoProfile"_s, u"-NonInteractive"_s, u"-Command"_s, question}, {},
            [this, done](const QByteArray& output, const QString& error) {
                const QStringList answers = QString::fromUtf8(output).split(u'\n');
                if (!error.isEmpty() || answers.size() < 2)
                    return done(error.isEmpty() ? QString::fromUtf8(output) : error);
                // With these it would complain at every start instead.
                if (const QString policy = answers.at(1).trimmed(); policy == u"Restricted" || policy == u"AllSigned")
                    return done(QCoreApplication::translate("Muxora", "This PowerShell does not run scripts (its execution "
                                                                      "policy is %1), so it cannot be configured.")
                                    .arg(policy));
                file_ = answers.first().trimmed();
                readFile(done);
            });
        return;
    }
    ask(target_ + QStringList{u"--exec"_s, u"sh"_s, u"-s"_s}, script(u"startup_file.sh"_s),
        [this, done](const QByteArray& output, const QString& error) {
            if (!error.isEmpty())
                return done(error);
            const qsizetype line = output.indexOf('\n');
            file_ = QString::fromUtf8(output.first(std::max<qsizetype>(line, 0)));
            if (!file_.endsWith(u"rc"_s))
                return done(QCoreApplication::translate("Muxora", "Only PowerShell, Bash and Zsh can be configured, "
                                                                  "and this is another shell: %1").arg(file_));
            lines_ = script(file_.endsWith(u".zshrc"_s) ? u"report.zsh"_s : u"report.bash"_s);
            text_ = output.sliced(line + 1);
            checkMarks(done);
        });
}

QByteArray ShellIntegration::contents(QString* error) const
{
    QFile file(file_);
    if (!file.exists())
        return {};
    QByteArray text;
    if (file.open(QIODevice::ReadOnly))
        text = file.readAll();
    if (file.error() != QFile::NoError)
        *error = file.errorString();
    return text;
}

void ShellIntegration::readFile(const Done& done)
{
    QString error;
    text_ = contents(&error);
    if (!error.isEmpty())
        return done(error);
    if (text_.startsWith("\xff\xfe") || text_.startsWith("\xfe\xff"))
        return done(QCoreApplication::translate("Muxora", "This file is not UTF-8 text and was left as it is: %1")
                        .arg(QDir::toNativeSeparators(file_)));
    checkMarks(done);
}

void ShellIntegration::checkMarks(const Done& done)
{
    done(intact(text_) ? QString()
                       : QCoreApplication::translate("Muxora", "The marks around the lines that Muxora added are damaged. "
                                                               "Please take the lines out yourself: %1")
                             .arg(shell_ == Shell::Wsl ? file_ : QDir::toNativeSeparators(file_)));
}

void ShellIntegration::save(const QByteArray& text, Done done)
{
    // The user may have gone on editing while the question was open.
    const QString changed = QCoreApplication::translate("Muxora", "The file was changed in the meantime and left as it is. "
                                                                  "Please try again.");
    if (shell_ == Shell::Wsl) {
        QByteArray name = file_.toUtf8();
        name.replace('\'', "'\\''");
        QByteArray commands = script(u"replace_file.sh"_s);
        commands.replace("@file@", "'" + name + "'");
        commands.replace("@before@", text_.toBase64());
        commands.replace("@after@", text.toBase64());
        ask(target_ + QStringList{u"--exec"_s, u"sh"_s, u"-s"_s}, commands,
            [this, text, done, changed](const QByteArray& output, const QString& error) {
                if (error.isEmpty() && !output.isEmpty())
                    return done(changed);
                if (error.isEmpty())
                    text_ = text;
                done(error);
            });
        return;
    }
    QString error;
    if (const QByteArray now = contents(&error); error.isEmpty() && now != text_)
        error = changed;
    if (error.isEmpty()) {
        QSaveFile file(file_); // Follows a link.
        if (!QDir().mkpath(QFileInfo(file_).absolutePath()) || !file.open(QIODevice::WriteOnly)
            || file.write(text) != text.size() || !file.commit())
            error = file.errorString();
        else
            text_ = text;
    }
    QMetaObject::invokeMethod(this, [done, error] { done(error); }, Qt::QueuedConnection);
}

} // namespace muxora
