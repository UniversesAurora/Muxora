// SPDX-License-Identifier: MIT
#include "dock_surface_item.hpp"
#include "content_host.hpp"
#include "dock_guide_item.hpp"
#include "button_item.hpp"
#include "group_item.hpp"
#include "peek_item.hpp"
#include "popup_menu.hpp"
#include "text_edit_menu.hpp"
#include "rail_button_item.hpp"
#include "rail_item.hpp"
#include "split_tree_item.hpp"
#include "tab_content_item.hpp"
#include "docking/dock_values.hpp"
#include "style/tab_appearance_p.hpp"
#include <ranges>
#include <window_system/ui_scale.hpp>
#include <window_system/window_manager.hpp>

#include <algorithm>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMetaProperty>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QScopeGuard>

namespace window_system::quick {

DockSurfaceItem::DockSurfaceItem(WindowManager& manager, ContentHost& host, ContentBars& bars, WindowId window, QQuickItem* parent)
    : QQuickItem(parent), manager_(manager), host_(host), bars_(bars), window_(window),
      center_(new SplitTreeItem(this)), guides_(new DockGuideItem(this))
{
    guides_->setZ(20);
    divider_ = std::max(1, manager.interfaceTheme().metrics.groupSplitterWidth);
    center_->setDividerMetrics(divider_, dividerBand);
    connect(center_, &SplitTreeItem::ratioRequested, this, [this](QUuid node, double ratio) {
        for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom})
            if (pinned_[size_t(edge)].split == node) return resizePinned(edge, ratio);
        manager_.execute(QStringLiteral("layout.setRatio"), {{"node", node}, {"ratio", ratio}}, window_);
    });
}

void DockSurfaceItem::geometryChange(const QRectF& now, const QRectF& previous)
{
    QQuickItem::geometryChange(now, previous);
    if (now.size() != previous.size()) layoutCenter();
    if (drag_) drag_->layoutMoved(window());
}

void DockSurfaceItem::layoutCenter()
{
    // The bottom rail owns both lower corners, the side rails the upper
    // ones. Only perpendicular rails are separated;
    // the workspace stays flush with each rail.
    const auto shown = [this](Edge edge) { const auto& rail = rails_[size_t(edge)]; return rail && rail->isVisible(); };
    const auto thickness = [&](Edge edge) { return shown(edge) ? rails_[size_t(edge)]->thickness() : 0; };
    const int w = int(width()), h = int(height());
    const int left = thickness(Edge::Left), right = thickness(Edge::Right);
    const int top = thickness(Edge::Top), bottom = thickness(Edge::Bottom);
    const int sideHeight = h - (shown(Edge::Bottom) ? bottom + (shown(Edge::Left) || shown(Edge::Right) ? 2 : 0) : 0);
    if (shown(Edge::Left)) { rails_[size_t(Edge::Left)]->setPosition({}); rails_[size_t(Edge::Left)]->setSize(QSizeF(left, sideHeight)); }
    if (shown(Edge::Right)) {
        rails_[size_t(Edge::Right)]->setPosition(QPointF(w - right, 0));
        rails_[size_t(Edge::Right)]->setSize(QSizeF(right, sideHeight));
    }
    if (shown(Edge::Top)) {
        const int first = shown(Edge::Left) ? left + 2 : 0, last = shown(Edge::Right) ? w - right - 2 : w;
        rails_[size_t(Edge::Top)]->setPosition(QPointF(first, 0));
        rails_[size_t(Edge::Top)]->setSize(QSizeF(std::max(0, last - first), top));
    }
    if (shown(Edge::Bottom)) {
        rails_[size_t(Edge::Bottom)]->setPosition(QPointF(0, h - bottom));
        rails_[size_t(Edge::Bottom)]->setSize(QSizeF(w, bottom));
    }
    inner_ = QRect(left, top, std::max(0, w - left - right), std::max(0, h - top - bottom));
    const QSize area(std::max(0, inner_.width() - 2 * margin_), std::max(0, inner_.height() - 2 * margin_));
    center_->setTree(composedTree(area));
    center_->setPosition(inner_.topLeft() + QPointF(margin_, margin_));
    center_->setSize(area);
    if (released_) return;
    guides_->setSize(size());
    placePeek();
}

void DockSurfaceItem::setTheme(const Theme& theme)
{
    // Groups restyle in place; the rails rebuild at the new thickness, as
    // they do when their tabs change.
    divider_ = std::max(1, theme.metrics.groupSplitterWidth);
    center_->setDividerMetrics(divider_, dividerBand);
    for (auto& tabs : railTabs_) tabs.clear();
    syncRails();
    layoutCenter();
}

