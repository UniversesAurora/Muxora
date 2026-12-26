#pragma once

#include <QVariant>
#include <cmath>
#include <optional>

namespace muxora {

// Whole milliseconds from 1 to maximum. Lua gives numbers of either kind.
inline std::optional<int> readTimeoutMs(const QVariant &value, int maximum) {
    const int type = value.metaType().id();
    if (type != QMetaType::Int && type != QMetaType::LongLong && type != QMetaType::Double)
        return std::nullopt;
    const double timeout = value.toDouble();
    if (!(timeout >= 1 && timeout <= maximum) || timeout != std::floor(timeout))
        return std::nullopt;
    return int(timeout);
}

} // namespace muxora
