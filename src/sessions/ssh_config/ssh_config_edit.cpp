#include "ssh_config_edit.hpp"

#include "ssh/ssh_config.hpp"
#include "ssh/ssh_target.hpp"

#include <QDir>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <ranges>

using namespace Qt::StringLiterals;

namespace muxora::ssh {
namespace {

const QByteArray marker = "# Added by Muxora for synced sessions (ssh.config.syncAppSessions).";

bool matches(const Line& line, const QString& alias)
{
    bool positive = false;
    for (const auto& token : line.args) {
        const bool negate = token.text.startsWith(u'!');
        QString pattern = QRegularExpression::escape(token.text.mid(negate ? 1 : 0));
        pattern.replace(u"\\*"_s, u".*"_s).replace(u"\\?"_s, u"."_s);
        if (QRegularExpression(QRegularExpression::anchoredPattern(pattern)).match(alias).hasMatch()) {
            if (negate)
                return false;
            positive = true;
        }
    }
    return positive;
}

qsizetype attached(const QList<Line>& lines, qsizetype i)
{
    while (i > 0 && lines[i - 1].kind == Kind::Comment)
        --i;
    return i;
}

qsizetype blockEnd(const QList<Line>& lines, qsizetype header)
{
    auto i = header + 1;
    while (i < lines.size() && !lines[i].header())
        ++i;
    if (i < lines.size())
        i = attached(lines, i);
    while (i > header + 1 && lines[i - 1].kind == Kind::Blank)
        --i;
    return i;
}

QByteArray prefix(const Document& doc, qsizetype block, const QByteArray& keyword)
{
    QMap<QByteArray, int> counts;
    QByteArray best = "    " + keyword + " ";
    int most = 0;
    for (const auto& line : doc.lines) {
        if (line.kind != Kind::Option || line.args.isEmpty())
            continue;
        const auto key = line.keyword == line.key ? keyword.toLower()
                       : line.keyword == line.key.toUpper() ? keyword.toUpper() : keyword;
        const auto style = line.indent + key + line.separator;
        if (block >= 0 && line.block == block)
            return style;
        if (++counts[style] > most) {
            most = counts[style];
            best = style;
        }
    }
    return best;
}

// Whether the file has an empty line between each block and what is above it.
bool isSpaced(const QList<Line>& lines)
{
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const auto start = attached(lines, i);
        if (lines[i].header() && start > 0 && lines[start - 1].kind != Kind::Blank)
            return false;
    }
    return true;
}

QByteArray assemble(const Document& doc, const QList<QByteArray>& rows)
{
    QByteArray bytes = doc.bom ? "\xef\xbb\xbf" : "";
    for (qsizetype i = 0; i < rows.size(); ++i) {
        auto row = rows[i];
        if (i + 1 == rows.size() && !doc.lines.isEmpty() && !doc.finalNewline) {
            if (row.endsWith('\n'))
                row.chop(row.endsWith("\r\n") ? 2 : 1);
        } else if (!row.endsWith('\n')) {
            row += doc.newline;
        }
        bytes += row;
    }
    return bytes;
}

QList<QRegularExpression> compileProtectedPatterns(const QStringList& patterns)
{
    QList<QRegularExpression> result;
    result.reserve(patterns.size());
    for (const auto& pattern : patterns) {
        result << QRegularExpression::fromWildcard(QDir::fromNativeSeparators(pattern),
            Qt::CaseInsensitive, QRegularExpression::NonPathWildcardConversion);
    }
    return result;
}

bool matchesAnyProtected(const QString& file, const QString& target, const QList<QRegularExpression>& compiled)
{
    for (const auto& re : compiled) {
        if (re.match(file).hasMatch() || (!target.isEmpty() && re.match(target).hasMatch()))
            return true;
    }
    return false;
}

} // namespace

