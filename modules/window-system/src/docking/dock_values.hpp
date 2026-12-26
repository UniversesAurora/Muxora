// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/layout_model.hpp>

#include <algorithm>

namespace window_system {

// Around the groups together, and once more around each.
inline constexpr int groupMargin = 4;
// Where a divider between them can be taken.
inline constexpr int dividerBand = 7;

// A pinned region's extent across its edge, from its groups' saved extents.
[[nodiscard]] inline int pinnedExtent(const LayoutTree& tree, const LayoutModel& model, Qt::Orientation axis, int gap)
{
    if (!tree) return 0;
    if (tree->isLeaf()) {
        const auto* group = model.group(tree->itemId);
        return group ? group->edgeExtent : 0;
    }
    const int first = pinnedExtent(tree->first, model, axis, gap);
    const int second = pinnedExtent(tree->second, model, axis, gap);
    return tree->orientation == axis ? first + second + gap : std::max(first, second);
}

} // namespace window_system
