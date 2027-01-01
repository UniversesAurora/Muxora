#include "control/terminal_text.hpp"

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

using terminal_core::Cell;
using terminal_core::Terminal;
using terminal_core::Underline;
using LineRange = terminal_core::CommandMark::LineRange;

namespace {

constexpr qint64 mostReadRows = 2'000;
constexpr qint64 longestWrappedLine = 256;

struct LogicalLine {
    qint64 firstRow = 0;
    qint64 lastRow = 0;
    QString text;
    QList<qint64> rowOfIndex;
    QList<int> columnOfIndex;
    QList<int> endColumnOfIndex;
};

LogicalLine buildLogicalLine(const Terminal& terminal, qint64 firstRow, qint64 lastRow)
{
    const int gridColumns = terminal.bufferSize().columns;
    LogicalLine line{.firstRow = firstRow, .lastRow = lastRow};
    struct Piece {
        int column = 0;
        int endColumn = 0;
        QString text;
        bool blank = false;
    };
    QList<Piece> pieces;
    for (qint64 row = firstRow; row <= lastRow; ++row) {
        pieces.clear();
        const bool wraps = row < lastRow;
        for (int col = 0; col < gridColumns; ++col) {
            const auto content = terminal.cell(row, col);
            if (!content || content->look.columns == 0)
                continue;
            const QString shown = content->text.isEmpty() ? u" "_s : content->text;
            const bool blank = content->text.isEmpty() || content->text == u" "_s;
            pieces.append({col, col + int(content->look.columns), shown, blank});
        }
        if (!wraps) {
            while (!pieces.isEmpty() && pieces.constLast().blank)
                pieces.removeLast();
        }
        for (const Piece& piece : pieces) {
            line.text += piece.text;
            for (qsizetype i = 0; i < piece.text.size(); ++i) {
                line.rowOfIndex.append(row);
                line.columnOfIndex.append(piece.column);
                line.endColumnOfIndex.append(piece.endColumn);
            }
        }
    }
    return line;
}

std::pair<qint64, int> startPosition(const LogicalLine& line, qsizetype offset)
{
    if (line.text.isEmpty())
        return {line.firstRow, 0};
    if (offset < line.text.size())
        return {line.rowOfIndex[offset], line.columnOfIndex[offset]};
    return {line.rowOfIndex.constLast(), line.endColumnOfIndex.constLast()};
}

std::pair<qint64, int> endPosition(const LogicalLine& line, qsizetype startOffset, qsizetype endOffset)
{
    if (endOffset > startOffset && endOffset <= line.text.size())
        return {line.rowOfIndex[endOffset - 1], line.endColumnOfIndex[endOffset - 1]};
    return startPosition(line, startOffset);
}

qsizetype approximateStyledBytes(const StyledRow& row)
{
    qsizetype bytes = 32;
    for (const TextSegment& segment : row.segments)
        bytes += 32 + segment.text.size() * 3 + segment.link.size();
    return bytes;
}

ReadResult readCharacters(const Terminal& terminal, qint64 top, qint64 first, qint64 last, int startColumn,
                          qsizetype wantedCount, qsizetype maxText)
{
    const auto buffer = terminal.bufferSize();
    ReadResult result;
    qint64 lastReadRow = first;
    qsizetype taken = 0;
    bool hitMaxText = false;

    struct Piece {
        QString text;
        int endColumn = 0;
        bool blank = false;
    };
    QList<Piece> pieces;

    for (qint64 row = first; row <= last && taken < wantedCount && !hitMaxText; ++row) {
        pieces.clear();
        const int colFrom = row == first ? std::max(0, startColumn) : 0;
        const bool wraps = row < last && row < buffer.rows - 1 && terminal.rowWraps(row);
        for (int col = colFrom; col < buffer.columns; ++col) {
            const auto content = terminal.cell(row, col);
            if (!content || content->look.columns == 0)
                continue;
            const QString shown = content->text.isEmpty() ? u" "_s : content->text;
            const bool blank = content->text.isEmpty() || content->text == u" "_s;
            pieces.append({shown, col + content->look.columns, blank});
        }
        if (!wraps) {
            while (!pieces.isEmpty() && pieces.constLast().blank)
                pieces.removeLast();
        }
        result.nextColumn = colFrom;
        for (const Piece& piece : pieces) {
            if (result.text.size() + piece.text.size() > maxText) {
                hitMaxText = true;
                break;
            }
            result.text += piece.text;
            result.nextColumn = piece.endColumn;
            if (++taken == wantedCount)
                break;
        }
        lastReadRow = row;
        if (taken < wantedCount && !hitMaxText && !wraps && row < last) {
            if (result.text.size() + 1 > maxText) {
                hitMaxText = true;
                break;
            }
            result.text += u'\n';
            result.nextColumn.reset();
            ++taken;
        }
    }
    if (taken < wantedCount && !hitMaxText)
        result.nextColumn.reset(); // There is no more.
    result.rows = LineRange{top + first, top + lastReadRow};
    return result;
}

} // namespace

