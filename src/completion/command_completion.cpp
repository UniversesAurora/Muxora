#include "command_completion.hpp"

#include "common/save_file.hpp"
#include "common/shell_quote.hpp"
#include "files/local_files.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMetaObject>
#include <QProcess>
#include <QScopedValueRollback>
#include <QThread>
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <span>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr int maxCachedDirectoriesPerHost = 32;
constexpr int maxCachedCommandsPerHost = 32;
constexpr int maxStatSymlinksPerListing = 16;
constexpr qsizetype maxDynamicOutputBytes = 256 * 1024;
constexpr int processPollSliceMs = 50;

bool hasControlCharacters(QStringView text) noexcept
{
    return std::ranges::any_of(text, [](QChar ch) { return ch.category() == QChar::Other_Control; });
}

QString commandCacheKey(const QString& directoryKey, const QStringList& command)
{
    QString key = directoryKey;
    for (const QString& part : command) {
        key.append(QChar(0));
        key.append(part);
    }
    return key;
}

bool isWindowsDrivePrefix(QStringView text) noexcept
{
    return text.size() >= 2 && text[1] == u':'
        && ((text[0] >= u'a' && text[0] <= u'z') || (text[0] >= u'A' && text[0] <= u'Z'));
}

bool looksLikeAssignmentName(QStringView name) noexcept
{
    if (name.isEmpty() || name.front().isDigit())
        return false;
    return std::ranges::all_of(name, [](QChar ch) { return ch.isLetterOrNumber() || ch == u'_'; });
}

enum class QuoteKind : quint8 {
    None,
    Single,
    Double,
};

struct PathQuery {
    bool applicable = false;
    bool atCommandPosition = false;
    bool directoriesOnly = false;
    bool filesOnly = false;
    QuoteKind quote = QuoteKind::None;
    QString directory; // As written in the shell (unescaped), without trailing file prefix.
    QString namePrefix;
    qsizetype tokenOffset = 0;
    qsizetype nameOffset = 0;
};

PathQuery parsePathQuery(QStringView input)
{
    QuoteKind quote = QuoteKind::None;
    QString currentWord;
    QString commandName;
    int completedWords = 0;
    bool afterRedirection = false;
    qsizetype tokenStart = 0;
    QuoteKind tokenQuote = QuoteKind::None;

    const auto finishWord = [&](qsizetype nextStart) {
        if (!currentWord.isEmpty()) {
            if (completedWords == 0) {
                const qsizetype eq = currentWord.indexOf(u'=');
                if (eq <= 0 || !looksLikeAssignmentName(QStringView(currentWord).first(eq)))
                    commandName = currentWord;
            }
            if (!commandName.isEmpty())
                ++completedWords;
            currentWord.clear();
        }
        tokenStart = nextStart;
        tokenQuote = QuoteKind::None;
    };

    const auto resetSimpleCommand = [&](qsizetype nextStart) {
        currentWord.clear();
        commandName.clear();
        completedWords = 0;
        afterRedirection = false;
        tokenStart = nextStart;
        tokenQuote = QuoteKind::None;
    };

    for (qsizetype i = 0; i < input.size(); ++i) {
        const QChar ch = input[i];
        if (quote == QuoteKind::Single) {
            if (ch == u'\'')
                quote = QuoteKind::None;
            else
                currentWord.append(ch);
            continue;
        }
        if (quote == QuoteKind::Double) {
            if (ch == u'\\' && i + 1 < input.size()) {
                const QChar next = input[i + 1];
                if (next == u'"' || next == u'\\' || next == u'$' || next == u'`') {
                    currentWord.append(next);
                    ++i;
                    continue;
                }
            }
            if (ch == u'"')
                quote = QuoteKind::None;
            else
                currentWord.append(ch);
            continue;
        }

        if (ch == u'\\') {
            if (i + 1 < input.size())
                currentWord.append(input[++i]);
            continue;
        }
        if (ch == u'\'' || ch == u'"') {
            if (currentWord.isEmpty() && tokenStart == i)
                tokenQuote = ch == u'\'' ? QuoteKind::Single : QuoteKind::Double;
            quote = ch == u'\'' ? QuoteKind::Single : QuoteKind::Double;
            continue;
        }
        if (ch == u'|' || ch == u';' || ch == u'&' || ch == u'\n') {
            resetSimpleCommand(i + 1);
            continue;
        }
        if (ch == u'<' || ch == u'>') {
            finishWord(i + 1);
            afterRedirection = true;
            continue;
        }
        if (ch.isSpace()) {
            finishWord(i + 1);
            continue;
        }
        currentWord.append(ch);
    }

    const bool atCommand = commandName.isEmpty() && !afterRedirection;

    // Split `--flag=/path` or `VAR=/path` so replacement starts after `=`.
    qsizetype pathStart = tokenStart;
    if (tokenQuote == QuoteKind::None) {
        const QStringView rawToken = input.sliced(tokenStart);
        const qsizetype eq = rawToken.indexOf(u'=');
        if (eq > 0) {
            const QStringView lhs = rawToken.first(eq);
            const bool optionValue = !atCommand && lhs.startsWith(u'-')
                && std::ranges::none_of(lhs, [](QChar c) { return c == u'/' || c == u'\'' || c == u'"'; });
            const bool envValue = looksLikeAssignmentName(lhs);
            if (optionValue || envValue) {
                pathStart = tokenStart + eq + 1;
                if (pathStart < input.size() && (input[pathStart] == u'\'' || input[pathStart] == u'"'))
                    tokenQuote = input[pathStart] == u'\'' ? QuoteKind::Single : QuoteKind::Double;
            }
        }
    }

    // Parse the path span `[pathStart, input.size())` to locate the last path separator
    // and track the quote state active at the replacement start so closed quoted paths
    // (for example `cat "docs/pa"`) re-close their opening quote instead of dropping it.
    qsizetype contentStart = pathStart;
    QuoteKind quoteAtStart = QuoteKind::None;
    if (tokenQuote != QuoteKind::None
        && contentStart < input.size() && (input[contentStart] == u'\'' || input[contentStart] == u'"')) {
        ++contentStart;
        quoteAtStart = tokenQuote;
    }

    QString unescaped;
    qsizetype lastSepUnescaped = -1;
    qsizetype afterLastSepRaw = contentStart;
    bool sawSeparator = false;
    QuoteKind quoteAtLastSep = quoteAtStart;

    QuoteKind innerQuote = quoteAtStart;
    for (qsizetype i = contentStart; i < input.size(); ++i) {
        const QChar ch = input[i];
        if (innerQuote == QuoteKind::Single) {
            if (ch == u'\'') {
                innerQuote = QuoteKind::None;
                continue;
            }
        } else if (innerQuote == QuoteKind::Double) {
            if (ch == u'\\' && i + 1 < input.size()) {
                const QChar next = input[i + 1];
                if (next == u'"' || next == u'\\' || next == u'$' || next == u'`') {
                    unescaped.append(next);
                    ++i;
                    continue;
                }
            }
            if (ch == u'"') {
                innerQuote = QuoteKind::None;
                continue;
            }
        } else {
            if (ch == u'\\') {
                if (i + 1 < input.size())
                    unescaped.append(input[++i]);
                continue;
            }
            if (ch == u'\'' || ch == u'"') {
                innerQuote = ch == u'\'' ? QuoteKind::Single : QuoteKind::Double;
                continue;
            }
        }

        if (ch == u'/') {
            sawSeparator = true;
            lastSepUnescaped = unescaped.size();
            afterLastSepRaw = i + 1;
            quoteAtLastSep = innerQuote;
        }
        unescaped.append(ch);
    }

    // At command position, only explicit paths (`./`, `../`, `~/`, `/...`, `dir/...`) complete files;
    // bare words like `git` are command names, not filenames in the working directory.
    const bool effectivelyCommand = atCommand && pathStart == tokenStart;
    if (effectivelyCommand && !sawSeparator)
        return {};
    // An unflagged `-` argument without a path separator is an option, not a filename.
    if (!effectivelyCommand && !sawSeparator && unescaped.startsWith(u'-'))
        return {};

    PathQuery result;
    result.applicable = true;
    result.atCommandPosition = effectivelyCommand;
    const QString baseCmd = QDir::fromNativeSeparators(commandName).section(u'/', -1).toLower();
    result.directoriesOnly = baseCmd == u"cd" || baseCmd == u"pushd" || baseCmd == u"rmdir";
    result.quote = sawSeparator ? quoteAtLastSep : quoteAtStart;
    result.tokenOffset = pathStart;
    result.nameOffset = afterLastSepRaw;

    if (lastSepUnescaped >= 0) {
        result.directory = lastSepUnescaped == 0 ? u"/"_s : unescaped.first(lastSepUnescaped);
        result.namePrefix = unescaped.sliced(lastSepUnescaped + 1);
    } else {
        result.namePrefix = unescaped;
    }
    return result;
}

using shell_quote::isPosixSpecial;

QString escapePosixUnquoted(QStringView text)
{
    QString out;
    out.reserve(text.size() + 4);
    for (const QChar ch : text) {
        if (isPosixSpecial(ch))
            out.append(u'\\');
        out.append(ch);
    }
    return out;
}

