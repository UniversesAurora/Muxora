#pragma once

#include <terminal_core/frame.hpp>

#include <QByteArrayView>
#include <functional>
#include <optional>

namespace terminal_view {

// For terminal_core::setImageDecoder(). May run on any thread.
[[nodiscard]] std::optional<terminal_core::Image> decodeImage(QByteArrayView file, const std::function<QSize(QSize)>& sizeFor);

} // namespace terminal_view
