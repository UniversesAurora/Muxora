#include "shell_history.hpp"

#include "command_history.hpp"

#include <QHash>
#include <QTimeZone>
#include <algorithm>
#include <limits>
#include <vector>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr qint64 maxReasonableSeconds = 32503680000; // Year 3000.

QByteArrayView stripCr(QByteArrayView line) noexcept
{
    return line.endsWith('\r') ? line.chopped(1) : line;
}

// Preserves leading blanks so `HISTCONTROL=ignorespace` entries stay recognizable
// and are dropped rather than normalized into recordable commands.
QString trimTrailingHorizontalSpace(QString text)
{
    qsizetype end = text.size();
    while (end > 0 && (text[end - 1] == u' ' || text[end - 1] == u'\t' || text[end - 1] == u'\r'))
        --end;
    text.truncate(end);
    return text;
}

std::optional<QDateTime> toUtcTimestamp(qint64 seconds)
{
    if (seconds <= 0 || seconds > maxReasonableSeconds)
        return std::nullopt;
    return QDateTime::fromSecsSinceEpoch(seconds, QTimeZone::UTC);
}

std::optional<qint64> parseDigits(QStringView digits) noexcept
{
    if (digits.isEmpty() || digits.size() > 12)
        return std::nullopt;
    qint64 value = 0;
    for (const QChar ch : digits) {
        if (ch < u'0' || ch > u'9')
            return std::nullopt;
        value = value * 10 + (ch.unicode() - u'0');
    }
    return value;
}

std::optional<qint64> parseBashTimestamp(QStringView line) noexcept
{
    if (line.size() < 2 || line.front() != u'#')
        return std::nullopt;
    return parseDigits(line.sliced(1));
}

// Tracks whether a physical line in plain `.bash_history` leaves an open quote
// or ends in an unescaped trailing backslash.
bool advanceBashLineState(QStringView line, QChar& openQuote) noexcept
{
    bool escaped = false;
    for (qsizetype i = 0; i < line.size(); ++i) {
        const QChar ch = line[i];
        if (openQuote == u'\'') {
            if (ch == u'\'')
                openQuote = QChar();
            continue;
        }
        if (escaped) {
            escaped = false;
            continue;
        }
        if (ch == u'\\') {
            escaped = true;
            continue;
        }
        if (openQuote == u'"') {
            if (ch == u'"')
                openQuote = QChar();
            continue;
        }
        // An unquoted `#` at a word start begins a comment; apostrophes in it do not open quotes.
        if (ch == u'#' && (i == 0 || line[i - 1].isSpace()))
            return false;
        if (ch == u'\'' || ch == u'"')
            openQuote = ch;
    }
    return openQuote != QChar() || escaped;
}

// zsh metafies bytes in {0x00, 0x83..0xa0} as 0x83 followed by (byte ^ 0x20).
// Any metafied UTF-8 multibyte character has an extra continuation byte and is
// therefore never valid UTF-8 before unmetafying.
QByteArray unmetafyZsh(QByteArrayView raw)
{
    if (raw.isValidUtf8())
        return raw.toByteArray();
    QByteArray out;
    out.reserve(raw.size());
    for (qsizetype i = 0; i < raw.size(); ++i) {
        const auto byte = static_cast<unsigned char>(raw[i]);
        if (byte == 0x83 && i + 1 < raw.size()) {
            out.append(char(static_cast<unsigned char>(raw[++i]) ^ 0x20u));
        } else {
            out.append(char(byte));
        }
    }
    return out;
}

struct ParsedZshEntry {
    QString command;
    std::optional<QDateTime> lastUsed;
};

ParsedZshEntry parseZshEntry(QString text)
{
    if (text.startsWith(u": "_s)) {
        qsizetype pos = 1;
        while (pos < text.size() && text[pos] == u' ')
            ++pos;
        const qsizetype tsStart = pos;
        while (pos < text.size() && text[pos] >= u'0' && text[pos] <= u'9')
            ++pos;
        if (const auto ts = parseDigits(QStringView(text).sliced(tsStart, pos - tsStart));
            ts && pos < text.size() && text[pos] == u':') {
            ++pos;
            const qsizetype elapsedStart = pos;
            while (pos < text.size() && text[pos] >= u'0' && text[pos] <= u'9')
                ++pos;
            if (pos > elapsedStart && pos < text.size() && text[pos] == u';') {
                return {
                    .command = trimTrailingHorizontalSpace(text.sliced(pos + 1)),
                    .lastUsed = toUtcTimestamp(*ts),
                };
            }
        }
    }
    return {.command = trimTrailingHorizontalSpace(std::move(text)), .lastUsed = std::nullopt};
}

QString unescapeFishCommand(QStringView raw)
{
    QString out;
    out.reserve(raw.size());
    for (qsizetype i = 0; i < raw.size(); ++i) {
        if (raw[i] == u'\\' && i + 1 < raw.size()) {
            const QChar next = raw[i + 1];
            if (next == u'n') {
                out.append(u'\n');
                ++i;
                continue;
            }
            if (next == u'\\') {
                out.append(u'\\');
                ++i;
                continue;
            }
        }
        out.append(raw[i]);
    }
    return trimTrailingHorizontalSpace(std::move(out));
}

