#pragma once

#include <terminal_core/frame.hpp>

#include <QList>
#include <QString>
#include <functional>

namespace terminal_view::detail {

// An address and the cells that show it, which may go on in the next row.
struct Link {
    struct Cells {
        int row = 0;
        int first = 0;
        int last = 0;

        friend bool operator==(const Cells&, const Cells&) = default;
    };
    QString address;
    QList<Cells> cells;

    friend bool operator==(const Link&, const Link&) = default;
};

// The link at a cell: one the program made, or an address in the text. Its
// address is empty where there is none. addressAt tells what the program said.
[[nodiscard]] Link linkAt(const terminal_core::Frame& frame, int column, int row,
                          const std::function<QString(int column, int row)>& addressAt);

} // namespace terminal_view::detail