qint64 rowNumberTop(Terminal& terminal)
{
    return terminal.alternateScreen() ? 0 : terminal.numberOfRow(0);
}

LineRange screenRowRange(const Terminal& terminal)
{
    const auto cursor = terminal.cursor();
    int last = terminal.bufferSize().rows - 1;
    while (last > cursor.row && terminal.rowTexts(last, last).join(QString()).isEmpty())
        --last;
    return {0, last};
}

std::optional<LineRange> resolveRowRange(Terminal& terminal, const RowSlice& slice)
{
    if (slice.baseFirst > slice.baseLast)
        return std::nullopt;
    const qint64 top = rowNumberTop(terminal);
    if (!slice.from) {
        const auto count = slice.rows ? slice.rows : slice.defaultRows;
        if (!count)
            return LineRange{slice.baseFirst, slice.baseLast};
        if (slice.tailByDefault)
            return LineRange{std::max(slice.baseFirst, slice.baseLast - *count + 1), slice.baseLast};
        return LineRange{slice.baseFirst, std::min(slice.baseLast, slice.baseFirst + *count - 1)};
    }

    const qint64 from = *slice.from;
    qint64 baseLast = slice.baseLast;
    if (slice.allowScreenBlankRows && from >= top && from - top > baseLast && from - top < terminal.bufferSize().rows)
        baseLast = terminal.bufferSize().rows - 1;
    const qint64 wantedFirst = from < 0 ? baseLast + from + 1 : from - top;
    if (wantedFirst > baseLast)
        return std::nullopt;
    const qint64 first = std::max(slice.baseFirst, wantedFirst);
    const auto count = slice.rows ? slice.rows : (from >= 0 ? slice.defaultRows : std::nullopt);
    // Not others instead of rows that are gone.
    const qint64 counted = from >= 0 ? wantedFirst : first;
    const qint64 last = count ? std::min(baseLast, counted + *count - 1) : baseLast;
    return first <= last ? std::optional(LineRange{first, last}) : std::nullopt;
}

