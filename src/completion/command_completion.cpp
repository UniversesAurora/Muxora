#include "command_completion.hpp"

#include "files/local_files.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QMetaObject>
#include <QScopedValueRollback>
#include <QThread>
#include <algorithm>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr int maxCachedDirectoriesPerHost = 32;
constexpr int maxStatSymlinksPerListing = 16;

bool hasControlCharacters(QStringView text) noexcept
{
    return std::ranges::any_of(text, [](QChar ch) { return ch.category() == QChar::Other_Control; });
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

// On a line without OSC 133, strips a leading shell prompt (`$ `, `# `, `% `,
// or non-redirection `> `) so manual mode matches history while keeping bare
// test lines and shell redirections (`echo a > b`, `cmd 2> out`) intact.
qsizetype manualPromptEnd(QStringView line) noexcept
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

enum class QuoteKind : quint8 {
    None,
    Single,
    Double,
};

struct PathQuery {
    bool applicable = false;
    bool atCommandPosition = false;
    bool directoriesOnly = false;
    QuoteKind quote = QuoteKind::None;
    QChar separator = u'/';
    QString directory; // As written in the shell (unescaped), without trailing file prefix.
    QString namePrefix;
    QString unescapedDirPrefix; // With trailing separator when non-empty, for Windows full-token quoting.
    qsizetype tokenOffset = 0;
    qsizetype nameOffset = 0;
};

bool isSeparator(QChar ch, CommandCompletion::PathStyle style) noexcept
{
    return ch == u'/' || (style == CommandCompletion::PathStyle::Windows && ch == u'\\');
}

PathQuery parsePathQuery(QStringView input, CommandCompletion::PathStyle style)
{
    const bool unixStyle = style == CommandCompletion::PathStyle::Unix;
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
            if (ch == u'\'') {
                if (!unixStyle && i + 1 < input.size() && input[i + 1] == u'\'') {
                    currentWord.append(u'\'');
                    ++i;
                } else {
                    quote = QuoteKind::None;
                }
            } else {
                currentWord.append(ch);
            }
            continue;
        }
        if (quote == QuoteKind::Double) {
            if (unixStyle && ch == u'\\' && i + 1 < input.size()) {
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

        if (unixStyle && ch == u'\\') {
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
                && std::ranges::none_of(lhs, [&](QChar c) { return isSeparator(c, style) || c == u'\'' || c == u'"'; });
            const bool envValue = looksLikeAssignmentName(lhs);
            if (optionValue || envValue) {
                pathStart = tokenStart + eq + 1;
                if (pathStart < input.size() && (input[pathStart] == u'\'' || input[pathStart] == u'"'))
                    tokenQuote = input[pathStart] == u'\'' ? QuoteKind::Single : QuoteKind::Double;
            }
        }
    }

    // Parse the path span `[pathStart, input.size())` to locate the last path separator.
    const QuoteKind activeQuote = quote != QuoteKind::None ? quote : QuoteKind::None;
    qsizetype contentStart = pathStart;
    if (tokenQuote != QuoteKind::None && activeQuote == tokenQuote
        && contentStart < input.size() && (input[contentStart] == u'\'' || input[contentStart] == u'"')) {
        ++contentStart;
    }

    QString unescaped;
    qsizetype lastSepUnescaped = -1;
    qsizetype afterLastSepRaw = contentStart;
    QChar chosenSep = unixStyle ? u'/' : u'\\';
    bool sawSeparator = false;

    QuoteKind innerQuote = activeQuote;
    if (contentStart == pathStart)
        innerQuote = QuoteKind::None;
    for (qsizetype i = contentStart; i < input.size(); ++i) {
        const QChar ch = input[i];
        if (innerQuote == QuoteKind::Single) {
            if (!unixStyle && ch == u'\'' && i + 1 < input.size() && input[i + 1] == u'\'') {
                unescaped.append(u'\'');
                ++i;
                continue;
            }
            if (ch == u'\'') {
                innerQuote = QuoteKind::None;
                continue;
            }
        } else if (innerQuote == QuoteKind::Double) {
            if (unixStyle && ch == u'\\' && i + 1 < input.size()) {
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
            if (unixStyle && ch == u'\\') {
                if (i + 1 < input.size())
                    unescaped.append(input[++i]);
                continue;
            }
            if (ch == u'\'' || ch == u'"') {
                innerQuote = ch == u'\'' ? QuoteKind::Single : QuoteKind::Double;
                continue;
            }
        }

        if (isSeparator(ch, style)) {
            sawSeparator = true;
            chosenSep = ch;
            lastSepUnescaped = unescaped.size();
            afterLastSepRaw = i + 1;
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
    result.quote = activeQuote;
    result.separator = chosenSep;
    result.tokenOffset = pathStart;
    result.nameOffset = afterLastSepRaw;

    if (lastSepUnescaped >= 0) {
        result.unescapedDirPrefix = unescaped.first(lastSepUnescaped + 1);
        result.directory = lastSepUnescaped == 0
            ? QString(chosenSep)
            : (lastSepUnescaped == 2 && isWindowsDrivePrefix(unescaped)
                   ? unescaped.first(3)
                   : unescaped.first(lastSepUnescaped));
        result.namePrefix = unescaped.sliced(lastSepUnescaped + 1);
    } else {
        result.namePrefix = unescaped;
    }
    return result;
}

bool isPosixSpecial(QChar ch) noexcept
{
    if (ch.isSpace())
        return true;
    switch (ch.unicode()) {
    case u'"':
    case u'\'':
    case u'\\':
    case u'$':
    case u'`':
    case u'&':
    case u'|':
    case u';':
    case u'<':
    case u'>':
    case u'(':
    case u')':
    case u'*':
    case u'?':
    case u'[':
    case u']':
    case u'{':
    case u'}':
    case u'!':
    case u'#':
    case u'~':
        return true;
    default:
        return false;
    }
}

bool needsWindowsQuotes(QStringView text) noexcept
{
    return std::ranges::any_of(text, [](QChar ch) {
        return ch.isSpace() || u"'\"`$&|;<>()[]{}#,"_s.contains(ch);
    });
}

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

// Formats a directory entry for display and for keystroke insertion.
void formatPathCandidate(const CommandCompletion::DirectoryEntry& entry,
                         const PathQuery& pathQuery,
                         CommandCompletion::PathStyle style,
                         qsizetype inputLength,
                         QString& displayText,
                         QString& insertText,
                         qsizetype& replaceOffset,
                         qsizetype& replaceLength)
{
    const QString suffix = entry.isDirectory ? QString(pathQuery.separator) : QString();
    displayText = entry.name + suffix;
    replaceOffset = pathQuery.nameOffset;
    replaceLength = inputLength - pathQuery.nameOffset;

    if (style == CommandCompletion::PathStyle::Unix) {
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

    // Windows / PowerShell path rules.
    switch (pathQuery.quote) {
    case QuoteKind::Single: {
        QString escaped = entry.name;
        escaped.replace(u'\'', u"''"_s);
        insertText = escaped + (entry.isDirectory ? suffix : u"'"_s);
        return;
    }
    case QuoteKind::Double:
        insertText = entry.name + (entry.isDirectory ? suffix : u"\""_s);
        return;
    case QuoteKind::None:
        if (!needsWindowsQuotes(entry.name) && !needsWindowsQuotes(pathQuery.unescapedDirPrefix)) {
            insertText = entry.name + suffix;
            return;
        }
        replaceOffset = pathQuery.tokenOffset;
        replaceLength = inputLength - pathQuery.tokenOffset;
        QString full = pathQuery.unescapedDirPrefix + entry.name + suffix;
        full.replace(u'\'', u"''"_s);
        insertText = u'\'' + full + u'\'';
        return;
    }
}

QString resolveDirectoryKey(const QString& directory, const QString& workingDirectory, CommandCompletion::PathStyle style)
{
    if (directory.isEmpty())
        return workingDirectory.isEmpty() ? u"."_s : QDir::fromNativeSeparators(workingDirectory);
    const QString norm = QDir::fromNativeSeparators(directory);
    if (norm == u"~" || norm.startsWith(u"~/"_s) || norm.startsWith(u'/')
        || (style == CommandCompletion::PathStyle::Windows && (isWindowsDrivePrefix(norm) || norm.startsWith(u"//"_s)))) {
        return QDir::cleanPath(norm);
    }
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

CommandCompletion::DirectoryResult CommandCompletion::listFileSystem(
    FileSystem& files,
    const QString& directory,
    const QString& workingDirectory,
    PathStyle style,
    const std::function<QString(const QString&)>& toLocalPath,
    const std::stop_token& stop,
    FileError* error)
{
    FileError localError;
    FileError* err = error ? error : &localError;
    *err = {};
    if (stop.stop_requested())
        return {};

    const auto mapDirect = [&](const QString& shellPath) -> std::optional<FilePath> {
        if (toLocalPath) {
            if (const QString mapped = toLocalPath(shellPath); !mapped.isEmpty())
                return LocalFiles::path(mapped);
            if (isWindowsDrivePrefix(shellPath) || shellPath.startsWith(u"\\\\"_s))
                return LocalFiles::path(shellPath);
            return std::nullopt;
        }
        if (style == PathStyle::Windows || isWindowsDrivePrefix(shellPath) || shellPath.startsWith(u"\\\\"_s))
            return LocalFiles::path(shellPath);
        return FilePath{QDir::fromNativeSeparators(shellPath).toUtf8()};
    };

    const auto expandHome = [&](const QString& tildePath) -> std::optional<FilePath> {
        if (toLocalPath) {
            if (const QString mapped = toLocalPath(tildePath); !mapped.isEmpty())
                return LocalFiles::path(mapped);
        }
        const auto home = files.home(err);
        if (!home)
            return std::nullopt;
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
            target = files.home(err);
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
        const auto base = workingDirectory.isEmpty() ? files.home(err) : expandHome(workingDirectory);
        if (base) {
            const QString baseText = QDir::fromNativeSeparators(
                style == PathStyle::Windows ? LocalFiles::native(*base) : base->text());
            const QString cleaned = QDir::cleanPath(baseText + u'/' + normDir);
            target = style == PathStyle::Windows ? LocalFiles::path(cleaned) : FilePath{cleaned.toUtf8()};
        }
    } else if (workingDirectory.startsWith(u"\\\\"_s) || isWindowsDrivePrefix(workingDirectory)) {
        target = LocalFiles::path(QDir::cleanPath(QDir(workingDirectory).filePath(normDir)));
    } else {
        target = FilePath{QDir::cleanPath(QDir::fromNativeSeparators(workingDirectory) + u'/' + normDir).toUtf8()};
    }

    if (!target || stop.stop_requested())
        return {};

    DirectoryResult out;
    int symlinkStats = 0;
    (void)files.list(*target, [&](QList<FileInfo> batch) {
        if (stop.stop_requested())
            return false;
        for (const FileInfo& item : batch) {
            if (item.name == "." || item.name == ".." || !item.name.isValidUtf8())
                continue;
            const QString name = QString::fromUtf8(item.name);
            if (name.isEmpty() || hasControlCharacters(name))
                continue;
            bool isDir = item.kind == FileInfo::Kind::Directory || item.leadsToDirectory;
            bool executable = !item.permissions.has_value() || (*item.permissions & 0111u) != 0;
            if (item.kind == FileInfo::Kind::Link && !isDir && symlinkStats < maxStatSymlinksPerListing) {
                ++symlinkStats;
                FileError ignored;
                if (const auto targetInfo = files.stat(target->child(item.name), true, &ignored)) {
                    isDir = targetInfo->kind == FileInfo::Kind::Directory;
                    executable = isDir || !targetInfo->permissions.has_value() || (*targetInfo->permissions & 0111u) != 0;
                }
            }
            if (isDir)
                executable = true;
            out.entries.append({.name = name, .isDirectory = isDir, .executable = executable});
            if (out.entries.size() >= maximumDirectoryEntries)
                return false;
        }
        return !stop.stop_requested();
    }, err);
    return out;
}

CommandCompletion::CommandCompletion(QString historyDirectory, int historyLimit, Clock clock, QObject* parent)
    : QObject(parent)
    , historyDirectory_(std::move(historyDirectory))
    , historyLimit_(historyLimit)
    , clock_(std::move(clock))
{
    Q_ASSERT(historyLimit_ > 0);
    Q_ASSERT(bool(clock_));
}

CommandCompletion::~CommandCompletion()
{
    for (HostCache& cache : hostCaches_)
        cache.stop.request_stop();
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

void CommandCompletion::removeSession(SessionId id)
{
    const auto it = sessions_.find(id);
    if (it == sessions_.end())
        return;
    const QString host = it->lastKnownHost;
    sessions_.erase(it);
    for (HostCache& cache : hostCaches_) {
        cache.waitingForRemoteHistory.remove(id);
        for (auto& waiters : cache.loadingDirectories)
            waiters.remove(id);
    }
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
    if (host.isEmpty())
        return false;
    CommandHistory& history = ensureHistory();
    const bool recorded = history.record(host, {
        .command = command,
        .directory = directory,
        .exitCode = exitCode,
        .at = at,
        .previousCommand = it->previousCommand,
    });
    if (recorded)
        it->previousCommand = command;
    return recorded;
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

    const Sources activeSources = line.integrated
        ? request.sources
        : (request.sources & (Sources(Source::History) | Source::RemoteHistory));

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

    // 1. Muxora recorded history.
    if (activeSources.testFlag(Source::History)) {
        const auto ranked = ensureHistory().rank(host, {
            .input = historyInput,
            .directory = request.directory,
            .previousCommand = sessionIt->previousCommand,
            .now = now,
            .limit = request.limit,
        });
        merged.reserve(size_t(ranked.size()));
        for (const CommandHistory::RankedEntry& item : ranked) {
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
                if (seenHistoryCommands.contains(entry.command))
                    continue;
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
    if (activeSources.testFlag(Source::Specs)) {
        const CommandSpecs::Completion known = specs_.complete(line.text);
        const QString foldedPrefix = known.prefix.toCaseFolded();
        const auto words = splitFuzzyWords(foldedPrefix);
        const std::span<const QStringView> wordSpan(words.constData(), size_t(words.size()));
        for (qsizetype i = 0; i < known.candidates.size(); ++i) {
            const CommandSpecs::Candidate& item = known.candidates.at(i);
            const QString folded = item.text.toCaseFolded();
            const bool prefix = folded.startsWith(foldedPrefix);
            merged.push_back({
                .candidate = {
                    .kind = specKind(item.kind),
                    .text = item.text,
                    .insertText = item.text,
                    .detail = item.description,
                    .replaceOffset = known.replaceStart,
                    .replaceLength = line.text.size() - known.replaceStart,
                    .matchRanges = {},
                },
                .matchQuery = known.prefix,
                .prefix = prefix,
                .hasTypedMatch = !known.prefix.isEmpty(),
                .fuzzy = prefix ? 0 : fuzzyScore(item.text, folded, wordSpan).value_or(0),
                .specOrder = int(i),
            });
        }
    }

    // 4. Filesystem paths (cached per directory for 30 seconds, up to 500 entries).
    if (line.integrated && activeSources.testFlag(Source::Paths)
        && (sessionIt->config.listDirectory || sessionIt->config.files)) {
        const PathQuery pq = parsePathQuery(line.text, sessionIt->config.pathStyle);
        if (pq.applicable) {
            const QString cacheKey = resolveDirectoryKey(pq.directory, request.directory, sessionIt->config.pathStyle);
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
                    formatPathCandidate(entry, pq, sessionIt->config.pathStyle, line.text.size(),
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
    out.notice = cache.notice;
    out.pending = pending;
    out.candidates.reserve(qsizetype(wanted));
    for (size_t i = 0; i < wanted; ++i) {
        ScoredCandidate& item = merged[i];
        if (!item.matchQuery.isEmpty()) {
            if (item.prefix) {
                item.candidate.matchRanges = {{0, std::min(item.matchQuery.size(), item.candidate.text.size())}};
            } else if (const auto fm = fuzzyMatch(item.candidate.text, item.matchQuery)) {
                item.candidate.matchRanges = fm->ranges;
            }
        }
        out.candidates.append(std::move(item.candidate));
    }
    return out;
}

void CommandCompletion::clearHistory()
{
    for (SessionState& session : sessions_)
        session.previousCommand.clear();
    if (history_)
        history_->clearAll();
    else
        CommandHistory(historyDirectory_, historyLimit_, clock_).clearAll();
}

void CommandCompletion::clearHostHistory(const QString& host)
{
    if (host.isEmpty())
        return;
    for (SessionState& session : sessions_) {
        if (resolveHost(session) == host)
            session.previousCommand.clear();
    }
    if (history_)
        history_->clear(host);
    else
        CommandHistory(historyDirectory_, historyLimit_, clock_).clear(host);
}

void CommandCompletion::release()
{
    for (HostCache& cache : hostCaches_)
        cache.stop.request_stop();
    hostCaches_.clear();
    history_.reset();
    specs_.clear();
}

QString CommandCompletion::historyProblem(const QString& host) const
{
    return history_ && !host.isEmpty() ? history_->problem(host) : QString();
}

CommandHistory& CommandCompletion::ensureHistory()
{
    if (!history_)
        history_ = std::make_unique<CommandHistory>(historyDirectory_, historyLimit_, clock_);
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
        hostCaches_.erase(it);
    }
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
    if (!result.notice.isEmpty())
        it->notice = result.notice;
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
    auto& waiters = cache.loadingDirectories[cacheKey];
    const bool alreadyRunning = !waiters.isEmpty();
    waiters.insert(id);
    if (alreadyRunning)
        return;

    const std::stop_token stop = cache.stop.get_token();
    auto done = [self = QPointer(this), stop, host, cacheKey](DirectoryResult result) {
        deliver(self, stop, [host, cacheKey, result = std::move(result)](CommandCompletion& completion, bool emitSignal) mutable {
            completion.applyDirectory(host, cacheKey, std::move(result), emitSignal);
        });
    };

    if (config.listDirectory) {
        config.listDirectory(directory, workingDirectory, stop, std::move(done));
        return;
    }

    directoryJobs_.add([files = config.files, directory, workingDirectory,
                        style = config.pathStyle, toLocal = config.toLocalPath,
                        done = std::move(done)](const std::stop_token& jobStop) {
        if (!files || jobStop.stop_requested())
            return;
        done(CommandCompletion::listFileSystem(*files, directory, workingDirectory, style, toLocal, jobStop));
    });
}

void CommandCompletion::applyDirectory(const QString& host, const QString& cacheKey,
                                       DirectoryResult&& result, bool emitSignal)
{
    const auto it = hostCaches_.find(host);
    if (it == hostCaches_.end())
        return;
    const QSet<SessionId> waiters = it->loadingDirectories.take(cacheKey);
    if (!result.notice.isEmpty())
        it->notice = result.notice;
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
    if (emitSignal)
        notifySessions(waiters);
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