QString escapePosixDoubleQuoted(QStringView text)
{
    QString out;
    out.reserve(text.size() + 4);
    for (const QChar ch : text) {
        if (ch == u'"' || ch == u'\\' || ch == u'$' || ch == u'`')
            out.append(u'\\');
        out.append(ch);
    }
    return out;
}

// Formats a single POSIX shell argument value (such as a dynamic spec candidate)
// for keystroke insertion according to the active quote state.
void formatArgumentValue(const QString& value,
                         QStringView rawToken,
                         qsizetype tokenOffset,
                         QString& insertText,
                         qsizetype& replaceOffset,
                         qsizetype& replaceLength)
{
    replaceOffset = tokenOffset;
    replaceLength = rawToken.size();

    QuoteKind quote = QuoteKind::None;
    if (!rawToken.isEmpty() && (rawToken.front() == u'\'' || rawToken.front() == u'"')) {
        quote = rawToken.front() == u'\'' ? QuoteKind::Single : QuoteKind::Double;
        ++replaceOffset;
        --replaceLength;
    }

    switch (quote) {
    case QuoteKind::None:
        insertText = escapePosixUnquoted(value);
        return;
    case QuoteKind::Double:
        insertText = escapePosixDoubleQuoted(value) + u'"';
        return;
    case QuoteKind::Single: {
        QString escaped = value;
        escaped.replace(u'\'', u"'\\''"_s);
        insertText = escaped + u'\'';
        return;
    }
    }
}

// Formats a directory entry for display and for keystroke insertion.
void formatPathCandidate(const CommandCompletion::DirectoryEntry& entry,
                         const PathQuery& pathQuery,
                         qsizetype inputLength,
                         QString& displayText,
                         QString& insertText,
                         qsizetype& replaceOffset,
                         qsizetype& replaceLength)
{
    const QString suffix = entry.isDirectory ? u"/"_s : QString();
    displayText = entry.name + suffix;
    replaceOffset = pathQuery.nameOffset;
    replaceLength = inputLength - pathQuery.nameOffset;

    switch (pathQuery.quote) {
    case QuoteKind::None:
        insertText = escapePosixUnquoted(entry.name) + suffix;
        return;
    case QuoteKind::Double:
        insertText = escapePosixDoubleQuoted(entry.name) + (entry.isDirectory ? suffix : u"\""_s);
        return;
    case QuoteKind::Single: {
        QString escaped = entry.name;
        escaped.replace(u'\'', u"'\\''"_s);
        insertText = escaped + (entry.isDirectory ? suffix : u"'"_s);
        return;
    }
    }
}

QString resolveDirectoryKey(const QString& directory, const QString& workingDirectory)
{
    if (directory.isEmpty())
        return workingDirectory.isEmpty() ? u"."_s : QDir::fromNativeSeparators(workingDirectory);
    const QString norm = QDir::fromNativeSeparators(directory);
    if (norm == u"~" || norm.startsWith(u"~/"_s) || norm.startsWith(u'/'))
        return QDir::cleanPath(norm);
    if (workingDirectory.isEmpty())
        return QDir::cleanPath(norm);
    return QDir::cleanPath(QDir::fromNativeSeparators(workingDirectory) + u'/' + norm);
}

CommandCompletion::Candidate::Kind specKind(CommandSpecs::CandidateKind kind)
{
    using Kind = CommandCompletion::Candidate::Kind;
    switch (kind) {
    case CommandSpecs::CandidateKind::Subcommand: return Kind::Subcommand;
    case CommandSpecs::CandidateKind::Option: return Kind::Option;
    case CommandSpecs::CandidateKind::Value: break;
    }
    return Kind::Value;
}

} // namespace

// Serialized non-blocking background queue for history file reads, writes and clears.
// Drains queued persistence tasks on normal application exit while staying non-blocking
// when ordinary terminals close.
struct CommandCompletion::PersistQueue : std::enable_shared_from_this<PersistQueue> {
    static std::shared_ptr<PersistQueue> shared()
    {
        static const auto instance = std::make_shared<PersistQueue>();
        return instance;
    }

    void ensureQuitHook()
    {
        QCoreApplication* app = QCoreApplication::instance();
        if (!app || !QThread::isMainThread())
            return;
        const std::scoped_lock lock(mutex);
        if (hookedApp == app)
            return;
        hookedApp = app;
        QObject::connect(app, &QCoreApplication::aboutToQuit, app,
                         [self = shared_from_this()] { self->drain(); },
                         Qt::DirectConnection);
    }

    void post(std::function<void()> task)
    {
        ensureQuitHook();
        const std::scoped_lock lock(mutex);
        tasks.push_back(std::move(task));
        ready.notify_one();
        if (std::exchange(running, true))
            return;
        std::thread([self = shared_from_this()] {
            for (;;) {
                std::function<void()> next;
                {
                    std::unique_lock lock(self->mutex);
                    if (!self->ready.wait_for(lock, std::chrono::seconds(2), [&] { return !self->tasks.empty(); })) {
                        self->running = false;
                        self->idle.notify_all();
                        return;
                    }
                    next = std::move(self->tasks.front());
                    self->tasks.pop_front();
                    self->busy = true;
                }
                next();
                {
                    const std::scoped_lock lock(self->mutex);
                    self->busy = false;
                    if (self->tasks.empty())
                        self->idle.notify_all();
                }
            }
        }).detach();
    }

    void drain()
    {
        std::unique_lock lock(mutex);
        idle.wait(lock, [&] { return tasks.empty() && !busy; });
    }

    void setError(const QString& path, const QString& error)
    {
        const std::scoped_lock lock(mutex);
        if (error.isEmpty())
            pathErrors.remove(path);
        else
            pathErrors.insert(path, error);
    }

    void clearDirectoryErrors(const QString& directory)
    {
        const QString prefix = QDir::cleanPath(directory) + u'/';
        const std::scoped_lock lock(mutex);
        for (auto it = pathErrors.begin(); it != pathErrors.end();) {
            if (QDir::cleanPath(it.key()).startsWith(prefix))
                it = pathErrors.erase(it);
            else
                ++it;
        }
    }

    [[nodiscard]] QString errorFor(const QString& path) const
    {
        const std::scoped_lock lock(mutex);
        return pathErrors.value(path);
    }

    mutable std::mutex mutex;
    std::condition_variable ready;
    std::condition_variable idle;
    std::deque<std::function<void()>> tasks;
    QHash<QString, QString> pathErrors;
    QPointer<QCoreApplication> hookedApp;
    bool running = false;
    bool busy = false;
};

const QList<QStringList>& CommandCompletion::allowedDynamicCommands()
{
    static const QList<QStringList> commands = [] {
        QList<QStringList> out;
        QFile file(u":/muxora/completion/allowed_dynamic_commands.json"_s);
        if (!file.open(QIODevice::ReadOnly))
            return out;
        const QJsonArray entries = QJsonDocument::fromJson(file.readAll()).array();
        out.reserve(entries.size());
        for (const QJsonValue& entry : entries) {
            const QJsonArray argv = entry.toArray();
            QStringList command;
            command.reserve(argv.size());
            bool valid = !argv.isEmpty();
            for (const QJsonValue& arg : argv) {
                if (!arg.isString() || arg.toString().isEmpty()) {
                    valid = false;
                    break;
                }
                command.append(arg.toString());
            }
            if (valid)
                out.append(std::move(command));
        }
        return out;
    }();
    return commands;
}

bool CommandCompletion::isAllowedDynamicCommand(const QStringList& command)
{
    return allowedDynamicCommands().contains(command);
}

// On a line without OSC 133, strips a leading shell prompt (`$ `, `# `, `% `,
// or non-redirection `> `) so manual mode matches history while keeping bare
// test lines and shell redirections (`echo a > b`, `cmd 2> out`) intact.
qsizetype CommandCompletion::manualPromptEnd(QStringView line) noexcept
{
    for (qsizetype i = 0; i + 1 < line.size(); ++i) {
        const QChar ch = line[i];
        if (line[i + 1] != u' ')
            continue;
        if (ch == u'$' || ch == u'#' || ch == u'%')
            return i + 2;
        if (ch == u'>') {
            if (i == 0)
                return 2;
            // Skip redirections like `echo a > b` (space before `>`) and `cmd 2> b` (space + fd digits).
            if (line[i - 1].isSpace())
                continue;
            qsizetype j = i - 1;
            while (j >= 0 && line[j].isDigit())
                --j;
            if (j < i - 1 && (j < 0 || line[j].isSpace()))
                continue;
            return i + 2;
        }
    }
    return 0;
}

