// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/layout_model.hpp>
#include <window_system/command_registry.hpp>
#include "tab_drag.hpp"
#include "commands/menu_definition.hpp"
#include "docking/drop_target.hpp"
#include "group_item.hpp"

#include <QHash>
#include <QPointer>
#include <QQuickItem>
#include <algorithm>
#include <array>
#include <optional>

namespace window_system {
class WindowManager;
struct MenuItemDescription;
struct Theme;
}

namespace window_system::quick {

class ContentHost;
class ContentBars;
class DockGuideItem;
class EdgeBarItem;
class PeekItem;
class SplitTreeItem;
class TabContentItem;
class PopupMenu;

// One window's docking area in Quick, built from the model on every
// layoutChanged: the central tree of tab groups, the pinned regions around
// it and the bars with the tabs put away at its sides, which open in a panel
// over the rest. Groups and pages keep their identity across
// rebuilds; user actions go through the manager's API. Drags read it through
// the shared drop-target queries, in global coordinates.
class DockSurfaceItem final : public QQuickItem, public DropSurface {
    Q_OBJECT
public:
    DockSurfaceItem(WindowManager& manager, ContentHost& host, ContentBars& bars, WindowId window, QQuickItem* parent = nullptr);
    [[nodiscard]] WindowId windowId() const { return window_; }
    void sync();
    // A theme set while the window is open, a zoom among them.
    void setTheme(const Theme& theme);
    [[nodiscard]] QSize minimumSize() const;
    [[nodiscard]] GroupItem* group(GroupId id) const;
    // In this item's coordinates.
    [[nodiscard]] QRect groupRect(GroupId id) const;
    [[nodiscard]] EdgeBarItem* edgeBar(Edge edge) const { return edges_[size_t(edge)]; }
    [[nodiscard]] PeekItem* peek() const;
    [[nodiscard]] TabId peekTab() const { return peekTab_; }
    // The tab's page when this surface built one.
    [[nodiscard]] TabContentItem* existingPage(TabId tab) const;
    // In the title bar, for the tabs of a window with a single bar at the top.
    void setTitlePlace(QQuickItem* place) { titlePlace_ = place; }
    [[nodiscard]] bool titleTaken() const { return titleTaken_; }
    void showPeek(GroupId group, TabId tab);
    // What was active before has the keys again.
    void closePeek();
    // The workspace went during a layout pass that called host code, as a
    // content resize does: the rest of that pass, here and in the pages,
    // does nothing.
    void release();
    // Doing what a group asks may close the window, whose view is still in
    // the middle of asking then.
    [[nodiscard]] bool answering() const { return answering_ > 0; }
    void showContextMenu(CommandMenuSurface surface, const CommandContext& context, QPoint global, TabBarOwner* bar = nullptr, QQuickItem* source = nullptr, QRect anchor = {});
    // Where a secondary choice menu should anchor while a dock menu command runs.
    [[nodiscard]] QRectF commandAnchor() const { return commandAnchor_; }
    // The workspace's drag, which the strips start.
    void setTabDrag(TabDrag* drag) { drag_ = drag; }
    // What the menu of a tab at the top or bottom has on the strip it is in.
    std::function<QVector<MenuItemDescription>(Edge)> stripItems;

    [[nodiscard]] QRect globalRect() const override;
    [[nodiscard]] QHash<GroupId, QRect> groupRects() const override;
    [[nodiscard]] QRect groupContentRect(GroupId group) const override;
    [[nodiscard]] QRect centralRectGlobal() const override;
    [[nodiscard]] QHash<GroupId, QRect> tabBarRects() const override;
    [[nodiscard]] QVector<DockStrip> dockStrips() const override;
    [[nodiscard]] QHash<Edge, QRect> edgeBarRects() const override;

    // The bar that the target means, if any.
    [[nodiscard]] TabBarOwner* barOf(const DropTarget& target) const;
    // The drag's presentation. The tabs it carries have a place in one bar;
    // none takes them out of it.
    void showGuest(TabBarOwner* bar, const TabRow& guest, QPoint global);
    // They stay in that bar as `now` until it has them, or not.
    [[nodiscard]] TabSpot dropGuest(QUuid now);
    // Shows the tabs that the bar has now, before the next sync.
    void syncBar(const DropTarget& target);
    // The place of a spot among the tabs of the bar without the moving ones.
    [[nodiscard]] int indexOf(const DropTarget& target, const TabSpot& spot, const QVector<TabId>& moving) const;
    void showGuides(const DropTarget& target, int count, bool whole);
    void clearGuides();
    // The active group's page as a picture, and a picture shown over one
    // group's pages; a null group clears it.
    [[nodiscard]] QImage activeContentPicture() const;
    void takeActiveContentPicture(std::function<void(QImage)> taken) const;
    void showContentPreview(GroupId group, const QImage& picture);
    void clearDragPresentation();
    // Lets the user name a tab or tab folder in its bar. False where that
    // does not show it, or not its name.
    bool nameInPlace(QUuid item);
    // A wheel step during a drag goes to the bar under the pointer; false when
    // none scrolls.
    bool scrollStripAt(QPoint global, QPoint delta, bool smooth);