void DockSurfaceItem::syncRails()
{
    const auto& model = manager_.model();
    const auto* window = model.window(window_);
    const auto theme = manager_.interfaceTheme();
    const bool shown = manager_.sideBarsVisible(window_);
    // Hiding the sidebars closes the open panel;
    // one opened by command while they are hidden stays.
    if (railsShown_ && !shown) closePeek();
    railsShown_ = shown;
    for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom}) {
        QVector<QPair<TabId, QString>> tabs;
        QHash<TabId, GroupId> groups;
        for (const auto id : window->edgeGroups)
            if (const auto* group = model.group(id); group && group->edge == edge && group->location == GroupLocation::AutoHide)
                for (const auto tab : group->tabs) { tabs.append({tab, model.tab(tab)->title}); groups.insert(tab, id); }
        auto& rail = rails_[size_t(edge)];
        std::optional<RailItem::ScrollAnchor> anchor;
        const bool rebuilt = tabs != railTabs_[size_t(edge)];
        if (rebuilt) {
            // Buttons keep no state worth carrying; the scroll position does.
            // Tabs added, closed or moved keep the offset; changed titles
            // keep the anchor tab in place.
            if (rail) { anchor = rail->scrollAnchor(); delete rail.data(); }
            const auto& before = railTabs_[size_t(edge)];
            if (anchor && !std::equal(tabs.cbegin(), tabs.cend(), before.cbegin(), before.cend(),
                                      [](const auto& now, const auto& was) { return now.first == was.first; }))
                anchor->tab = TabId();
            railTabs_[size_t(edge)] = tabs;
            if (!tabs.isEmpty()) {
                rail = new RailItem(edge, theme, this);
                for (const auto& [tab, title] : tabs) {
                    auto* button = new RailButtonItem(theme, tab, title, rail->vertical(), theme.metrics.edgeThickness, rail);
                    button->clicked = [this, tab, group = groups.value(tab)] {
                        if (peekTab_ == tab) closePeek(); else showPeek(group, tab);
                    };
                    button->menu = [this, tab, group = groups.value(tab)](QPoint global) {
                        showContextMenu(CommandMenuSurface::Tab, group, tab, global);
                    };
                    button->close = [this, tab] { manager_.closeTab(tab); };
                    button->drag = [this, edge, tab](DragStart start) { if (drag_) drag_->beginRailTab(window_, edge, tab, start); };
                    rail->addButton(button);
                }
                auto* pinAll = new ButtonItem(theme, rail);
                pinAll->setIcon(iconFor(QStringLiteral("pin-all"), theme));
                pinAll->setToolTip(QCoreApplication::translate("WindowSystem", "Pin all sidebar tabs"));
                connect(pinAll, &ButtonItem::clicked, this, [this, edge] { manager_.pinEdge(window_, edge, true); });
                rail->setTail(pinAll);
                rail->thicknessChanged = [this] { layoutCenter(); };
                rail->hoverGeometryChanged = [this] { placePeek(); };
            }
        }
        if (!rail) continue;
        rail->setVisible(shown);
        // The settings change the buttons' lengths; the tab at the leading
        // edge stays where it was, as when titles change.
        if (!anchor) anchor = rail->scrollAnchor();
        int ordinal = 0;
        for (auto* button : rail->buttons()) {
            configureRailButton(*button, ++ordinal);
            button->setChecked(button->tab() == peekTab_);
        }
        if (rebuilt) rail->restoreScrollAnchor(*anchor); else rail->relayout(*anchor);
    }
}

void DockSurfaceItem::configureRailButton(RailButtonItem& button, int ordinal) const
{
    const auto tab = button.tab();
    const auto appearance = manager_.tabAppearance();
    button.setPreset(manager_.tabColorPreset(manager_.model().tab(tab)->colorId));
    button.setTitleClipping(appearance.clipSidebarTitles, appearance.maximumSidebarTitleWidth);
    button.setPresentation(appearance.showSidebarIcons && manager_.tabOptions(tab).showIcon
        ? iconFor(QStringLiteral("window"), manager_.interfaceTheme()) : QIcon{}, appearance.showSidebarNumbers ? ordinal : 0);
}

void DockSurfaceItem::showPeek(GroupId group, TabId tab)
{
    closePeek();
    // A panel the host opened while the old one closed is the newer request.
    if (peek_) return;
    const auto* record = manager_.model().tab(tab);
    if (!record) return;
    peekGroup_ = group; peekTab_ = tab;
    auto* panel = new PeekItem(manager_.interfaceTheme(), this);
    panel->setZ(5);
    panel->setTitle(record->title, QGuiApplication::font());
    panel->setPage(page(tab));
    panel->pinRequested = [this, tab] { manager_.pinTab(tab, true); };
    panel->closeRequested = [this, tab] { manager_.closeTab(tab); };
    if (const auto* owner = manager_.model().group(group)) {
        const auto edge = owner->edge;
        panel->setEdge(edge);
        panel->requestedSize = [this, tab, edge] { return manager_.peekSizePolicy(tab, edge); };
        panel->resizeRequested = [this, tab, edge](PeekSizePolicy size) {
            if (manager_.setPeekSizePolicy(tab, edge, size)) placePeek();
        };
        // The panel's title drags the tab, as its rail button does.
        panel->dragRequested = [this, tab, edge](DragStart start) { if (drag_) drag_->beginRailTab(window_, edge, tab, start); };
    }
    panel->contextMenuRequested = [this, group, tab](QPoint global) {
        showContextMenu(CommandMenuSurface::Tab, group, tab, global);
    };
    peek_ = panel;
    if (window()) window()->installEventFilter(this);
    for (const auto& rail : rails_)
        if (rail) for (auto* button : rail->buttons()) button->setChecked(button->tab() == tab);
    placePeek();
    manager_.activateTab(tab);
}

void DockSurfaceItem::closePeek()
{
    if (!peek_) return;
    // Parking the page tells the host, which may open another panel; the
    // closing one is no longer the current panel by then.
    const QPointer<PeekItem> closing = std::exchange(peek_, nullptr);
    if (window()) window()->removeEventFilter(this);
    peekGroup_ = GroupId(); peekTab_ = TabId();
    for (const auto& rail : rails_)
        if (rail) for (auto* button : rail->buttons()) button->setChecked(false);
    const QPointer<DockSurfaceItem> self(this);
    // A group that took the page while the panel was open, as a pin does,
    // keeps it.
    if (auto* page = closing->page(); page && page->parentItem() == closing) { page->setVisible(false); page->setParentItem(nullptr); }
    if (self) delete closing.data();
}