QStringList CommandCompletion::parseCommandOutputLines(QByteArrayView bytes, int maximumLines)
{
    QStringList lines;
    QSet<QString> seen;
    qsizetype start = 0;
    while (start < bytes.size() && lines.size() < maximumLines) {
        const qsizetype end = bytes.indexOf('\n', start);
        QByteArrayView slice = end >= 0 ? bytes.sliced(start, end - start) : bytes.sliced(start);
        start = end >= 0 ? end + 1 : bytes.size();
        if (slice.endsWith('\r'))
            slice = slice.chopped(1);
        if (slice.isEmpty() || !slice.isValidUtf8())
            continue;
        const QString line = QString::fromUtf8(slice).trimmed();
        if (line.isEmpty() || hasControlCharacters(line) || seen.contains(line))
            continue;
        seen.insert(line);
        lines.append(line);
    }
    return lines;
}

CommandCompletion::CommandResult CommandCompletion::runLocalCommand(
    const QStringList& command,
    const QString& workingDirectory,
    const std::stop_token& stop,
    QDeadlineTimer deadline,
    const QProcessEnvironment& environment)
{
    if (stop.stop_requested() || deadline.hasExpired() || command.isEmpty() || command.first().isEmpty()
        || workingDirectory.contains(QChar(0))
        || std::ranges::any_of(command, [](const QString& arg) { return arg.contains(QChar(0)); })) {
        return {.ok = false};
    }
    if (!workingDirectory.isEmpty() && !QDir(workingDirectory).exists())
        return {.ok = false};

    QProcess process;
    process.setProgram(command.first());
    process.setArguments(command.sliced(1));
    if (!workingDirectory.isEmpty())
        process.setWorkingDirectory(workingDirectory);
    if (!environment.isEmpty())
        process.setProcessEnvironment(environment);
    process.setProcessChannelMode(QProcess::SeparateChannels);
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.start();

    while (process.state() == QProcess::Starting) {
        if (stop.stop_requested() || deadline.hasExpired()) {
            process.kill();
            process.waitForFinished(1000);
            return {.ok = false};
        }
        const qint64 remaining = deadline.remainingTime();
        if (process.waitForStarted(int(std::min<qint64>(remaining, processPollSliceMs))))
            break;
        if (process.error() == QProcess::FailedToStart)
            return {.ok = false};
    }
    if (process.state() == QProcess::NotRunning && process.error() == QProcess::FailedToStart)
        return {.ok = false};

    QByteArray output;
    bool capped = false;
    int newlineCount = 0;
    const auto drain = [&] {
        const QByteArray chunk = process.readAllStandardOutput();
        if (chunk.isEmpty())
            return;
        const qsizetype room = maxDynamicOutputBytes - output.size();
        if (room <= 0) {
            capped = true;
            return;
        }
        const qsizetype take = std::min(room, chunk.size());
        const QByteArrayView slice(chunk.constData(), take);
        newlineCount += int(slice.count('\n'));
        output.append(slice);
        if (take < chunk.size() || newlineCount >= maximumCommandValues)
            capped = true;
    };

    while (process.state() != QProcess::NotRunning) {
        drain();
        if (capped) {
            process.kill();
            process.waitForFinished(1000);
            break;
        }
        if (stop.stop_requested() || deadline.hasExpired()) {
            process.kill();
            process.waitForFinished(1000);
            return {.ok = false};
        }
        const qint64 remaining = deadline.remainingTime();
        process.waitForReadyRead(int(std::min<qint64>(remaining, processPollSliceMs)));
    }
    if (!capped) {
        drain();
        if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
            return {.ok = false};
    }
    return {.lines = parseCommandOutputLines(output, maximumCommandValues), .notice = {}, .ok = true};
}

CommandCompletion::Acceptance CommandCompletion::computeAcceptance(QStringView lineText, const Candidate& candidate)
{
    Q_ASSERT(candidate.replaceOffset >= 0 && candidate.replaceLength >= 0
             && candidate.replaceOffset + candidate.replaceLength <= lineText.size());
    if (hasControlCharacters(candidate.insertText))
        return {};
    const QStringView replaced = lineText.sliced(candidate.replaceOffset, candidate.replaceLength);
    // Shells may treat earlier continuation lines as already committed, so never backspace across a newline.
    if (replaced.contains(u'\n') || replaced.contains(u'\r'))
        return {};
    if (candidate.insertText.startsWith(replaced))
        return {.backspaces = 0, .text = candidate.insertText.sliced(replaced.size())};
    return {
        .backspaces = replaced.toUcs4().size(),
        .text = candidate.insertText,
    };
}

void CommandCompletion::clearHistoryFilesAsync(const QString& directory, const QString& host,
                                               std::function<void(QString error)> done)
{
    PersistQueue::shared()->post([directory, host, done = std::move(done)]() mutable {
        const QString error = host.isEmpty()
            ? CommandHistory::removeAllHostFiles(directory)
            : CommandHistory::removeHostFile(directory, host);
        if (done) {
            if (QCoreApplication* app = QCoreApplication::instance()) {
                QMetaObject::invokeMethod(app, [done = std::move(done), error]() mutable {
                    done(error);
                }, Qt::QueuedConnection);
            }
        }
    });
}

CommandCompletion::DirectoryResult CommandCompletion::listFileSystem(
    FileSystem& files,
    const QString& directory,
    const QString& workingDirectory,
    const std::function<QString(const QString&)>& toLocalPath,
    const std::stop_token& stop,
    FileError* error)
{
    FileError localError;
    FileError* err = error ? error : &localError;
    *err = {};
    if (stop.stop_requested())
        return {.ok = false};

    const auto mapDirect = [&](const QString& shellPath) -> std::optional<FilePath> {
        if (toLocalPath) {
            if (const QString mapped = toLocalPath(shellPath); !mapped.isEmpty())
                return LocalFiles::path(mapped);
            if (isWindowsDrivePrefix(shellPath) || shellPath.startsWith(u"\\\\"_s))
                return LocalFiles::path(shellPath);
            return std::nullopt;
        }
        if (isWindowsDrivePrefix(shellPath) || shellPath.startsWith(u"\\\\"_s))
            return LocalFiles::path(shellPath);
        return FilePath{QDir::fromNativeSeparators(shellPath).toUtf8()};
    };

    bool homeFailed = false;
    const auto expandHome = [&](const QString& tildePath) -> std::optional<FilePath> {
        if (toLocalPath) {
            if (const QString mapped = toLocalPath(tildePath); !mapped.isEmpty())
                return LocalFiles::path(mapped);
            // Do not fall back to the Windows user directory when a Unix shell's home is unknown.
            return std::nullopt;
        }
        const auto home = files.home(err);
        if (!home) {
            homeFailed = true;
            return std::nullopt;
        }
        if (tildePath.size() <= 2)
            return *home;
        return home->child(QDir::fromNativeSeparators(tildePath.sliced(2)).toUtf8());
    };

    const auto isTilde = [](const QString& path) noexcept {
        return path == u"~" || path.startsWith(u"~/"_s) || path.startsWith(u"~\\"_s);
    };

    const QString normDir = QDir::fromNativeSeparators(directory);
    std::optional<FilePath> target;
    if (normDir.isEmpty()) {
        if (workingDirectory.isEmpty())
            target = expandHome(u"~"_s);
        else if (isTilde(workingDirectory))
            target = expandHome(workingDirectory);
        else
            target = mapDirect(workingDirectory);
    } else if (isTilde(directory)) {
        target = expandHome(directory);
    } else if (normDir.startsWith(u'/') || isWindowsDrivePrefix(normDir) || directory.startsWith(u"\\\\"_s)) {
        target = mapDirect(directory);
    } else if (toLocalPath) {
        if (workingDirectory.startsWith(u"\\\\"_s) || isWindowsDrivePrefix(workingDirectory))
            target = LocalFiles::path(QDir::cleanPath(QDir(workingDirectory).filePath(normDir)));
        else {
            const QString combined = workingDirectory.isEmpty()
                ? normDir
                : QDir::cleanPath(QDir::fromNativeSeparators(workingDirectory) + u'/' + normDir);
            target = isTilde(combined) ? expandHome(combined) : mapDirect(combined);
        }
    } else if (workingDirectory.isEmpty() || isTilde(workingDirectory)) {
        const auto base = workingDirectory.isEmpty() ? expandHome(u"~"_s) : expandHome(workingDirectory);
        if (base) {
            const QString cleaned = QDir::cleanPath(QDir::fromNativeSeparators(base->text()) + u'/' + normDir);
            target = FilePath{cleaned.toUtf8()};
        }
    } else if (workingDirectory.startsWith(u"\\\\"_s) || isWindowsDrivePrefix(workingDirectory)) {
        target = LocalFiles::path(QDir::cleanPath(QDir(workingDirectory).filePath(normDir)));
    } else {
        target = FilePath{QDir::cleanPath(QDir::fromNativeSeparators(workingDirectory) + u'/' + normDir).toUtf8()};
    }

    if (stop.stop_requested())
        return {.ok = false};
    if (!target)
        return {.ok = !homeFailed};

    DirectoryResult out;
    int symlinkStats = 0;
    const bool listed = files.list(*target, [&](QList<FileInfo> batch) {
        if (stop.stop_requested())
            return false;
        for (const FileInfo& item : batch) {
            if (stop.stop_requested())
                return false;
            if (item.name == "." || item.name == ".." || !item.name.isValidUtf8())
                continue;
            const QString name = QString::fromUtf8(item.name);
            if (name.isEmpty() || hasControlCharacters(name))
                continue;
            bool isDir = item.kind == FileInfo::Kind::Directory || item.leadsToDirectory;
            bool executable = !item.permissions.has_value() || (*item.permissions & 0111u) != 0;
            if (item.kind == FileInfo::Kind::Link && !isDir && symlinkStats < maxStatSymlinksPerListing) {
                if (stop.stop_requested())
                    return false;
                ++symlinkStats;
                FileError ignored;
                if (const auto targetInfo = files.stat(target->child(item.name), true, &ignored)) {
                    isDir = targetInfo->kind == FileInfo::Kind::Directory;
                    executable = isDir || !targetInfo->permissions.has_value() || (*targetInfo->permissions & 0111u) != 0;
                }
                if (stop.stop_requested())
                    return false;
            }
            if (isDir)
                executable = true;
            out.entries.append({.name = name, .isDirectory = isDir, .executable = executable});
            if (out.entries.size() >= maximumDirectoryEntries)
                return false;
        }
        return !stop.stop_requested();
    }, err);
    if (stop.stop_requested() || !listed)
        return {.ok = false};
    return out;
}

