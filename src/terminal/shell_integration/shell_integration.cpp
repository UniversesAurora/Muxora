#include "shell_integration.hpp"

#include "platform/windows/system_probe.hpp"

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

// Where the block is, with the line break before it.
struct Block {
    qsizetype start = -1;
    qsizetype end = -1;
};

Block blockIn(const QByteArray& text)
{
    // The line breaks around it may be of either kind.
    const qsizetype start = text.indexOf(beginning.chopped(1));
    const qsizetype last = start < 0 ? -1 : text.indexOf(ending.chopped(1), start);
    if (last < 0 || (start > 0 && text.at(start - 1) != '\n'))
        return {};
    Block block{start, last + ending.size() - 1};
    if (block.end < text.size() && text.at(block.end) == '\r')
        ++block.end;
    if (block.end < text.size() && text.at(block.end) == '\n')
        ++block.end;
    if (block.start > 0)
        --block.start;
    if (block.start > 0 && text.at(block.start - 1) == '\r')
        --block.start;
    return block;
}

} // namespace

QByteArray ShellIntegration::without(const QByteArray& text)
{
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
    if (const qsizetype at = command.indexOf(u"-d"_s); shell == Shell::Wsl && at >= 0)
        distribution_ = command.sliced(at, std::min<qsizetype>(2, command.size() - at));
    if (shell != Shell::Wsl)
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
    ask(distribution_ + QStringList{u"--exec"_s, u"sh"_s, u"-s"_s}, script(u"startup_file.sh"_s),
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
            done({});
        });
}

void ShellIntegration::readFile(const Done& done)
{
    QFile file(file_);
    text_.clear();
    if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly))
            return done(file.errorString());
        text_ = file.readAll();
        if (text_.startsWith("\xff\xfe") || text_.startsWith("\xfe\xff"))
            return done(QCoreApplication::translate("Muxora", "This file is not UTF-8 text and was left as it is: %1")
                            .arg(QDir::toNativeSeparators(file_)));
    }
    done({});
}

void ShellIntegration::save(const QByteArray& text, Done done)
{
    if (shell_ == Shell::Wsl) {
        // Written over, not replaced: it may be a link, and has its rights.
        QByteArray name = file_.toUtf8();
        name.replace('\'', "'\\''");
        ask(distribution_ + QStringList{u"--exec"_s, u"sh"_s, u"-s"_s},
            "base64 -d > '" + name + "' <<'END'\n" + text.toBase64() + "\nEND\n",
            [this, text, done](const QByteArray&, const QString& error) {
                if (error.isEmpty())
                    text_ = text;
                done(error);
            });
        return;
    }
    QString error;
    QSaveFile file(file_); // Follows a link.
    if (!QDir().mkpath(QFileInfo(file_).absolutePath()) || !file.open(QIODevice::WriteOnly)
        || file.write(text) != text.size() || !file.commit())
        error = file.errorString();
    else
        text_ = text;
    QMetaObject::invokeMethod(this, [done, error] { done(error); }, Qt::QueuedConnection);
}

} // namespace muxora