// The panel's size and placement: a requested or default extent
// across the edge, following its own rail button along it.
void DockSurfaceItem::placePeek()
{
    if (!peek_ || released_) return;
    const auto* group = manager_.model().group(peekGroup_);
    if (!group) return;
    const auto edge = group->edge;
    const bool vertical = edge == Edge::Left || edge == Edge::Right;
    const auto requested = manager_.peekSizePolicy(peekTab_, edge);
    const auto available = inner_;
    const int h = std::min(available.height(), requested.height.value_or(vertical ? available.height() : 170));
    const int w = std::min(available.width(), requested.width.value_or(vertical ? 250 : available.width()));
    QPoint origin = available.topLeft();
    if (const auto& rail = rails_[size_t(edge)]; rail && rail->isVisible())
        for (auto* button : rail->buttons()) {
            if (button->tab() != peekTab_) continue;
            const auto trigger = button->mapRectToItem(this, button->boundingRect()).toRect();
            if (vertical) origin.setY(std::clamp(trigger.top(), available.top(), std::max(available.top(), available.bottom() - h + 1)));
            else origin.setX(std::clamp(trigger.left(), available.left(), std::max(available.left(), available.right() - w + 1)));
            break;
        }
    switch (edge) {
    case Edge::Left: peek_->setPosition(QPointF(available.x(), origin.y())); break;
    case Edge::Right: peek_->setPosition(QPointF(available.right() - w + 1, origin.y())); break;
    case Edge::Top: peek_->setPosition(QPointF(origin.x(), available.y())); break;
    case Edge::Bottom: peek_->setPosition(QPointF(origin.x(), available.bottom() - h + 1)); break;
    }
    peek_->setSize(QSizeF(w, h));
}

bool DockSurfaceItem::eventFilter(QObject* watched, QEvent* event)
{
    if (peek_ && watched == window() && !(menu_ && menu_->isOpen())) {
        if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            closePeek();
            return true;
        }
        if (event->type() == QEvent::MouseButtonPress) {
            const auto point = mapFromScene(static_cast<QMouseEvent*>(event)->scenePosition());
            const auto inside = [&point](const QQuickItem* item) {
                return item && item->isVisible() && QRectF(item->position(), item->size()).contains(point);
            };
            bool onRail = false;
            for (const auto& rail : rails_) onRail = onRail || inside(rail);
            if (!inside(peek_) && !onRail) closePeek();
        }
    }
    return QQuickItem::eventFilter(watched, event);
}

// The top and bottom regions span the window, the left and right regions
// sit beside the center.
LayoutTree DockSurfaceItem::composedTree(QSize area)
{
    if (!focusGroup_.isNull()) {
        auto leaf = std::make_shared<LayoutNode>();
        leaf->itemId = focusGroup_;
        return leaf;
    }
    const auto& model = manager_.model();
    struct Split { Edge edge; Qt::Orientation axis; double ratio; };
    QVector<Split> splits; // Outermost first.
    int lengths[] = {area.height(), area.width()};
    for (const auto edge : {Edge::Top, Edge::Bottom, Edge::Left, Edge::Right}) {
        auto& region = pinned_[size_t(edge)];
        if (!region.tree) continue;
        const bool across = edge == Edge::Left || edge == Edge::Right;
        const auto axis = across ? Qt::Horizontal : Qt::Vertical;
        int& length = lengths[across ? 1 : 0];
        region.available = std::max(1, length - divider_);
        const int extent = std::clamp(region.dragged.value_or(pinnedExtent(region.tree, model, axis, divider_)), 0, region.available);
        length = region.available - extent;
        const bool leading = edge == Edge::Left || edge == Edge::Top;
        splits.append({edge, axis, double(leading ? extent : region.available - extent) / region.available});
    }
    auto tree = central_;
    for (const auto& split : std::views::reverse(splits)) {
        const auto& region = pinned_[size_t(split.edge)];
        if (!tree) { tree = region.tree; continue; }
        const bool leading = split.edge == Edge::Left || split.edge == Edge::Top;
        auto node = std::make_shared<LayoutNode>();
        node->id = region.split; node->orientation = split.axis; node->ratio = split.ratio;
        node->first = leading ? region.tree : tree;
        node->second = leading ? tree : region.tree;
        tree = std::move(node);
    }
    return tree;
}

// A dragged region keeps the dragged extent until the model holds it: each
// pinned group saves its new size.
void DockSurfaceItem::resizePinned(Edge edge, double ratio)
{
    auto& region = pinned_[size_t(edge)];
    const bool leading = edge == Edge::Left || edge == Edge::Top;
    const int first = qRound(region.available * ratio);
    region.dragged = leading ? first : region.available - first;
    layoutCenter();
    const bool across = edge == Edge::Left || edge == Edge::Right;
    QVector<QPair<GroupId, int>> extents;
    for (auto it = groups_.cbegin(); it != groups_.cend(); ++it) {
        const auto* record = manager_.model().group(it.key());
        if (!record || record->location != GroupLocation::Pinned || record->edge != edge) continue;
        const auto rect = center_->leafRect(it.key());
        extents.append({it.key(), across ? rect.width() : rect.height()});
    }
    const QPointer<DockSurfaceItem> self(this);
    for (const auto& [group, extent] : extents) {
        manager_.execute(QStringLiteral("layout.setEdgeExtent"), {{"group", group}, {"extent", extent}}, window_);
        if (!self) return;
    }
}

TabContentItem* DockSurfaceItem::existingPage(TabId tab) const { return pages_.value(tab); }

TabContentItem* DockSurfaceItem::page(TabId tab)
{
    auto page = pages_.value(tab);
    if (!page) {
        page = new TabContentItem(manager_, host_, bars_, tab);
        connect(page, &TabContentItem::contextMenuRequested, this, &DockSurfaceItem::paneMenuRequested);
        // QObject ownership follows this surface; visual parenting follows
        // the group or peek panel. Moving content never transfers the page.
        page->setParent(this);
        page->setVisible(false);
        pages_.insert(tab, page);
    }
    page->sync();
    return page;
}