Analysis analyze(const Documents& docs, const QString& alias, const QByteArray& keyword)
{
    Analysis a;
    QSet<QString> visited;
    bool defined = false;
    const auto key = keyword.toLower();
    const bool list = !key.isEmpty() && SshConfig::isMultiValueOption(key);
    const auto affects = [&](const QByteArray& lineKey) {
        return key.isEmpty() || lineKey == key
            || ((key == "proxyjump" || key == "proxycommand") && (lineKey == "proxyjump" || lineKey == "proxycommand"));
    };
    QList<MatchCondition> conditions; // Match blocks before the target that may alter `keyword`.
    const auto visit = [&](auto&& self, const QString& file) -> void {
        if (visited.contains(file))
            return;
        visited.insert(file);
        const auto found = docs.files.constFind(file);
        if (found == docs.files.cend())
            return;
        const auto& lines = found->lines;
        bool active = true, exact = false;
        qsizetype currentOccurrence = -1;
        std::optional<MatchCondition> inMatch;
        bool matchRecorded = false;
        for (qsizetype i = 0; i < lines.size(); ++i) {
            const auto& line = lines[i];
            const Location here{file, line.block, i};
            if (line.kind == Kind::Match) {
                active = exact = false;
                currentOccurrence = -1;
                inMatch = MatchCondition{here, line.raw.trimmed()};
                matchRecorded = false;
                if (key.isEmpty()) {
                    conditions << *inMatch;
                    matchRecorded = true;
                }
            } else if (line.kind == Kind::Host) {
                inMatch.reset();
                active = matches(line, alias);
                exact = active && std::ranges::any_of(line.args, [&](const Token& t) { return t.text == alias; });
                if (exact) {
                    currentOccurrence = a.definitions.size();
                    a.definitions << here;
                    if (a.target.file.isEmpty()) {
                        a.target = here;
                        a.conditions = conditions;
                    }
                } else {
                    currentOccurrence = -1;
                }
            } else if (inMatch) {
                if (!matchRecorded && (line.kind == Kind::Include || (line.kind == Kind::Option && affects(line.key)))) {
                    conditions << *inMatch;
                    matchRecorded = true;
                }
            } else if (active && line.kind == Kind::Include) {
                for (const auto& token : line.args) {
                    for (const auto& child : docs.includes.value(token.text))
                        self(self, child);
                }
            } else if (active && line.kind == Kind::Option && (key.isEmpty() || line.key == key)) {
                if (exact)
                    a.entries << OptionEntry{here, currentOccurrence, line.keyword, line.value()};
                if (key.isEmpty())
                    continue;
                if (a.source.file.isEmpty()) {
                    a.source = here;
                    a.value = line.value();
                    if (!list)
                        a.shadowed = !exact && a.target.file.isEmpty();
                }
                if (exact && !defined) {
                    a.target = {file, line.block, line.block};
                    a.conditions = conditions;
                    defined = true;
                    if (!list)
                        a.shadowed = a.source != here;
                } else if (exact && list) {
                    a.conditions = conditions;
                }
            }
        }
    };
    visit(visit, docs.root);
    return a;
}

