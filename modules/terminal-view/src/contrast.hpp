#pragma once

#include <terminal_core/frame.hpp>

namespace terminal_view::detail {

// As WCAG defines it, from 1 to 21.
[[nodiscard]] double contrast(terminal_core::Rgb a, terminal_core::Rgb b);

// The text as it is when its contrast suffices; else as little lighter or
// darker as it takes, or as far as that goes.
[[nodiscard]] terminal_core::Rgb readable(terminal_core::Rgb text, terminal_core::Rgb ground, double minimum);

} // namespace terminal_view::detail
