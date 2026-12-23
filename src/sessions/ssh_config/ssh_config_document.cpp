#include "ssh_config_document.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#ifdef Q_OS_WIN
#include "platform/windows/file_replace.hpp"
#endif

using namespace Qt::StringLiterals;

namespace muxora::ssh {
namespace {

constexpr auto mark = "\xef\xbb\xbf";

// readconf.c processes physical lines. A terminal backslash is literal.
Line parseLine(const QByteArray& raw)
{
    Line line;
    line.raw = raw;
    qsizetype i = 0, end = raw.size();
    while (end && (raw[end - 1] == '\n' || raw[end - 1] == '\r'))
        --end;
    auto blank = [&] { return raw[i] == ' ' || raw[i] == '\t'; };
    auto skip = [&] { while (i < end && blank()) ++i; };
    skip();
    line.indent = raw.left(i);
    if (i == end)
        return line;
    if (raw[i] == '#') {
        line.kind = Kind::Comment;
        line.comment = raw.sliced(i, end - i);
        return line;
    }
    while (i < end && !blank() && raw[i] != '=')
        ++i;
    line.keyword = raw.left(i).mid(line.indent.size());
    line.key = line.keyword.toLower();
    line.kind = line.key == "host" ? Kind::Host : line.key == "match" ? Kind::Match
              : line.key == "include" ? Kind::Include : Kind::Option;
    const auto separator = i;
    skip();
    if (i < end && raw[i] == '=') {
        ++i;
        skip();
    }
    line.separator = raw.sliced(separator, i - separator);
    for (; i < end; skip()) {
        if (raw[i] == '#') {
            line.comment = raw.sliced(i, end - i);
            break;
        }
        const auto start = i;
        QByteArray word;
        char quote = 0;
        while (i < end && (quote || !blank())) {
            const char c = raw[i++];
            if (c == '\\' && i < end && (raw[i] == '\\' || raw[i] == '"' || raw[i] == '\''
                                         || (!quote && raw[i] == ' ')))
                word += raw[i++];
            else if (!quote && (c == '"' || c == '\''))
                quote = c;
            else if (quote && c == quote)
                quote = 0;
            else
                word += c;
        }
        line.args.append(Token{QString::fromUtf8(word), start, i});
    }
    return line;
}

} // namespace

QByteArray Line::value() const
{
    return args.isEmpty() ? QByteArray() : raw.sliced(args.first().start, args.last().end - args.first().start);
}

Document Document::parse(const QByteArray& bytes)
{
    Document doc;
    doc.bom = bytes.startsWith(mark);
    doc.finalNewline = bytes.endsWith('\n');
    qsizetype block = -1, balance = 0;
    for (qsizetype start = doc.bom ? 3 : 0; start < bytes.size();) {
        auto end = bytes.indexOf('\n', start);
        end = end < 0 ? bytes.size() : end + 1;
        Line line = parseLine(bytes.sliced(start, end - start));
        if (line.header())
            block = doc.lines.size();
        line.block = block;
        if (line.raw.endsWith('\n'))
            balance += line.raw.endsWith("\r\n") ? 1 : -1;
        doc.lines.append(std::move(line));
        start = end;
    }
    if (balance > 0)
        doc.newline = "\r\n";
    return doc;
}

QByteArray Document::toText() const
{
    QByteArray result = bom ? mark : "";
    for (const auto& line : lines)
        result += line.raw;
    return result;
}

QString Documents::includePath(const QString& pattern) const
{
    const auto name = QDir::fromNativeSeparators(pattern);
    return QDir::cleanPath(name.startsWith(u"~/"_s) ? QDir::homePath() + name.mid(1)
        : QFileInfo(root).absoluteDir().absoluteFilePath(name));
}

Documents Documents::read(const QString& path)
{
    Documents docs;
    docs.root = QFileInfo(path).absoluteFilePath();
    QMap<QString, QString> seen;
    const auto visit = [&](auto&& self, const QString& name) -> QString {
        const QString target = QFileInfo(name).canonicalFilePath();
        if (!target.isEmpty() && seen.contains(target))
            return seen.value(target);
        docs.watched << name;
        QFile file(name);
        QByteArray bytes;
        if (file.open(QIODevice::ReadOnly)) {
            bytes = file.readAll();
            if (file.error() != QFile::NoError)
                docs.unreadable << name;
            seen.insert(target, name);
#ifdef Q_OS_WIN
            const auto resolved = windows::finalPath(file.handle());
            if (resolved.isEmpty())
                docs.unreadable << name;
            docs.targets.insert(name, resolved);
#else
            docs.targets.insert(name, target);
#endif
        } else if (file.exists() || QFileInfo(name).isSymLink()) {
            docs.unreadable << name;
        }
        const auto doc = Document::parse(bytes);
        docs.files.insert(name, doc);
        for (const auto& line : doc.lines) {
            for (const auto& arg : line.args) {
                const auto& text = arg.text;
                if (line.kind == Kind::Host && !text.isEmpty() && !text.contains(u'*')
                    && !text.contains(u'?') && !text.startsWith(u'!') && !docs.aliases.contains(text))
                    docs.aliases << text;
                if (line.kind != Kind::Include || docs.includes.contains(text) || text.isEmpty())
                    continue;
                auto& children = docs.includes[text];
                const QFileInfo info(docs.includePath(text));
                const QDir dir = info.absoluteDir();
                const auto names = dir.entryList({info.fileName()}, QDir::Files | QDir::Hidden, QDir::Name);
                if (names.isEmpty())
                    docs.watched << info.absoluteFilePath();
                for (const auto& child : names)
                    children << self(self, dir.absoluteFilePath(child));
            }
        }
        return name;
    };
    visit(visit, docs.root);
    return docs;
}

} // namespace muxora::ssh