CommandCompletion::CommandCompletion(QString historyDirectory, int historyLimit, Clock clock, QObject* parent)
    : QObject(parent)
    , historyDirectory_(std::move(historyDirectory))
    , historyLimit_(historyLimit)
    , clock_(std::move(clock))
    , historyIo_(PersistQueue::shared())
{
    Q_ASSERT(historyLimit_ > 0);
    Q_ASSERT(bool(clock_));
    historyIo_->ensureQuitHook();
}

CommandCompletion::~CommandCompletion()
{
    flushPendingRecords();
    for (SessionState& session : sessions_) {
        if (session.externalStop)
            session.externalStop->request_stop();
    }
    for (HostCache& cache : hostCaches_) {
        cache.stop.request_stop();
        for (InFlightQuery& q : cache.loadingDirectories)
            q.stop->request_stop();
        for (InFlightQuery& q : cache.loadingCommands)
            q.stop->request_stop();
    }
}

CommandCompletion::SessionId CommandCompletion::addSession(Session session, QObject* lifetime)
{
    const SessionId id = nextSessionId_++;
    const QString initialHost = session.host ? session.host() : QString();
    sessions_.insert(id, SessionState{.config = std::move(session), .lastKnownHost = initialHost, .previousCommand = {}});
    if (lifetime) {
        connect(lifetime, &QObject::destroyed, this, [this, id] { removeSession(id); });
    }
    return id;
}

void CommandCompletion::setExternalQuery(QueryExternal query)
{
    externalQuery_ = std::move(query);
    for (SessionState& session : sessions_) {
        if (session.externalStop) {
            session.externalStop->request_stop();
            session.externalStop.reset();
        }
        session.externalPending.reset();
        session.externalCache.reset();
    }
}