void DockSurfaceItem::releaseGroup(GroupId id)
{
    if (const auto view = groups_.take(id)) {
        view->setVisible(false);
        view->setPage(nullptr);
        view->setTitlePlace(nullptr);
        view->deleteLater();
    }
}

PopupMenu* DockSurfaceItem::showMenu(const QVector<MenuItemDescription>& items, const CommandContext& context,
                               QPoint global, GroupItem* bar, QQuickItem* editor)
{
    auto* menu = createMenu(context, bar, editor);
    if (!menu->open(this, global, items)) { delete menu; return nullptr; }
    return menu;
}

PopupMenu* DockSurfaceItem::showMenu(const QVector<MenuItemDescription>& items, const CommandContext& context,
                               const QRect& trigger, GroupItem* bar)
{
    auto* menu = createMenu(context, bar, nullptr);
    if (!menu->open(this, trigger, items)) { delete menu; return nullptr; }
    return menu;
}

PopupMenu* DockSurfaceItem::createMenu(const CommandContext& context, GroupItem* bar, QQuickItem* editor)
{
    // The end of the one before must not fold up the bar of the new one.
    delete menu_.data();
    tabListGroup_ = GroupId();
    auto* menu = new PopupMenu(manager_.interfaceTheme(), this);
    menu_ = menu;
    const QPointer<WindowManager> owner(&manager_);
    const QPointer<QQuickItem> edit(editor);
    connect(menu, &PopupMenu::closed, menu, &QObject::deleteLater);
    if (bar) {
        bar->setBusy(true);
        connect(menu, &QObject::destroyed, bar, [bar] { bar->setBusy(false); });
    }
    const auto tabAction = [owner, context](const MenuItemDescription& item, const QString& action) {
        if (!owner) return;
        const auto tab = item.arguments.value(QStringLiteral("tab")).toUuid();
        const auto* group = owner->model().group(context.group);
        if (!group || group->windowId != context.window || !group->tabs.contains(tab)) return;
        if (action == QStringLiteral("close")) owner->closeTab(tab);
        else if (action == QStringLiteral("unstick")) owner->setTabSticky(tab, false);
        else owner->activateTab(tab);
    };
    connect(menu, &PopupMenu::rowActionTriggered, menu, tabAction);
    connect(menu, &PopupMenu::triggered, menu, [this, owner, context, tabAction, edit](const MenuItemDescription& item) {
        if (!owner) return;
        if (item.kind == MenuItemDescription::Kind::TextEdit) {
            if (edit && edit->window() == window() && host_.paneForItem(edit) == context.pane)
                executeTextEditAction(edit, item.commandId);
            return;
        }
        if (item.kind == MenuItemDescription::Kind::Tab) { tabAction(item, {}); return; }
        auto captured = context;
        for (auto it = item.arguments.cbegin(); it != item.arguments.cend(); ++it) captured.args.insert(it.key(), it.value());
        owner->executeInContext(item.commandId, captured);
    });
    return menu;
}

void DockSurfaceItem::showContextMenu(CommandMenuSurface surface, GroupId group, TabId tab,
                                      QPoint global, GroupItem* bar)
{
    const auto* record = manager_.model().group(group);
    if (!record || record->windowId != window_ || (!tab.isNull() && !record->tabs.contains(tab))) return;
    auto captured = manager_.context(window_);
    captured.group = group; captured.tab = tab.isNull() ? record->activeTab : tab;
    const auto* target = manager_.model().tab(captured.tab);
    captured.pane = target ? target->activePane : PaneId{};
    showContextMenu(surface, captured, global, bar);
}

void DockSurfaceItem::showContextMenu(CommandMenuSurface surface, const CommandContext& captured,
                                      QPoint global, GroupItem* group, QQuickItem* source)
{
    Q_ASSERT(captured.window == window_);
    const QPointer<DockSurfaceItem> self(this);
    const QPointer<GroupItem> bar(group);
    const QPointer<WindowManager> owner(&manager_);
    const QPointer<QQuickItem> editor(surface == CommandMenuSurface::Pane ? textEditorFor(source) : nullptr);
    const auto valid = [owner, captured] {
        if (!owner || !owner->model().window(captured.window)) return false;
        const auto* group = owner->model().group(captured.group);
        return captured.group.isNull() || (group && group->windowId == captured.window
            && (captured.tab.isNull() || group->tabs.contains(captured.tab)));
    };
    const auto describe = [owner, captured, surface, editor, valid] {
        if (!valid()) return QVector<MenuItemDescription>{};
        auto items = surface == CommandMenuSurface::Tab || surface == CommandMenuSurface::Group
            ? describeTabPresentationMenu(owner, captured) : describeTextEditMenu(editor);
        if (!owner) return QVector<MenuItemDescription>{};
        auto commands = describeContextMenu(surface, owner, captured);
        if (!valid()) return QVector<MenuItemDescription>{};
        if (!items.isEmpty() && !commands.isEmpty()) {
            MenuItemDescription separator; separator.kind = MenuItemDescription::Kind::Separator;
            items.append(std::move(separator));
        }
        items += commands;
        return items;
    };
    const auto items = describe();
    if (!self || !owner || !valid()) return;
    auto* menu = showMenu(items, captured, global, bar, editor);
    if (!menu) return;
    menu->setRefreshHandler(describe);
    connect(owner, &WindowManager::commandsChanged, menu, &PopupMenu::requestRefresh);
    connect(owner, &WindowManager::layoutChanged, menu, &PopupMenu::requestRefresh);
    if (editor) {
        const auto receiver = menu->metaObject()->method(menu->metaObject()->indexOfSlot("requestRefresh()"));
        for (const auto* name : {"text", "readOnly", "selectedText", "canUndo", "canRedo", "canPaste", "echoMode"}) {
            const int index = editor->metaObject()->indexOfProperty(name);
            if (index < 0) continue;
            const auto property = editor->metaObject()->property(index);
            if (property.hasNotifySignal()) connect(editor, property.notifySignal(), menu, receiver);
        }
        connect(editor, &QObject::destroyed, menu, &PopupMenu::requestRefresh);
    }
}

