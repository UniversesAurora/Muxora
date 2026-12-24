#pragma once

#include <terminal_core/frame.hpp>

#include <QByteArrayView>
#include <optional>

namespace terminal_view {

// For terminal_core::setPngDecoder(). May run on any thread.
[[nodiscard]] std::optional<terminal_core::Image> decodePng(QByteArrayView file);

} // namespace terminal_view