StyledRow readStyledRow(const Terminal& terminal, qint64 row, qint64 rowNumber, int firstColumn, int columns)
{
    const int gridColumns = terminal.bufferSize().columns;
    const int start = std::clamp(firstColumn, 0, gridColumns);
    const int end = start + std::min(std::max(0, columns), gridColumns - start);

    struct CellPiece {
        TextSegment segment;
        bool plainDefaultBlank = false;
    };
    QList<CellPiece> pieces;
    for (int col = start; col < end; ++col) {
        const auto content = terminal.cell(row, col);
        if (!content || content->look.columns == 0)
            continue;
        const Cell& look = content->look;
        const auto has = [&](Cell::Attribute attribute) { return (look.attributes & attribute) != 0; };
        TextSegment segment{
            .column = col,
            .text = content->text.isEmpty() ? u" "_s : content->text,
            .foreground = look.foreground,
            .background = look.background,
            .underline = look.underline,
            .bold = has(Cell::Bold),
            .italic = has(Cell::Italic),
            .faint = has(Cell::Faint),
            .inverse = has(Cell::Inverse),
            .strikeOut = has(Cell::StrikeOut),
            .link = content->hyperlink,
        };
        const bool blank = content->text.isEmpty() || content->text == u" "_s;
        const bool visibleBlank = segment.background != 0 || segment.inverse || segment.underline != Underline::None
                                  || segment.strikeOut || !segment.link.isEmpty();
        pieces.append({std::move(segment), blank && !visibleBlank});
    }
    while (!pieces.isEmpty() && pieces.constLast().plainDefaultBlank)
        pieces.removeLast();

    StyledRow out{.row = rowNumber};
    for (CellPiece& piece : pieces) {
        if (!out.segments.isEmpty() && out.segments.constLast().sameStyle(piece.segment))
            out.segments.last().text += piece.segment.text;
        else
            out.segments.append(std::move(piece.segment));
    }
    return out;
}

ReadResult readTerminalText(Terminal& terminal, const ReadRequest& request)
{
    RowSlice slice = request.slice;
    if (request.characters)
        slice.defaultRows.reset();
    const auto resolved = resolveRowRange(terminal, slice);
    if (!resolved)
        return {};

    const qint64 top = rowNumberTop(terminal);
    qint64 first = resolved->from;
    const qint64 last = resolved->to;

    if (request.characters)
        return readCharacters(terminal, top, first, last, request.column, *request.characters, request.maxText);

    const int col = std::max(0, request.column);
    const int cols = request.columns.value_or(std::numeric_limits<int>::max());
    const bool rectangle = request.hasColumn || request.columns.has_value();

    if (request.form == ReadForm::Styled) {
        const qint64 wanted = first;
        first = std::max(first, last - mostReadRows + 1);
        QList<StyledRow> reversed;
        qsizetype totalBytes = 0;
        qint64 keptFirst = last;
        for (qint64 row = last; row >= first; --row) {
            StyledRow styled = readStyledRow(terminal, row, top + row, col, cols);
            const qsizetype rowBytes = approximateStyledBytes(styled);
            if (!reversed.isEmpty() && totalBytes + rowBytes > request.maxText)
                break;
            totalBytes += rowBytes;
            keptFirst = row;
            reversed.append(std::move(styled));
        }
        std::ranges::reverse(reversed);
        ReadResult result{.styled = std::move(reversed), .rows = LineRange{top + keptFirst, top + last}};
        if (keptFirst > wanted)
            result.leftOut = LineRange{top + wanted, top + keptFirst - 1};
        return result;
    }

    const auto build = [&](qint64 fromRow, qint64 toRow) {
        if (request.form == ReadForm::Text && !rectangle)
            return terminal.textOfRows(fromRow, toRow);
        const QStringList lines = terminal.rowTexts(fromRow, toRow, col, cols);
        if (request.form == ReadForm::Text)
            return lines.join(u'\n');
        const int width = int(std::max(QString::number(top + fromRow).size(), QString::number(top + toRow).size()));
        QStringList numbered;
        numbered.reserve(lines.size());
        for (qsizetype i = 0; i < lines.size(); ++i) {
            const QString prefix = u"%1:"_s.arg(top + fromRow + i, width);
            numbered.append(lines[i].isEmpty() ? prefix : prefix + u' ' + lines[i]);
        }
        return numbered.join(u'\n');
    };

    const qint64 wanted = first;
    first = std::max(first, last - mostReadRows + 1);
    QString text = build(first, last);
    while (text.size() > request.maxText && first < last) {
        first += std::max<qint64>(1, (last - first + 1) * (text.size() - request.maxText) / text.size());
        text = build(first, last);
    }
    if (text.size() > request.maxText)
        text = text.right(request.maxText);

    ReadResult result{.text = std::move(text), .rows = LineRange{top + first, top + last}};
    if (first > wanted)
        result.leftOut = LineRange{top + wanted, top + first - 1};
    return result;
}

