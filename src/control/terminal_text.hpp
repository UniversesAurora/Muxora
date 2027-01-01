#pragma once

#include "terminal/terminal_session.hpp"

#include <QDateTime>
#include <QList>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <limits>
#include <optional>

namespace muxora {

struct TextSegment {
    int column = 0;
    QString text;
    terminal_core::Rgb foreground = 0;
    terminal_core::Rgb background = 0;
    terminal_core::Underline underline = terminal_core::Underline::None;
    bool bold = false;
    bool italic = false;
    bool faint = false;
    bool inverse = false;
    bool strikeOut = false;
    QString link;

    [[nodiscard]] bool sameStyle(const TextSegment& other) const
    {
        return foreground == other.foreground && background == other.background && underline == other.underline
               && bold == other.bold && italic == other.italic && faint == other.faint && inverse == other.inverse
               && strikeOut == other.strikeOut && link == other.link;
    }

    friend bool operator==(const TextSegment&, const TextSegment&) = default;
};

struct StyledRow {
    qint64 row = 0;
    QList<TextSegment> segments;

    friend bool operator==(const StyledRow&, const StyledRow&) = default;
};

struct ListedCommand {
    int number = 0;
    QString command;
    QString directory;
    std::optional<int> exitCode;
    qint64 durationMs = 0;
    QDateTime startedAt;
    std::optional<terminal_core::CommandMark::LineRange> rows; // Only while still in history.
};

struct CommandOutput {
    enum class Status : quint8 {
        Found,
        NoIntegration,
        NotFound,
        OutputGone,
        FullScreen,
    };

    Status status = Status::Found;
    FinishedCommand command;
    bool running = false;
    std::optional<terminal_core::CommandMark::LineRange> rows; // In Terminal coordinates.
    int firstKeptNumber = 0;
    int lastNumber = 0;
};

enum class ReadForm : quint8 { Text, Rows, Styled };

struct RowSlice {
    qint64 baseFirst = 0; // In Terminal coordinates (-historyRows .. rows - 1).
    qint64 baseLast = -1;
    std::optional<qint64> from = {}; // Invariant row number, or negative from baseLast.
    std::optional<qint64> rows = {};
    std::optional<qint64> defaultRows = {};
    bool tailByDefault = false;
    bool allowScreenBlankRows = false;
};

struct ReadRequest {
    RowSlice slice;
    int column = 0;
    bool hasColumn = false;
    std::optional<int> columns = {};
    std::optional<qsizetype> characters = {};
    ReadForm form = ReadForm::Text;
    qsizetype maxText = std::numeric_limits<qsizetype>::max();
};

struct ReadResult {
    QString text;
    QList<StyledRow> styled;
    std::optional<terminal_core::CommandMark::LineRange> rows;    // Invariant row numbers [from, to].
    std::optional<terminal_core::CommandMark::LineRange> leftOut; // Invariant row numbers omitted.
    std::optional<int> nextColumn; // In the last of the rows, when the characters end within it.
};

struct FindOptions {
    QRegularExpression pattern;
    std::optional<QRegularExpression> until = {};
    qint64 firstRow = 0; // In Terminal coordinates.
    qint64 lastRow = -1;
    int before = 0;
    int after = 0;
    bool newestFirst = false;
    qsizetype most = 20;
    qsizetype maxText = std::numeric_limits<qsizetype>::max();
};

struct FoundMatch {
    qint64 row = 0; // Invariant row number.
    int column = 0;
    qint64 endRow = 0; // Invariant row number.
    int endColumn = 0; // After the last cell.
    QString text;
    QStringList groups; // Empty when pattern has no capture groups.
};

struct FindResult {
    QList<FoundMatch> matches;
    bool more = false;
};

// Invariant number of screen row 0; 0 while a full-screen program runs.
[[nodiscard]] qint64 rowNumberTop(terminal_core::Terminal& terminal);

// Screen rows without trailing blank rows below the cursor, in Terminal coordinates.
[[nodiscard]] terminal_core::CommandMark::LineRange screenRowRange(const terminal_core::Terminal& terminal);

// Resolves a RowSlice to Terminal row coordinates [from, to], or nullopt when empty.
[[nodiscard]] std::optional<terminal_core::CommandMark::LineRange> resolveRowRange(terminal_core::Terminal& terminal,
                                                                                   const RowSlice& slice);

[[nodiscard]] StyledRow readStyledRow(const terminal_core::Terminal& terminal, qint64 row, qint64 rowNumber,
                                      int firstColumn = 0, int columns = std::numeric_limits<int>::max());

[[nodiscard]] ReadResult readTerminalText(terminal_core::Terminal& terminal, const ReadRequest& request);

[[nodiscard]] FindResult findTerminalText(terminal_core::Terminal& terminal, const FindOptions& options);

[[nodiscard]] QList<ListedCommand> listCommands(const TerminalSession& session,
                                                const terminal_core::Terminal& terminal);

[[nodiscard]] CommandOutput findCommandOutput(const TerminalSession& session, terminal_core::Terminal& terminal,
                                              std::optional<qint64> wantedNumber = {});

} // namespace muxora
