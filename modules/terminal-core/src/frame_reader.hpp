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

    void setBoldIsBright(bool bright); // As Terminal has it.
    [[nodiscard]] bool boldIsBright() const { return boldIsBright_; }

    // cell: its size in pixels.
    [[nodiscard]] Frame read(GhosttyTerminal terminal, const QSize& cell);

private:
    struct IdentifiedRow {
        GhosttyRenderStateRowId id{};
        std::shared_ptr<const Row> row;
    };

    [[nodiscard]] Row readRow();
    void readCell(GhosttyCell raw, int column, Row& row);
    void readImages(GhosttyTerminal terminal, const QSize& cell);

    RenderStateHandle state_;
    RowIteratorHandle iterator_;
    RowCellsHandle cells_;
    ImageIteratorHandle imageIterator_;
    GhosttyRenderStateColors colors_{};
    bool boldIsBright_ = false;
    bool readsAll_ = false; // The library sees no change, but rows look different.
    QList<IdentifiedRow> rows_;
    quint64 placements_ = 0; // Which of them images_ has, as the library counts.
    QSize cell_;             // Theirs.
    QList<PlacedImage> images_;
    QHash<quint64, std::shared_ptr<const Image>> pixels_; // Those of images_.
};

} // namespace terminal_core::detail