GroupItem* DockSurfaceItem::ensureGroup(GroupId id)
{
    if (auto existing = groups_.value(id)) return existing;
    auto* view = new GroupItem(center_);
    groups_.insert(id, view);
    connect(view, &GroupItem::asked, this, [this, id](GroupItem::Ask what, QUuid item, QRect where) {
        ++answering_;
        const auto answered = qScopeGuard([this] { --answering_; });
        answer(id, what, item, where);
    });
    connect(view, &GroupItem::dropped, this, [this, id](QUuid item, const TabSpot& spot) {
        ++answering_;
        const auto answered = qScopeGuard([this] { --answering_; });
        if (manager_.model().folder(item))
            manager_.moveTabFolderToGroup(item, id, indexOf(id, spot, manager_.model().folderTabs(item)));
        else manager_.moveTab(item, id, Placement::Center, indexOf(id, spot, {item}), spot.pinned, spot.folder);
        // It glides from the pointer to its place, not back first.
        if (!released_) syncTabs(id);
    });
    // Its tabs are laid out later than the sync that shows them.
    connect(view, &GroupItem::minimumChanged, &host_, &ContentHost::minimumChanged);
    connect(view, &GroupItem::kindChosen, this, [this, id](const QString& kind) { manager_.requestNewTab(window_, id, kind); });
    const auto keepKinds = [this, view, id] { if (view->busy() && !view->kinds().isEmpty()) offerKinds(*view, id); };
    connect(&manager_, &WindowManager::commandsChanged, view, keepKinds);
    connect(&manager_, &WindowManager::layoutChanged, view, keepKinds);
    connect(view, &GroupItem::named, this, [this](QUuid item, const QString& name) {
        if (const auto* folder = manager_.model().folder(item)) {
            auto changed = *folder;
            changed.name = name;
            manager_.updateTabFolder(changed);
        } else manager_.renameTab(item, name);
    });
    connect(view, &GroupItem::columnChanged, this, [this, id](int width, bool folded) { manager_.setGroupTabStrip(id, width, folded); });
    return view;
}

void DockSurfaceItem::answer(GroupId group, GroupItem::Ask what, QUuid item, QRect where)
{
    const auto& model = manager_.model();
    const auto* record = model.group(group);
    if (!record) return; // Until the next sync.
    const auto* folder = model.folder(item);
    switch (what) {
    case GroupItem::Choose: manager_.activateTab(item); break;
    case GroupItem::MiddleClick:
        if (model.isTabSticky(item) && guardsMiddleClick(manager_.tabAppearance().preventStickyClose)) break;
        [[fallthrough]];
    case GroupItem::Close: manager_.closeTab(item); break;
    case GroupItem::Unpin: manager_.setTabSticky(item, false); break;
    case GroupItem::FoldFolder:
        if (folder) {
            auto changed = *folder;
            changed.collapsed = !changed.collapsed;
            manager_.updateTabFolder(changed);
        }
        break;
    case GroupItem::NewInFolder: manager_.requestNewTab(window_, group, {}, item); break;
    case GroupItem::Menu:
        if (folder) {
            const auto tabs = model.folderTabs(item);
            showContextMenu(CommandMenuSurface::TabFolder, group, tabs.contains(record->activeTab) ? record->activeTab : tabs.value(0),
                            where.topLeft(), groups_.value(group));
        } else showContextMenu(item.isNull() ? CommandMenuSurface::Group : CommandMenuSurface::Tab, group, item, where.topLeft(), groups_.value(group));
        break;
    case GroupItem::NewTab: manager_.requestNewTab(window_, group); break;
    case GroupItem::Kinds: offerKinds(*groups_.value(group), group); break;
    case GroupItem::TabList: showTabList(group, where); break;
    case GroupItem::UnpinCurrent: manager_.pinTab(record->activeTab, false); break;
    case GroupItem::UnpinAll: manager_.pinEdge(window_, record->edge, false); break;
    case GroupItem::Detach:
        if (!drag_) break;
        if (folder) drag_->beginFolder(window_, group, item, where.topLeft());
        else drag_->beginTab(window_, group, item, where.topLeft());
        break;
    }
}

void DockSurfaceItem::offerKinds(GroupItem& view, GroupId group)
{
    QVariantList kinds;
    const QPointer<GroupItem> alive(&view);
    for (const auto& item : describeTabCreationMenu(&manager_, window_, group))
        kinds.append(QVariantMap{{"id", item.commandId}, {"title", item.action.title}, {"enabled", item.action.enabled},
                                 {"separator", item.kind == MenuItemDescription::Kind::Separator}});
    if (alive) view.setKinds(kinds);
}

void DockSurfaceItem::showTabList(GroupId id, QRect trigger)
{
    if (menu_ && menu_->isOpen() && tabListGroup_ == id) return menu_->dismiss();
    auto captured = manager_.context(window_);
    captured.group = id;
    if (showMenu(describeTabListMenu(&manager_, id), captured, trigger, groups_.value(id))) tabListGroup_ = id;
}

QColor DockSurfaceItem::tint(const QString& colorId) const
{
    const auto preset = manager_.tabColorPreset(colorId);
    return preset ? preset->groupActive.line : QColor(Qt::transparent);
}