    // Runs a chosen command item in the given context; tab, text editing
    // and new-tab items act on their targets.
    PopupMenu* showMenu(const QVector<MenuItemDescription>& items, const CommandContext& context, QPoint global, TabBarOwner* bar = nullptr, QQuickItem* editor = nullptr);
    // A menu dropped from a trigger rectangle in global coordinates.
    PopupMenu* showMenu(const QVector<MenuItemDescription>& items, const CommandContext& context, const QRect& trigger, TabBarOwner* bar = nullptr, QQuickItem* editor = nullptr);
    // Whether the menu for a new tab is open.
    [[nodiscard]] bool showsKinds() const { return std::ranges::any_of(groups_, [](const GroupItem* group) { return group && group->busy(); }); }
    // Whether an open peek panel or expanded tab rows claim Escape before window shortcuts.
    [[nodiscard]] bool takesEscape() const;
    // Closes an open peek panel after no focused control or popup handled Escape.
    bool closePeekOnEscape();

signals:
    void kindsClosed();
    void paneMenuRequested(TabId tab, PaneId pane, QPoint global, QQuickItem* source, QRect anchor = {});

protected:
    void geometryChange(const QRectF& now, const QRectF& previous) override;
    // Watches the window while a panel is open: Escape or a click elsewhere
    // closes it, and the click still reaches its target.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // A pinned side: its group tree and the split joining it to the rest.
    // The split exists only in this view. Its ratio follows the groups'
    // saved extents, so the center takes every change of the window size.
    struct PinnedRegion {
        LayoutTree tree;
        QUuid split = QUuid::createUuid();
        int available = 0;
        std::optional<int> dragged;
    };
    // A themed menu wired to run its rows in the context, not yet open.
    PopupMenu* createMenu(const CommandContext& context, TabBarOwner* bar, QQuickItem* editor);
    GroupItem* ensureGroup(GroupId id);
    void connectBar(TabBarOwner& bar, std::function<void(TabBarOwner::Ask, QUuid, QRect)> answer,
                    std::function<void(QUuid, const TabSpot&)> drop);
    void answer(GroupId group, TabBarOwner::Ask what, QUuid item, QRect where);
    void answer(EdgeBarItem& bar, TabBarOwner::Ask what, TabId tab, QRect where);
    void offerKinds(GroupItem& view, GroupId group);
    void showTabList(GroupId group, QRect trigger);
    void releaseGroup(GroupId id);
    void syncTabs(GroupId group);
    void syncGroup(GroupItem& view, const GroupRecord& record, bool barShown);
    [[nodiscard]] QList<TabRow> rowsOf(const GroupRecord& record) const;
    [[nodiscard]] QColor tint(const QString& colorId) const;
    TabContentItem* page(TabId tab);
    void layoutCenter();
    void syncEdges();
    [[nodiscard]] bool isPutAway(TabId tab) const;
    // Closes it without a change of what is active.
    void leavePeek();
    void placePeek(bool leaps);
    [[nodiscard]] QRectF peekEntry(TabId tab, Edge edge) const;
    void resizePeek(const QRectF& place);
    void endPeekResize(bool commit);
    [[nodiscard]] LayoutTree composedTree(QSize area);
    void resizePinned(Edge edge, double ratio);
    void showContextMenu(CommandMenuSurface surface, GroupId group, TabId tab, QPoint global, TabBarOwner* bar = nullptr, QRect anchor = {});

    WindowManager& manager_;
    ContentHost& host_;
    ContentBars& bars_;
    WindowId window_;
    SplitTreeItem* center_;
    DockGuideItem* guides_;
    QPointer<TabDrag> drag_;
    QPointer<PopupMenu> menu_;
    QRectF commandAnchor_;
    GroupId tabListGroup_;
    QPointer<TabBarOwner> guestBar_;
    GroupId previewGroup_;
    int divider_ = 1;
    int margin_ = 0; // Around the groups, which have the same around them.
    LayoutTree central_;
    std::array<PinnedRegion, 4> pinned_;
    QHash<GroupId, QPointer<GroupItem>> groups_;
    QPointer<QQuickItem> titlePlace_;
    bool titleTaken_ = false;
    QHash<TabId, QPointer<TabContentItem>> pages_;
    // Above everything else in the window, over the same part of it as this:
    // the glass there shows what lies below.
    QQuickItem* overlay_;
    std::array<EdgeBarItem*, 4> edges_;
    bool edgesShown_ = true;
    QPointer<PeekItem> peek_;
    GroupId peekGroup_;
    TabId peekTab_;
    TabId beforePeek_; // The active one until then.
    // Where the user pulled its edges to, as long as it has that size.
    std::optional<QRectF> pulledPeek_;
    PeekSizePolicy pulledSize_;
    struct PeekResize {
        std::optional<QRectF> pulledBefore;
        QRectF placeBefore;
        bool widthChanged = false;
        bool heightChanged = false;
    };
    std::optional<PeekResize> peekResize_;
    // On its way back, from where it may be opened again.
    QPointer<PeekItem> folding_;
    TabId foldingTab_;
    // Group or pane fullscreen: only this group fills the surface.
    GroupId focusGroup_;
    // Saved tabStripWidth and folded state before a vertical tab-strip edge drag,
    // so folding by dragging keeps the prior width and cancelling restores both.
    struct ColumnDrag {
        GroupId group;
        int width = 0;
        bool folded = false;
    };
    std::optional<ColumnDrag> dragColumn_;
    bool released_ = false;
    int answering_ = 0;
};

} // namespace window_system::quick