HostInspection inspectHost(const Documents& docs, const QString& alias, const Documents* systemDocs)
{
    HostInspection result{.alias = alias};
    QSet<QByteArray> seenSingle;
    QSet<QPair<QByteArray, QByteArray>> seenMulti;
    const auto walk = [&](const Documents& currentDocs) {
        result.unreadable << currentDocs.unreadable;
        if (currentDocs.root.isEmpty())
            return;
        QSet<QString> reading;
        const auto visit = [&](auto&& self, const QString& file, const QByteArray& inheritedHeader, bool inheritedExact) -> void {
            if (reading.contains(file))
                return;
            const auto found = currentDocs.files.constFind(file);
            if (found == currentDocs.files.cend())
                return;
            reading.insert(file);
            bool active = true;
            bool exact = inheritedExact;
            QByteArray header = inheritedHeader;
            const auto& lines = found->lines;
            for (qsizetype i = 0; i < lines.size(); ++i) {
                const auto& line = lines[i];
                const Location here{file, line.block, i};
                if (line.kind == Kind::Match) {
                    active = exact = false;
                    header.clear();
                    result.conditions << MatchCondition{here, line.raw.trimmed()};
                } else if (line.kind == Kind::Host) {
                    active = matches(line, alias);
                    exact = active && std::ranges::any_of(line.args, [&](const Token& t) { return t.text == alias; });
                    header = line.raw.trimmed();
                    if (exact)
                        result.definitions << HostDefinition{here, header};
                } else if (active && line.kind == Kind::Include) {
                    for (const auto& token : line.args) {
                        for (const auto& child : currentDocs.includes.value(token.text))
                            self(self, child, header, exact);
                    }
                } else if (active && line.kind == Kind::Option && !line.args.isEmpty()) {
                    const QByteArray key = SshConfig::canonicalOption(line.key);
                    const QByteArray value = line.value();
                    if (SshConfig::isMultiValueOption(key)) {
                        const QPair<QByteArray, QByteArray> entry{key, value};
                        if (seenMulti.contains(entry))
                            continue;
                        seenMulti.insert(entry);
                    } else {
                        if (seenSingle.contains(key))
                            continue;
                        seenSingle.insert(key);
                        // OpenSSH ignores ProxyCommand once ProxyJump is set and vice versa.
                        if (key == "proxyjump")
                            seenSingle.insert("proxycommand");
                        else if (key == "proxycommand")
                            seenSingle.insert("proxyjump");
                    }
                    QStringList words;
                    words.reserve(line.args.size());
                    for (const Token& arg : line.args)
                        words << arg.text;
                    result.options << EffectiveOption{line.keyword, key, value, std::move(words), here, header, exact};
                }
            }
            reading.remove(file);
        };
        visit(visit, currentDocs.root, {}, false);
    };
    walk(docs);
    if (systemDocs)
        walk(*systemDocs);
    result.unreadable.removeDuplicates();
    return result;
}

QList<Option> ownOptions(const Documents& docs, const QString& alias)
{
    QList<Option> result;
    QHash<QByteArray, qsizetype> seen;
    for (const auto& entry : analyze(docs, alias, {}).entries) {
        const auto lowered = entry.keyword.toLower();
        const auto found = seen.constFind(lowered);
        if (found == seen.cend()) {
            seen.insert(lowered, result.size());
            result << Option{entry.keyword, {entry.value}};
        } else if (SshConfig::isMultiValueOption(lowered)) {
            result[*found].values << entry.value;
        }
    }
    return result;
}