QList<TabRow> DockSurfaceItem::rowsOf(const GroupRecord& record) const
{
    const auto& model = manager_.model();
    const auto appearance = manager_.tabAppearance();
    const bool pinned = record.location == GroupLocation::Pinned;
    QList<TabRow> rows;
    FolderId within;
    for (int index = 0; index < record.tabs.size(); ++index) {
        const auto& tab = *model.tab(record.tabs.at(index));
        const auto* folder = model.folder(tab.folder);
        if (folder && folder->id != within)
            rows.append({.id = folder->id, .head = true, .folder = folder->id, .tint = tint(folder->colorId), .title = folder->name,
                         .symbol = folder->icon, .count = int(model.folderTabs(folder->id).size()), .folded = folder->collapsed});
        within = tab.folder;
        // Of a folded folder only the current tab is left.
        if (folder && folder->collapsed && tab.id != record.activeTab) continue;
        const bool numbered = pinned ? appearance.showSidebarNumbers : appearance.showNumbers;
        const bool symbols = pinned ? appearance.showSidebarIcons : appearance.showIcons;
        rows.append({.id = tab.id, .pinned = index < record.stickyTabs, .folder = tab.folder, .tint = tint(tab.colorId),
                     .title = numbered ? QStringLiteral("%1  %2").arg(index + 1).arg(tab.title) : tab.title,
                     .symbol = symbols ? manager_.tabSymbol(tab.id) : QString()});
    }
    return rows;
}

void DockSurfaceItem::syncTabs(GroupId group)
{
    const auto view = groups_.value(group);
    const auto* record = manager_.model().group(group);
    if (!view || !record) return;
    view->tabs()->show(rowsOf(*record));
    view->setCurrent(record->activeTab);
}

void DockSurfaceItem::syncGroup(GroupItem& view, const GroupRecord& record, bool barShown)
{
    const auto appearance = manager_.tabAppearance();
    const auto theme = manager_.interfaceTheme();
    const bool pinned = record.location == GroupLocation::Pinned;
    const auto placement = pinned ? appearance.pinnedPlacement : appearance.centralPlacement;
    const auto* window = manager_.model().window(window_);
    GroupLook look;
    look.shown = barShown;
    look.upright = placement == TabBarPlacement::Left || placement == TabBarPlacement::Right;
    look.atEnd = placement == TabBarPlacement::Right || placement == TabBarPlacement::Bottom;
    look.rows = appearance.multiline;
    look.allRows = appearance.showAllRows;
    look.overContent = appearance.rowExpansion == TabRowExpansion::Overlay;
    look.wheelOpens = appearance.wheelExpandRows;
    look.pinnedApart = appearance.stickyTabsOnSeparateRow;
    look.plus = appearance.showNewTabButton;
    look.panel = pinned;
    look.strong = this->window() && this->window()->isActive() && window && window->activeGroup == record.id;
    look.folded = record.tabStripIconsOnly;
    look.leastWidth = appearance.minimumTabWidth;
    look.greatestPinnedWidth = appearance.maximumStickyTabWidth;
    look.columnWidth = record.tabStripWidth ? record.tabStripWidth : appearance.verticalTabWidth;
    if (appearance.showGroupNames) look.name = record.name;
    look.ground = theme.headerBackground;
    look.surface = theme.surface;
    view.setLook(look);
    syncTabs(record.id);
    view.setPage(page(record.activeTab));
}

void DockSurfaceItem::sync()
{
    const auto* record = manager_.model().window(window_);
    if (!record) return;
    const auto& model = manager_.model();
    central_ = record->central;
    for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom}) {
        pinned_[size_t(edge)].tree = model.pinnedLayout(window_, edge);
        pinned_[size_t(edge)].dragged.reset();
    }
    // In group or pane fullscreen only that group shows, a sidebar one included; zen hides every strip.
    const auto state = manager_.windowViewState(window_);
    const auto* focused = model.group(state.group);
    focusGroup_ = (state.mode == ViewMode::GroupFullscreen || state.mode == ViewMode::PaneFullscreen)
        && focused && focused->windowId == window_ ? focused->id : GroupId{};
    if (!focusGroup_.isNull()) closePeek();
    const bool centralStrips = state.effective.tabBars && !manager_.singleTabHidesTabBar(window_);
    QHash<QUuid, QPointer<QQuickItem>> leaves;
    QHash<QUuid, QSize> minima;
    for (const auto& group : model.groups()) {
        if (group.windowId != window_) continue;
        if (focusGroup_.isNull() ? group.location == GroupLocation::AutoHide : group.id != focusGroup_) continue;
        auto* view = ensureGroup(group.id);
        syncGroup(*view, group, !state.zen && (group.location != GroupLocation::Central || centralStrips));
        if (released_) return;
        leaves.insert(group.id, view);
    }
    // A bar alone in the window takes the place of its title, and one beside
    // the page needs no frame around that.
    auto* alone = leaves.size() == 1 ? groups_.value(leaves.cbegin().key()).data() : nullptr;
    titleTaken_ = titlePlace_ && alone && alone->look().shown && !alone->look().upright && !alone->look().atEnd;
    margin_ = alone && (alone->look().upright || !alone->look().shown) ? 0 : uiPixels(groupMargin);
    for (auto it = leaves.cbegin(); it != leaves.cend(); ++it) {
        auto* view = groups_.value(it.key()).data();
        view->setTitlePlace(titleTaken_ ? titlePlace_.data() : nullptr);
        view->setMargins(QMargins(margin_, titleTaken_ ? 0 : margin_, margin_, margin_));
        const auto* page = pages_.value(model.group(it.key())->activeTab).data();
        minima.insert(it.key(), view->minimumSize(page ? page->minimumSize() : QSize{}));
    }
    for (const auto id : groups_.keys())
        if (!leaves.contains(id)) releaseGroup(id);
    syncRails();
    // A panel closes when its tab leaves this window's sidebar.
    if (peek_) {
        const auto* group = model.group(model.groupForTab(peekTab_));
        if (!group || group->id != peekGroup_ || group->windowId != window_ || group->location != GroupLocation::AutoHide) closePeek();
        else {
            peek_->setTitle(model.tab(peekTab_)->title, QGuiApplication::font());
            if (auto* page = pages_.value(peekTab_).data()) page->sync();
            if (released_) return;
        }
    }
    // Pages of tabs that left this window or closed release their content.
    for (auto it = pages_.begin(); it != pages_.end();) {
        const auto* group = manager_.model().group(manager_.model().groupForTab(it.key()));
        if (group && group->windowId == window_) { ++it; continue; }
        if (it.value()) it.value()->deleteLater();
        it = pages_.erase(it);
    }
    center_->setLeaves(leaves, minima);
    layoutCenter();
}

