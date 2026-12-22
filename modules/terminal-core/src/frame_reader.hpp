#pragma once

#include "handles.hpp"

#include <terminal_core/frame.hpp>

namespace terminal_core::detail {

// Copies what the library shows into a Frame. Works only on the rows the
// library reports as changed, and keeps the previous object of a row that
// turns out the same.
class FrameReader {
public:
    FrameReader();

    [[nodiscard]] Frame read(GhosttyTerminal terminal);

private:
    struct IdentifiedRow {
        GhosttyRenderStateRowId id{};
        std::shared_ptr<const Row> row;
    };

    [[nodiscard]] Row readRow();
    void readCell(GhosttyCell raw, int column, Row& row);

    RenderStateHandle state_;
    RowIteratorHandle iterator_;
    RowCellsHandle cells_;
    GhosttyRenderStateColors colors_{};
    QList<IdentifiedRow> rows_;
};

} // namespace terminal_core::detail
