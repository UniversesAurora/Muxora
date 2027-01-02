#pragma once

namespace muxora {

// Whether the user is dragging an edge of one of the program's windows. Qt does
// not tell: the system keeps the pointer to itself until that ends.
[[nodiscard]] bool resizesWindow();

} // namespace muxora
