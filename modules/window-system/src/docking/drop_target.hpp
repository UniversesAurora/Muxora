// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/layout_model.hpp>
#include "dock_guides.hpp"

#include <QHash>
#include <QRect>
#include <QVector>

namespace window_system {

struct DropTarget {
    WindowId window;
    GroupId group;
    Placement placement = Placement::Center;
    bool toEdge = false;
    bool toEdgeBar = false;
    // Among the tabs of the group, whose bar has a place for them.
    bool toTabBar = false;
    bool pinned = false;
    bool accepted = false;
    bool splitGroup = true;
    Edge edge = Edge::Left;
    QRect preview;
    QRect groupRect;
    QRect windowRect;
    QVector<DockGuide> guides;
};

// What a window's docking area tells a drag about itself, in global
// coordinates. Every surface answers these, so drop targets follow one
// rule set.
class DropSurface {
public:
    virtual ~DropSurface() = default;
    [[nodiscard]] virtual QRect globalRect() const = 0;
    // Visible groups only.
    [[nodiscard]] virtual QHash<GroupId, QRect> groupRects() const = 0;
    [[nodiscard]] virtual QRect groupContentRect(GroupId group) const = 0;
    // The central area, or the focused group when focus mode shows only it.
    [[nodiscard]] virtual QRect centralRectGlobal() const = 0;
    [[nodiscard]] virtual QHash<GroupId, QRect> tabBarRects() const = 0;
    [[nodiscard]] virtual QVector<DockStrip> dockStrips() const = 0;
    // Of the tabs put away at its sides, where there are any.
    [[nodiscard]] virtual QHash<Edge, QRect> edgeBarRects() const = 0;
};

struct DropQuery {
    QPoint global;
    // The target whose guides are on screen, if any: its cross keeps the
    // pointer until it leaves the cross's bounds.
    const DropTarget* shown = nullptr;
};

// Whether the target is the guide's own operation.
[[nodiscard]] bool selectsGuide(const DropTarget& target, const DockGuide& guide);
// The caption over an accepted target's preview; `count` tabs are carried,
// `whole` when a window is carried with its groups.
[[nodiscard]] QString dropCaption(const DropTarget& target, int count, bool whole);

// The drop target under a point of one window's surface; `window` stays
// for the caller to fill. Not accepted over content without a guide.
[[nodiscard]] DropTarget dropTargetAt(const DropSurface& surface, const LayoutModel& model, const DropQuery& query);

} // namespace window_system
