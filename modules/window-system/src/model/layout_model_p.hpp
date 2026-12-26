#pragma once

#include <window_system/layout_model.hpp>
#include "../size_limits.hpp"

#include <atomic>
#include <utility>

namespace window_system {

inline OperationResult success() { return {true, {}}; }
// Process-wide, so models restored from the same snapshot never share an ID.
inline quint64 nextStateId()
{
    static std::atomic<quint64> counter{0};
    return ++counter;
}
inline OperationResult failure(QString message) { return {false, std::move(message)}; }

inline LayoutTree leaf(QUuid itemId)
{
    LayoutNode node;
    node.id = QUuid::createUuid();
    node.itemId = itemId;
    return std::make_shared<LayoutNode>(std::move(node));
}

inline LayoutTree split(LayoutTree target, LayoutTree added, Placement placement)
{
    LayoutNode node;
    node.id = QUuid::createUuid();
    node.orientation = (placement == Placement::Left || placement == Placement::Right)
        ? Qt::Horizontal : Qt::Vertical;
    const bool before = placement == Placement::Left || placement == Placement::Top;
    node.first = before ? std::move(added) : std::move(target);
    node.second = before ? std::move(target) : std::move(added);
    return std::make_shared<LayoutNode>(std::move(node));
}

inline LayoutTree replace(LayoutTree tree, QUuid itemId, const LayoutTree& replacement)
{
    if (!tree) return {};
    if (tree->isLeaf()) return tree->itemId == itemId ? replacement : tree;
    auto first = replace(tree->first, itemId, replacement);
    auto second = replace(tree->second, itemId, replacement);
    if (!first) return second;
    if (!second) return first;
    if (first == tree->first && second == tree->second) return tree;
    auto node = *tree;
    node.first = std::move(first);
    node.second = std::move(second);
    return std::make_shared<LayoutNode>(std::move(node));
}

inline LayoutTree findLeaf(const LayoutTree& tree, QUuid itemId)
{
    if (!tree) return {};
    if (tree->isLeaf()) return tree->itemId == itemId ? tree : LayoutTree{};
    if (auto result = findLeaf(tree->first, itemId)) return result;
    return findLeaf(tree->second, itemId);
}

inline QString edgeText(Edge edge)
{
    switch (edge) {
    case Edge::Left: return "left";
    case Edge::Right: return "right";
    case Edge::Top: return "top";
    case Edge::Bottom: return "bottom";
    }
    return {};
}

// Persistence is untrusted input. Limits also prevent pathological recursion.
inline constexpr int maximumTreeDepth = 64;
inline constexpr int maximumRecords = 10000;
inline constexpr int minimumPeekWidth = 140;
inline constexpr int minimumPeekHeight = 100;

inline bool validPeekPolicy(const PeekSizePolicy& size)
{
    return (!size.width || (*size.width >= minimumPeekWidth && *size.width <= maximumSize))
        && (!size.height || (*size.height >= minimumPeekHeight && *size.height <= maximumSize));
}

} // namespace window_system
