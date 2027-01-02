#include "command_specs.hpp"

#include "common/json_file.hpp"
#include "fuzzy_match.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <initializer_list>
#include <optional>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

using namespace Qt::StringLiterals;

namespace muxora {

namespace {

constexpr int maxSpecDepth = 16;
constexpr int maxNestedCommands = 8;
constexpr int maxShellNesting = 16;
constexpr qsizetype maxMissingCacheEntries = 256;

struct ValueSpec {
    QString text;
    QString folded;
    QString description;
    bool hidden = false;
};

struct ArgSpec {
    bool optional = false;
    bool variadic = false;
    bool noOptionBreak = false;
    bool isCommand = false;
    bool files = false;
    bool folders = false;
    std::vector<ValueSpec> values;
    QList<QStringList> commands;
};

struct OptionSpec {
    QStringList names;
    QString description;
    bool hidden = false;
    bool persistent = false;
    int maxOccurrences = 1; // <= 0 means unlimited.
    bool requiresSeparator = false;
    QStringList exclusiveOn;
    std::vector<ArgSpec> args;
};

} // namespace

struct CommandSpecs::Spec {
    QStringList names;
    QString description;
    bool hidden = false;
    QString loadSpec;
    bool nonPosixFlags = false;
    bool optionsBeforeArgs = false;
    QStringList separators;
    std::vector<Spec> subcommands;
    std::vector<OptionSpec> options;
    std::vector<ArgSpec> args;
};

namespace {

QStringList readNames(const QJsonValue& value)
{
    QStringList result;
    if (value.isString()) {
        if (const QString single = value.toString(); !single.isEmpty())
            result.append(single);
        return result;
    }
    for (const QJsonValue item : value.toArray()) {
        if (const QString name = item.toString(); !name.isEmpty() && !result.contains(name))
            result.append(name);
    }
    return result;
}

ArgSpec parseArg(const QJsonObject& obj)
{
    ArgSpec arg{
        .optional = obj["optional"_L1].toBool(),
        .variadic = obj["variadic"_L1].toBool(),
        .noOptionBreak = obj["noOptionBreak"_L1].toBool(),
        .isCommand = obj["isCommand"_L1].toBool(),
        .files = obj["files"_L1].toBool(),
        .folders = obj["folders"_L1].toBool(),
    };

    for (const QJsonValue item : obj["values"_L1].toArray()) {
        if (item.isString()) {
            const QString text = item.toString();
            if (!text.isEmpty())
                arg.values.push_back({text, text.toCaseFolded(), {}, false});
        } else if (item.isObject()) {
            const QJsonObject val = item.toObject();
            const QString text = val["name"_L1].toString();
            if (!text.isEmpty()) {
                arg.values.push_back({
                    text,
                    text.toCaseFolded(),
                    val["description"_L1].toString(),
                    val["hidden"_L1].toBool(),
                });
            }
        }
    }

    for (const QJsonValue item : obj["commands"_L1].toArray()) {
        if (!item.isArray())
            continue;
        QStringList command;
        bool valid = true;
        for (const QJsonValue part : item.toArray()) {
            if (!part.isString()) {
                valid = false;
                break;
            }
            command.append(part.toString());
        }
        if (valid && !command.isEmpty() && !command.first().isEmpty())
            arg.commands.append(std::move(command));
    }
    return arg;
}

std::optional<OptionSpec> parseOption(const QJsonObject& obj)
{
    QStringList names = readNames(obj["name"_L1]);
    if (names.isEmpty())
        return std::nullopt;

    int maxOccurrences = 1;
    const QJsonValue repeatable = obj["repeatable"_L1];
    if (repeatable.isBool() && repeatable.toBool())
        maxOccurrences = 0;
    else if (repeatable.isDouble() && repeatable.toInt() > 1)
        maxOccurrences = repeatable.toInt();

    OptionSpec opt{
        .names = std::move(names),
        .description = obj["description"_L1].toString(),
        .hidden = obj["hidden"_L1].toBool(),
        .persistent = obj["persistent"_L1].toBool(),
        .maxOccurrences = maxOccurrences,
        .requiresSeparator = obj["requiresSeparator"_L1].toBool(),
        .exclusiveOn = readNames(obj["exclusiveOn"_L1]),
    };
    for (const QJsonValue item : obj["args"_L1].toArray()) {
        if (item.isObject())
            opt.args.push_back(parseArg(item.toObject()));
    }
    return opt;
}

template <typename SpecType>
std::optional<SpecType> parseSubcommand(const QJsonObject& obj, int depth)
{
    if (depth > maxSpecDepth)
        return std::nullopt;
    QStringList names = readNames(obj["name"_L1]);
    if (names.isEmpty())
        return std::nullopt;

    SpecType spec{
        .names = std::move(names),
        .description = obj["description"_L1].toString(),
        .hidden = obj["hidden"_L1].toBool(),
        .loadSpec = obj["loadSpec"_L1].toString(),
        .nonPosixFlags = obj["nonPosixFlags"_L1].toBool(),
        .optionsBeforeArgs = obj["optionsBeforeArgs"_L1].toBool(),
        .separators = readNames(obj["separators"_L1]),
    };
    for (const QJsonValue item : obj["subcommands"_L1].toArray()) {
        if (!item.isObject())
            continue;
        if (auto child = parseSubcommand<SpecType>(item.toObject(), depth + 1))
            spec.subcommands.push_back(std::move(*child));
    }
    for (const QJsonValue item : obj["options"_L1].toArray()) {
        if (!item.isObject())
            continue;
        if (auto opt = parseOption(item.toObject()))
            spec.options.push_back(std::move(*opt));
    }
    for (const QJsonValue item : obj["args"_L1].toArray()) {
        if (item.isObject())
            spec.args.push_back(parseArg(item.toObject()));
    }
    return spec;
}

bool isAsciiIdentifierStart(QChar ch) noexcept
{
    return (ch >= u'a' && ch <= u'z') || (ch >= u'A' && ch <= u'Z') || ch == u'_';
}

bool isAsciiIdentifierContinue(QChar ch) noexcept
{
    return isAsciiIdentifierStart(ch) || (ch >= u'0' && ch <= u'9');
}

bool isValidAssignmentPrefix(QStringView prefix) noexcept
{
    if (prefix.endsWith(u'+'))
        prefix.chop(1);
    if (prefix.isEmpty() || !isAsciiIdentifierStart(prefix.front()))
        return false;
    return std::ranges::all_of(prefix.sliced(1), isAsciiIdentifierContinue);
}

QString normalizeCommandName(QStringView raw)
{
    if (raw.startsWith(u'/'))
        raw = raw.sliced(raw.lastIndexOf(u'/') + 1);
    if (raw.isEmpty() || raw == "."_L1 || raw == ".."_L1)
        return {};
    for (const QChar ch : raw) {
        if (ch == u'/' || ch == u'\\' || ch == u':' || ch.isNull() || ch.category() == QChar::Other_Control)
            return {};
    }
    return raw.toString();
}

struct ShellToken {
    QString text;
    std::vector<qsizetype> endOffsets; // Offset in `beforeCursor` after each character in `text`.
    qsizetype start = 0;
    bool assignment = false;

