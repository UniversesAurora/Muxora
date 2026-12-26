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
class PeekItem;
class RailButtonItem;
class RailItem;
class SplitTreeItem;
class TabContentItem;
class PopupMenu;

// One window's docking area in Quick, built from the model on every
// layoutChanged: the central tree of tab groups, the pinned regions around
// it and the auto-hide rails at the window's edges, whose tabs open in a
// panel over the rest. Groups and pages keep their identity across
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
    [[nodiscard]] RailItem* rail(Edge edge) const;
    [[nodiscard]] PeekItem* peek() const;
    [[nodiscard]] TabId peekTab() const { return peekTab_; }
    // The tab's page when this surface built one.
    [[nodiscard]] TabContentItem* existingPage(TabId tab) const;
    // In the title bar, for the tabs of a window with a single bar at the top.
    void setTitlePlace(QQuickItem* place) { titlePlace_ = place; }
    [[nodiscard]] bool titleTaken() const { return titleTaken_; }
    void showPeek(GroupId group, TabId tab);
    void closePeek();
    // The workspace went during a layout pass that called host code, as a
    // content resize does: the rest of that pass, here and in the pages,
    // does nothing.
    void release();
    // Doing what a group asks may close the window, whose view is still in
    // the middle of asking then.
    [[nodiscard]] bool answering() const { return answering_ > 0; }
    void showContextMenu(CommandMenuSurface surface, const CommandContext& context, QPoint global, GroupItem* bar = nullptr, QQuickItem* source = nullptr);
    // The workspace's drag, which the strips start.
    void setTabDrag(TabDrag* drag) { drag_ = drag; }

    [[nodiscard]] QRect globalRect() const override;
    [[nodiscard]] QHash<GroupId, QRect> groupRects() const override;
    [[nodiscard]] QRect groupContentRect(GroupId group) const override;
    [[nodiscard]] QRect centralRectGlobal() const override;
    [[nodiscard]] QHash<GroupId, QRect> tabBarRects() const override;
    [[nodiscard]] QVector<DockStrip> dockStrips() const override;
    [[nodiscard]] QHash<Edge, QRect> edgeBarRects() const override;
    [[nodiscard]] int edgeTabInsertionIndex(Edge edge, QPoint global, QRect carriedGlobal) const override;
    [[nodiscard]] QRect edgeTabInsertionRect(Edge edge, int index) const override;

    // The drag's presentation. The tabs it carries have a place in one bar; a
    // null group takes them out of it.
    void showGuest(GroupId group, const TabRow& guest, QPoint global);
    // They stay in that bar as `now` until its group has them, or not.
    [[nodiscard]] TabSpot dropGuest(QUuid now);
    // Shows the tabs that the group has now, before the next sync.
    void syncTabs(GroupId group);
    // The place of a spot among the tabs of the group without the moving ones.
    [[nodiscard]] int indexOf(GroupId group, const TabSpot& spot, const QVector<TabId>& moving) const;
    void showGuides(const DropTarget& target, int count, bool whole);
    void clearGuides();
    // The active group's page as a picture, and a picture shown over one
    // group's pages; a null group clears it.
    [[nodiscard]] QImage activeContentPicture() const;
    void takeActiveContentPicture(std::function<void(QImage)> taken) const;
    void showContentPreview(GroupId group, const QImage& picture);
    // The gap in one rail; no edge closes it. The extent is the carried
    // tabs' length along that rail.
    void showRailInsertion(std::optional<Edge> edge, int index, int extent);
    [[nodiscard]] int railExtent(Edge edge, const QVector<TabId>& tabs) const;
    [[nodiscard]] QRect railInsertionRectGlobal(Edge edge) const;
    // The carried tabs as checked rail buttons under the pointer, while
    // the carrier hides over that rail; no edge clears them.
    void showRailCarrier(std::optional<Edge> edge, const QVector<TabId>& tabs, QPoint global);
    void clearDragPresentation();
    // The pointer of a drag, for rails to scroll under it; a far
    // point leaves them.
    void setDragHover(QPoint global);
    // A wheel step during a drag goes to the strip or rail under the
    // pointer; false when none scrolls.
    // Lets the user name a tab or tab folder in its bar. False where that
    // does not show it, or not its name.
    bool nameInPlace(QUuid item);
    bool scrollStripAt(QPoint global, QPoint delta, bool smooth);

    // Runs a chosen command item in the given context; tab, text editing
    // and new-tab items act on their targets.
    PopupMenu* showMenu(const QVector<MenuItemDescription>& items, const CommandContext& context, QPoint global, GroupItem* bar = nullptr, QQuickItem* editor = nullptr);
    // A menu dropped from a trigger rectangle in global coordinates.
    PopupMenu* showMenu(const QVector<MenuItemDescription>& items, const CommandContext& context, const QRect& trigger, GroupItem* bar);
signals:
    void paneMenuRequested(TabId tab, PaneId pane, QPoint global, QQuickItem* source);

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
    PopupMenu* createMenu(const CommandContext& context, GroupItem* bar, QQuickItem* editor);
    GroupItem* ensureGroup(GroupId id);
    void answer(GroupId group, GroupItem::Ask what, QUuid item, QRect where);
    void offerKinds(GroupItem& view, GroupId group);
    void showTabList(GroupId group, QRect trigger);
    void releaseGroup(GroupId id);
    void syncGroup(GroupItem& view, const GroupRecord& record, bool barShown);
    [[nodiscard]] QList<TabRow> rowsOf(const GroupRecord& record) const;
    [[nodiscard]] QColor tint(const QString& colorId) const;
    TabContentItem* page(TabId tab);
    void layoutCenter();
    void syncRails();
    // Its preset, title clipping, icon and number; buttons in a rail count
    // from one.
    void configureRailButton(RailButtonItem& button, int ordinal) const;
    void placePeek();
    [[nodiscard]] LayoutTree composedTree(QSize area);
    void resizePinned(Edge edge, double ratio);
    void showContextMenu(CommandMenuSurface surface, GroupId group, TabId tab, QPoint global, GroupItem* bar = nullptr);

    WindowManager& manager_;
    ContentHost& host_;
    ContentBars& bars_;
    WindowId window_;
    SplitTreeItem* center_;
    DockGuideItem* guides_;
    QPointer<TabDrag> drag_;
    QPointer<PopupMenu> menu_;
    GroupId tabListGroup_;
    GroupId guestGroup_;
    GroupId previewGroup_;
    std::optional<Edge> railInsertion_;
    QPointer<QQuickItem> railCarrier_;
    std::optional<Edge> railCarrierEdge_;
    QVector<TabId> railCarrierTabs_;
    int divider_ = 1;
    int margin_ = 0; // Around the groups, which have the same around them.
    LayoutTree central_;
    std::array<PinnedRegion, 4> pinned_;
    QHash<GroupId, QPointer<GroupItem>> groups_;
    QPointer<QQuickItem> titlePlace_;
    bool titleTaken_ = false;
    QHash<TabId, QPointer<TabContentItem>> pages_;
    std::array<QPointer<RailItem>, 4> rails_;
    // The tabs and titles each rail was built from; a change rebuilds it.
    std::array<QVector<QPair<TabId, QString>>, 4> railTabs_;
    bool railsShown_ = true;
    QPointer<PeekItem> peek_;
    GroupId peekGroup_;
    TabId peekTab_;
    // Inside the visible rails.
    QRect inner_;
    // Group or pane fullscreen: only this group fills the surface.
    GroupId focusGroup_;
    bool released_ = false;
    int answering_ = 0;
};

} // namespace window_system::quick