void CommandCompletion::cancelPending(SessionId id)
{
    if (const auto sit = sessions_.find(id); sit != sessions_.end()) {
        if (sit->externalStop) {
            sit->externalStop->request_stop();
            sit->externalStop.reset();
        }
        sit->externalPending.reset();
        sit->externalCache.reset();
    }
    for (HostCache& cache : hostCaches_) {
        for (auto it = cache.loadingDirectories.begin(); it != cache.loadingDirectories.end();) {
            it->waiters.remove(id);
            if (it->waiters.isEmpty()) {
                it->stop->request_stop();
                it = cache.loadingDirectories.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = cache.loadingCommands.begin(); it != cache.loadingCommands.end();) {
            it->waiters.remove(id);
            if (it->waiters.isEmpty()) {
                it->stop->request_stop();
                it = cache.loadingCommands.erase(it);
            } else {
                ++it;
            }
        }
    }
}

void CommandCompletion::removeSession(SessionId id)
{
    const auto it = sessions_.find(id);
    if (it == sessions_.end())
        return;
    if (it->externalStop)
        it->externalStop->request_stop();
    const QString host = it->lastKnownHost;
    sessions_.erase(it);
    cancelPending(id);
    for (HostCache& cache : hostCaches_)
        cache.waitingForRemoteHistory.remove(id);
    for (QSet<SessionId>& waiters : loadingHistory_)
        waiters.remove(id);
    for (QSet<SessionId>& waiters : loadingSpecs_)
        waiters.remove(id);
    if (!host.isEmpty())
        releaseHostIfUnused(host);
    if (sessions_.isEmpty())
        release();
}

bool CommandCompletion::record(SessionId id, const QString& command, const QString& directory,
                               int exitCode, const QDateTime& at)
{
    const auto it = sessions_.find(id);
    if (it == sessions_.end())
        return false;
    const QString host = resolveHost(*it);
    if (host.isEmpty() || !isRecordableCommand(command))
        return false;

    CommandHistory::Execution exec{
        .command = command,
        .directory = directory,
        .exitCode = exitCode,
        .at = (at.isValid() ? at : clock_()).toUTC(),
        .previousCommand = it->previousCommand,
    };
    it->previousCommand = command;
    // A command may have created or removed tags, containers or resources.
    if (const auto cacheIt = hostCaches_.find(host); cacheIt != hostCaches_.end())
        cacheIt->commandValues.clear();

    CommandHistory& history = ensureHistory();
    if (!history.isLoaded(host)) {
        pendingRecords_[host].append(std::move(exec));
        requestHostHistory(0, host);
        return true;
    }
    return history.record(host, exec);
}

CommandCompletion::Result CommandCompletion::complete(SessionId id, const Request& request)
{
    const auto sessionIt = sessions_.find(id);
    if (sessionIt == sessions_.end() || request.broadcasting || !request.commandLine)
        return {};

    const terminal_core::CommandLine& line = *request.commandLine;
    if (!line.integrated && !request.manual)
        return {};
    if (!request.manual && line.text.isEmpty())
        return {};

    const QString host = resolveHost(*sessionIt);
    if (host.isEmpty())
        return {};

    const QScopedValueRollback completing(inComplete_, true);
    const QDateTime now = clock_().toUTC();
    const qint64 nowMs = now.toMSecsSinceEpoch();
    HostCache& cache = hostCaches_[host];

    qsizetype historyOffset = 0;
    QString historyInput = line.text;
    if (!line.integrated) {
        historyOffset = manualPromptEnd(line.text);
        historyInput = line.text.sliced(historyOffset);
    }
    const qsizetype lastNewline = std::max(line.text.lastIndexOf(u'\n'), line.text.lastIndexOf(u'\r'));
    const qsizetype editableStart = lastNewline >= 0 ? lastNewline + 1 : 0;
    const bool multiLine = lastNewline >= 0;

    // When a remote host refused auxiliary exec, fall back to local sources per design §3.5.
    Sources activeSources = line.integrated
        ? request.sources
        : (request.sources & (Sources(Source::History) | Source::RemoteHistory | Source::Lua | Source::Snippets));
    if (cache.remoteDegraded)
        activeSources &= (Sources(Source::History) | Source::Lua | Source::Snippets);
    if (multiLine)
        activeSources &= ~(Sources(Source::History) | Source::RemoteHistory | Source::Snippets);

    struct ScoredCandidate {
        Candidate candidate;
        QString matchQuery;
        bool prefix = false;
        bool hasTypedMatch = false;
        int sourceGroup = 0; // 0: history / command specs, 1: filesystem paths.
        int fuzzy = 0;
        double history = 0.0;
        int specOrder = 0;
        bool exactCase = false;
        bool nonDot = true;
        bool isDirectory = false;
        QDateTime lastUsed;
        int count = 0;
    };

    std::vector<ScoredCandidate> merged;
    QSet<QString> seenHistoryCommands;
    bool pending = false;

    // 1. Muxora recorded history (loaded asynchronously on first access so UI never blocks on disk).
    if (activeSources.testFlag(Source::History)) {
        CommandHistory& history = ensureHistory();
        if (!history.isLoaded(host)) {
            requestHostHistory(id, host);
            pending = true;
        } else {
            const auto ranked = history.rank(host, {
                .input = historyInput,
                .directory = request.directory,
                .previousCommand = sessionIt->previousCommand,
                .now = now,
                .limit = request.limit,
            });
            merged.reserve(size_t(ranked.size()));
            for (const CommandHistory::RankedEntry& item : ranked) {
                // Multi-line commands cannot be inserted losslessly as single-line keystrokes.
                if (item.entry.command.contains(u'\n') || item.entry.command.contains(u'\r'))
                    continue;
                seenHistoryCommands.insert(item.entry.command);
                merged.push_back({
                    .candidate = {
                        .kind = Candidate::Kind::History,
                        .text = item.entry.command,
                        .insertText = item.entry.command,
                        .detail = item.entry.lastDirectory,
                        .replaceOffset = historyOffset,
                        .replaceLength = line.text.size() - historyOffset,
                        .matchRanges = {},
                    },
                    .matchQuery = historyInput,
                    .prefix = item.prefix,
                    .hasTypedMatch = !historyInput.isEmpty(),
                    .sourceGroup = 0,
                    .fuzzy = item.fuzzy,
                    .history = item.history,
                    .exactCase = item.prefix && item.entry.command.startsWith(historyInput),
                    .lastUsed = item.entry.lastUsed,
                    .count = item.entry.count,
                });
            }
        }
    }

    // 2. Remote shell history (async on first trigger, cached per host until its last session closes).
    if (activeSources.testFlag(Source::RemoteHistory) && sessionIt->config.fetchRemoteHistory) {
        if (!cache.remoteHistoryFetched) {
            requestRemoteHistory(id, host, cache, sessionIt->config);
        }
        if (cache.remoteHistoryLoading)
            pending = true;

        if (!cache.remoteHistory.empty()) {
            const QString foldedInput = historyInput.toCaseFolded();
            const auto words = splitFuzzyWords(foldedInput);
            const std::span<const QStringView> wordSpan(words.constData(), size_t(words.size()));
            const int totalRemote = int(cache.remoteHistory.size());

            const auto addRemote = [&](const StoredRemoteEntry& entry, bool prefix, int fuzzy) {
                // Untimestamped shell history preserves file order via a synthetic age starting 1 hour back.
                const QDateTime effectiveTime = entry.lastUsed.has_value()
                    ? *entry.lastUsed
                    : now.addSecs(-3600 - qint64(std::max(0, totalRemote - 1 - entry.order)) * 900);
                const double histScore = CommandHistory::historyScore(entry.count, effectiveTime, nowMs);
                merged.push_back({
                    .candidate = {
                        .kind = Candidate::Kind::History,
                        .text = entry.command,
                        .insertText = entry.command,
                        .detail = {},
                        .replaceOffset = historyOffset,
                        .replaceLength = line.text.size() - historyOffset,
                        .matchRanges = {},
                    },
                    .matchQuery = historyInput,
                    .prefix = prefix,
                    .hasTypedMatch = !historyInput.isEmpty(),
                    .sourceGroup = 0,
                    .fuzzy = fuzzy,
                    .history = histScore,
                    .exactCase = prefix && entry.command.startsWith(historyInput),
                    .lastUsed = effectiveTime,
                    .count = entry.count,
                });
            };

            for (const StoredRemoteEntry& entry : cache.remoteHistory) {
                if (seenHistoryCommands.contains(entry.command)
                    || entry.command.contains(u'\n') || entry.command.contains(u'\r')) {
                    continue;
                }
                if (entry.folded.startsWith(foldedInput))
                    addRemote(entry, true, 0);
                else if (!words.isEmpty()) {
                    if (const auto score = fuzzyScore(entry.command, entry.folded, wordSpan))
                        addRemote(entry, false, *score);
                }
            }
        }
    }

    // 3. Subcommands, options and values of commands that are known, in the order of their specs.
    CommandSpecs::Completion known;
    const bool specActive = activeSources.testFlag(Source::Specs);
    if (specActive) {
        QString missingSpec;
        known = specs_.completeLoaded(line.text, &missingSpec);
        if (!missingSpec.isEmpty()) {
            requestSpec(id, missingSpec);
            pending = true;
        }
        const QString foldedPrefix = known.prefix.toCaseFolded();
        const auto words = splitFuzzyWords(foldedPrefix);
        const std::span<const QStringView> wordSpan(words.constData(), size_t(words.size()));
        const QStringView rawSpecToken = QStringView(line.text).sliced(known.replaceStart);
        const bool specEditable = known.replaceStart >= editableStart;
        QSet<QString> seenSpecValues;
        int nextSpecOrder = 0;
        for (qsizetype i = 0; specEditable && i < known.candidates.size(); ++i) {
            const CommandSpecs::Candidate& item = known.candidates.at(i);
            seenSpecValues.insert(item.text);
            const QString folded = item.text.toCaseFolded();
            const bool prefix = folded.startsWith(foldedPrefix);
            QString insertText = item.text;
            qsizetype replaceOffset = known.replaceStart;
            qsizetype replaceLength = line.text.size() - known.replaceStart;
            if (item.kind == CommandSpecs::CandidateKind::Value) {
                formatArgumentValue(item.text, rawSpecToken, known.replaceStart,
                                    insertText, replaceOffset, replaceLength);
            }
            merged.push_back({
                .candidate = {
                    .kind = specKind(item.kind),
                    .text = item.text,
                    .insertText = std::move(insertText),
                    .detail = item.description,
                    .replaceOffset = replaceOffset,
                    .replaceLength = replaceLength,
                    .matchRanges = {},
                },
                .matchQuery = known.prefix,
                .prefix = prefix,
                .hasTypedMatch = !known.prefix.isEmpty(),
                .fuzzy = prefix ? 0 : fuzzyScore(item.text, folded, wordSpan).value_or(0),
                .specOrder = nextSpecOrder++,
                .exactCase = prefix && item.text.startsWith(known.prefix),
            });
        }

        if (line.integrated && specEditable && !known.commands.isEmpty() && sessionIt->config.runCommand) {
            const QString dirKey = resolveDirectoryKey({}, request.directory);
            for (const QStringList& command : known.commands) {
                if (!isAllowedDynamicCommand(command))
                    continue;
                const QString cacheKey = commandCacheKey(dirKey, command);
                auto cachedIt = cache.commandValues.find(cacheKey);
                if (cachedIt != cache.commandValues.end()
                    && cachedIt->fetchedAt.secsTo(now) >= commandCacheSeconds) {
                    cache.commandValues.erase(cachedIt);
                    cachedIt = cache.commandValues.end();
                }
                if (cachedIt == cache.commandValues.end()) {
                    requestCommand(id, host, cache, sessionIt->config, cacheKey, command, request.directory);
                    cachedIt = cache.commandValues.find(cacheKey);
                }
                if (cache.loadingCommands.contains(cacheKey))
                    pending = true;
                if (cachedIt == cache.commandValues.end())
                    continue;
                for (const QString& value : std::as_const(cachedIt->values)) {
                    if (value.isEmpty() || hasControlCharacters(value) || seenSpecValues.contains(value))
                        continue;
                    const QString folded = value.toCaseFolded();
                    bool prefix = false;
                    int fuzzy = 0;
                    if (folded.startsWith(foldedPrefix)) {
                        prefix = true;
                    } else if (!words.isEmpty()) {
                        const auto score = fuzzyScore(value, folded, wordSpan);
                        if (!score)
                            continue;
                        fuzzy = *score;
                    } else {
                        continue;
                    }
                    seenSpecValues.insert(value);
                    QString insertText;
                    qsizetype replaceOffset = known.replaceStart;
                    qsizetype replaceLength = line.text.size() - known.replaceStart;
                    formatArgumentValue(value, rawSpecToken, known.replaceStart,
                                        insertText, replaceOffset, replaceLength);
                    merged.push_back({
                        .candidate = {
                            .kind = Candidate::Kind::Value,
                            .text = value,
                            .insertText = std::move(insertText),
                            .detail = {},
                            .replaceOffset = replaceOffset,
                            .replaceLength = replaceLength,
                            .matchRanges = {},
                        },
                        .matchQuery = known.prefix,
                        .prefix = prefix,
                        .hasTypedMatch = !known.prefix.isEmpty(),
                        .fuzzy = fuzzy,
                        .specOrder = nextSpecOrder++,
                        .exactCase = prefix && value.startsWith(known.prefix),
                    });
                }
            }
        }
    }

    // 4. Filesystem paths (cached per directory for 30 seconds, up to 500 entries).
    if (line.integrated && activeSources.testFlag(Source::Paths)
        && (sessionIt->config.listDirectory || sessionIt->config.files)) {
        PathQuery pq = parsePathQuery(line.text);
        if (specActive && (known.files || known.folders) && (!pq.applicable || known.replaceStart > pq.tokenOffset)) {
            pq = parsePathQuery(u"_ "_s + line.text.sliced(known.replaceStart));
            if (pq.applicable && pq.nameOffset < editableStart)
            pq.applicable = false;
        if (pq.applicable) {
                pq.tokenOffset += known.replaceStart - 2;
                pq.nameOffset += known.replaceStart - 2;
            }
        }
        const bool specMatched = specActive && !known.isEmpty();
        if (specMatched) {
            if (known.folders && !known.files)
                pq.directoriesOnly = true;
            else if (known.files && !known.folders)
                pq.filesOnly = true;
            else if (!known.files && !known.folders)
                pq.applicable = false;
        }
        if (pq.applicable && pq.nameOffset < editableStart)
            pq.applicable = false;
        if (pq.applicable) {
            const QString cacheKey = resolveDirectoryKey(pq.directory, request.directory);
            auto cachedIt = cache.directories.find(cacheKey);
            if (cachedIt != cache.directories.end()
                && cachedIt->fetchedAt.secsTo(now) >= directoryCacheSeconds) {
                cache.directories.erase(cachedIt);
                cachedIt = cache.directories.end();
            }
            if (cachedIt == cache.directories.end()) {
                requestDirectory(id, host, cache, sessionIt->config, cacheKey, pq.directory, request.directory);
                cachedIt = cache.directories.find(cacheKey);
            }
            if (cache.loadingDirectories.contains(cacheKey))
                pending = true;

            if (cachedIt != cache.directories.end()) {
                const QString foldedNameQuery = pq.namePrefix.toCaseFolded();
                const auto words = splitFuzzyWords(foldedNameQuery);
                const std::span<const QStringView> wordSpan(words.constData(), size_t(words.size()));
                const bool wantsDot = pq.namePrefix.startsWith(u'.');
                const QString detail = pq.directory.isEmpty() ? request.directory : cacheKey;

                for (const DirectoryEntry& entry : std::as_const(cachedIt->entries)) {
                    if (entry.name.isEmpty() || hasControlCharacters(entry.name))
                        continue;
                    if (pq.directoriesOnly && !entry.isDirectory)
                        continue;
                    if (pq.filesOnly && entry.isDirectory)
                        continue;
                    if (pq.atCommandPosition && !entry.isDirectory && !entry.executable)
                        continue;
                    const bool isDot = entry.name.startsWith(u'.');
                    if (isDot && !wantsDot && pq.namePrefix.isEmpty())
                        continue;
                    if (wantsDot && !isDot) // The dot asks for hidden ones, not for any name with a dot in it.
                        continue;

                    const QString foldedName = entry.name.toCaseFolded();
                    bool prefix = false;
                    int fuzzy = 0;
                    if (foldedName.startsWith(foldedNameQuery)) {
                        prefix = true;
                    } else if (!words.isEmpty()) {
                        const auto score = fuzzyScore(entry.name, foldedName, wordSpan);
                        if (!score)
                            continue;
                        fuzzy = *score;
                    } else {
                        continue;
                    }

                    QString displayText;
                    QString insertText;
                    qsizetype replaceOffset = 0;
                    qsizetype replaceLength = 0;
                    formatPathCandidate(entry, pq, line.text.size(),
                                        displayText, insertText, replaceOffset, replaceLength);

                    merged.push_back({
                        .candidate = {
                            .kind = entry.isDirectory ? Candidate::Kind::Directory : Candidate::Kind::File,
                            .text = std::move(displayText),
                            .insertText = std::move(insertText),
                            .detail = detail,
                            .replaceOffset = replaceOffset,
                            .replaceLength = replaceLength,
                            .matchRanges = {},
                        },
                        .matchQuery = pq.namePrefix,
                        .prefix = prefix,
                        .hasTypedMatch = !pq.namePrefix.isEmpty(),
                        .sourceGroup = 1,
                        .fuzzy = fuzzy,
                        .history = 0.0,
                        .exactCase = prefix && entry.name.startsWith(pq.namePrefix),
                        .nonDot = !isDot || wantsDot,
                        .isDirectory = entry.isDirectory,
                    });
                }
            }
        }
    }

    // 5. External (Lua) completion providers (zero work when no provider is registered).
    if (externalQuery_ && activeSources.testFlag(Source::Lua)) {
        const ExternalRequest extReq{
            .paneId = sessionIt->config.paneId,
            .line = historyInput + request.textAfterCursor,
            .cursor = historyInput.size(),
            .directory = request.directory,
            .host = host,
        };
        const bool hasCache = sessionIt->externalCache && sessionIt->externalCache->request == extReq;
        const bool isPending = sessionIt->externalPending && *sessionIt->externalPending == extReq;
        if (!hasCache && !isPending) {
            if (sessionIt->externalStop)
                sessionIt->externalStop->request_stop();
            sessionIt->externalCache.reset();
            auto queryStop = std::make_shared<std::stop_source>();
            sessionIt->externalStop = queryStop;
            sessionIt->externalPending = extReq;
            const std::stop_token stop = queryStop->get_token();
            const bool started = externalQuery_(
                extReq, stop,
                [self = QPointer(this), stop, id, extReq](QList<ExternalCandidate> items, bool done) {
                    deliver(self, stop, [id, extReq, items = std::move(items), done](CommandCompletion& completion, bool emitSignal) mutable {
                        completion.applyExternal(id, extReq, std::move(items), done, emitSignal);
                    });
                });
            if (!started && sessions_.contains(id)) {
                SessionState& s = sessions_[id];
                if (s.externalStop == queryStop) {
                    s.externalStop.reset();
                    s.externalPending.reset();
                }
            }
        }
        if (sessions_.contains(id) && sessions_[id].externalPending == extReq)
            pending = true;
        if (const auto sIt = sessions_.constFind(id);
            sIt != sessions_.cend() && sIt->externalCache && sIt->externalCache->request == extReq) {
            qsizetype wordOffset = historyInput.size();
            while (wordOffset > 0 && !historyInput.at(wordOffset - 1).isSpace())
                --wordOffset;
            int nextOrder = 0;
            for (const ExternalCandidate& item : std::as_const(sIt->externalCache->candidates)) {
                if (item.text.isEmpty() || hasControlCharacters(item.text))
                    continue;
                const QString insert = item.insertText.isEmpty() ? item.text : item.insertText;
                if (hasControlCharacters(insert))
                    continue;
                qsizetype relStart = wordOffset;
                if (item.replaceStart) {
                    if (*item.replaceStart < 0 || *item.replaceStart > historyInput.size())
                        continue;
                    relStart = *item.replaceStart;
                } else if (!multiLine && wordOffset > 0 && item.text.startsWith(historyInput, Qt::CaseInsensitive)) {
                    relStart = 0;
                }
                const qsizetype replaceOffset = historyOffset + relStart;
                if (replaceOffset < editableStart)
                    continue;
                const QString tokenPrefix = historyInput.sliced(relStart);
                const QString foldedPrefix = tokenPrefix.toCaseFolded();
                const QString foldedText = item.text.toCaseFolded();
                bool prefix = false;
                int fuzzy = 0;
                if (foldedText.startsWith(foldedPrefix)) {
                    prefix = true;
                } else if (!foldedPrefix.isEmpty()) {
                    const auto words = splitFuzzyWords(foldedPrefix);
                    const std::span<const QStringView> wordSpan(words.constData(), size_t(words.size()));
                    const auto score = fuzzyScore(item.text, foldedText, wordSpan);
                    if (!score)
                        continue;
                    fuzzy = *score;
                } else {
                    continue;
                }
                merged.push_back({
                    .candidate = {
                        .kind = item.kind,
                        .text = item.text,
                        .insertText = insert,
                        .detail = item.detail,
                        .replaceOffset = replaceOffset,
                        .replaceLength = line.text.size() - replaceOffset,
                        .matchRanges = {},
                    },
                    .matchQuery = tokenPrefix,
                    .prefix = prefix,
                    .hasTypedMatch = !tokenPrefix.isEmpty(),
                    .sourceGroup = 0,
                    .fuzzy = fuzzy,
                    .specOrder = nextOrder++,
                    .exactCase = prefix && item.text.startsWith(tokenPrefix),
                });
            }
        }
    }

    // 6. Snippets, by what they are called or what they say.
    if (activeSources.testFlag(Source::Snippets)) {
        const QString typed = historyInput.toCaseFolded();
        const auto words = splitFuzzyWords(typed);
        const std::span<const QStringView> wordSpan(words.constData(), size_t(words.size()));
        int order = 0;
        for (const Snippet& snippet : request.snippets) {
            const QString name = snippet.name.toCaseFolded();
            const QString text = snippet.text.toCaseFolded();
            const bool prefix = name.startsWith(typed) || text.startsWith(typed);
            const auto byName = fuzzyScore(snippet.name, name, wordSpan);
            const auto byText = fuzzyScore(snippet.text, text, wordSpan);
            if (!prefix && !byName && !byText)
                continue;
            merged.push_back({
                .candidate = {
                    .kind = Candidate::Kind::Snippet,
                    .text = snippet.name,
                    .insertText = snippet.text,
                    .detail = snippet.text.simplified(),
                    .replaceOffset = historyOffset,
                    .replaceLength = line.text.size() - historyOffset,
                    .matchRanges = {},
                },
                .matchQuery = name.startsWith(typed) || byName ? historyInput : QString(),
                .prefix = prefix,
                .hasTypedMatch = !typed.isEmpty(),
                .fuzzy = std::max(byName.value_or(0), byText.value_or(0)),
                .specOrder = order++,
            });
        }
    }

    const auto key = [](const ScoredCandidate& s) {
        return std::tuple(
            s.prefix,
            s.hasTypedMatch,
            s.prefix ? -s.sourceGroup : 0,
            s.prefix ? 0 : s.fuzzy,
            s.history,
            -s.specOrder,
            s.exactCase,
            s.nonDot,
            s.isDirectory,
            s.lastUsed,
            s.count);
    };
    const auto better = [&](const ScoredCandidate& a, const ScoredCandidate& b) {
        const auto ka = key(a), kb = key(b);
        if (ka != kb)
            return ka > kb;
        const int cmp = a.candidate.text.compare(b.candidate.text, Qt::CaseInsensitive);
        return cmp != 0 ? cmp < 0 : a.candidate.text < b.candidate.text;
    };

    const size_t wanted = request.limit > 0 ? std::min(size_t(request.limit), merged.size()) : merged.size();
    if (wanted < merged.size())
        std::partial_sort(merged.begin(), merged.begin() + ptrdiff_t(wanted), merged.end(), better);
    else
        std::sort(merged.begin(), merged.end(), better);

    Result out;
    out.notice = !cache.notice.isEmpty() ? cache.notice : historyProblem(host);
    out.pending = pending;
    out.candidates.reserve(qsizetype(wanted));
    for (size_t i = 0; i < wanted; ++i) {
        ScoredCandidate& item = merged[i];
        if (!item.matchQuery.isEmpty()) {
            if (item.prefix && item.candidate.text.startsWith(item.matchQuery, Qt::CaseInsensitive)) {
                item.candidate.matchRanges = {{0, std::min(item.matchQuery.size(), item.candidate.text.size())}};
            } else if (const auto fm = fuzzyMatch(item.candidate.text, item.matchQuery)) {
                item.candidate.matchRanges = fm->ranges;
            }
        }
        out.candidates.append(std::move(item.candidate));
    }
    return out;
}

void CommandCompletion::clearHistory(std::function<void(QString error)> done)
{
    for (SessionState& session : sessions_)
        session.previousCommand.clear();
    pendingRecords_.clear();
    loadingHistory_.clear();
    for (auto it = historyGenerations_.begin(); it != historyGenerations_.end(); ++it)
        ++(*it);
    if (history_)
        history_->clearAllInMemory();
    const QString dir = historyDirectory_;
    const std::shared_ptr<PersistQueue> io = historyIo_;
    io->post([io, dir, done = std::move(done)]() mutable {
        const QString error = CommandHistory::removeAllHostFiles(dir);
        if (error.isEmpty())
            io->clearDirectoryErrors(dir);
        if (done) {
            if (QCoreApplication* app = QCoreApplication::instance()) {
                QMetaObject::invokeMethod(app, [done = std::move(done), error]() mutable {
                    done(error);
                }, Qt::QueuedConnection);
            }
        }
    });
}

void CommandCompletion::clearHostHistory(const QString& host, std::function<void(QString error)> done)
{
    if (host.isEmpty()) {
        if (done)
            done({});
        return;
    }
    for (SessionState& session : sessions_) {
        if (resolveHost(session) == host)
            session.previousCommand.clear();
    }
    pendingRecords_.remove(host);
    loadingHistory_.remove(host);
    ++historyGenerations_[host];
    if (history_)
        history_->clearInMemory(host);
    const QString dir = historyDirectory_;
    const std::shared_ptr<PersistQueue> io = historyIo_;
    io->post([io, dir, host, done = std::move(done)]() mutable {
        const QString error = CommandHistory::removeHostFile(dir, host);
        io->setError(CommandHistory::hostFilePath(dir, host), error);
        if (done) {
            if (QCoreApplication* app = QCoreApplication::instance()) {
                QMetaObject::invokeMethod(app, [done = std::move(done), error]() mutable {
                    done(error);
                }, Qt::QueuedConnection);
            }
        }
    });
}

void CommandCompletion::release()
{
    flushPendingRecords();
    for (SessionState& session : sessions_) {
        if (session.externalStop) {
            session.externalStop->request_stop();
            session.externalStop.reset();
        }
        session.externalPending.reset();
        session.externalCache.reset();
    }
    for (HostCache& cache : hostCaches_) {
        cache.stop.request_stop();
        for (InFlightQuery& q : cache.loadingDirectories)
            q.stop->request_stop();
        for (InFlightQuery& q : cache.loadingCommands)
            q.stop->request_stop();
    }
    hostCaches_.clear();
    loadingHistory_.clear();
    loadingSpecs_.clear();
    history_.reset();
    specs_.clear();
}

void CommandCompletion::flushPendingRecords()
{
    if (pendingRecords_.isEmpty())
        return;
    const auto pending = std::exchange(pendingRecords_, {});
    for (auto it = pending.cbegin(); it != pending.cend(); ++it) {
        if (it.value().isEmpty())
            continue;
        const QString host = it.key();
        const QList<CommandHistory::Execution> records = it.value();
        const QString dir = historyDirectory_;
        const int limit = historyLimit_;
        const QDateTime nowUtc = clock_().toUTC();
        const std::shared_ptr<PersistQueue> io = historyIo_;
        ++historyGenerations_[host];
        io->post([io, dir, host, limit, nowUtc, records] {
            QString finalPath;
            std::function<QByteArray()> finalSerialize;
            bool finalRemove = false;
            CommandHistory::Persistence capture{
                .write = [&](const QString& path, std::function<QByteArray()> serialize) {
                    finalPath = path;
                    finalSerialize = std::move(serialize);
                    finalRemove = false;
                },
                .remove = [&](const QString& path) {
                    finalPath = path;
                    finalSerialize = {};
                    finalRemove = true;
                },
            };
            CommandHistory temp(dir, limit, [nowUtc] { return nowUtc; }, std::move(capture));
            temp.installLoaded(host, CommandHistory::readHostFile(dir, host, limit, nowUtc));
            for (const CommandHistory::Execution& exec : records)
                (void)temp.record(host, exec);
            if (finalRemove) {
                QFile file(finalPath);
                io->setError(finalPath, !file.exists() || file.remove() ? QString() : file.errorString());
            } else if (finalSerialize) {
                io->setError(finalPath, saveFile(finalPath, finalSerialize()));
            }
        });
    }
}

QString CommandCompletion::historyProblem(const QString& host) const
{
    if (host.isEmpty())
        return {};
    if (const QString ioError = historyIo_->errorFor(CommandHistory::hostFilePath(historyDirectory_, host));
        !ioError.isEmpty()) {
        return ioError;
    }
    return history_ ? history_->problem(host) : QString();
}

CommandHistory& CommandCompletion::ensureHistory()
{
    if (!history_) {
        const std::shared_ptr<PersistQueue> io = historyIo_;
        CommandHistory::Persistence persistence{
            .write = [io](const QString& path, std::function<QByteArray()> serialize) {
                io->post([io, path, serialize = std::move(serialize)] {
                    io->setError(path, saveFile(path, serialize()));
                });
            },
            .remove = [io](const QString& path) {
                io->post([io, path] {
                    QFile file(path);
                    io->setError(path, !file.exists() || file.remove() ? QString() : file.errorString());
                });
            },
        };
        history_ = std::make_unique<CommandHistory>(historyDirectory_, historyLimit_, clock_, std::move(persistence));
    }
    return *history_;
}

QString CommandCompletion::resolveHost(SessionState& state)
{
    const QString current = state.config.host ? state.config.host() : QString();
    if (current != state.lastKnownHost) {
        const QString old = std::exchange(state.lastKnownHost, current);
        state.previousCommand.clear();
        if (!old.isEmpty())
            releaseHostIfUnused(old);
    }
    return current;
}

void CommandCompletion::releaseHostIfUnused(const QString& host)
{
    const bool stillUsed = std::ranges::any_of(sessions_, [&](const SessionState& s) {
        const QString active = s.config.host ? s.config.host() : s.lastKnownHost;
        return active == host || s.lastKnownHost == host;
    });
    if (stillUsed)
        return;
    if (const auto it = hostCaches_.find(host); it != hostCaches_.end()) {
        it->stop.request_stop();
        for (InFlightQuery& q : it->loadingDirectories)
            q.stop->request_stop();
        for (InFlightQuery& q : it->loadingCommands)
            q.stop->request_stop();
        hostCaches_.erase(it);
    }
}

void CommandCompletion::requestHostHistory(SessionId id, const QString& host)
{
    const bool alreadyLoading = loadingHistory_.contains(host);
    auto& waiters = loadingHistory_[host];
    if (id != 0)
        waiters.insert(id);
    if (alreadyLoading)
        return;

    const quint64 generation = ++historyGenerations_[host];
    const QString dir = historyDirectory_;
    const int limit = historyLimit_;
    const QDateTime nowUtc = clock_().toUTC();
    const QPointer<CommandCompletion> self(this);
    historyIo_->post([self, dir, host, limit, nowUtc, generation] {
        CommandHistory::LoadedHost loaded = CommandHistory::readHostFile(dir, host, limit, nowUtc);
        if (QCoreApplication* app = QCoreApplication::instance()) {
            QMetaObject::invokeMethod(app, [self, host, generation, loaded = std::move(loaded)]() mutable {
                if (self)
                    self->applyHostHistory(host, generation, std::move(loaded));
            }, Qt::QueuedConnection);
        }
    });
}

void CommandCompletion::applyHostHistory(const QString& host, quint64 generation, CommandHistory::LoadedHost loaded)
{
    if (historyGenerations_.value(host) != generation)
        return;
    const QSet<SessionId> waiters = loadingHistory_.take(host);
    const QList<CommandHistory::Execution> queued = pendingRecords_.take(host);
    if (!history_ && waiters.isEmpty() && queued.isEmpty())
        return;
    CommandHistory& history = ensureHistory();
    history.installLoaded(host, std::move(loaded));
    for (const CommandHistory::Execution& exec : queued)
        (void)history.record(host, exec);
    notifySessions(waiters);
}

void CommandCompletion::requestSpec(SessionId id, const QString& command)
{
    auto& waiters = loadingSpecs_[command];
    const bool alreadyLoading = !waiters.isEmpty();
    waiters.insert(id);
    if (alreadyLoading)
        return;

    const QString dir = specs_.directory();
    const QPointer<CommandCompletion> self(this);
    queryJobs_.add([self, dir, command](const std::stop_token& stop) {
        if (stop.stop_requested())
            return;
        CommandSpecs::LoadedSpec loaded = CommandSpecs::loadSpecFile(dir, command);
        QMetaObject::invokeMethod(qApp, [self, command, loaded = std::move(loaded)]() mutable {
            if (self)
                self->applySpec(command, std::move(loaded));
        }, Qt::QueuedConnection);
    });
}

void CommandCompletion::applySpec(const QString& command, CommandSpecs::LoadedSpec spec)
{
    const QSet<SessionId> waiters = loadingSpecs_.take(command);
    if (sessions_.isEmpty())
        return;
    specs_.installLoaded(command, std::move(spec));
    notifySessions(waiters);
}

void CommandCompletion::requestRemoteHistory(SessionId id, const QString& host, HostCache& cache, const Session& config)
{
    cache.waitingForRemoteHistory.insert(id);
    if (cache.remoteHistoryLoading)
        return;
    cache.remoteHistoryLoading = true;
    const std::stop_token stop = cache.stop.get_token();
    config.fetchRemoteHistory(stop, [self = QPointer(this), stop, host](RemoteHistoryResult result) {
        deliver(self, stop, [host, result = std::move(result)](CommandCompletion& completion, bool emitSignal) mutable {
            completion.applyRemoteHistory(host, std::move(result), emitSignal);
        });
    });
}

void CommandCompletion::applyRemoteHistory(const QString& host, RemoteHistoryResult&& result, bool emitSignal)
{
    const auto it = hostCaches_.find(host);
    if (it == hostCaches_.end())
        return;
    it->remoteHistoryLoading = false;
    it->remoteHistoryFetched = true;
    if (!result.notice.isEmpty()) {
        it->notice = result.notice;
        it->remoteDegraded = true;
    }
    it->remoteHistory.clear();
    it->remoteHistory.reserve(size_t(result.entries.size()));
    for (ShellHistoryEntry& entry : result.entries) {
        QString folded = entry.command.toCaseFolded();
        it->remoteHistory.push_back({std::move(entry), std::move(folded)});
    }
    const QSet<SessionId> waiters = std::exchange(it->waitingForRemoteHistory, {});
    if (emitSignal)
        notifySessions(waiters);
}

void CommandCompletion::requestDirectory(SessionId id, const QString& host, HostCache& cache, const Session& config,
                                         const QString& cacheKey, const QString& directory, const QString& workingDirectory)
{
    auto it = cache.loadingDirectories.find(cacheKey);
    if (it != cache.loadingDirectories.end()) {
        it->waiters.insert(id);
        return;
    }
    auto queryStop = std::make_shared<std::stop_source>();
    it = cache.loadingDirectories.insert(cacheKey, InFlightQuery{.stop = queryStop, .waiters = {id}});
    const std::stop_token stop = queryStop->get_token();
    auto done = [self = QPointer(this), stop, host, cacheKey](DirectoryResult result) {
        deliver(self, stop, [host, cacheKey, result = std::move(result)](CommandCompletion& completion, bool emitSignal) mutable {
            completion.applyDirectory(host, cacheKey, std::move(result), emitSignal);
        });
    };

    if (config.listDirectory) {
        config.listDirectory(directory, workingDirectory, stop, std::move(done));
        return;
    }

    queryJobs_.add([files = config.files, directory, workingDirectory,
                    toLocal = config.toLocalPath,
                    stop, done = std::move(done)](const std::stop_token& jobStop) {
        if (!files || stop.stop_requested() || jobStop.stop_requested())
            return;
        std::stop_source combined;
        const std::stop_callback fromQuery(stop, [&] { combined.request_stop(); });
        const std::stop_callback fromPool(jobStop, [&] { combined.request_stop(); });
        done(CommandCompletion::listFileSystem(*files, directory, workingDirectory, toLocal, combined.get_token()));
    });
}

void CommandCompletion::applyDirectory(const QString& host, const QString& cacheKey,
                                       DirectoryResult&& result, bool emitSignal)
{
    const auto it = hostCaches_.find(host);
    if (it == hostCaches_.end())
        return;
    const InFlightQuery query = it->loadingDirectories.take(cacheKey);
    if (!result.notice.isEmpty()) {
        it->notice = result.notice;
        it->remoteDegraded = true;
    }
    if (result.ok) {
        if (it->directories.size() >= maxCachedDirectoriesPerHost && !it->directories.contains(cacheKey)) {
            auto oldest = it->directories.begin();
            for (auto cur = it->directories.begin(); cur != it->directories.end(); ++cur) {
                if (cur->fetchedAt < oldest->fetchedAt)
                    oldest = cur;
            }
            it->directories.erase(oldest);
        }
        if (result.entries.size() > maximumDirectoryEntries)
            result.entries.resize(maximumDirectoryEntries);
        it->directories.insert(cacheKey, CachedDirectory{
            .entries = std::move(result.entries),
            .fetchedAt = clock_().toUTC(),
        });
    }
    if (emitSignal && (result.ok || !result.notice.isEmpty()))
        notifySessions(query.waiters);
}

void CommandCompletion::requestCommand(SessionId id, const QString& host, HostCache& cache, const Session& config,
                                       const QString& cacheKey, const QStringList& command, const QString& workingDirectory)
{
    auto it = cache.loadingCommands.find(cacheKey);
    if (it != cache.loadingCommands.end()) {
        it->waiters.insert(id);
        return;
    }
    auto queryStop = std::make_shared<std::stop_source>();
    it = cache.loadingCommands.insert(cacheKey, InFlightQuery{.stop = queryStop, .waiters = {id}});
    const std::stop_token stop = queryStop->get_token();
    config.runCommand(command, workingDirectory, stop,
                      [self = QPointer(this), stop, host, cacheKey](CommandResult result) {
                          deliver(self, stop, [host, cacheKey, result = std::move(result)](CommandCompletion& completion, bool emitSignal) mutable {
                              completion.applyCommandValues(host, cacheKey, std::move(result), emitSignal);
                          });
                      });
}

void CommandCompletion::applyCommandValues(const QString& host, const QString& cacheKey,
                                           CommandResult&& result, bool emitSignal)
{
    const auto it = hostCaches_.find(host);
    if (it == hostCaches_.end())
        return;
    const InFlightQuery query = it->loadingCommands.take(cacheKey);
    if (!result.notice.isEmpty()) {
        it->notice = result.notice;
        it->remoteDegraded = true;
    }
    if (result.ok) {
        if (it->commandValues.size() >= maxCachedCommandsPerHost && !it->commandValues.contains(cacheKey)) {
            auto oldest = it->commandValues.begin();
            for (auto cur = it->commandValues.begin(); cur != it->commandValues.end(); ++cur) {
                if (cur->fetchedAt < oldest->fetchedAt)
                    oldest = cur;
            }
            it->commandValues.erase(oldest);
        }
        if (result.lines.size() > maximumCommandValues)
            result.lines.resize(maximumCommandValues);
        it->commandValues.insert(cacheKey, CachedValues{
            .values = std::move(result.lines),
            .fetchedAt = clock_().toUTC(),
        });
    }
    if (emitSignal && (result.ok || !result.notice.isEmpty()))
        notifySessions(query.waiters);
}

void CommandCompletion::applyExternal(SessionId id, const ExternalRequest& request,
                                      QList<ExternalCandidate>&& candidates, bool done, bool emitSignal)
{
    const auto it = sessions_.find(id);
    if (it == sessions_.end())
        return;
    if (!it->externalPending || *it->externalPending != request)
        return;
    if (done) {
        it->externalPending.reset();
        it->externalStop.reset();
    }
    it->externalCache = ExternalCache{.request = request, .candidates = std::move(candidates)};
    if (emitSignal)
        notifySessions({id});
}

void CommandCompletion::deliver(const QPointer<CommandCompletion>& self, const std::stop_token& stop,
                                std::function<void(CommandCompletion& self, bool emitSignal)> apply)
{
    const auto take = [self, stop, apply = std::move(apply)](bool emitSignal) {
        if (self && !stop.stop_requested())
            apply(*self, emitSignal);
    };
    if (QThread::isMainThread() && self && self->inComplete_)
        take(false);
    else
        QMetaObject::invokeMethod(qApp, [take] { take(true); }, Qt::QueuedConnection);
}

void CommandCompletion::notifySessions(const QSet<SessionId>& sessions)
{
    const QPointer<CommandCompletion> self(this);
    for (const SessionId session : sessions) {
        if (!self)
            return;
        if (sessions_.contains(session))
            emit updated(session);
    }
}

} // namespace muxora