FindResult findTerminalText(Terminal& terminal, const FindOptions& options)
{
    const auto buffer = terminal.bufferSize();
    const qint64 firstRow = std::max(options.firstRow, -buffer.historyRows);
    const qint64 lastRow = std::min(options.lastRow, qint64(buffer.rows) - 1);
    if (firstRow > lastRow || options.most <= 0 || !options.pattern.isValid())
        return {};

    const qint64 top = rowNumberTop(terminal);
    QList<std::pair<qint64, qint64>> spans;
    for (qint64 row = firstRow; row <= lastRow;) {
        const qint64 start = row;
        while (row < lastRow && row - start + 1 < longestWrappedLine && terminal.rowWraps(row))
            ++row;
        spans.append({start, row});
        ++row;
    }

    QList<std::optional<LogicalLine>> cache(spans.size());
    const auto lineAt = [&](qsizetype index) -> const LogicalLine& {
        if (!cache[index])
            cache[index] = buildLogicalLine(terminal, spans[index].first, spans[index].second);
        return *cache[index];
    };

    const bool hasCaptures = options.pattern.captureCount() > 0;
    FindResult result;
    qsizetype usedText = 0;

    // The first line from this one on where `until` matches, or behind the last.
    // Keeps what it has found, or many matches without an end would take
    // forever, with the terminal locked.
    std::pair<qsizetype, qsizetype> known{-1, -1};
    const auto endLine = [&](qsizetype from) {
        if (from >= known.first && from <= known.second)
            return known.second;
        qsizetype line = from;
        while (line < spans.size() && line != known.first && !options.until->matchView(QStringView(lineAt(line).text)).hasMatch())
            ++line;
        known = {from, line == known.first ? known.second : line};
        return known.second;
    };

    const auto buildMatch = [&](qsizetype lineIndex, const QRegularExpressionMatch& match) -> std::optional<FoundMatch> {
        const LogicalLine& line = lineAt(lineIndex);
        const qsizetype start = match.capturedStart();
        const qsizetype end = match.capturedEnd();
        const auto [startRow, startCol] = startPosition(line, start);
        qint64 endRow = 0;
        int endCol = 0;
        QString extracted;

        if (options.until) {
            const auto sameLine = options.until->matchView(QStringView(line.text), end);
            if (sameLine.hasMatch()) {
                std::tie(endRow, endCol) = endPosition(line, sameLine.capturedStart(), sameLine.capturedEnd());
                extracted = line.text.sliced(start, sameLine.capturedEnd() - start);
            } else {
                const qsizetype endIndex = endLine(lineIndex + 1);
                if (endIndex >= spans.size())
                    return std::nullopt;
                extracted = line.text.sliced(start);
                for (qsizetype next = lineIndex + 1; next < endIndex && extracted.size() <= options.maxText; ++next)
                    extracted += u'\n' + lineAt(next).text;
                const LogicalLine& last = lineAt(endIndex);
                const auto lastMatch = options.until->matchView(QStringView(last.text));
                std::tie(endRow, endCol) = endPosition(last, lastMatch.capturedStart(), lastMatch.capturedEnd());
                extracted += u'\n' + last.text.first(lastMatch.capturedEnd());
            }
            if (options.before > 0 && startRow > firstRow)
                extracted = terminal.textOfRows(std::max(firstRow, startRow - options.before), startRow - 1) + u'\n' + extracted;
            if (options.after > 0 && endRow < lastRow)
                extracted += u'\n' + terminal.textOfRows(endRow + 1, std::min(lastRow, endRow + options.after));
        } else {
            std::tie(endRow, endCol) = endPosition(line, start, end);
            const qint64 contextFirst = std::max(firstRow, line.firstRow - options.before);
            const qint64 contextLast = std::min(lastRow, line.lastRow + options.after);
            extracted = terminal.textOfRows(contextFirst, contextLast);
        }

        FoundMatch item{
            .row = top + startRow,
            .column = startCol,
            .endRow = top + endRow,
            .endColumn = endCol,
            .text = std::move(extracted),
        };
        if (hasCaptures)
            item.groups = match.capturedTexts().sliced(1);
        return item;
    };

    const qsizetype step = options.newestFirst ? -1 : 1;
    for (qsizetype idx = options.newestFirst ? spans.size() - 1 : 0;
         idx >= 0 && idx < spans.size();
         idx += step) {
        const LogicalLine& line = lineAt(idx);
        QList<QRegularExpressionMatch> lineMatches;
        for (auto it = options.pattern.globalMatchView(QStringView(line.text)); it.hasNext();) {
            const QRegularExpressionMatch m = it.next();
            if (m.capturedLength() == 0 && !lineMatches.isEmpty() && lineMatches.constLast().capturedEnd() == m.capturedStart())
                continue;
            lineMatches.append(m);
        }
        if (options.newestFirst)
            std::ranges::reverse(lineMatches);

        for (const QRegularExpressionMatch& m : lineMatches) {
            auto built = buildMatch(idx, m);
            if (!built)
                continue;
            if (result.matches.size() == options.most) {
                result.more = true;
                return result;
            }
            if (built->text.size() > options.maxText)
                built->text.truncate(options.maxText);
            const qsizetype cost = built->text.size() + 64;
            if (!result.matches.isEmpty() && usedText + cost > options.maxText) {
                result.more = true;
                return result;
            }
            usedText += cost;
            result.matches.append(std::move(*built));
        }
    }
    return result;
}