void DockSurfaceItem::release()
{
    released_ = true;
    for (const auto& page : std::as_const(pages_)) if (page) page->release();
}

QRect DockSurfaceItem::globalRect() const { return QRect(mapToGlobal(QPointF()).toPoint(), size().toSize()); }

QHash<GroupId, QRect> DockSurfaceItem::groupRects() const
{
    QHash<GroupId, QRect> result;
    for (auto it = groups_.cbegin(); it != groups_.cend(); ++it)
        if (it.value() && it.value()->isVisible())
            result.insert(it.key(), QRect(it.value()->mapToGlobal(QPointF()).toPoint(), it.value()->size().toSize()));
    return result;
}

QRect DockSurfaceItem::groupContentRect(GroupId group) const
{
    const auto view = groups_.value(group);
    return view ? view->pageRectGlobal() : QRect{};
}

QRect DockSurfaceItem::centralRectGlobal() const
{
    return QRect(center_->mapToGlobal(QPointF()).toPoint(), center_->size().toSize());
}

QHash<GroupId, QRect> DockSurfaceItem::tabBarRects() const
{
    QHash<GroupId, QRect> result;
    for (auto it = groups_.cbegin(); it != groups_.cend(); ++it)
        if (it.value() && it.value()->isVisible())
            if (const auto bar = it.value()->barRectGlobal(); !bar.isEmpty()) {
                // What is in it already does not fall out at once.
                const int hold = it.key() == guestGroup_ ? uiPixels(15) : 0;
                result.insert(it.key(), bar.adjusted(-hold, -hold, hold, hold));
            }
    return result;
}

QVector<DockStrip> DockSurfaceItem::dockStrips() const
{
    QVector<DockStrip> result;
    for (const auto& view : groups_)
        if (view && view->isVisible())
            if (const auto bar = view->barRectGlobal(); !bar.isEmpty()) {
                const auto& look = view->look();
                result.append({bar, look.upright ? look.atEnd ? Edge::Right : Edge::Left : look.atEnd ? Edge::Bottom : Edge::Top});
            }
    return result;
}

QHash<Edge, QRect> DockSurfaceItem::edgeBarRects() const
{
    QHash<Edge, QRect> result;
    for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom})
        if (const auto& rail = rails_[size_t(edge)]; rail && rail->isVisible())
            result.insert(edge, QRect(rail->mapToGlobal(QPointF()).toPoint(), rail->size().toSize()));
    return result;
}

// Inserting among a rail's buttons comes with the sidebar drag; until then a
// drop on a rail appends to it and the whole rail is the preview.
int DockSurfaceItem::edgeTabInsertionIndex(Edge edge, QPoint global, QRect carriedGlobal) const
{
    const auto& rail = rails_[size_t(edge)];
    return rail && rail->isVisible() ? rail->insertionIndex(global, carriedGlobal) : -1;
}

// The rail's gap once the drag has opened it, the whole rail before that.
QRect DockSurfaceItem::edgeTabInsertionRect(Edge edge, int) const
{
    const auto gap = railInsertionRectGlobal(edge);
    return gap.isEmpty() ? edgeBarRects().value(edge) : gap;
}

void DockSurfaceItem::showGuest(GroupId group, const TabRow& guest, QPoint global)
{
    if (guestGroup_ != group)
        if (const auto previous = groups_.value(std::exchange(guestGroup_, group))) previous->dismissGuest();
    if (const auto view = groups_.value(group)) view->carryGuest(guest, global);
}

TabSpot DockSurfaceItem::dropGuest(QUuid now)
{
    const auto view = groups_.value(std::exchange(guestGroup_, {}));
    Q_ASSERT(view);
    return view->dropGuest(now);
}

int DockSurfaceItem::indexOf(GroupId id, const TabSpot& spot, const QVector<TabId>& moving) const
{
    const auto& model = manager_.model();
    const auto& group = *model.group(id);
    int index = 0;
    for (const auto tab : group.tabs) {
        if (tab == spot.before || (!spot.before.isNull() && model.tab(tab)->folder == spot.before)) return index;
        if (!moving.contains(tab)) ++index;
    }
    return index;
}

void DockSurfaceItem::showGuides(const DropTarget& target, int count, bool whole) { guides_->setTarget(target, count, whole); }
void DockSurfaceItem::clearGuides() { guides_->clear(); }

QImage DockSurfaceItem::activeContentPicture() const
{
    const auto* window = manager_.model().window(window_);
    const auto view = window ? groups_.value(window->activeGroup) : QPointer<GroupItem>{};
    return view ? view->pagePicture() : QImage{};
}

void DockSurfaceItem::takeActiveContentPicture(std::function<void(QImage)> taken) const
{
    const auto* window = manager_.model().window(window_);
    if (const auto view = window ? groups_.value(window->activeGroup) : QPointer<GroupItem>{}) view->takePagePicture(std::move(taken));
}

void DockSurfaceItem::showContentPreview(GroupId group, const QImage& picture)
{
    if (previewGroup_ != group)
        if (const auto previous = groups_.value(std::exchange(previewGroup_, group))) previous->setPagePreview({});
    if (const auto view = groups_.value(group)) view->setPagePreview(picture);
}