    void append(QChar ch, qsizetype consumedIndex)
    {
        text.append(ch);
        endOffsets.push_back(consumedIndex + 1);
    }

    [[nodiscard]] qsizetype offsetAfter(qsizetype charCount) const noexcept
    {
        if (charCount <= 0)
            return start;
        if (size_t(charCount) <= endOffsets.size())
            return endOffsets[size_t(charCount - 1)];
        return endOffsets.empty() ? start : endOffsets.back();
    }
};

struct ActiveCommand {
    std::vector<ShellToken> tokens;
    bool redirectingToFile = false;
    QString redirectionPrefix;
    qsizetype redirectionStart = 0;
    bool inComment = false;
};

// Returns the index of the closing one, or -1 when there is none yet.
qsizetype findClosing(QStringView input, qsizetype at, QChar open, QChar close)
{
    int depth = 1;
    for (qsizetype i = at + 1; i < input.size(); ++i) {
        const QChar ch = input[i];
        if (ch == u'\\') {
            ++i;
        } else if (ch == u'\'') {
            ++i;
            while (i < input.size() && input[i] != u'\'')
                ++i;
        } else if (ch == u'"') {
            ++i;
            while (i < input.size() && input[i] != u'"') {
                if (input[i] == u'\\')
                    ++i;
                ++i;
            }
        } else if (ch == open) {
            ++depth;
        } else if (ch == close && --depth == 0) {
            return i;
        }
    }
    return -1;
}

qsizetype findClosingBacktick(QStringView input, qsizetype openTick)
{
    for (qsizetype i = openTick + 1; i < input.size(); ++i) {
        if (input[i] == u'\\')
            ++i;
        else if (input[i] == u'`')
            return i;
    }
    return -1;
}

QChar decodeAnsiCEscape(QChar ch) noexcept
{
    switch (ch.unicode()) {
    case u'a': return u'\a';
    case u'b': return u'\b';
    case u'e':
    case u'E': return u'\x1b';
    case u'f': return u'\f';
    case u'n': return u'\n';
    case u'r': return u'\r';
    case u't': return u'\t';
    case u'v': return u'\v';
    default: return ch;
    }
}

ActiveCommand tokenizeActiveCommand(QStringView input, qsizetype baseOffset = 0, int depth = 0)
{
    if (depth > maxShellNesting)
        return {};

    std::vector<ShellToken> tokens;
    bool hasCurrent = false;
    ShellToken current;
    bool allUnquoted = true;
    bool checkedAssignment = false;
    bool pendingRedirection = false;
    bool currentIsRedirection = false;

    const auto startToken = [&](qsizetype pos) {
        if (!hasCurrent) {
            hasCurrent = true;
            current = {.start = baseOffset + pos};
            allUnquoted = true;
            checkedAssignment = false;
            currentIsRedirection = pendingRedirection;
            pendingRedirection = false;
        }
    };

    const auto finishToken = [&] {
        if (hasCurrent) {
            if (!currentIsRedirection)
                tokens.push_back(std::move(current));
            hasCurrent = false;
            current = {};
            allUnquoted = true;
            checkedAssignment = false;
            currentIsRedirection = false;
        }
    };

    const auto resetCommand = [&] {
        tokens.clear();
        hasCurrent = false;
        current = {};
        allUnquoted = true;
        checkedAssignment = false;
        pendingRedirection = false;
        currentIsRedirection = false;
    };

    const qsizetype n = input.size();
    qsizetype i = 0;
    // What the shell puts something else in place of; `close` is -1 if it is not finished.
    const auto takeAsItIs = [&](qsizetype close) {
        for (const qsizetype end = close >= 0 ? close + 1 : n; i < end; ++i)
            current.append(input[i], baseOffset + i);
    };
    const auto insideFrom = [&](qsizetype start) {
        return tokenizeActiveCommand(input.sliced(start), baseOffset + start, depth + 1);
    };
    while (i < n) {
        const QChar ch = input[i];

        if (ch == u' ' || ch == u'\t' || ch == u'\r') {
            finishToken();
            ++i;
            continue;
        }
        if (ch == u'\n') {
            resetCommand();
            ++i;
            continue;
        }
        if (ch == u'#' && !hasCurrent) {
            while (i < n && input[i] != u'\n')
                ++i;
            if (i == n)
                return {.inComment = true};
            continue;
        }
        if (ch == u'\\') {
            if (i + 1 < n && input[i + 1] == u'\n') {
                i += 2;
                continue;
            }
            if (i + 2 < n && input[i + 1] == u'\r' && input[i + 2] == u'\n') {
                i += 3;
                continue;
            }
            startToken(i);
            allUnquoted = false;
            if (i + 1 < n) {
                current.append(input[i + 1], baseOffset + i + 1);
                i += 2;
            } else {
                ++i;
            }
            continue;
        }
        if (ch == u'\'') {
            startToken(i);
            allUnquoted = false;
            ++i;
            while (i < n && input[i] != u'\'') {
                current.append(input[i], baseOffset + i);
                ++i;
            }
            if (i < n)
                ++i;
            continue;
        }
        if (ch == u'$' && i + 1 < n && input[i + 1] == u'\'') {
            startToken(i);
            allUnquoted = false;
            i += 2;
            while (i < n && input[i] != u'\'') {
                if (input[i] == u'\\' && i + 1 < n) {
                    current.append(decodeAnsiCEscape(input[i + 1]), baseOffset + i + 1);
                    i += 2;
                } else {
                    current.append(input[i], baseOffset + i);
                    ++i;
                }
            }
            if (i < n)
                ++i;
            continue;
        }
        if (ch == u'"') {
            startToken(i);
            allUnquoted = false;
            ++i;
            while (i < n && input[i] != u'"') {
                if (input[i] == u'\\') {
                    if (i + 1 < n && input[i + 1] == u'\n') {
                        i += 2;
                    } else if (i + 2 < n && input[i + 1] == u'\r' && input[i + 2] == u'\n') {
                        i += 3;
                    } else if (i + 1 < n && (input[i + 1] == u'$' || input[i + 1] == u'`' || input[i + 1] == u'"' || input[i + 1] == u'\\')) {
                        current.append(input[i + 1], baseOffset + i + 1);
                        i += 2;
                    } else if (i + 1 < n) {
                        current.append(u'\\', baseOffset + i);
                        current.append(input[i + 1], baseOffset + i + 1);
                        i += 2;
                    } else {
                        ++i;
                    }
                } else if (input[i] == u'$' && i + 1 < n && input[i + 1] == u'(') {
                    const bool arithmetic = i + 2 < n && input[i + 2] == u'(';
                    const qsizetype close = findClosing(input, i + 1, u'(', u')');
                    if (close < 0 && !arithmetic)
                        return insideFrom(i + 2);
                    takeAsItIs(close);
                } else if (input[i] == u'`') {
                    const qsizetype close = findClosingBacktick(input, i);
                    if (close < 0)
                        return insideFrom(i + 1);
                    takeAsItIs(close);
                } else {
                    current.append(input[i], baseOffset + i);
                    ++i;
                }
            }
            if (i < n)
                ++i;
            continue;
        }
        if (ch == u'$' && i + 1 < n && input[i + 1] == u'(') {
            startToken(i);
            allUnquoted = false;
            const bool arithmetic = i + 2 < n && input[i + 2] == u'(';
            const qsizetype close = findClosing(input, i + 1, u'(', u')');
            if (close < 0 && !arithmetic)
                return insideFrom(i + 2);
            takeAsItIs(close);
            continue;
        }
        if (ch == u'$' && i + 1 < n && input[i + 1] == u'{') {
            startToken(i);
            allUnquoted = false;
            const qsizetype close = findClosing(input, i + 1, u'{', u'}');
            takeAsItIs(close);
            continue;
        }
        if (ch == u'`') {
            const qsizetype close = findClosingBacktick(input, i);
            if (close < 0)
                return insideFrom(i + 1);
            startToken(i);
            allUnquoted = false;
            takeAsItIs(close);
            continue;
        }
        if ((ch == u'<' || ch == u'>') && i + 1 < n && input[i + 1] == u'(') {
            const qsizetype close = findClosing(input, i + 1, u'(', u')');
            if (close < 0)
                return insideFrom(i + 2);
            startToken(i);
            allUnquoted = false;
            takeAsItIs(close);
            continue;
        }
        if (ch == u'(' && !hasCurrent) {
            const qsizetype close = findClosing(input, i, u'(', u')');
            if (close < 0)
                return insideFrom(i + 1);
            resetCommand();
            i = close + 1;
            continue;
        }
        if (ch == u')') {
            resetCommand();
            ++i;
            continue;
        }
        if (ch == u'{' && !hasCurrent && tokens.empty() && i + 1 < n && input[i + 1].isSpace()) {
            resetCommand();
            ++i;
            continue;
        }
        if (ch == u';') {
            i += (i + 1 < n && input[i + 1] == u';') ? 2 : 1;
            resetCommand();
            continue;
        }
        if (ch == u'|') {
            i += (i + 1 < n && (input[i + 1] == u'|' || input[i + 1] == u'&')) ? 2 : 1;
            resetCommand();
            continue;
        }
        if (ch == u'&') {
            if (i + 1 < n && input[i + 1] == u'>') {
                finishToken();
                i += (i + 2 < n && input[i + 2] == u'>') ? 3 : 2;
                pendingRedirection = true;
                continue;
            }
            i += (i + 1 < n && (input[i + 1] == u'&' || input[i + 1] == u';')) ? 2 : 1;
            resetCommand();
            continue;
        }
        if (ch == u'<' || ch == u'>') {
            if (hasCurrent && allUnquoted && !current.text.isEmpty()
                && std::ranges::all_of(current.text, [](QChar c) { return c.isDigit(); })) {
                hasCurrent = false;
                current = {};
            } else {
                finishToken();
            }
            if (i + 1 < n && input[i + 1] == u'&') {
                i += 2;
                if (i < n && (input[i] == u'-' || input[i].isDigit())) {
                    if (input[i] == u'-')
                        ++i;
                    else
                        while (i < n && input[i].isDigit())
                            ++i;
                    pendingRedirection = false;
                } else {
                    pendingRedirection = true;
                }
                continue;
            }
            if (ch == u'<' && i + 2 < n && input[i + 1] == u'<' && input[i + 2] == u'<')
                i += 3;
            else if (i + 1 < n && (input[i + 1] == ch || (ch == u'<' && input[i + 1] == u'>') || (ch == u'>' && input[i + 1] == u'|')))
                i += 2;
            else
                ++i;
            pendingRedirection = true;
            continue;
        }

        startToken(i);
        if (ch == u'=' && !checkedAssignment) {
            checkedAssignment = true;
            if (allUnquoted && !currentIsRedirection && isValidAssignmentPrefix(current.text))
                current.assignment = true;
        }
        current.append(ch, baseOffset + i);
        ++i;
    }

    if (currentIsRedirection || pendingRedirection) {
        return {
            .redirectingToFile = true,
            .redirectionPrefix = hasCurrent ? current.text : QString(),
            .redirectionStart = hasCurrent ? current.start : baseOffset + n,
        };
    }

    if (hasCurrent)
        tokens.push_back(std::move(current));
    else if (!tokens.empty())
        tokens.push_back({.start = baseOffset + n});
    return {.tokens = std::move(tokens)};
}

// Commands that run the one after their options.
struct Prefix {
    QLatin1StringView name;
    QLatin1StringView shortWithArgs;
    std::initializer_list<QLatin1StringView> longWithArgs;
};
const Prefix prefixes[]{
    {"sudo"_L1, "ugCpDRrtTU"_L1,
     {"--chdir"_L1, "--chroot"_L1, "--close-from"_L1, "--command-timeout"_L1, "--group"_L1, "--host"_L1,
      "--other-user"_L1, "--prompt"_L1, "--role"_L1, "--type"_L1, "--user"_L1}},
    {"doas"_L1, "uC"_L1, {}},
    {"env"_L1, "uCPS"_L1, {"--chdir"_L1, "--split-string"_L1, "--unset"_L1}},
    {"command"_L1, {}, {}},
    {"builtin"_L1, {}, {}},
    {"nohup"_L1, {}, {}},
    {"exec"_L1, "a"_L1, {}},
    {"time"_L1, "fo"_L1, {"--format"_L1, "--output"_L1}},
    {"nice"_L1, "n"_L1, {"--adjustment"_L1}},
};

bool takesNextArg(const Prefix& prefix, QStringView option)
{
    if (option.startsWith("--"_L1))
        return std::ranges::any_of(prefix.longWithArgs, [&](QLatin1StringView each) { return each == option; });
    // In a cluster what follows such a letter is its argument already.
    const auto letter = std::ranges::find_if(option, [&](QChar ch) { return prefix.shortWithArgs.contains(ch); });
    return letter != option.end() && letter + 1 == option.end();
}

// From the command that is run in the end. The last token is the one being
// typed, which still belongs to the prefix.
std::span<const ShellToken> unwrapCommandPrefix(std::span<const ShellToken> tokens)
{
    for (;;) {
        while (tokens.size() > 1 && tokens.front().assignment)
            tokens = tokens.subspan(1);
        if (tokens.empty())
            return tokens;
        const auto prefix = std::ranges::find(prefixes, normalizeCommandName(tokens.front().text), &Prefix::name);
        if (prefix == std::end(prefixes))
            return tokens;
        size_t next = 1;
        for (; next + 1 < tokens.size(); ++next) {
            const ShellToken& token = tokens[next];
            if (token.text == "--"_L1) {
                ++next;
                break;
            }
            if (token.assignment)
                continue;
            if (!token.text.startsWith(u'-'))
                break;
            if (prefix->name == "command"_L1 && token.text.contains(u'v', Qt::CaseInsensitive))
                return tokens; // Asks what the command is.
            if (takesNextArg(*prefix, token.text))
                ++next;
        }
        if (next + 1 >= tokens.size())
            return tokens;
        tokens = tokens.subspan(next);
    }
}

struct ArgCursor {
    const std::vector<ArgSpec>* list = nullptr;
    size_t index = 0;
    int variadicCount = 0;