QList<ListedCommand> listCommands(const TerminalSession& session, const Terminal& terminal)
{
    QList<ListedCommand> listed;
    const QList<FinishedCommand> commands = session.commands();
    listed.reserve(commands.size());
    for (const FinishedCommand& each : commands) {
        listed.append({
            .number = each.number,
            .command = each.command,
            .directory = each.directory,
            .exitCode = each.exitCode,
            .durationMs = each.durationMs,
            .startedAt = each.startedAt,
            .rows = each.output && terminal.rowsNow(*each.output) ? each.output : std::nullopt,
        });
    }
    return listed;
}

CommandOutput findCommandOutput(const TerminalSession& session, Terminal& terminal, std::optional<qint64> wantedNumber)
{
    if (terminal.alternateScreen())
        return {.status = CommandOutput::Status::FullScreen};

    const ShellState shell = session.shell();
    const auto submitted = session.submittedCommand();
    const bool running = shell.running() || submitted;
    QList<FinishedCommand> commands = session.commands();
    if (running)
        commands.append(shell.running() ? shell.command : submitted->command);
    if (commands.isEmpty())
        return {.status = CommandOutput::Status::NoIntegration};

    CommandOutput out{.firstKeptNumber = commands.first().number, .lastNumber = commands.last().number};
    const qint64 wanted = wantedNumber.value_or(-1);
    const qint64 index = wanted < 0 ? commands.size() + wanted
                                    : std::ranges::find(commands, wanted, &FinishedCommand::number) - commands.cbegin();
    if (index < 0 || index >= commands.size()) {
        out.status = CommandOutput::Status::NotFound;
        return out;
    }
    out.command = commands[index];
    out.running = running && index == commands.size() - 1;
    if (out.running)
        out.command.output = shell.running() ? terminal.outputSoFar() : std::nullopt;
    if (out.command.output) {
        out.rows = terminal.rowsNow(*out.command.output);
        if (!out.rows)
            out.status = CommandOutput::Status::OutputGone;
    }
    return out;
}

} // namespace muxora
