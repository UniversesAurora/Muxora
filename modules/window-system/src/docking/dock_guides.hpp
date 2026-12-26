// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/layout_model.hpp>
#include <window_system/ui_scale.hpp>
#include <QHash>
#include <QRect>
#include <QVector>
#include <algorithm>
#include <limits>

namespace window_system {

struct DockGuide {
    QRect rect;
    Placement placement = Placement::Center;
    bool toEdge = false;
    Edge edge = Edge::Left;
    bool pinned = false;
};

struct DockStrip {
    QRect rect;
    Edge edge = Edge::Top;
};

// Keep a side's normal coordinate fixed. Labels which cross its center only
// move the pair along that edge, never across a whole label row into the body.
inline QRect placeEdgeGuidePair(QRect pair, const QRect& available, const QList<QRect>& obstacles, bool vertical)
{
    if (!available.contains(pair)) return {};
    const int length = vertical ? pair.height() : pair.width();
    const int low = vertical ? available.top() : available.left();
    const int high = (vertical ? available.bottom() : available.right()) - length + 1;
    const int preferred = vertical ? pair.top() : pair.left();
    QVector<QPair<int, int>> blocked;
    for (const auto& obstacle : obstacles) {
        const bool crosses = vertical ? obstacle.left() <= pair.right() && obstacle.right() >= pair.left()
                                      : obstacle.top() <= pair.bottom() && obstacle.bottom() >= pair.top();
        if (!crosses) continue;
        const int start = (vertical ? obstacle.top() : obstacle.left()) - length - 3;
        const int end = (vertical ? obstacle.bottom() : obstacle.right()) + 4;
        if (end >= low && start <= high) blocked.append({std::max(low, start), std::min(high, end)});
    }
    std::sort(blocked.begin(), blocked.end());
    int next = low; int best = preferred; int distance = std::numeric_limits<int>::max();
    auto consider = [&](int begin, int end) {
        if (begin > end) return;
        const int candidate = std::clamp(preferred, begin, end);
        const int cost = std::abs(candidate - preferred);
        if (cost < distance || (cost == distance && candidate < best)) { best = candidate; distance = cost; }
    };
    for (const auto& range : blocked) { consider(next, range.first - 1); next = std::max(next, range.second + 1); }
    consider(next, high);
    if (distance == std::numeric_limits<int>::max()) return {};
    if (vertical) pair.moveTop(best); else pair.moveLeft(best);
    return pair;
}

// A narrow pinned group can put its cross on top of a window-edge pair.
// Keep the pair anchored to the edge and move the whole cross just inward;
// its five hit rectangles must move together with the painted rectangles.
inline QRect placeGroupCrossInward(QRect cross, const QRect& available, const QList<QRect>& obstacles, Edge edge)
{
    if (cross.width() > available.width() || cross.height() > available.height()) return {};
    // Another group's header can span the full edge-parallel axis. In that
    // case sliding along the edge cannot find a slot: advance past the header
    // toward the workspace instead of removing every group drop target.
    for (qsizetype attempt = 0; attempt <= obstacles.size(); ++attempt) {
        if (!available.contains(cross)) return {};
        auto next = cross;
        for (const auto& obstacle : obstacles) {
            if (!cross.intersects(obstacle)) continue;
            switch (edge) {
            case Edge::Left: next.moveLeft(std::max(next.left(), obstacle.right() + 3)); break;
            case Edge::Right: next.moveRight(std::min(next.right(), obstacle.left() - 3)); break;
            case Edge::Top: next.moveTop(std::max(next.top(), obstacle.bottom() + 3)); break;
            case Edge::Bottom: next.moveBottom(std::min(next.bottom(), obstacle.top() - 3)); break;
            }
        }
        if (next == cross) return cross;
        cross = next;
    }
    return {};
}

inline void separateGroupGuides(QVector<DockGuide>& guides, int groupCount, QRect available,
                                const QList<QRect>& strips)
{
    if (!groupCount || groupCount == guides.size()) return;
    QRect cross;
    for (int index = 0; index < groupCount; ++index) cross = cross.united(guides[index].rect);
    QList<QRect> obstacles = strips;
    QHash<Edge, QRect> pairs;
    for (int index = groupCount; index < guides.size(); ++index) {
        const auto& guide = guides[index];
        pairs[guide.edge] = pairs.value(guide.edge).united(guide.rect);
        obstacles.append(guide.rect);
    }
    QRect best;
    int bestDistance = std::numeric_limits<int>::max();
    bool overlaps = false;
    for (auto iterator = pairs.cbegin(); iterator != pairs.cend(); ++iterator) {
        if (!cross.intersects(iterator.value())) continue;
        overlaps = true;
        auto candidate = cross;
        const int gap = uiPixels(2);
        const auto pair = iterator.value();
        // The pair and cross read as one control. Keep their perpendicular
        // centers aligned, even when the pair moved to avoid a tab header.
        if (iterator.key() == Edge::Left || iterator.key() == Edge::Right)
            candidate.moveCenter({candidate.center().x(), pair.center().y()});
        else candidate.moveCenter({pair.center().x(), candidate.center().y()});
        switch (iterator.key()) {
        case Edge::Left: candidate.moveLeft(iterator.value().right() + 1 + gap); break;
        case Edge::Right: candidate.moveRight(iterator.value().left() - 1 - gap); break;
        case Edge::Top: candidate.moveTop(iterator.value().bottom() + 1 + gap); break;
        case Edge::Bottom: candidate.moveBottom(iterator.value().top() - 1 - gap); break;
        }
        candidate = placeGroupCrossInward(candidate, available, obstacles, iterator.key());
        if (candidate.isEmpty()) continue;
        const int distance = (candidate.topLeft() - cross.topLeft()).manhattanLength();
        if (distance < bestDistance || (distance == bestDistance &&
            (candidate.x() < best.x() || (candidate.x() == best.x() && candidate.y() < best.y())))) {
            best = candidate; bestDistance = distance;
        }
    }
    if (!overlaps) return;
    // If no full cross fits, do not paint overlapping, ambiguous hit targets.
    if (best.isEmpty()) { guides.remove(0, groupCount); return; }
    const auto delta = best.topLeft() - cross.topLeft();
    for (int index = 0; index < groupCount; ++index) guides[index].rect.translate(delta);
}

// Group cards keep a small margin around their strip. Orientation comes
// from the strip itself: a full-height column is never a top header.
inline constexpr int dockHeaderSlack = 12;

enum class DockGuideArea { Group, Content };

inline QRect dockContentBounds(const QRect& bounds, const QVector<DockStrip>& strips)
{
    auto content = bounds;
    for (const auto& strip : strips) {
        if (!strip.rect.intersects(bounds)) continue;
        // Compare against the original bounds so intersecting strips do not
        // make the result depend on their iteration order.
        switch (strip.edge) {
        case Edge::Left:
            if (strip.rect.left() <= bounds.left() + dockHeaderSlack)
                content.setLeft(std::max(content.left(), strip.rect.right() + 1));
            break;
        case Edge::Right:
            if (strip.rect.right() >= bounds.right() - dockHeaderSlack)
                content.setRight(std::min(content.right(), strip.rect.left() - 1));
            break;
        case Edge::Top:
            if (strip.rect.top() <= bounds.top() + dockHeaderSlack)
                content.setTop(std::max(content.top(), strip.rect.bottom() + 1));
            break;
        case Edge::Bottom:
            if (strip.rect.bottom() >= bounds.bottom() - dockHeaderSlack)
                content.setBottom(std::min(content.bottom(), strip.rect.top() - 1));
            break;
        }
    }
    return content;
}

inline QVector<DockGuide> dockGuides(QRect bounds, QRect group, bool splitGroup = true,
                                    const QVector<DockStrip>& strips = {}, const QHash<Edge, QRect>& edgeStrips = {},
                                    DockGuideArea area = DockGuideArea::Group)
{
    QVector<DockGuide> guides;
    // Keep group controls inside its content, including vertical columns.
    // Rendering and hit testing consume the same resulting rectangles.
    if (area == DockGuideArea::Group) group = dockContentBounds(group, strips);
    if (!group.isEmpty()) {
        const int cell = std::clamp((std::min(group.width(), group.height()) - uiPixels(8)) / 3, uiPixels(12), uiPixels(28));
        const int step = cell + uiPixels(4);
        for (const auto placement : {Placement::Center, Placement::Left, Placement::Right, Placement::Top, Placement::Bottom}) {
            if (!splitGroup && placement != Placement::Center) continue;
            QPoint offset;
            switch (placement) {
            case Placement::Left: offset = {-step, 0}; break;
            case Placement::Right: offset = {step, 0}; break;
            case Placement::Top: offset = {0, -step}; break;
            case Placement::Bottom: offset = {0, step}; break;
            case Placement::Center: break;
            }
            guides.append({QRect(group.center() + offset - QPoint(cell / 2, cell / 2), QSize(cell, cell)), placement});
        }
    }
    const int groupGuideCount = guides.size();
    QRect available = bounds;
    for (auto it = edgeStrips.cbegin(); it != edgeStrips.cend(); ++it) {
        if (it.value().isEmpty()) continue;
        switch (it.key()) {
        case Edge::Left: available.setLeft(std::max(available.left(), it.value().right() + 1)); break;
        case Edge::Right: available.setRight(std::min(available.right(), it.value().left() - 1)); break;
        case Edge::Top: available.setTop(std::max(available.top(), it.value().bottom() + 1)); break;
        case Edge::Bottom: available.setBottom(std::min(available.bottom(), it.value().top() - 1)); break;
        }
    }
    available = dockContentBounds(available, strips);
    if (available.isEmpty()) return guides;
    auto obstacles = edgeStrips.values();
    for (const auto& strip : strips) obstacles.append(strip.rect);
    const int cell = uiPixels(28), step = cell + uiPixels(4);
    for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom}) {
        QPoint outer, inward;
        switch (edge) {
        case Edge::Left: outer = {available.left() + 6, available.center().y() - cell / 2}; inward = {step, 0}; break;
        case Edge::Right: outer = {available.right() - cell - 5, available.center().y() - cell / 2}; inward = {-step, 0}; break;
        case Edge::Top: outer = {available.center().x() - cell / 2, available.top() + 6}; inward = {0, step}; break;
        case Edge::Bottom: outer = {available.center().x() - cell / 2, available.bottom() - cell - 5}; inward = {0, -step}; break;
        }
        const QRect initial = QRect(outer, QSize(cell, cell)).united(QRect(outer + inward, QSize(cell, cell)));
        const auto placed = placeEdgeGuidePair(initial, available, obstacles, edge == Edge::Left || edge == Edge::Right);
        if (placed.isEmpty()) continue;
        outer += placed.topLeft() - initial.topLeft();
        guides.append({QRect(outer, QSize(cell, cell)), Placement::Center, true, edge, false});
        guides.append({QRect(outer + inward, QSize(cell, cell)), Placement::Center, true, edge, true});
    }
    separateGroupGuides(guides, groupGuideCount, available, obstacles);
    return guides;
}

} // namespace window_system