    [[nodiscard]] const ArgSpec* current() const noexcept
    {
        return list && index < list->size() ? &(*list)[index] : nullptr;
    }

    void consume() noexcept
    {
        if (!list || index >= list->size())
            return;
        if ((*list)[index].variadic) {
            ++variadicCount;
        } else if (index + 1 < list->size()) {
            ++index;
            variadicCount = 0;
        } else {
            list = nullptr;
            index = 0;
            variadicCount = 0;
        }
    }
};

bool isMandatoryOrVariadic(const ArgSpec* arg) noexcept
{
    return arg != nullptr && (arg->variadic || !arg->optional);
}

std::pair<qsizetype, qsizetype> findOptionSeparator(QStringView token, const QStringList& separators)
{
    if (separators.isEmpty()) {
        const qsizetype pos = token.indexOf(u'=');
        return pos > 0 ? std::pair{pos, qsizetype(1)} : std::pair{qsizetype(-1), qsizetype(0)};
    }
    qsizetype bestPos = -1;
    qsizetype bestLen = 0;
    for (const QString& sep : separators) {
        if (sep.isEmpty())
            continue;
        if (const qsizetype pos = token.indexOf(sep); pos > 0 && (bestPos < 0 || pos < bestPos)) {
            bestPos = pos;
            bestLen = sep.size();
        }
    }
    return {bestPos, bestLen};
}

int kindRank(CommandSpecs::CandidateKind kind) noexcept
{
    switch (kind) {
    case CommandSpecs::CandidateKind::Value: return 0;
    case CommandSpecs::CandidateKind::Subcommand: return 1;
    case CommandSpecs::CandidateKind::Option: return 2;
    }
    return 3;
}

struct RawCandidate {
    QString text;
    QString folded;
    QString description;
    CommandSpecs::CandidateKind kind = CommandSpecs::CandidateKind::Subcommand;
    bool hidden = false;
    int order = 0;
};

QList<CommandSpecs::Candidate> filterAndRankCandidates(const std::vector<RawCandidate>& raw,
                                                       QStringView prefix,
                                                       bool ignoreDashBoundary)
{
    if (raw.empty())
        return {};

    if (prefix.isEmpty()) {
        std::vector<const RawCandidate*> kept;
        kept.reserve(raw.size());
        for (const RawCandidate& item : raw) {
            if (!item.hidden)
                kept.push_back(&item);
        }
        std::ranges::sort(kept, [](const RawCandidate* a, const RawCandidate* b) {
            return std::tuple(kindRank(a->kind), a->order) < std::tuple(kindRank(b->kind), b->order);
        });
        QList<CommandSpecs::Candidate> result;
        result.reserve(qsizetype(kept.size()));
        for (const RawCandidate* item : kept)
            result.append({item->text, item->description, item->kind});
        return result;
    }

    const QString foldedPrefix = prefix.toString().toCaseFolded();
    const auto words = splitFuzzyWords(foldedPrefix);
    const std::span<const QStringView> wordSpan(words.constData(), size_t(words.size()));
    const bool prefixHasDash = prefix.startsWith(u'-');

    struct Scored {
        const RawCandidate* item = nullptr;
        bool isPrefix = false;
        bool exactFull = false;
        bool exactCase = false;
        int fuzzy = 0;
    };

    std::vector<Scored> matches;
    matches.reserve(raw.size());
    for (const RawCandidate& item : raw) {
        if (item.hidden && item.text != prefix)
            continue;
        if (!ignoreDashBoundary && item.text.startsWith(u'-') != prefixHasDash)
            continue;

        if (item.folded.startsWith(foldedPrefix)) {
            matches.push_back({
                .item = &item,
                .isPrefix = true,
                .exactFull = item.folded.size() == foldedPrefix.size(),
                .exactCase = item.text.startsWith(prefix),
            });
        } else if (!wordSpan.empty()) {
            if (const auto score = fuzzyScore(item.text, item.folded, wordSpan)) {
                matches.push_back({
                    .item = &item,
                    .isPrefix = false,
                    .fuzzy = *score,
                });
            }
        }
    }

    std::ranges::sort(matches, [](const Scored& a, const Scored& b) {
        if (a.isPrefix != b.isPrefix)
            return a.isPrefix > b.isPrefix;
        if (a.isPrefix) {
            if (a.exactCase != b.exactCase)
                return a.exactCase > b.exactCase;
            if (a.exactFull != b.exactFull)
                return a.exactFull > b.exactFull;
            if (kindRank(a.item->kind) != kindRank(b.item->kind))
                return kindRank(a.item->kind) < kindRank(b.item->kind);
            if (a.item->text.size() != b.item->text.size())
                return a.item->text.size() < b.item->text.size();
            return a.item->order < b.item->order;
        }
        if (a.fuzzy != b.fuzzy)
            return a.fuzzy > b.fuzzy;
        if (kindRank(a.item->kind) != kindRank(b.item->kind))
            return kindRank(a.item->kind) < kindRank(b.item->kind);
        if (a.item->text.size() != b.item->text.size())
            return a.item->text.size() < b.item->text.size();
        return a.item->text < b.item->text;
    });

    QList<CommandSpecs::Candidate> result;
    result.reserve(qsizetype(matches.size()));
    for (const Scored& match : matches)
        result.append({match.item->text, match.item->description, match.item->kind});
    return result;
}

CommandSpecs::Completion completeSingleArg(const ArgSpec& arg, const QString& prefix, qsizetype replaceStart)
{
    std::vector<RawCandidate> raw;
    raw.reserve(arg.values.size());
    QSet<QString> seen;
    int order = 0;
    for (const ValueSpec& val : arg.values) {
        if (!seen.contains(val.text)) {
            seen.insert(val.text);
            raw.push_back({val.text, val.folded, val.description, CommandSpecs::CandidateKind::Value, val.hidden, order++});
        }
    }
    return {
        .prefix = prefix,
        .replaceStart = replaceStart,
        .candidates = filterAndRankCandidates(raw, prefix, true),
        .files = arg.files,
        .folders = arg.folders,
        .commands = arg.commands,
    };
}

} // namespace

CommandSpecs::CommandSpecs(QString directory)
    : directory_(std::move(directory))
{
}

CommandSpecs::~CommandSpecs() = default;

void CommandSpecs::clear()
{
    specs_.clear();
    missing_.clear();
}

const CommandSpecs::Spec* CommandSpecs::ensureLoaded(const QString& command)
{
    if (const auto it = specs_.constFind(command); it != specs_.cend())
        return it->get();
    if (missing_.contains(command))
        return nullptr;

    LoadedSpec loaded = loadSpecFile(directory_, command);
    const Spec* ptr = loaded.get();
    installLoaded(command, std::move(loaded));
    return ptr;
}

CommandSpecs::LoadedSpec CommandSpecs::loadSpecFile(const QString& directory, const QString& command)
{
    QFile file(QDir(directory).filePath(command + u".json"_s));
    if (!file.open(QIODevice::ReadOnly))
        return nullptr;

    const QByteArray bytes = file.read(JsonFile::maximumBytes + 1);
    if (bytes.isEmpty() || bytes.size() > JsonFile::maximumBytes)
        return nullptr;

    auto parsed = parseSubcommand<Spec>(QJsonDocument::fromJson(bytes).object(), 0);
    // Rejects case mismatches on case-insensitive filesystems.
    if (!parsed || !parsed->names.contains(command))
        return nullptr;
    return std::make_shared<const Spec>(std::move(*parsed));
}

void CommandSpecs::installLoaded(const QString& command, LoadedSpec spec)
{
    if (spec) {
        missing_.remove(command);
        specs_.insert(command, std::move(spec));
        return;
    }
    if (missing_.size() >= maxMissingCacheEntries)
        missing_.clear();
    missing_.insert(command);
}

CommandSpecs::Completion CommandSpecs::complete(QStringView beforeCursor)
{
    return completeWith(beforeCursor, [this](const QString& command) { return ensureLoaded(command); });
}

CommandSpecs::Completion CommandSpecs::completeLoaded(QStringView beforeCursor, QString* missingCommand) const
{
    if (missingCommand)
        missingCommand->clear();
    return completeWith(beforeCursor, [this, missingCommand](const QString& command) -> const Spec* {
        if (const auto it = specs_.constFind(command); it != specs_.cend())
            return it->get();
        if (missing_.contains(command))
            return nullptr;
        if (missingCommand && missingCommand->isEmpty())
            *missingCommand = command;
        return nullptr;
    });
}

CommandSpecs::Completion CommandSpecs::completeWith(
    QStringView beforeCursor, const std::function<const Spec*(const QString&)>& resolve) const
{
    const ActiveCommand active = tokenizeActiveCommand(beforeCursor);
    if (active.inComment)
        return {};
    if (active.redirectingToFile) {
        return {
            .prefix = active.redirectionPrefix,
            .replaceStart = active.redirectionStart,
            .files = true,
        };
    }

    std::span<const ShellToken> tokens = unwrapCommandPrefix(active.tokens);
    if (tokens.size() < 2)
        return {};

    for (int nested = 0; nested < maxNestedCommands; ++nested) {
        tokens = unwrapCommandPrefix(tokens);
        if (tokens.size() < 2)
            return {};

        const QString commandName = normalizeCommandName(tokens[0].text);
        if (commandName.isEmpty())
            return {};

        const Spec* current = resolve(commandName);
        if (!current)
            return {};

        QSet<QString> visitedSpecs{commandName};
        while (!current->loadSpec.isEmpty() && !visitedSpecs.contains(current->loadSpec)) {
            visitedSpecs.insert(current->loadSpec);
            const Spec* delegated = resolve(current->loadSpec);
            if (!delegated)
                break;
            current = delegated;
        }

        std::vector<const OptionSpec*> persistentOptions;
        QHash<const OptionSpec*, int> passedCounts;
        QSet<QString> passedOptionNames;
        QSet<QString> excludedNames;
        bool nonPosixFlags = current->nonPosixFlags;
        bool optionsBeforeArgs = current->optionsBeforeArgs;
        QStringList separators = current->separators;
        ArgCursor optionArgs;
        ArgCursor positionalArgs{current->args.empty() ? nullptr : &current->args, 0, 0};
        bool enteredPositionalArgs = false;
        bool endOfOptions = false;

        const auto canConsumeSubcommands = [&]() noexcept {
            return !endOfOptions && !enteredPositionalArgs && !isMandatoryOrVariadic(optionArgs.current());
        };

        const auto canConsumeOptions = [&]() noexcept {
            if (endOfOptions)
                return false;
            if (enteredPositionalArgs && optionsBeforeArgs)
                return false;
            if (const ArgSpec* optArg = optionArgs.current(); isMandatoryOrVariadic(optArg))
                return optArg->variadic && optionArgs.variadicCount > 0 && !optArg->noOptionBreak;
            if (const ArgSpec* posArg = positionalArgs.current(); posArg && positionalArgs.variadicCount > 0 && posArg->noOptionBreak)
                return false;
            return true;
        };

        const auto findOption = [&](QStringView name) -> const OptionSpec* {
            for (const OptionSpec& opt : current->options) {
                if (opt.names.contains(name))
                    return &opt;
            }
            for (auto it = persistentOptions.rbegin(); it != persistentOptions.rend(); ++it) {
                if ((*it)->names.contains(name))
                    return *it;
            }
            return nullptr;
        };

        const auto canStillPassOption = [&](const OptionSpec& opt) {
            if (opt.maxOccurrences > 0 && passedCounts.value(&opt, 0) >= opt.maxOccurrences)
                return false;
            if (std::ranges::any_of(opt.names, [&](const QString& n) { return excludedNames.contains(n); }))
                return false;
            if (std::ranges::any_of(opt.exclusiveOn, [&](const QString& ex) { return passedOptionNames.contains(ex); }))
                return false;
            return true;
        };

        const auto recordOptionPassed = [&](const OptionSpec& opt) {
            ++passedCounts[&opt];
            for (const QString& n : opt.names)
                passedOptionNames.insert(n);
            for (const QString& ex : opt.exclusiveOn)
                excludedNames.insert(ex);
            optionArgs = (!opt.args.empty() && !opt.requiresSeparator) ? ArgCursor{&opt.args, 0, 0} : ArgCursor{};
        };

        const auto enterSubcommand = [&](const Spec& child) {
            for (const OptionSpec& opt : current->options) {
                if (opt.persistent)
                    persistentOptions.push_back(&opt);
            }
            const Spec* next = &child;
            while (!next->loadSpec.isEmpty() && !visitedSpecs.contains(next->loadSpec)) {
                visitedSpecs.insert(next->loadSpec);
                const Spec* delegated = resolve(next->loadSpec);
                if (!delegated)
                    break;
                next = delegated;
            }

            QHash<const OptionSpec*, int> keptCounts;
            passedOptionNames.clear();
            excludedNames.clear();
            for (const OptionSpec* persistent : persistentOptions) {
                if (const int count = passedCounts.value(persistent, 0); count > 0) {
                    keptCounts.insert(persistent, count);
                    for (const QString& n : persistent->names)
                        passedOptionNames.insert(n);
                    for (const QString& ex : persistent->exclusiveOn)
                        excludedNames.insert(ex);
                }
            }
            passedCounts = std::move(keptCounts);

            if (next->nonPosixFlags)
                nonPosixFlags = true;
            if (next->optionsBeforeArgs)
                optionsBeforeArgs = true;
            if (!next->separators.isEmpty())
                separators = next->separators;

            current = next;
            optionArgs = {};
            positionalArgs = {current->args.empty() ? nullptr : &current->args, 0, 0};
            enteredPositionalArgs = false;
        };

        bool restartedIntoNestedCommand = false;
        for (size_t i = 1; i + 1 < tokens.size(); ++i) {
            const QString& tok = tokens[i].text;

            if (canConsumeSubcommands()) {
                const auto sub = std::ranges::find_if(current->subcommands, [&](const Spec& s) { return s.names.contains(tok); });
                if (sub != current->subcommands.end()) {
                    enterSubcommand(*sub);
                    continue;
                }
            }

            if (canConsumeOptions()) {
                if (tok == "--"_L1) {
                    endOfOptions = true;
                    optionArgs = {};
                    continue;
                }

                if (tok.startsWith(u'-') || nonPosixFlags) {
                    if (const qsizetype sepPos = findOptionSeparator(tok, separators).first; sepPos > 0) {
                        if (const OptionSpec* opt = findOption(QStringView(tok).first(sepPos))) {
                            recordOptionPassed(*opt);
                            if (!opt->args.empty()) {
                                optionArgs = {&opt->args, 0, 0};
                                optionArgs.consume();
                            }
                            continue;
                        }
                    }
                }

                if (const OptionSpec* opt = findOption(tok)) {
                    recordOptionPassed(*opt);
                    continue;
                }

                if (!nonPosixFlags && tok.startsWith(u'-') && !tok.startsWith("--"_L1) && tok.size() > 2) {
                    bool matchedCluster = false;
                    for (qsizetype k = 1; k < tok.size(); ++k) {
                        const OptionSpec* opt = findOption(u"-"_s + tok[k]);
                        if (!opt)
                            break;
                        matchedCluster = true;
                        recordOptionPassed(*opt);
                        if (isMandatoryOrVariadic(optionArgs.current())) {
                            if (k + 1 < tok.size())
                                optionArgs.consume();
                            break;
                        }
                    }
                    if (matchedCluster)
                        continue;
                }

                if (tok.startsWith(u'-') && tok != "-"_L1 && !isMandatoryOrVariadic(optionArgs.current()))
                    continue;
            }

            if ((isMandatoryOrVariadic(optionArgs.current()) || !positionalArgs.current()) && optionArgs.current()) {
                optionArgs.consume();
                continue;
            }

            if (const ArgSpec* posArg = positionalArgs.current(); posArg && posArg->isCommand) {
                tokens = tokens.subspan(i);
                restartedIntoNestedCommand = true;
                break;
            }
            positionalArgs.consume();
            enteredPositionalArgs = true;
        }

        if (restartedIntoNestedCommand)
            continue;

        const ShellToken& last = tokens.back();
        if (canConsumeOptions()) {
            if (last.text.startsWith(u'-') || nonPosixFlags) {
                if (const auto [sepPos, sepLen] = findOptionSeparator(last.text, separators); sepPos > 0) {
                    if (const OptionSpec* opt = findOption(QStringView(last.text).first(sepPos))) {
                        const QString valuePrefix = last.text.sliced(sepPos + sepLen);
                        const qsizetype valueStart = last.offsetAfter(sepPos + sepLen);
                        if (opt->args.empty())
                            return {.prefix = valuePrefix, .replaceStart = valueStart};
                        return completeSingleArg(opt->args.front(), valuePrefix, valueStart);
                    }
                }
            }

            if (!nonPosixFlags && last.text.startsWith(u'-') && !last.text.startsWith("--"_L1)
                && last.text.size() > 2 && !findOption(last.text)) {
                for (qsizetype k = 1; k < last.text.size(); ++k) {
                    const OptionSpec* opt = findOption(u"-"_s + last.text[k]);
                    if (!opt)
                        break;
                    if (!opt->args.empty() && !opt->requiresSeparator && isMandatoryOrVariadic(&opt->args.front())) {
                        if (k + 1 < last.text.size()) {
                            return completeSingleArg(opt->args.front(),
                                                     last.text.sliced(k + 1),
                                                     last.offsetAfter(k + 1));
                        }
                        break;
                    }
                }
            }
        }

        const bool awaitingOptionArg = isMandatoryOrVariadic(optionArgs.current());
        const ArgSpec* activeArg = (awaitingOptionArg || !positionalArgs.current())
            ? optionArgs.current()
            : positionalArgs.current();

        std::vector<RawCandidate> raw;
        QSet<QString> seen;
        int order = 0;
        const auto addCandidate = [&](const QString& text, const QString& description, CandidateKind kind, bool hidden) {
            if (!text.isEmpty() && !seen.contains(text)) {
                seen.insert(text);
                raw.push_back({text, text.toCaseFolded(), description, kind, hidden, order++});
            }
        };

        Completion result{
            .prefix = last.text,
            .replaceStart = last.start,
        };

        if (activeArg) {
            for (const ValueSpec& val : activeArg->values)
                addCandidate(val.text, val.description, CandidateKind::Value, val.hidden);
            if (awaitingOptionArg || endOfOptions || !last.text.startsWith(u'-')) {
                result.files = activeArg->files;
                result.folders = activeArg->folders;
                result.commands = activeArg->commands;
            }
        }

        if (canConsumeSubcommands()) {
            for (const Spec& sub : current->subcommands) {
                for (const QString& name : sub.names)
                    addCandidate(name, sub.description, CandidateKind::Subcommand, sub.hidden);
            }
        }

        if (canConsumeOptions()) {
            for (const OptionSpec& opt : current->options) {
                if (canStillPassOption(opt)) {
                    for (const QString& name : opt.names)
                        addCandidate(name, opt.description, CandidateKind::Option, opt.hidden);
                }
            }
            for (const OptionSpec* opt : persistentOptions) {
                if (canStillPassOption(*opt)) {
                    for (const QString& name : opt->names)
                        addCandidate(name, opt->description, CandidateKind::Option, opt->hidden);
                }
            }
        }

        result.candidates = filterAndRankCandidates(raw, last.text, endOfOptions || awaitingOptionArg);
        return result;
    }
    return {};
}

} // namespace muxora