class Collector {
public:
    void add(const QString& command, std::optional<QDateTime> when)
    {
        if (!isRecordableCommand(command))
            return;
        const int order = nextOrder_++;
        if (const auto it = indexByCommand_.constFind(command); it != indexByCommand_.cend()) {
            ShellHistoryEntry& existing = entries_[size_t(*it)];
            ++existing.count;
            existing.order = order;
            if (when && (!existing.lastUsed || *when > *existing.lastUsed))
                existing.lastUsed = std::move(when);
            return;
        }
        indexByCommand_.insert(command, qsizetype(entries_.size()));
        entries_.push_back({.command = command, .count = 1, .lastUsed = std::move(when), .order = order});
    }

    [[nodiscard]] QList<ShellHistoryEntry> finish(int maximumEntries)
    {
        std::ranges::sort(entries_, {}, &ShellHistoryEntry::order);
        if (maximumEntries > 0 && qsizetype(entries_.size()) > maximumEntries)
            entries_.erase(entries_.begin(), entries_.end() - maximumEntries);
        QList<ShellHistoryEntry> out;
        out.reserve(qsizetype(entries_.size()));
        for (size_t i = 0; i < entries_.size(); ++i) {
            entries_[i].order = int(i);
            out.append(std::move(entries_[i]));
        }
        return out;
    }

private:
    std::vector<ShellHistoryEntry> entries_;
    QHash<QString, qsizetype> indexByCommand_;
    int nextOrder_ = 0;
};

void parseBash(QByteArrayView content, Collector& collector)
{
    bool timestamped = false;
    std::optional<QDateTime> currentWhen;
    QString current;
    bool hasLines = false;
    QChar openQuote;

    const auto flush = [&] {
        if (hasLines)
            collector.add(trimTrailingHorizontalSpace(current), currentWhen);
        current.clear();
        hasLines = false;
        openQuote = QChar();
    };

    qsizetype pos = 0;
    while (pos <= content.size()) {
        const qsizetype nl = content.indexOf('\n', pos);
        const QByteArrayView rawLine = stripCr(nl < 0 ? content.sliced(pos) : content.sliced(pos, nl - pos));
        if (nl < 0 && rawLine.isEmpty())
            break;
        const QString line = QString::fromUtf8(rawLine);

        if (openQuote == QChar()) {
            if (const auto ts = parseBashTimestamp(line)) {
                flush();
                timestamped = true;
                currentWhen = toUtcTimestamp(*ts);
                if (nl < 0)
                    break;
                pos = nl + 1;
                continue;
            }
        }

        if (hasLines)
            current.append(u'\n');
        current.append(line);
        hasLines = true;

        const bool continues = advanceBashLineState(line, openQuote);
        if (!timestamped && !continues)
            flush();

        if (nl < 0)
            break;
        pos = nl + 1;
    }
    flush();
}

void parseZsh(QByteArrayView content, Collector& collector)
{
    QByteArray entryBytes;
    bool hasLines = false;

    const auto flush = [&] {
        if (!hasLines)
            return;
        const QByteArray decoded = unmetafyZsh(entryBytes);
        entryBytes.clear();
        hasLines = false;
        if (!decoded.isValidUtf8())
            return;
        const ParsedZshEntry parsed = parseZshEntry(QString::fromUtf8(decoded));
        collector.add(parsed.command, parsed.lastUsed);
    };

    qsizetype pos = 0;
    while (pos <= content.size()) {
        const qsizetype nl = content.indexOf('\n', pos);
        QByteArrayView line = stripCr(nl < 0 ? content.sliced(pos) : content.sliced(pos, nl - pos));
        if (nl < 0 && line.isEmpty() && !hasLines)
            break;

        hasLines = true;
        // In `.zsh_history`, every internal newline is preceded by one `\`.
        if (nl >= 0 && line.endsWith('\\')) {
            entryBytes.append(line.chopped(1));
            entryBytes.append('\n');
        } else {
            entryBytes.append(line);
            flush();
        }

        if (nl < 0)
            break;
        pos = nl + 1;
    }
    flush();
}

void parseFish(QByteArrayView content, Collector& collector)
{
    std::optional<QString> currentCommand;
    std::optional<QDateTime> currentWhen;

    const auto flush = [&] {
        if (currentCommand)
            collector.add(*currentCommand, currentWhen);
        currentCommand.reset();
        currentWhen.reset();
    };

    qsizetype pos = 0;
    while (pos <= content.size()) {
        const qsizetype nl = content.indexOf('\n', pos);
        const QByteArrayView rawLine = stripCr(nl < 0 ? content.sliced(pos) : content.sliced(pos, nl - pos));
        if (nl < 0 && rawLine.isEmpty())
            break;
        const QString line = QString::fromUtf8(rawLine);

        if (line.startsWith(u"- cmd:"_s)) {
            flush();
            QStringView rest = QStringView(line).sliced(6);
            if (rest.startsWith(u' '))
                rest = rest.sliced(1);
            currentCommand = unescapeFishCommand(rest);
        } else if (currentCommand && line.startsWith(u"  when:"_s)) {
            if (const auto ts = parseDigits(QStringView(line).sliced(7).trimmed()))
                currentWhen = toUtcTimestamp(*ts);
        }

        if (nl < 0)
            break;
        pos = nl + 1;
    }
    flush();
}

} // namespace

QList<ShellHistoryEntry> parseShellHistory(const QList<ShellHistoryFile>& files, int maximumEntries)
{
    Collector collector;
    for (const auto& [format, content] : files) {
        switch (format) {
        case ShellHistoryFormat::Bash:
            parseBash(content, collector);
            break;
        case ShellHistoryFormat::Zsh:
            parseZsh(content, collector);
            break;
        case ShellHistoryFormat::Fish:
            parseFish(content, collector);
            break;
        }
    }
    return collector.finish(maximumEntries);
}

} // namespace muxora
