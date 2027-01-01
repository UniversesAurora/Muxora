#include "prompt_input.hpp"

namespace terminal_core::detail {
namespace {

// Longer ones are rather the output of a command whose start was not reported.
constexpr qint64 mostRows = 256;

int cursorColumn(GhosttyTerminal terminal)
{
    return get<uint16_t>(terminal, GHOSTTY_TERMINAL_DATA_CURSOR_X) + get<bool>(terminal, GHOSTTY_TERMINAL_DATA_CURSOR_PENDING_WRAP);
}

} // namespace

void PromptInput::follow(const GhosttyTerminalSemanticPrompt& mark)
{
    if (get<GhosttyTerminalScreen>(terminal_, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN) != GHOSTTY_TERMINAL_SCREEN_PRIMARY)
        return;
    integrated_ = true;
    switch (mark.kind) {
    case GHOSTTY_SEMANTIC_PROMPT_PROMPT_START:
        isAside_ = mark.prompt_kind != GHOSTTY_SEMANTIC_PROMPT_PROMPT_PRIMARY;
        if (!isAside_)
            clear();
        break;
    case GHOSTTY_SEMANTIC_PROMPT_INPUT_START:
        // Also without a prompt before it, as shells draw theirs again.
        if (!isAside_ || !promptEnd_)
            start();
        isAside_ = false;
        break;
    default:
        clear();
        break;
    }
}

void PromptInput::clear()
{
    promptEnd_.reset();
}

void PromptInput::reset()
{
    promptEnd_.reset();
    hasPrompt_ = false;
    isAside_ = false;
    integrated_ = false;
}

void PromptInput::start()
{
    const int column = cursorColumn(terminal_);
    hasPrompt_ = column > 0;
    track(promptEnd_, terminal_, pointAt(hasPrompt_ ? column - 1 : 0, cursorRow(terminal_)));
}

CommandLine PromptInput::readCursorRow() const
{
    const int columns = get<uint16_t>(terminal_, GHOSTTY_TERMINAL_DATA_COLS);
    const qint64 endRow = cursorRow(terminal_);
    const int endColumn = cursorColumn(terminal_);
    QString text;
    GhosttyGridRef ref = cellAt(terminal_, 0, endRow);
    for (int column = 0; column < std::min(endColumn, columns); ++column) {
        ref.x = uint16_t(column);
        GhosttyCell cell = 0;
        ghostty_grid_ref_cell(&ref, &cell);
        const qsizetype before = text.size();
        if (appendCell(ref, cell, text) && text.size() == before)
            text += u' ';
    }
    return CommandLine{text, QPoint(0, int(endRow - shownRow(terminal_))), false};
}

QString PromptInput::readCursorRowAfterCursor() const
{
    const int columns = get<uint16_t>(terminal_, GHOSTTY_TERMINAL_DATA_COLS);
    const qint64 endRow = cursorRow(terminal_);
    const int endColumn = cursorColumn(terminal_);
    QString text;
    GhosttyGridRef ref = cellAt(terminal_, 0, endRow);
    for (int column = endColumn; column < columns; ++column) {
        ref.x = uint16_t(column);
        GhosttyCell cell = 0;
        ghostty_grid_ref_cell(&ref, &cell);
        const qsizetype before = text.size();
        if (appendCell(ref, cell, text) && text.size() == before)
            text += u' ';
    }
    while (!text.isEmpty() && text.back().isSpace())
        text.chop(1);
    return text;
}

std::optional<CommandLine> PromptInput::read(bool manual) const
{
    const int columns = get<uint16_t>(terminal_, GHOSTTY_TERMINAL_DATA_COLS);
    const qint64 endRow = cursorRow(terminal_);
    const int endColumn = cursorColumn(terminal_);
    const auto promptEnd = pointOf(promptEnd_);
    if (!promptEnd) {
        if (!manual || integrated_)
            return std::nullopt;
        return readCursorRow();
    }
    const qint64 startRow = promptEnd->y;
    const int startColumn = promptEnd->x + hasPrompt_;
    if (std::pair(endRow, endColumn) < std::pair(startRow, startColumn) || endRow - startRow > mostRows)
        return std::nullopt;

    QString text;
    for (qint64 row = startRow; row <= endRow; ++row) {
        bool isPrompt = row > startRow && !wraps(terminal_, row - 1); // Perhaps one of a further line.
        if (isPrompt)
            text += u'\n';
        GhosttyGridRef ref = cellAt(terminal_, 0, row);
        for (int column = row == startRow ? startColumn : 0; column < (row == endRow ? endColumn : columns); ++column) {
            ref.x = uint16_t(column);
            GhosttyCell cell = 0;
            ghostty_grid_ref_cell(&ref, &cell);
            GhosttyCellSemanticContent content = GHOSTTY_CELL_SEMANTIC_OUTPUT;
            ghostty_cell_get(cell, GHOSTTY_CELL_DATA_SEMANTIC_CONTENT, &content);
            if (isPrompt && content == GHOSTTY_CELL_SEMANTIC_PROMPT)
                continue;
            isPrompt = false;
            const qsizetype before = text.size();
            // A prompt at the right has its own mark, or is beyond blank cells.
            if (content != GHOSTTY_CELL_SEMANTIC_INPUT || (appendCell(ref, cell, text) && text.size() == before))
                break;
        }
    }
    const bool isAtEdge = startColumn == columns;
    return CommandLine{text, QPoint(isAtEdge ? 0 : startColumn, int(startRow + isAtEdge - shownRow(terminal_)))};
}

QString PromptInput::readAfterCursor(bool manual) const
{
    const int columns = get<uint16_t>(terminal_, GHOSTTY_TERMINAL_DATA_COLS);
    const qint64 endRow = cursorRow(terminal_);
    const int endColumn = cursorColumn(terminal_);
    const auto promptEnd = pointOf(promptEnd_);
    if (!promptEnd) {
        if (!manual || integrated_)
            return {};
        return readCursorRowAfterCursor();
    }

    const qint64 startRow = promptEnd->y;
    const int startColumn = promptEnd->x + hasPrompt_;
    if (std::pair(endRow, endColumn) < std::pair(startRow, startColumn) || endRow - startRow > mostRows)
        return {};

    const qint64 lastScreenRow = shownRow(terminal_) + get<uint16_t>(terminal_, GHOSTTY_TERMINAL_DATA_ROWS) - 1;
    QString text;
    for (qint64 row = endRow; row <= lastScreenRow && row - startRow <= mostRows; ++row) {
        GhosttyGridRef ref = cellAt(terminal_, 0, row);
        bool hitBoundary = false;
        for (int column = row == endRow ? endColumn : 0; column < columns; ++column) {
            ref.x = uint16_t(column);
            GhosttyCell cell = 0;
            ghostty_grid_ref_cell(&ref, &cell);
            GhosttyCellSemanticContent content = GHOSTTY_CELL_SEMANTIC_OUTPUT;
            ghostty_cell_get(cell, GHOSTTY_CELL_DATA_SEMANTIC_CONTENT, &content);
            const qsizetype before = text.size();
            if (content != GHOSTTY_CELL_SEMANTIC_INPUT || (appendCell(ref, cell, text) && text.size() == before)) {
                hitBoundary = true;
                break;
            }
        }
        if (hitBoundary || !wraps(terminal_, row))
            break;
    }
    while (!text.isEmpty() && text.back().isSpace())
        text.chop(1);
    return text;
}

QString PromptInput::promptText(bool manual) const
{
    const int columns = get<uint16_t>(terminal_, GHOSTTY_TERMINAL_DATA_COLS);
    const auto promptEnd = pointOf(promptEnd_);
    qint64 row = 0;
    int limit = 0;
    if (promptEnd) {
        row = promptEnd->y;
        limit = std::min(promptEnd->x + hasPrompt_, columns);
    } else if (manual && !integrated_) {
        row = cursorRow(terminal_);
        limit = std::min(cursorColumn(terminal_), columns);
    } else {
        return {};
    }
    QString text;
    GhosttyGridRef ref = cellAt(terminal_, 0, row);
    for (int column = 0; column < limit; ++column) {
        ref.x = uint16_t(column);
        GhosttyCell cell = 0;
        ghostty_grid_ref_cell(&ref, &cell);
        const qsizetype before = text.size();
        if (appendCell(ref, cell, text) && text.size() == before)
            text += u' ';
    }
    return text;
}

} // namespace terminal_core::detail
