#include "ssh_config_edit.hpp"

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

// Those that ssh takes more than one of.
bool isList(const QByteArray& key)
{
    return key == "identityfile" || key == "certificatefile" || key.endsWith("forward");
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

} // namespace

Analysis analyze(const Documents& docs, const QString& alias, const QByteArray& keyword)
{
    Analysis a;
    QSet<QString> visited;
    bool defined = false;
    const auto key = keyword.toLower();
    const auto visit = [&](auto&& self, const QString& file) -> void {
        if (visited.contains(file))
            return;
        visited.insert(file);
        const auto& lines = docs.files.constFind(file)->lines;
        bool active = true, exact = false;
        for (qsizetype i = 0; i < lines.size(); ++i) {
            const auto& line = lines[i];
            const Location here{file, line.block, i};
            if (line.kind == Kind::Match) {
                a.conditions << here;
                active = exact = false;
            } else if (line.kind == Kind::Host) {
                active = matches(line, alias);
                exact = active && std::ranges::any_of(line.args, [&](const Token& t) { return t.text == alias; });
                if (exact) {
                    a.definitions << here;
                    if (a.target.file.isEmpty())
                        a.target = here;
                }
            } else if (active && line.kind == Kind::Include) {
                for (const auto& token : line.args) {
                    for (const auto& child : docs.includes.value(token.text))
                        self(self, child);
                }
            } else if (active && line.key == key && line.kind == Kind::Option) {
                if (a.source.file.isEmpty()) {
                    a.source = here;
                    a.value = line.value();
                    a.shadowed = !exact && a.target.file.isEmpty();
                }
                if (exact && !defined) {
                    a.target = {file, line.block, line.block};
                    defined = true;
                    a.shadowed = a.source != here;
                }
            }
        }
    };
    visit(visit, docs.root);
    return a;
}

QList<Option> ownOptions(const Documents& docs, const QString& alias)
{
    QList<Option> result;
    QSet<QByteArray> known; // From an earlier block.
    for (const auto& block : analyze(docs, alias, {}).definitions) {
        QHash<QByteArray, qsizetype> here;
        for (const auto& line : docs.files.constFind(block.file)->lines) {
            if (line.block != block.block || line.kind != Kind::Option || known.contains(line.key))
                continue;
            const auto found = here.constFind(line.key);
            if (found == here.cend()) {
                here.insert(line.key, result.size());
                result << Option{line.keyword, {line.value()}};
            } else if (isList(line.key)) {
                result[*found].values << line.value();
            }
        }
        for (const auto& key : here.keys())
            known << key;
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
    for (const auto& pattern : patterns) {
        const auto re = QRegularExpression::fromWildcard(QDir::fromNativeSeparators(pattern),
            Qt::CaseInsensitive, QRegularExpression::NonPathWildcardConversion);
        if (re.match(file).hasMatch() || re.match(docs.targets.value(file, file)).hasMatch())
            return true;
    }
    return false;
}

namespace {

struct Editor {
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

    void operator()(const SetOption& op)
    {
        const auto& [key, values] = op.option;
        if (!valid(op.option)) {
            result.issue = Issue::InvalidValue;
            return;
        }
        const auto a = analyze(docs, op.alias, key);
        result.conditions.append(a.conditions);
        const auto& loc = a.target;
        if (loc.file.isEmpty()) {
            result.issue = Issue::Missing;
            return;
        }
        const auto& header = docs.files.constFind(loc.file)->lines[loc.block];
        for (const auto& arg : header.args) {
            if (arg.text != op.alias)
                result.shared << arg.text;
        }
        if (header.args.size() > 1)
            result.alternatives << Operation(SplitAlias{op.alias, a.definitions.indexOf(loc)});
        if (a.shadowed && !values.isEmpty()) {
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
        edit(loc.file, [&](const Document& doc, auto& rows) {
            auto end = blockEnd(doc.lines, loc.block);
            QList<qsizetype> indices;
            for (auto i = loc.block + 1; i < end; ++i) {
                if (doc.lines[i].kind == Kind::Option && doc.lines[i].key == key.toLower())
                    indices << i;
            }
            if (!isList(key.toLower()) && !indices.isEmpty() && !values.isEmpty())
                indices.resize(1);
            if (indices.isEmpty())
                result.previous << QByteArray();
            qsizetype n = 0;
            for (const auto i : indices) {
                const auto& line = doc.lines[i];
                result.previous << line.value();
                if (n < values.size() && !line.args.isEmpty())
                    rows[i].replace(line.args.first().start, line.value().size(), values[n++]);
                else
                    rows[i].clear();
            }
            for (; n < values.size(); ++n)
                rows.insert(end++, prefix(doc, loc.block, key) + values[n]);
            rows.removeAll(QByteArray());
        });
        if (result.issue == Issue::None && !values.isEmpty() && analyze(docs, op.alias, key).value != values.first())
            result.issue = Issue::InvalidValue;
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
                    for (auto it = args.crbegin(); it != args.crend(); ++it) {
                        if (it->text == alias)
                            rows[i].replace(it->start, it->end - it->start, replacement.toUtf8());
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
    Editor editor{docs, protectedFiles, {}};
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

} // namespace muxora::ssh
