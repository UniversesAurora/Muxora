#pragma once

#include <QVariant>
#include <cmath>
#include <optional>

namespace muxora {

// A whole number from minimum to maximum. Lua gives numbers of either kind.
inline std::optional<int> readWhole(const QVariant &value, int minimum, int maximum) {
    const int type = value.metaType().id();
    if (type != QMetaType::Int && type != QMetaType::LongLong && type != QMetaType::Double)
        return std::nullopt;
    const double number = value.toDouble();
    if (!(number >= minimum && number <= maximum) || number != std::floor(number))
        return std::nullopt;
    return int(number);
}

// Whole milliseconds from 1 to maximum.
inline std::optional<int> readTimeoutMs(const QVariant &value, int maximum) { return readWhole(value, 1, maximum); }

} // namespace muxora