bool isAlias(const QString& alias)
{
    static const QRegularExpression invalid(uR"([\s*?!,#"'\\\x00=])"_s);
    const auto target = SshTarget::parse(alias);
    return target && target->host == alias && !alias.contains(invalid);
}

bool protectedFile(const Documents& docs, const QString& file, const QStringList& patterns)
{
    return matchesAnyProtected(file, docs.targets.value(file, file), compileProtectedPatterns(patterns));
}

QString protectedHost(const Documents& docs, const QString& alias, const QStringList& patterns)
{
    if (patterns.isEmpty())
        return {};
    const auto compiled = compileProtectedPatterns(patterns);
    if (!docs.aliasFiles.isEmpty()) {
        for (const QString& file : docs.aliasFiles.value(alias)) {
            if (matchesAnyProtected(file, docs.targets.value(file, file), compiled))
                return file;
        }
        return {};
    }
    for (const auto& block : analyze(docs, alias, {}).definitions) {
        if (matchesAnyProtected(block.file, docs.targets.value(block.file, block.file), compiled))
            return block.file;
    }
    return {};
}

QHash<QString, QString> protectedHosts(const QHash<QString, QStringList>& aliasFiles,
                                       const QMap<QString, QString>& targets,
                                       const QStringList& patterns)
{
    QHash<QString, QString> result;
    if (patterns.isEmpty())
        return result;
    const auto compiled = compileProtectedPatterns(patterns);
    QSet<QString> checked, protectedSet;
    for (auto it = aliasFiles.cbegin(); it != aliasFiles.cend(); ++it) {
        for (const QString& file : *it) {
            if (!checked.contains(file)) {
                checked.insert(file);
                if (matchesAnyProtected(file, targets.value(file, file), compiled))
                    protectedSet.insert(file);
            }
        }
    }
    if (protectedSet.isEmpty())
        return result;
    for (auto it = aliasFiles.cbegin(); it != aliasFiles.cend(); ++it) {
        for (const QString& file : *it) {
            if (protectedSet.contains(file)) {
                result.insert(it.key(), file);
                break;
            }
        }
    }
    return result;
}

namespace {

struct Editor {
    const Documents& original;
    Documents& docs;
    const QStringList& protectedFiles;
    Plan result;

    template<class Edit>
    void edit(const QString& file, Edit apply)
    {
        result.file = file;
        if (protectedFile(docs, file, protectedFiles)) {
            result.issue = Issue::Protected;
            return;
        }
        auto& doc = docs.files[file];
        QList<QByteArray> rows;
        for (const auto& line : std::as_const(doc.lines))
            rows << line.raw;
        apply(std::as_const(doc), rows);
        const auto bytes = assemble(doc, rows);
        if (bytes != doc.toText()) {
            result.changes.insert(file, bytes);
            doc = Document::parse(bytes);
        }
    }

    bool available(const QString& alias)
    {
        if (!isAlias(alias)) {
            result.issue = Issue::InvalidAlias;
            return false;
        }
        const auto named = [&](const Token& token) { return token.text == alias; };
        const auto declares = [&](const Line& line) {
            return line.kind == Kind::Host && std::ranges::any_of(line.args, named);
        };
        if (std::ranges::any_of(std::as_const(docs.files), [&](const Document& doc) {
                return std::ranges::any_of(doc.lines, declares);
            }))
            result.issue = Issue::Duplicate;
        return result.issue == Issue::None;
    }

    static bool valid(const Option& option)
    {
        const auto key = option.keyword.toLower();
        if (key == "host" || key == "match" || key == "include" || key.isEmpty())
            return false;
        for (const auto& value : option.values) {
            const auto doc = Document::parse(option.keyword + " " + value);
            if (doc.lines.size() != 1 || doc.lines.first().kind != Kind::Option || doc.lines.first().openQuote
                || doc.lines.first().keyword != option.keyword || value.isEmpty()
                || doc.lines.first().value() != value || value.contains('\0') || value.contains('\r'))
                return false;
        }
        return true;
    }

    MatchCondition originalCondition(const MatchCondition& current) const
    {
        const auto curDoc = docs.files.constFind(current.location.file);
        const auto origDoc = original.files.constFind(current.location.file);
        if (curDoc == docs.files.cend() || origDoc == original.files.cend())
            return current;
        // Operations never insert, delete, or reorder Match headers, so ordinal position is invariant.
        qsizetype ordinal = 0;
        for (qsizetype i = 0; i < current.location.line && i < curDoc->lines.size(); ++i) {
            if (curDoc->lines[i].kind == Kind::Match)
                ++ordinal;
        }
        qsizetype seen = 0;
        for (qsizetype i = 0; i < origDoc->lines.size(); ++i) {
            if (origDoc->lines[i].kind == Kind::Match && seen++ == ordinal)
                return {{current.location.file, i, i}, origDoc->lines[i].raw.trimmed()};
        }
        return current;
    }

    void addConditions(const QList<MatchCondition>& conditions)
    {
        for (const MatchCondition& condition : conditions) {
            const MatchCondition mapped = originalCondition(condition);
            if (!result.conditions.contains(mapped))
                result.conditions << mapped;
        }
    }

    void operator()(const SetOption& op)
    {
        const auto& [key, values] = op.option;
        if (!valid(op.option)) {
            result.issue = Issue::InvalidValue;
            return;
        }
        const auto lowered = key.toLower();
        const bool list = SshConfig::isMultiValueOption(lowered);
        const auto a = analyze(docs, op.alias, key);
        addConditions(a.conditions);
        const auto& loc = a.target;
        if (loc.file.isEmpty()) {
            result.issue = Issue::Missing;
            return;
        }
        const auto addShared = [&](const Location& where, qsizetype occurrence) {
            const auto& header = docs.files.constFind(where.file)->lines[where.block];
            for (const auto& arg : header.args) {
                if (arg.text != op.alias)
                    result.shared << arg.text;
            }
            if (header.args.size() > 1)
                result.alternatives << Operation(SplitAlias{op.alias, occurrence});
        };
        if (!list && a.shadowed && !values.isEmpty()) {
            addShared(loc, a.definitions.indexOf(loc));
            result.occurrences << a.source;
            result.file = loc.file;
            if (protectedFile(docs, loc.file, protectedFiles)) {
                result.issue = Issue::Protected;
                return;
            }
            result.issue = Issue::GlobalValue;
            if (a.source.block >= 0 && a.source.file == loc.file) {
                result.issue = Issue::NeedsMove;
                result.alternatives << Operation(MoveBlockBefore{op.alias, a.source, a.definitions.indexOf(loc)});
            }
            return;
        }

        if (list) {
            const auto& old = a.entries;
            for (const auto& entry : old)
                result.previous << entry.value;
            if (old.isEmpty())
                result.previous << QByteArray();

            // Suffix LCS DP preserves unchanged lines verbatim (raw text, comments, block).
            const qsizetype m = old.size();
            const qsizetype n = values.size();
            QList<QList<qsizetype>> dp(m + 1, QList<qsizetype>(n + 1, 0));
            for (qsizetype i = m - 1; i >= 0; --i) {
                for (qsizetype j = n - 1; j >= 0; --j) {
                    dp[i][j] = old[i].value == values[j]
                        ? dp[i + 1][j + 1] + 1
                        : std::max(dp[i + 1][j], dp[i][j + 1]);
                }
            }
            QList<QPair<qsizetype, qsizetype>> matched;
            for (qsizetype i = 0, j = 0; i < m && j < n;) {
                if (old[i].value == values[j] && dp[i][j] == dp[i + 1][j + 1] + 1) {
                    matched << QPair{i, j};
                    ++i;
                    ++j;
                } else if (dp[i + 1][j] >= dp[i][j + 1]) {
                    ++i;
                } else {
                    ++j;
                }
            }

            struct FileEdit {
                QSet<qsizetype> removeLines;
                QMap<qsizetype, QList<QPair<qsizetype, QByteArray>>> insertions;
            };
            QMap<QString, FileEdit> fileEdits;
            QSet<qsizetype> touchedOccurrences;

            for (qsizetype g = 0; g <= matched.size(); ++g) {
                const qsizetype oldStart = g == 0 ? 0 : matched[g - 1].first + 1;
                const qsizetype oldEnd = g == matched.size() ? m : matched[g].first;
                const qsizetype newStart = g == 0 ? 0 : matched[g - 1].second + 1;
                const qsizetype newEnd = g == matched.size() ? n : matched[g].second;

                for (qsizetype oi = oldStart; oi < oldEnd; ++oi) {
                    const auto& entry = old[oi];
                    fileEdits[entry.location.file].removeLines.insert(entry.location.line);
                    touchedOccurrences.insert(entry.occurrence);
                }
                if (newStart == newEnd)
                    continue;

                QString insertFile;
                qsizetype insertBlock = -1;
                qsizetype insertLine = -1;
                qsizetype insertOccurrence = -1;
                if (oldStart < oldEnd) {
                    const auto& anchor = old[oldStart];
                    insertFile = anchor.location.file;
                    insertBlock = anchor.location.block;
                    insertLine = anchor.location.line;
                    insertOccurrence = anchor.occurrence;
                } else if (g > 0) {
                    const auto& prev = old[matched[g - 1].first];
                    insertFile = prev.location.file;
                    insertBlock = prev.location.block;
                    insertLine = prev.location.line + 1;
                    insertOccurrence = prev.occurrence;
                } else if (g < matched.size()) {
                    const auto& next = old[matched[g].first];
                    insertFile = next.location.file;
                    insertBlock = next.location.block;
                    insertLine = next.location.line;
                    insertOccurrence = next.occurrence;
                } else {
                    const auto& firstBlock = a.definitions.first();
                    insertFile = firstBlock.file;
                    insertBlock = firstBlock.block;
                    insertLine = blockEnd(docs.files.constFind(insertFile)->lines, insertBlock);
                    insertOccurrence = 0;
                }
                auto& bucket = fileEdits[insertFile].insertions[insertLine];
                for (qsizetype ni = newStart; ni < newEnd; ++ni)
                    bucket << QPair{insertBlock, values[ni]};
                touchedOccurrences.insert(insertOccurrence);
            }

            for (qsizetype occ = 0; occ < a.definitions.size(); ++occ) {
                if (touchedOccurrences.contains(occ))
                    addShared(a.definitions[occ], occ);
            }

            for (auto it = fileEdits.cbegin(); it != fileEdits.cend(); ++it) {
                const auto& fe = it.value();
                edit(it.key(), [&](const Document& doc, auto& rows) {
                    QList<QByteArray> next;
                    next.reserve(rows.size());
                    for (qsizetype i = 0; i <= doc.lines.size(); ++i) {
                        for (const auto& [block, val] : fe.insertions.value(i))
                            next << prefix(doc, block, key) + val;
                        if (i < doc.lines.size() && !fe.removeLines.contains(i))
                            next << rows[i];
                    }
                    rows = std::move(next);
                });
                if (result.issue != Issue::None)
                    return;
            }
        } else if (values.isEmpty()) {
            // Clearing a single-value option removes all own directives of that keyword across all blocks.
            QMap<QString, QSet<qsizetype>> removals;
            QSet<qsizetype> touchedOccurrences;
            for (const auto& entry : a.entries) {
                result.previous << entry.value;
                removals[entry.location.file].insert(entry.location.line);
                touchedOccurrences.insert(entry.occurrence);
            }
            if (a.entries.isEmpty())
                result.previous << QByteArray();
            for (qsizetype occ = 0; occ < a.definitions.size(); ++occ) {
                if (touchedOccurrences.contains(occ))
                    addShared(a.definitions[occ], occ);
            }
            for (auto it = removals.cbegin(); it != removals.cend(); ++it) {
                const auto& linesToRemove = it.value();
                edit(it.key(), [&](const Document& doc, auto& rows) {
                    QList<QByteArray> next;
                    next.reserve(rows.size());
                    for (qsizetype i = 0; i < doc.lines.size(); ++i) {
                        if (!linesToRemove.contains(i))
                            next << rows[i];
                    }
                    rows = std::move(next);
                });
                if (result.issue != Issue::None)
                    return;
            }
        } else if (!a.entries.isEmpty()) {
            const auto& first = a.entries.first();
            result.previous << first.value;
            addShared(a.definitions[first.occurrence], first.occurrence);
            edit(first.location.file, [&](const Document& doc, auto& rows) {
                const auto& line = doc.lines[first.location.line];
                if (!line.args.isEmpty())
                    rows[first.location.line].replace(line.args.first().start, line.value().size(), values.first());
            });
        } else {
            result.previous << QByteArray();
            addShared(loc, a.definitions.indexOf(loc));
            edit(loc.file, [&](const Document& doc, auto& rows) {
                const auto end = blockEnd(doc.lines, loc.block);
                rows.insert(end, prefix(doc, loc.block, key) + values.first());
            });
        }

        if (result.issue == Issue::None) {
            const auto after = analyze(docs, op.alias, key);
            if (list) {
                QList<QByteArray> actual;
                actual.reserve(after.entries.size());
                for (const auto& entry : after.entries)
                    actual << entry.value;
                if (actual != values)
                    result.issue = Issue::InvalidValue;
            } else if (values.isEmpty() ? !after.entries.isEmpty() : after.value != values.first()) {
                result.issue = Issue::InvalidValue;
            }
        }
    }

    void operator()(const RemoveOption& op) { (*this)(SetOption{op.alias, {op.keyword, {}}}); }

    void operator()(const AddHost& op)
    {
        if (!available(op.alias))
            return;
        const auto file = op.file.isEmpty() ? docs.root : op.file;
        if (!docs.files.contains(file)) {
            result.issue = Issue::Missing;
            return;
        }
        edit(file, [&](const Document& doc, auto& rows) {
            auto at = op.position;
            if (at > rows.size()) {
                result.issue = Issue::Missing;
                return;
            }
            if (at < 0) {
                at = 0;
                for (; at < rows.size(); ++at) {
                    const auto& line = doc.lines[at];
                    if (line.kind == Kind::Host && matches(line, op.alias)) {
                        at = attached(doc.lines, at);
                        break;
                    }
                }
            }
            const bool spaced = isSpaced(doc.lines);
            if (spaced && at > 0 && doc.lines[at - 1].kind != Kind::Blank)
                rows.insert(at++, doc.newline);
            const bool more = at < rows.size();
            rows.insert(at++, "Host " + op.alias.toUtf8());
            for (const auto& opt : op.options) {
                if (!valid(opt)) {
                    result.issue = Issue::InvalidValue;
                    return;
                }
                for (const auto& value : opt.values)
                    rows.insert(at++, prefix(doc, -1, opt.keyword) + value);
            }
            if (spaced && more)
                rows.insert(at, doc.newline);
        });
        // It may only be included for other hosts.
        if (result.issue == Issue::None && analyze(docs, op.alias, {}).definitions.isEmpty())
            result.issue = Issue::Unreached;
        for (const auto& opt : op.options) {
            const auto a = analyze(docs, op.alias, opt.keyword);
            addConditions(a.conditions);
            if (result.issue == Issue::None && a.shadowed) {
                result.issue = Issue::GlobalValue;
                result.occurrences << a.source;
            }
        }
    }

    void aliasEdit(const QString& alias, qsizetype occurrence, bool split, const QString& replacement = {})
    {
        auto locations = analyze(docs, alias, {}).definitions;
        if (occurrence >= locations.size() || locations.isEmpty()) {
            result.issue = Issue::Missing;
            return;
        }
        if (occurrence >= 0)
            locations = {locations.at(occurrence)};
        // From the last on, since an edit moves what comes after it.
        for (const auto& loc : std::views::reverse(std::as_const(locations))) {
            edit(loc.file, [&](const Document& doc, auto& rows) {
                const auto i = loc.block;
                const auto& line = doc.lines[i];
                const auto& args = line.args;
                const auto end = blockEnd(doc.lines, i);
                result.previous << line.value();
                if (!replacement.isEmpty()) {
                    for (const auto& arg : std::views::reverse(args)) {
                        if (arg.text == alias)
                            rows[i].replace(arg.start, arg.end - arg.start, replacement.toUtf8());
                    }
                } else if (args.size() == 1 && split) {
                    result.issue = Issue::Missing;
                } else if (args.size() == 1) {
                    const auto start = attached(doc.lines, i);
                    result.previous << rows.sliced(start, end - start).join();
                    rows.remove(start, end - start);
                } else {
                    auto copy = rows.sliced(i, end - i);
                    const auto n = std::ranges::find(args, alias, &Token::text) - args.cbegin();
                    const auto first = n ? args[n - 1].end : args[n].start;
                    const auto last = n ? args[n].end : args[n + 1].start;
                    rows[i].remove(first, last - first);
                    if (split) {
                        copy[0].replace(args.first().start, line.value().size(), alias.toUtf8());
                        for (auto j = copy.size(); j > 0; --j)
                            rows.insert(i, copy[j - 1]);
                    }
                }
            });
            if (result.issue != Issue::None)
                return;
        }
    }

    void operator()(const RemoveHost& op) { aliasEdit(op.alias, op.occurrence, false); }
    void operator()(const SplitAlias& op) { aliasEdit(op.alias, op.occurrence, true); }

    void operator()(const RenameHost& op)
    {
        if (!available(op.to))
            return;
        result.occurrences = analyze(docs, op.from, {}).definitions;
        if (op.scope == Scope::Ask && result.occurrences.size() > 1) {
            result.issue = Issue::ChooseScope;
            for (const auto scope : {Scope::One, Scope::All})
                result.alternatives << Operation(RenameHost{op.from, op.to, scope, op.occurrence});
        } else {
            aliasEdit(op.from, op.scope == Scope::All ? -1 : op.occurrence, false, op.to);
        }
    }

    void operator()(const MoveBlockBefore& op)
    {
        const auto loc = analyze(docs, op.alias, {}).definitions.value(op.occurrence);
        if (loc.file.isEmpty() || loc.file != op.before.file || op.before.block < 0 || op.before.block >= loc.block) {
            result.issue = Issue::Missing;
            return;
        }
        edit(loc.file, [&](const Document& doc, auto& rows) {
            if (!doc.lines[op.before.block].header()) {
                result.issue = Issue::Missing;
                return;
            }
            const auto start = attached(doc.lines, loc.block);
            const auto count = blockEnd(doc.lines, loc.block) - start;
            const auto at = attached(doc.lines, op.before.block);
            const auto copy = rows.sliced(start, count);
            result.previous << rows[op.before.block];
            rows.remove(start, count);
            for (auto j = count; j > 0; --j)
                rows.insert(at, copy[j - 1]);
        });
    }

    void include(const QString& path, bool remove)
    {
        edit(docs.root, [&](const Document& doc, auto& rows) {
            const auto target = docs.includePath(path);
            qsizetype at = 0;
            for (qsizetype i = 0; i < rows.size(); ++i) {
                const auto& line = doc.lines[i];
                if (line.header())
                    break;
                if (i == at && (line.kind == Kind::Comment || line.kind == Kind::Blank))
                    ++at;
                if (line.kind != Kind::Include)
                    continue;
                for (const auto& arg : line.args) {
                    if (docs.includePath(arg.text) != target && !docs.includes.value(arg.text).contains(target))
                        continue;
                    if (!remove)
                        return;
                    if (i && line.args.size() == 1 && line.comment.isEmpty()
                        && rows[i - 1].trimmed() == marker && arg.text == path) {
                        rows.remove(i - 1, 2);
                        return;
                    }
                }
            }
            if (!remove) {
                auto name = path.toUtf8();
                if (name.contains('\n') || name.contains('\r') || name.contains('\0') || name.isEmpty()) {
                    result.issue = Issue::InvalidValue;
                    return;
                }
                if (name.contains(' ') || name.contains('\t') || name.contains('#')
                    || name.contains('"') || name.contains('\'') || name.contains('\\')) {
                    name.replace("\\", "\\\\").replace("\"", "\\\"");
                    name = '"' + name + '"';
                }
                rows.insert(at, marker);
                rows.insert(at + 1, "Include " + name);
            }
        });
    }

    void operator()(const InsertInclude& op) { include(op.path, false); }
    void operator()(const RemoveMuxoraInclude& op) { include(op.path, true); }
};

} // namespace

Plan plan(Documents docs, const QList<Operation>& operations, const QStringList& protectedFiles)
{
    if (!docs.unreadable.isEmpty())
        return {.issue = Issue::Unreadable, .file = docs.unreadable.first()};
    const Documents original = docs;
    Editor editor{original, docs, protectedFiles, {}};
    for (qsizetype i = 0; i < operations.size(); ++i) {
        std::visit(editor, operations[i]);
        if (editor.result.issue != Issue::None) {
            editor.result.failed = i;
            editor.result.changes.clear();
            break;
        }
    }
    return editor.result;
}

QString expandStaticHostName(const QString& raw, const QString& alias, bool* hasDynamicTokens)
{
    QString result;
    result.reserve(raw.size());
    for (qsizetype i = 0; i < raw.size(); ++i) {
        if (raw[i] != u'%' || i + 1 >= raw.size()) {
            result += raw[i];
            continue;
        }
        const QChar next = raw[++i];
        if (next == u'%') {
            result += u'%';
        } else if (next == u'h' || next == u'n') {
            result += alias;
        } else {
            if (hasDynamicTokens)
                *hasDynamicTokens = true;
            result += u'%';
            result += next;
        }
    }
    return result;
}

} // namespace muxora::ssh