void DockSurfaceItem::showRailInsertion(std::optional<Edge> edge, int index, int extent)
{
    if (railInsertion_ != edge)
        if (const auto previous = std::exchange(railInsertion_, edge))
            if (const auto& rail = rails_[size_t(*previous)]) rail->setInsertionPreview(-1, 0);
    if (edge) if (const auto& rail = rails_[size_t(*edge)]) rail->setInsertionPreview(index, extent);
}

// The buttons the tabs would get there, with the number the next button
// would show.
int DockSurfaceItem::railExtent(Edge edge, const QVector<TabId>& tabs) const
{
    const auto appearance = manager_.tabAppearance();
    const auto& rail = rails_[size_t(edge)];
    int number = rail ? int(rail->buttons().size()) : 0;
    int extent = 0;
    for (const auto tab : tabs) if (const auto* record = manager_.model().tab(tab)) {
        ++number;
        extent += RailButtonItem::extent(record->title, appearance.showSidebarIcons && manager_.tabOptions(tab).showIcon,
            appearance.showSidebarNumbers ? number : 0, manager_.interfaceTheme().metrics.edgeThickness,
            appearance.clipSidebarTitles, appearance.maximumSidebarTitleWidth);
    }
    return extent;
}

// The carrier over a rail, painted by the target: the buttons the tabs would get
// there, numbered as railExtent() measures them, the first one centered on
// the pointer.
void DockSurfaceItem::showRailCarrier(std::optional<Edge> edge, const QVector<TabId>& tabs, QPoint global)
{
    if (!edge || tabs.isEmpty()) {
        delete railCarrier_.data();
        railCarrierEdge_.reset(); railCarrierTabs_.clear();
        return;
    }
    const bool vertical = *edge == Edge::Left || *edge == Edge::Right;
    if (!railCarrier_ || railCarrierEdge_ != edge || railCarrierTabs_ != tabs) {
        delete railCarrier_.data();
        railCarrier_ = new QQuickItem(this);
        railCarrier_->setZ(15);
        railCarrierEdge_ = edge; railCarrierTabs_ = tabs;
        const auto theme = manager_.interfaceTheme();
        const auto& rail = rails_[size_t(*edge)];
        int ordinal = rail ? int(rail->buttons().size()) : 0;
        qreal along = 0;
        QSizeF size;
        for (const auto tab : tabs) if (const auto* record = manager_.model().tab(tab)) {
            auto* button = new RailButtonItem(theme, tab, record->title, vertical, theme.metrics.edgeThickness, railCarrier_);
            button->setAcceptedMouseButtons(Qt::NoButton);
            button->setAcceptHoverEvents(false);
            configureRailButton(*button, ++ordinal);
            button->setChecked(true);
            const QSizeF extent = button->preferredSize();
            button->setSize(extent);
            button->setPosition(vertical ? QPointF(0, along) : QPointF(along, 0));
            along += vertical ? extent.height() : extent.width();
            size = vertical ? QSizeF(std::max(size.width(), extent.width()), along)
                            : QSizeF(along, std::max(size.height(), extent.height()));
        }
        railCarrier_->setSize(size);
    }
    const auto buttons = railCarrier_->childItems();
    const auto anchor = buttons.isEmpty() ? QPointF() : buttons.first()->boundingRect().center() + buttons.first()->position();
    railCarrier_->setPosition(mapFromGlobal(QPointF(global)) - anchor);
}

QRect DockSurfaceItem::railInsertionRectGlobal(Edge edge) const
{
    const auto& rail = rails_[size_t(edge)];
    return rail ? rail->insertionPreviewRect() : QRect{};
}

void DockSurfaceItem::clearDragPresentation()
{
    showGuest({}, {}, {});
    showContentPreview({}, {});
    showRailInsertion({}, -1, 0);
    showRailCarrier({}, {}, {});
    for (const auto& rail : rails_) if (rail) rail->setDraggedTab({});
    clearGuides();
}

void DockSurfaceItem::setDragHover(QPoint global)
{
    for (const auto& rail : rails_) if (rail) rail->setDragHover(global);
}

bool DockSurfaceItem::nameInPlace(QUuid item)
{
    const auto& model = manager_.model();
    // Of a pinned tab there may be only the symbol.
    if (model.isTabSticky(item)) return false;
    const auto group = model.folder(item) ? model.groupForFolder(item) : model.groupForTab(item);
    const auto view = groups_.value(group);
    if (!view || !view->isVisible()) return false;
    syncTabs(group); // It may be a new one.
    return view->startNaming(item);
}

bool DockSurfaceItem::scrollStripAt(QPoint global, QPoint delta, bool smooth)
{
    for (const auto& view : groups_)
        if (view && view->isVisible() && view->scrollBar(global, -(delta.y() ? delta.y() : delta.x()), smooth)) return true;
    for (const auto& rail : rails_)
        if (rail && rail->isVisible() && rail->viewportRectGlobal().contains(global)) {
            rail->scrollByWheel(delta, smooth);
            return true;
        }
    return false;
}

GroupItem* DockSurfaceItem::group(GroupId id) const { return groups_.value(id); }
RailItem* DockSurfaceItem::rail(Edge edge) const { return rails_[size_t(edge)]; }
PeekItem* DockSurfaceItem::peek() const { return peek_; }

QRect DockSurfaceItem::groupRect(GroupId id) const { return center_->leafRect(id).translated(center_->position().toPoint()); }

QSize DockSurfaceItem::minimumSize() const
{
    const auto thickness = [this](Edge edge) {
        const auto& rail = rails_[size_t(edge)];
        return rail && rail->isVisible() ? rail->thickness() : 0;
    };
    return center_->minimumSize() + QSize(2 * margin_ + thickness(Edge::Left) + thickness(Edge::Right),
                                          2 * margin_ + thickness(Edge::Top) + thickness(Edge::Bottom));
}

} // namespace window_system::quick
