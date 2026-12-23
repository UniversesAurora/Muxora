#include "frame_reader.hpp"

#include <algorithm>
#include <array>

namespace terminal_core::detail {
namespace {

Rgb rgb(GhosttyColorRgb color)
{
    return 0xff000000u | (Rgb(color.r) << 16) | (Rgb(color.g) << 8) | Rgb(color.b);
}

CursorShape shape(GhosttyCursorStyle style)
{
    switch (style) {
    case GHOSTTY_CURSOR_STYLE_BAR: return CursorShape::Bar;
    case GHOSTTY_CURSOR_STYLE_UNDERLINE: return CursorShape::Underline;
    case GHOSTTY_CURSOR_STYLE_BLOCK_HOLLOW: return CursorShape::HollowBlock;
    default: return CursorShape::Block;
    }
}

bool same(const GhosttyRenderStateRowId& a, const GhosttyRenderStateRowId& b)
{
    return a.bits[0] == b.bits[0] && a.bits[1] == b.bits[1];
}

// Cell::Attribute has the bits of the library's style flags.
static_assert(Cell::Bold == GHOSTTY_STYLE_FLAG_BOLD && Cell::Italic == GHOSTTY_STYLE_FLAG_ITALIC
              && Cell::Faint == GHOSTTY_STYLE_FLAG_FAINT && Cell::Blink == GHOSTTY_STYLE_FLAG_BLINK
              && Cell::Inverse == GHOSTTY_STYLE_FLAG_INVERSE && Cell::Invisible == GHOSTTY_STYLE_FLAG_INVISIBLE
              && Cell::StrikeOut == GHOSTTY_STYLE_FLAG_STRIKETHROUGH && Cell::Overline == GHOSTTY_STYLE_FLAG_OVERLINE);
static_assert(int(Underline::Dashed) == GHOSTTY_SGR_UNDERLINE_DASHED);

} // namespace

FrameReader::FrameReader()
    : state_(create<RenderStateHandle>(ghostty_render_state_new))
    , iterator_(create<RowIteratorHandle>(ghostty_render_state_row_iterator_new))
    , cells_(create<RowCellsHandle>(ghostty_render_state_row_cells_new))
{
}

Frame FrameReader::read(GhosttyTerminal terminal)
{
    ghostty_render_state_update(state_.get(), terminal);
    colors_ = GHOSTTY_INIT_SIZED(GhosttyRenderStateColors);
    ghostty_render_state_get(state_.get(), GHOSTTY_RENDER_STATE_DATA_COLORS, &colors_);
    quint16 columns = 0;
    quint16 rowCount = 0;
    ghostty_render_state_get(state_.get(), GHOSTTY_RENDER_STATE_DATA_COLS, &columns);
    ghostty_render_state_get(state_.get(), GHOSTTY_RENDER_STATE_DATA_ROWS, &rowCount);

    // Scrolling moves rows that stay the same, so look for the previous object
    // by identity. They move together, so the search starts where the last
    // one was found.
    const QList<IdentifiedRow> previous = rows_;
    rows_.resize(rowCount);
    qsizetype near = 0;
    const auto findPrevious = [&](const GhosttyRenderStateRowId& id) -> std::shared_ptr<const Row> {
        for (qsizetype step = 0; step < previous.size(); ++step) {
            const IdentifiedRow& candidate = previous.at((near + step) % previous.size());
            if (candidate.row && same(candidate.id, id)) {
                near = near + step + 1;
                return candidate.row;
            }
        }
        return nullptr;
    };

    GhosttyRenderStateRowIterator iterator = iterator_.get();
    ghostty_render_state_get(state_.get(), GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR, &iterator);
    quint16 y = 0;
    while (ghostty_render_state_row_iterator_next_dirty(iterator, &y)) {
        IdentifiedRow& target = rows_[y];
        ghostty_render_state_row_get(iterator, GHOSTTY_RENDER_STATE_ROW_DATA_ID, &target.id);
        Row row = readRow();
        std::shared_ptr<const Row> old = findPrevious(target.id);
        target.row = old && *old == row ? std::move(old) : std::make_shared<const Row>(std::move(row));
    }
    ghostty_render_state_clean(state_.get());

    Frame frame;
    frame.columns = columns;
    frame.rows.reserve(rowCount);
    for (const IdentifiedRow& row : std::as_const(rows_))
        frame.rows.append(row.row);
    frame.foreground = rgb(colors_.foreground);
    frame.background = rgb(colors_.background);
    if (colors_.cursor_has_value)
        frame.cursorColor = rgb(colors_.cursor);

    auto cursor = GHOSTTY_INIT_SIZED(GhosttyRenderStateCursor);
    ghostty_render_state_get(state_.get(), GHOSTTY_RENDER_STATE_DATA_CURSOR, &cursor);
    frame.cursor.shape = shape(cursor.visual_style);
    frame.cursor.blinking = cursor.blinking;
    if (cursor.viewport_has_value) {
        frame.cursor.visible = cursor.visible;
        frame.cursor.row = cursor.viewport_y;
        frame.cursor.column = cursor.viewport_x - (cursor.wide_tail ? 1 : 0);
        const QList<Cell>& cells = frame.rows.at(frame.cursor.row)->cells;
        frame.cursor.wide = cells.value(frame.cursor.column).columns == 2;
    }

    GhosttyTerminalScrollbar scrollbar{};
    ghostty_terminal_get(terminal, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &scrollbar);
    frame.totalRows = qint64(scrollbar.total);
    frame.firstRow = qint64(scrollbar.offset);
    return frame;
}

Row FrameReader::readRow()
{
    Row row;
    auto selection = GHOSTTY_INIT_SIZED(GhosttyRenderStateRowSelection);
    if (ghostty_render_state_row_get(iterator_.get(), GHOSTTY_RENDER_STATE_ROW_DATA_SELECTION, &selection)
        == GHOSTTY_SUCCESS) {
        row.selectionStart = selection.start_x;
        row.selectionEnd = selection.end_x;
    }
    GhosttyRow whole{};
    ghostty_render_state_row_get(iterator_.get(), GHOSTTY_RENDER_STATE_ROW_DATA_RAW, &whole);
    ghostty_row_get(whole, GHOSTTY_ROW_DATA_WRAP, &row.wraps);
    GhosttyRenderStateRowCells cells = cells_.get();
    ghostty_render_state_row_get(iterator_.get(), GHOSTTY_RENDER_STATE_ROW_DATA_CELLS, &cells);
    GhosttyCellsView raw{};
    ghostty_render_state_row_get(iterator_.get(), GHOSTTY_RENDER_STATE_ROW_DATA_CELLS_RAW, &raw);
    row.cells.resize(qsizetype(raw.len));
    for (size_t column = 0; column < raw.len; ++column) {
        // An all-zero cell is an untouched one, which most of a screen is.
        if (raw.ptr[column] != 0)
            readCell(raw.ptr[column], int(column), row);
    }
    return row;
}

void FrameReader::readCell(GhosttyCell raw, int column, Row& row)
{
    Cell& cell = row.cells[column];
    GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
    ghostty_cell_get(raw, GHOSTTY_CELL_DATA_WIDE, &wide);
    cell.columns = wide == GHOSTTY_CELL_WIDE_WIDE ? 2 : wide == GHOSTTY_CELL_WIDE_SPACER_TAIL ? 0 : 1;
    ghostty_cell_get(raw, GHOSTTY_CELL_DATA_HAS_HYPERLINK, &cell.hyperlink);
    row.links |= cell.hyperlink;

    GhosttyCellContentTag content = GHOSTTY_CELL_CONTENT_CODEPOINT;
    ghostty_cell_get(raw, GHOSTTY_CELL_DATA_CONTENT_TAG, &content);
    const bool hasText = content == GHOSTTY_CELL_CONTENT_CODEPOINT || content == GHOSTTY_CELL_CONTENT_CODEPOINT_GRAPHEME;
    if (hasText) {
        quint32 codepoint = 0;
        ghostty_cell_get(raw, GHOSTTY_CELL_DATA_CODEPOINT, &codepoint);
        cell.character = codepoint;
    }

    bool styled = false;
    ghostty_cell_get(raw, GHOSTTY_CELL_DATA_HAS_STYLING, &styled);
    if (hasText && !styled && content == GHOSTTY_CELL_CONTENT_CODEPOINT)
        return;

    GhosttyRenderStateRowCells cells = cells_.get();
    ghostty_render_state_row_cells_select(cells, quint16(column));
    GhosttyColorRgb color{};
    if (ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_BG_COLOR, &color)
        == GHOSTTY_SUCCESS)
        cell.background = rgb(color);
    if (content == GHOSTTY_CELL_CONTENT_CODEPOINT_GRAPHEME) {
        std::array<char, 256> buffer;
        GhosttyBuffer text{reinterpret_cast<uint8_t*>(buffer.data()), buffer.size(), 0};
        // A cluster too long for the buffer shows its first character.
        if (ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_UTF8, &text)
            == GHOSTTY_SUCCESS)
            row.clusters.insert(column, QString::fromUtf8(buffer.data(), qsizetype(text.len)));
    }
    if (!styled)
        return;
    if (ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_FG_COLOR, &color)
        == GHOSTTY_SUCCESS)
        cell.foreground = rgb(color);
    GhosttyStyle style{};
    ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_STYLE, &style);
    cell.attributes = quint8(style.flags & 0xff);
    row.blinks |= (cell.attributes & Cell::Blink) != 0;
    cell.underline = Underline(GHOSTTY_STYLE_UNDERLINE(style));
    if (style.underline_color.tag == GHOSTTY_STYLE_COLOR_RGB)
        cell.underlineColor = rgb(style.underline_color.value.rgb);
    else if (style.underline_color.tag == GHOSTTY_STYLE_COLOR_PALETTE)
        cell.underlineColor = rgb(colors_.palette[style.underline_color.value.palette]);
}

} // namespace terminal_core::detail
