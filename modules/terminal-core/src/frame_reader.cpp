#include "frame_reader.hpp"
#include "grid.hpp"

#include <algorithm>
#include <array>
#include <tuple>
#include <utility>
#include <vector>

namespace terminal_core::detail {
namespace {

CursorShape shape(GhosttyCursorStyle style)
{
    switch (style) {
    case GHOSTTY_CURSOR_STYLE_BAR: return CursorShape::Bar;
    case GHOSTTY_CURSOR_STYLE_UNDERLINE: return CursorShape::Underline;
    default: return CursorShape::Block;
    }
}

// Where a program wants a part of an image, which moves with the text.
constexpr char32_t imagePlaceholder = 0x10eeee;

std::shared_ptr<const Image> copied(GhosttyKittyGraphicsImage source)
{
    quint32 width = 0;
    quint32 height = 0;
    GhosttyKittyImageFormat format{};
    GhosttyString pixels{};
    ghostty_kitty_graphics_image_get(source, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_WIDTH, &width);
    ghostty_kitty_graphics_image_get(source, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_HEIGHT, &height);
    ghostty_kitty_graphics_image_get(source, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_FORMAT, &format);
    if (ghostty_kitty_graphics_image_get(source, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_PIXELS, &pixels) != GHOSTTY_SUCCESS)
        return nullptr;
    // The library turns everything else into one of these.
    Q_ASSERT(format == GHOSTTY_KITTY_IMAGE_FORMAT_RGB || format == GHOSTTY_KITTY_IMAGE_FORMAT_RGBA);
    return std::make_shared<const Image>(Image{QSize(int(width), int(height)), format == GHOSTTY_KITTY_IMAGE_FORMAT_RGBA,
                                               QByteArray(reinterpret_cast<const char*>(pixels.ptr), qsizetype(pixels.len))});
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
    , imageIterator_(create<ImageIteratorHandle>(ghostty_render_state_image_iterator_new))
{
    const GhosttyRenderStateOverscan beyond{0, 1};
    ghostty_render_state_set(state_.get(), GHOSTTY_RENDER_STATE_OPT_OVERSCAN, &beyond);
}

void FrameReader::setBoldIsBright(bool bright)
{
    readsAll_ |= bright != boldIsBright_;
    boldIsBright_ = bright;
}

Frame FrameReader::read(GhosttyTerminal terminal, const QSize& cell)
{
    ghostty_render_state_update(state_.get(), terminal);
    if (std::exchange(readsAll_, false)) {
        const auto all = GHOSTTY_RENDER_STATE_DIRTY_FULL;
        ghostty_render_state_set(state_.get(), GHOSTTY_RENDER_STATE_OPT_DIRTY, &all);
    }
    colors_ = GHOSTTY_INIT_SIZED(GhosttyRenderStateColors);
    ghostty_render_state_get(state_.get(), GHOSTTY_RENDER_STATE_DATA_COLORS, &colors_);
    quint16 columns = 0;
    quint16 rowCount = 0;
    ghostty_render_state_get(state_.get(), GHOSTTY_RENDER_STATE_DATA_COLS, &columns);
    ghostty_render_state_get(state_.get(), GHOSTTY_RENDER_STATE_DATA_ROWS, &rowCount);
    GhosttyRenderStateOverscan beyond{};
    ghostty_render_state_get(state_.get(), GHOSTTY_RENDER_STATE_DATA_OVERSCAN, &beyond);

    // Scrolling moves rows that stay the same, so look for the previous object
    // by identity. They move together, so the search starts where the last
    // one was found.
    const QList<IdentifiedRow> previous = rows_;
    rows_.resize(rowCount + beyond.below);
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
    for (const IdentifiedRow& row : std::as_const(rows_).first(rowCount))
        frame.rows.append(row.row);
    if (beyond.below > 0)
        frame.rowBelow = rows_.constLast().row;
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

    readImages(terminal, cell);
    frame.images = images_;

    GhosttyTerminalScrollbar scrollbar{};
    ghostty_terminal_get(terminal, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &scrollbar);
    frame.totalRows = qint64(scrollbar.total);
    frame.firstRow = qint64(scrollbar.offset);
    return frame;
}

void FrameReader::readImages(GhosttyTerminal terminal, const QSize& cell)
{
    quint64 placements = 0;
    ghostty_render_state_get(state_.get(), GHOSTTY_RENDER_STATE_DATA_IMAGE_PLACEMENTS_GENERATION, &placements);
    if (placements == placements_ && cell == cell_)
        return;
    placements_ = placements;
    cell_ = cell;

    GhosttyKittyGraphics storage = nullptr;
    ghostty_terminal_get(terminal, GHOSTTY_TERMINAL_DATA_KITTY_GRAPHICS, &storage);
    GhosttyRenderStateImageIterator iterator = imageIterator_.get();
    ghostty_render_state_get(state_.get(), GHOSTTY_RENDER_STATE_DATA_IMAGE_ITERATOR, &iterator);
    const auto get = [iterator]<typename T>(GhosttyRenderStateImageData data, T value) {
        ghostty_render_state_image_get(iterator, data, &value);
        return value;
    };
    struct Placed {
        std::tuple<GhosttyImageLayer, qint32, quint32> order;
        PlacedImage image;
    };
    std::vector<Placed> placed;
    QHash<quint64, std::shared_ptr<const Image>> pixels;
    while (ghostty_render_state_image_iterator_next(iterator)) {
        const auto id = get(GHOSTTY_RENDER_STATE_IMAGE_DATA_IMAGE_ID, quint32());
        std::shared_ptr<const Image>& image = pixels[get(GHOSTTY_RENDER_STATE_IMAGE_DATA_IMAGE_GENERATION, quint64())];
        if (!image)
            image = pixels_.value(get(GHOSTTY_RENDER_STATE_IMAGE_DATA_IMAGE_GENERATION, quint64()));
        if (!image)
            image = copied(ghostty_kitty_graphics_image(storage, id));
        if (!image)
            continue;
        const auto layer = get(GHOSTTY_RENDER_STATE_IMAGE_DATA_LAYER, GhosttyImageLayer());
        static_assert(int(ImageLayer::AboveText) == GHOSTTY_IMAGE_LAYER_ABOVE_TEXT);
        const QPointF position(qreal(get(GHOSTTY_RENDER_STATE_IMAGE_DATA_VIEWPORT_COL, qint32())) * cell.width()
                                   + get(GHOSTTY_RENDER_STATE_IMAGE_DATA_CELL_OFFSET_X, quint32()),
                               qreal(get(GHOSTTY_RENDER_STATE_IMAGE_DATA_VIEWPORT_ROW, qint32())) * cell.height()
                                   + get(GHOSTTY_RENDER_STATE_IMAGE_DATA_CELL_OFFSET_Y, quint32()));
        placed.push_back({{layer, get(GHOSTTY_RENDER_STATE_IMAGE_DATA_Z, qint32()), id},
                          {.image = image,
                           .layer = ImageLayer(layer),
                           .source = QRect(int(get(GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_X, quint32())),
                                           int(get(GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_Y, quint32())),
                                           int(get(GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_WIDTH, quint32())),
                                           int(get(GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_HEIGHT, quint32()))),
                           .target = QRectF(position, QSizeF(get(GHOSTTY_RENDER_STATE_IMAGE_DATA_PIXEL_WIDTH, quint32()),
                                                             get(GHOSTTY_RENDER_STATE_IMAGE_DATA_PIXEL_HEIGHT, quint32())))}});
    }
    std::ranges::stable_sort(placed, {}, &Placed::order);
    images_.clear();
    for (Placed& each : placed)
        images_.append(std::move(each.image));
    pixels_ = std::move(pixels);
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
        if (codepoint == imagePlaceholder)
            content = GHOSTTY_CELL_CONTENT_CODEPOINT; // What it is combined with says which part.
        else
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
    if (boldIsBright_ && cell.attributes & Cell::Bold && style.fg_color.tag == GHOSTTY_STYLE_COLOR_PALETTE
        && style.fg_color.value.palette < 8)
        cell.foreground = rgb(colors_.palette[style.fg_color.value.palette + 8]);
    row.blinks |= (cell.attributes & Cell::Blink) != 0;
    cell.underline = Underline(GHOSTTY_STYLE_UNDERLINE(style));
    if (style.underline_color.tag == GHOSTTY_STYLE_COLOR_RGB)
        cell.underlineColor = rgb(style.underline_color.value.rgb);
    else if (style.underline_color.tag == GHOSTTY_STYLE_COLOR_PALETTE)
        cell.underlineColor = rgb(colors_.palette[style.underline_color.value.palette]);
}

} // namespace terminal_core::detail
