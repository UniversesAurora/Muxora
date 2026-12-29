// SPDX-License-Identifier: MIT
#include "dock_surface_item.hpp"
#include "content_host.hpp"
#include "dock_guide_item.hpp"
#include "edge_bar_item.hpp"
#include "group_item.hpp"
#include "peek_item.hpp"
#include "popup_menu.hpp"
#include "qml_scene_component.hpp"
#include "text_edit_menu.hpp"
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
#include <QScopedValueRollback>

namespace window_system::quick {
namespace {

constexpr std::array allEdges{Edge::Left, Edge::Right, Edge::Top, Edge::Bottom};
constexpr int peekGap = 8; // between a panel and the bar it came out of
constexpr int peekMargin = 4; // and the ends of the side
constexpr QSize leastPeek(140, 100);

} // namespace

DockSurfaceItem::DockSurfaceItem(WindowManager& manager, ContentHost& host, ContentBars& bars, WindowId window, QQuickItem* parent)
    : QQuickItem(parent), manager_(manager), host_(host), bars_(bars), window_(window),
      center_(new SplitTreeItem(this)), guides_(new DockGuideItem(this)), overlay_(new QQuickItem(parent))
{
    overlay_->setParent(this);
    overlay_->setZ(2);
    for (const auto edge : allEdges) {
        auto* bar = edges_[size_t(edge)] = new EdgeBarItem(edge, this);
        connectBar(*bar, [this, bar](TabBarOwner::Ask what, QUuid tab, QRect where) { answer(*bar, what, tab, where); },
            [this, edge](QUuid tab, const TabSpot& spot) {
                DropTarget here;
                here.toEdgeBar = true;
                here.edge = edge;
                manager_.moveTabToEdgeBar(tab, window_, edge, indexOf(here, spot, {tab}));
                if (!released_) syncEdges();
            });
        connect(bar, &EdgeBarItem::roomChanged, this, [this] { placePeek(false); }, Qt::QueuedConnection); // The bar is still being laid out.
    }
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
    overlay_->setPosition(now.topLeft());
    overlay_->setSize(now.size());
    if (now.size() != previous.size()) layoutCenter();
    if (drag_) drag_->layoutMoved(window());
}

void DockSurfaceItem::layoutCenter()
{
    const QSize area(std::max(0, int(width()) - 2 * margin_), std::max(0, int(height()) - 2 * margin_));
    center_->setTree(composedTree(area));
    center_->setPosition(QPointF(margin_, margin_));
    center_->setSize(area);
    if (released_) return;
    guides_->setSize(size());
    placePeek(true);
}

void DockSurfaceItem::setTheme(const Theme& theme)
{
    divider_ = std::max(1, theme.metrics.groupSplitterWidth);
    center_->setDividerMetrics(divider_, dividerBand);
    layoutCenter();
}

bool DockSurfaceItem::isPutAway(TabId tab) const
{
    const auto* group = manager_.model().group(manager_.model().groupForTab(tab));
    return group && group->windowId == window_ && group->location == GroupLocation::AutoHide;
}

void DockSurfaceItem::syncEdges()
{
    const auto& model = manager_.model();
    const auto appearance = manager_.tabAppearance();
    const bool shown = manager_.sideBarsVisible(window_);
    // Hiding them closes the open panel; one opened by command while they are
    // hidden stays.
    if (edgesShown_ && !shown) leavePeek();
    edgesShown_ = shown;
    for (auto* bar : edges_) {
        QList<TabRow> rows;
        for (const auto id : model.autoHiddenTabs(window_, bar->edge())) {
            const auto& tab = *model.tab(id);
            rows.append({.id = id, .tint = tint(tab.colorId),
                         .title = appearance.showSidebarNumbers ? QStringLiteral("%1  %2").arg(rows.size() + 1).arg(tab.title) : tab.title,
                         .symbol = manager_.tabSymbol(id)});
        }
        bar->show(shown && !rows.isEmpty(), appearance.clipSidebarTitles ? uiPixels(appearance.maximumSidebarTitleWidth) : 0);
        bar->tabs()->show(rows);
        bar->setCurrent(std::ranges::find(rows, peekTab_, &TabRow::id) == rows.end() ? TabId{} : peekTab_);
        if (bar->upright() && bar->shown() && !bar->view())
            createSceneItem(SceneComponent::EdgeCapsule, *overlay_, {{QStringLiteral("owner"), QVariant::fromValue(bar)}});
    }
}

void DockSurfaceItem::answer(EdgeBarItem& bar, TabBarOwner::Ask what, TabId tab, QRect where)
{
    const auto group = manager_.model().groupForTab(tab);
    switch (what) {
    case TabBarOwner::Choose:
        if (peekTab_ == tab) closePeek(); else showPeek(group, tab);
        break;
    case TabBarOwner::DoubleClick: manager_.pinTab(tab, true); break;
    case TabBarOwner::Close:
    case TabBarOwner::CloseByKey:
    case TabBarOwner::MiddleClick: manager_.closeTab(tab); break;
    case TabBarOwner::Menu:
        if (!group.isNull()) showContextMenu(CommandMenuSurface::Tab, group, tab, where.topLeft(), &bar, where);
        break;
    case TabBarOwner::Detach: if (drag_) drag_->beginTab(window_, group, tab, where.topLeft()); break;
    default: break;
    }
}

void DockSurfaceItem::showPeek(GroupId group, TabId tab)
{
    if (!isPutAway(tab)) return;
    if (!peek_) beforePeek_ = manager_.context(window_).tab;
    leavePeek();
    if (released_ || peek_) return; // The host was told, and has opened another one.
    peekGroup_ = group;
    peekTab_ = tab;
    if (folding_ && foldingTab_ == tab) peek_ = std::exchange(folding_, nullptr);
    else {
        auto* panel = new PeekItem(leastPeek, overlay_);
        peek_ = panel;
        const auto answering = [this](auto act) {
            return [this, act](auto... from) {
                ++answering_;
                const auto answered = qScopeGuard([this] { --answering_; });
                act(from...);
            };
        };
        connect(panel, &PeekItem::pinWanted, this, answering([this, tab] { manager_.pinTab(tab, true); }));
        connect(panel, &PeekItem::closeWanted, this, answering([this, tab] { manager_.closeTab(tab); }));
        connect(panel, &PeekItem::menuWanted, this, answering([this, group, tab](QRectF where) {
            const QRect anchor = where.isEmpty() ? QRect() : where.toRect();
            showContextMenu(CommandMenuSurface::Tab, group, tab, where.topLeft().toPoint(), nullptr, anchor);
        }));
        connect(panel, &PeekItem::dragged, this, answering([this, group, tab](QPointF at) {
            if (drag_) drag_->beginTab(window_, group, tab, window()->mapToGlobal(at).toPoint());
        }));
        connect(panel, &PeekItem::resized, this, &DockSurfaceItem::resizePeek);
        connect(panel, &PeekItem::resizeFinished, this, &DockSurfaceItem::endPeekResize);
        connect(panel, &PeekItem::usualSizeWanted, this, [this, tab] {
            peekResize_.reset();
            pulledPeek_.reset();
            const auto* owner = manager_.model().group(peekGroup_);
            if (owner && manager_.resetPeekSize(tab, owner->edge)) placePeek(false);
        });
        connect(panel, &PeekItem::gone, this, [this, panel = QPointer<PeekItem>(panel)] {
            if (folding_ == panel) folding_ = nullptr; // It cannot open again.
            panel->park(); // The host hears of that.
            if (panel) panel->deleteLater();
        });
    }
    peek_->setSize(overlay_->size());
    peek_->setTitle(manager_.model().tab(tab)->title, manager_.tabSymbol(tab));
    peek_->setPage(page(tab));
    // Either tells the host, which may close or delete anything.
    if (released_ || !peek_ || peekTab_ != tab) return;
    if (window()) window()->installEventFilter(this);
    syncEdges();
    placePeek(peek_->way() != PeekItem::Folding);
    peek_->open();
    // Not activateTab(), which asks for the panel once more: that would come
    // after whatever the host does with it on hearing of this.
    if (!released_) manager_.focusPane(tab, manager_.model().tab(tab)->activePane);
}

void DockSurfaceItem::closePeek()
{
    if (!peek_) return;
    const auto* page = peek_->page();
    const bool hadKeys = page && window() && page->isAncestorOf(window()->activeFocusItem());
    leavePeek();
    const auto* before = manager_.model().group(manager_.model().groupForTab(std::exchange(beforePeek_, {})));
    if (hadKeys && !released_ && before && before->windowId == window_ && before->location != GroupLocation::AutoHide)
        manager_.activateTab(before->activeTab);
}

void DockSurfaceItem::leavePeek()
{
    if (!peek_) return;
    const auto panel = std::exchange(peek_, nullptr);
    const auto tab = std::exchange(peekTab_, {});
    peekGroup_ = GroupId();
    peekResize_.reset();
    pulledPeek_.reset();
    if (window()) window()->removeEventFilter(this);
    for (auto* bar : edges_) bar->setCurrent({});
    const auto* group = manager_.model().group(manager_.model().groupForTab(tab));
    if (isPutAway(tab)) {
        folding_ = panel;
        foldingTab_ = tab;
        panel->fold(peekEntry(tab, group->edge));
    } else if (group && group->windowId == window_ && !panel->page()) panel->land(QRectF(groupRect(group->id)));
    else {
        panel->setVisible(false);
        emit panel->gone();
    }
}

// Where it comes out of; of a bar that is not shown the middle of its side.
QRectF DockSurfaceItem::peekEntry(TabId tab, Edge edge) const
{
    if (const auto entry = edges_[size_t(edge)]->entryInScene(tab); !entry.isEmpty()) return overlay_->mapRectFromScene(entry);
    const double size = uiPixels(32);
    QPointF middle(width() / 2, height() / 2);
    if (edge == Edge::Left) middle.setX(0); else if (edge == Edge::Right) middle.setX(width());
    else if (edge == Edge::Top) middle.setY(0); else middle.setY(height());
    return {middle - QPointF(size, size) / 2, QSizeF(size, size)};
}

void DockSurfaceItem::placePeek(bool leaps)
{
    const auto* group = manager_.model().group(peekGroup_);
    if (!peek_ || released_ || !group || !isPutAway(peekTab_)) return;
    const auto edge = group->edge;
    const auto& bar = *edges_[size_t(edge)];
    const auto entry = peekEntry(peekTab_, edge);
    const double gap = uiPixels(peekGap), margin = uiPixels(peekMargin), room = bar.shown() ? bar.room() : 0;
    QRectF place(QPointF(), manager_.peekSize(peekTab_, edge));
    if (pulledPeek_ && pulledSize_ != manager_.peekSizePolicy(peekTab_, edge)) {
        if (peekResize_) {
            peekResize_.reset();
            peek_->cancelResize();
        }
        pulledPeek_.reset();
    }
    const auto within = [](double at, double least, double most) { return std::max(least, std::min(at, most)); };
    QRectF area;
    if (bar.upright()) {
        const double from = room + gap;
        area = {edge == Edge::Left ? from : margin, margin, width() - from - margin, height() - 2 * margin};
        place.setSize(place.size().boundedTo(area.size()).expandedTo(leastPeek));
        place.moveTop(within(entry.y() - uiPixels(6), margin, height() - margin - place.height()));
        place.moveLeft(edge == Edge::Left ? from : width() - from - place.width());
    } else {
        const bool below = overlay_->mapToScene(entry.center()).y() < window()->height() / 2.0;
        const double from = below ? std::max(margin, entry.bottom() + gap) : margin;
        const double to = below ? height() - margin : std::min(height() - margin, entry.top() - gap);
        area = {gap, from, width() - 2 * gap, to - from};
        place.setSize(place.size().boundedTo(area.size()).expandedTo(leastPeek));
        place.moveLeft(within(entry.x() - uiPixels(6), gap, width() - gap - place.width()));
        place.moveTop(below ? from : to - place.height());
    }
    // Names that come out of the bar, or a smaller window, push it aside.
    if (pulledPeek_) {
        place.setSize(pulledPeek_->size().boundedTo(area.size()).expandedTo(leastPeek));
        place.moveLeft(within(pulledPeek_->x(), area.x(), area.right() - place.width()));
        place.moveTop(within(pulledPeek_->y(), area.y(), area.bottom() - place.height()));
    }
    peek_->setSize(overlay_->size());
    peek_->setPlace(entry, place, leaps);
}

void DockSurfaceItem::resizePeek(const QRectF& place)
{
    const auto* group = manager_.model().group(peekGroup_);
    if (!peek_ || !group) return;
    if (!peekResize_) {
        peekResize_ = PeekResize{pulledPeek_, peek_->place()};
        pulledSize_ = manager_.peekSizePolicy(peekTab_, group->edge);
    }
    peekResize_->widthChanged = peekResize_->widthChanged || place.width() != peekResize_->placeBefore.width();
    peekResize_->heightChanged = peekResize_->heightChanged || place.height() != peekResize_->placeBefore.height();
    pulledPeek_ = place;
    placePeek(true);
}

void DockSurfaceItem::endPeekResize(bool commit)
{
    const auto resize = std::exchange(peekResize_, std::nullopt);
    if (!resize) return;
    const auto* group = manager_.model().group(peekGroup_);
    if (!peek_ || !group) return;
    if (!commit) {
        pulledPeek_ = resize->pulledBefore;
        pulledSize_ = manager_.peekSizePolicy(peekTab_, group->edge);
        peek_->cancelResize();
        placePeek(true);
        return;
    }
    // What is not pulled keeps its usual length.
    auto size = manager_.peekSizePolicy(peekTab_, group->edge);
    if (pulledPeek_) {
        if (resize->widthChanged) size.width = qRound(pulledPeek_->width());
        if (resize->heightChanged) size.height = qRound(pulledPeek_->height());
    }
    pulledSize_ = size;
    manager_.setPeekSizePolicy(peekTab_, group->edge, size);
    placePeek(true);
}

bool DockSurfaceItem::takesEscape() const
{
    return (peek_ && !(menu_ && menu_->isOpen())) || dragColumn_.has_value()
        || std::ranges::any_of(groups_, [](const GroupItem* group) { return group && group->rowsOpen(); });
}

bool DockSurfaceItem::closePeekOnEscape()
{
    if (!peek_ || (menu_ && menu_->isOpen())) return false;
    closePeek();
    return true;
}

bool DockSurfaceItem::eventFilter(QObject* watched, QEvent* event)
{
    if (peek_ && watched == window() && !(menu_ && menu_->isOpen())) {
        if (peekResize_) {
            if (event->type() == QEvent::WindowDeactivate) {
                endPeekResize(false);
                return false;
            }
            if ((event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)
                && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape
                && static_cast<QKeyEvent*>(event)->modifiers() == Qt::NoModifier) {
                event->accept();
                if (event->type() == QEvent::KeyPress) endPeekResize(false);
                return true;
            }
        }
        if (event->type() == QEvent::MouseButtonPress) {
            const auto global = static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
            const bool onBar = std::ranges::any_of(edges_, [&](const auto* bar) { return bar->barRectGlobal().contains(global); });
            if (!onBar && !peek_->place().contains(peek_->mapFromGlobal(QPointF(global)))) closePeek();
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
                               QPoint global, TabBarOwner* bar, QQuickItem* editor)
{
    auto* menu = createMenu(context, bar, editor);
    if (!menu->open(this, global, items)) { delete menu; return nullptr; }
    return menu;
}

PopupMenu* DockSurfaceItem::showMenu(const QVector<MenuItemDescription>& items, const CommandContext& context,
                               const QRect& trigger, TabBarOwner* bar, QQuickItem* editor)
{
    auto* menu = createMenu(context, bar, editor);
    if (!menu->open(this, trigger, items)) { delete menu; return nullptr; }
    return menu;
}

PopupMenu* DockSurfaceItem::createMenu(const CommandContext& context, TabBarOwner* bar, QQuickItem* editor)
{
    // The end of the one before must not fold up the bar of the new one.
    delete menu_.data();
    tabListGroup_ = GroupId();
    auto* menu = new PopupMenu(this);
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
    connect(menu, &PopupMenu::triggered, menu, [this, owner, context, tabAction, edit, menu = QPointer<PopupMenu>(menu)](const MenuItemDescription& item) {
        if (!owner) return;
        if (item.kind == MenuItemDescription::Kind::TextEdit) {
            if (edit && edit->window() == window() && host_.paneForItem(edit) == context.pane)
                executeTextEditAction(edit, item.commandId);
            return;
        }
        if (item.kind == MenuItemDescription::Kind::Tab) { tabAction(item, {}); return; }
        auto captured = context;
        for (auto it = item.arguments.cbegin(); it != item.arguments.cend(); ++it) captured.args.insert(it.key(), it.value());
        const QScopedValueRollback anchorGuard(commandAnchor_, menu ? menu->lastActivatedRect() : QRectF());
        owner->executeInContext(item.commandId, captured);
    });
    return menu;
}

void DockSurfaceItem::showContextMenu(CommandMenuSurface surface, GroupId group, TabId tab,
                                      QPoint global, TabBarOwner* bar, QRect anchor)
{
    const auto* record = manager_.model().group(group);
    if (!record || record->windowId != window_ || (!tab.isNull() && !record->tabs.contains(tab))) return;
    auto captured = manager_.context(window_);
    captured.group = group; captured.tab = tab.isNull() ? record->activeTab : tab;
    const auto* target = manager_.model().tab(captured.tab);
    captured.pane = target ? target->activePane : PaneId{};
    showContextMenu(surface, captured, global, bar, nullptr, anchor);
}

void DockSurfaceItem::showContextMenu(CommandMenuSurface surface, const CommandContext& captured,
                                      QPoint global, TabBarOwner* shownIn, QQuickItem* source, QRect anchor)
{
    Q_ASSERT(captured.window == window_);
    const QPointer<DockSurfaceItem> self(this);
    const QPointer<TabBarOwner> bar(shownIn);
    const QPointer<WindowManager> owner(&manager_);
    const QPointer<QQuickItem> editor(surface == CommandMenuSurface::Pane ? textEditorFor(source) : nullptr);
    const auto valid = [owner, captured] {
        if (!owner || !owner->model().window(captured.window)) return false;
        const auto* group = owner->model().group(captured.group);
        return captured.group.isNull() || (group && group->windowId == captured.window
            && (captured.tab.isNull() || group->tabs.contains(captured.tab)));
    };
    const auto describe = [this, owner, captured, surface, editor, valid] {
        if (!valid()) return QVector<MenuItemDescription>{};
        QVector<MenuItemDescription> items;
        if (surface != CommandMenuSurface::Tab && surface != CommandMenuSurface::Group)
            items = describeTextEditMenu(editor);
        if (!owner) return QVector<MenuItemDescription>{};
        auto commands = describeContextMenu(surface, owner, captured);
        if (!valid()) return QVector<MenuItemDescription>{};
        if (!items.isEmpty() && !commands.isEmpty()) {
            MenuItemDescription separator; separator.kind = MenuItemDescription::Kind::Separator;
            items.append(std::move(separator));
        }
        items += commands;
        const auto* group = owner->model().group(captured.group);
        const bool showPresentation = surface == CommandMenuSurface::Group
            || (surface == CommandMenuSurface::Tab && group && group->location == GroupLocation::AutoHide);
        if (showPresentation) {
            auto presentation = describeTabPresentationMenu(owner, captured);
            if (!owner) return QVector<MenuItemDescription>{};
            if (!items.isEmpty() && !presentation.isEmpty()) {
                MenuItemDescription separator; separator.kind = MenuItemDescription::Kind::Separator;
                items.append(std::move(separator));
            }
            items += presentation;
        }
        if (surface == CommandMenuSurface::Tab && group && group->location == GroupLocation::AutoHide && stripItems)
            items += stripItems(group->edge);
        return items;
    };
    const auto items = describe();
    if (!self || !owner || !valid()) return;
    auto* menu = !anchor.isEmpty()
        ? showMenu(items, captured, anchor, bar, editor)
        : showMenu(items, captured, global, bar, editor);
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

void DockSurfaceItem::connectBar(TabBarOwner& bar, std::function<void(TabBarOwner::Ask, QUuid, QRect)> answer,
                                 std::function<void(QUuid, const TabSpot&)> drop)
{
    connect(&bar, &TabBarOwner::asked, this, [this, answer = std::move(answer)](TabBarOwner::Ask what, QUuid item, QRect where) {
        ++answering_;
        const auto answered = qScopeGuard([this] { --answering_; });
        answer(what, item, where);
    });
    connect(&bar, &TabBarOwner::dropped, this, [this, drop = std::move(drop)](QUuid item, const TabSpot& spot) {
        ++answering_;
        const auto answered = qScopeGuard([this] { --answering_; });
        drop(item, spot);
    });
}

GroupItem* DockSurfaceItem::ensureGroup(GroupId id)
{
    if (auto existing = groups_.value(id)) return existing;
    auto* view = new GroupItem(center_);
    groups_.insert(id, view);
    connectBar(*view, [this, id](TabBarOwner::Ask what, QUuid item, QRect where) { answer(id, what, item, where); },
        [this, id](QUuid item, const TabSpot& spot) {
            DropTarget here;
            here.group = id;
            if (manager_.model().folder(item))
                manager_.moveTabFolderToGroup(item, id, indexOf(here, spot, manager_.model().folderTabs(item)));
            else manager_.moveTab(item, id, Placement::Center, indexOf(here, spot, {item}), spot.pinned, spot.folder);
            // It glides from the pointer to its place, not back first.
            if (!released_) syncTabs(id);
        });
    // Its tabs are laid out later than the sync that shows them.
    connect(view, &GroupItem::minimumChanged, &host_, &ContentHost::minimumChanged);
    connect(view, &GroupItem::kindChosen, this, [this, id](const QString& kind) { manager_.requestNewTab(window_, id, kind); });
    const auto keepKinds = [this, view, id] { if (view->busy() && !view->kinds().isEmpty()) offerKinds(*view, id); };
    connect(view, &GroupItem::busyChanged, this, [this, view] { if (!view->busy()) emit kindsClosed(); });
    connect(&manager_, &WindowManager::commandsChanged, view, keepKinds);
    connect(&manager_, &WindowManager::layoutChanged, view, keepKinds);
    connect(view, &GroupItem::named, this, [this](QUuid item, const QString& name) {
        if (const auto* folder = manager_.model().folder(item)) {
            auto changed = *folder;
            changed.name = name;
            manager_.updateTabFolder(changed);
        } else manager_.renameTab(item, name);
    });
    connect(view, &GroupItem::columnDragStarted, this, [this, id] {
        if (const auto* record = manager_.model().group(id))
            dragColumn_ = ColumnDrag{id, record->tabStripWidth, record->tabStripIconsOnly};
    });
    connect(view, &GroupItem::columnDragEnded, this, [this, id](bool commit) {
        if (!dragColumn_ || dragColumn_->group != id) return;
        const ColumnDrag saved = *std::exchange(dragColumn_, std::nullopt);
        if (!commit) manager_.setGroupTabStrip(id, saved.width, saved.folded);
    });
    connect(view, &GroupItem::columnChanged, this, [this, id](int width, bool folded, bool restoreWidth) {
        const int chosen = restoreWidth && dragColumn_ && dragColumn_->group == id
            ? dragColumn_->width : width;
        manager_.setGroupTabStrip(id, chosen, folded);
    });
    connect(view, &GroupItem::columnFoldedChanged, this, [this, id](bool folded) {
        if (const auto* record = manager_.model().group(id)) manager_.setGroupTabStrip(id, record->tabStripWidth, folded);
    });
    return view;
}

void DockSurfaceItem::answer(GroupId group, TabBarOwner::Ask what, QUuid item, QRect where)
{
    const auto& model = manager_.model();
    const auto* record = model.group(group);
    if (!record) return; // Until the next sync.
    const auto* folder = model.folder(item);
    switch (what) {
    case TabBarOwner::Choose: manager_.activateTab(item); break;
    case TabBarOwner::MiddleClick:
        if (model.isTabSticky(item) && guardsMiddleClick(manager_.tabAppearance().preventStickyClose)) break;
        [[fallthrough]];
    case TabBarOwner::Close: manager_.closeTab(item); break;
    case TabBarOwner::CloseByKey:
        if (!keepStickyTabOnKeyboardClose(manager_, item)) manager_.closeTab(item);
        break;
    case TabBarOwner::Unpin: manager_.setTabSticky(item, false); break;
    case TabBarOwner::FoldFolder:
        if (folder) {
            auto changed = *folder;
            changed.collapsed = !changed.collapsed;
            manager_.updateTabFolder(changed);
        }
        break;
    case TabBarOwner::NewInFolder: manager_.requestNewTab(window_, group, {}, item); break;
    case TabBarOwner::Menu:
        if (folder) {
            const auto tabs = model.folderTabs(item);
            showContextMenu(CommandMenuSurface::TabFolder, group, tabs.contains(record->activeTab) ? record->activeTab : tabs.value(0),
                            where.topLeft(), groups_.value(group), where);
        } else showContextMenu(item.isNull() ? CommandMenuSurface::Group : CommandMenuSurface::Tab, group, item, where.topLeft(), groups_.value(group), where);
        break;
    case TabBarOwner::NewTab: manager_.requestNewTab(window_, group); break;
    case TabBarOwner::Kinds: offerKinds(*groups_.value(group), group); break;
    case TabBarOwner::TabList: showTabList(group, where); break;
    case TabBarOwner::UnpinCurrent: manager_.pinTab(record->activeTab, false); break;
    case TabBarOwner::UnpinAll: manager_.pinEdge(window_, record->edge, false); break;
    case TabBarOwner::Detach:
        if (!drag_) break;
        if (folder) drag_->beginFolder(window_, group, item, where.topLeft());
        else drag_->beginTab(window_, group, item, where.topLeft());
        break;
    case TabBarOwner::DoubleClick: break; // Only the snug ones ask that.
    }
}

void DockSurfaceItem::offerKinds(GroupItem& view, GroupId group)
{
    QVariantList kinds;
    const QPointer<GroupItem> alive(&view);
    for (const auto& item : describeTabCreationMenu(&manager_, window_, group))
        kinds.append(QVariantMap{{"id", item.commandId}, {"title", item.action.title}, {"icon", item.iconName},
                                 {"enabled", item.action.enabled},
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
        rows.append({.id = tab.id, .pinned = index < record.stickyTabs, .folder = tab.folder, .tint = tint(tab.colorId),
                     .title = numbered ? QStringLiteral("%1  %2").arg(index + 1).arg(tab.title) : tab.title,
                     .symbol = manager_.tabSymbol(tab.id)});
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
    look.plain = !(pinned ? appearance.showSidebarIcons : appearance.showIcons);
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
    if (!focusGroup_.isNull()) leavePeek();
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
    // A bar alone in the window is one of the strips around the content.
    auto* alone = leaves.size() == 1 ? groups_.value(leaves.cbegin().key()).data() : nullptr;
    titleTaken_ = titlePlace_ && alone && alone->look().shown && !alone->look().upright;
    margin_ = alone && !alone->look().shown && !state.effective.toolbars ? 0 : uiPixels(groupMargin);
    for (auto it = leaves.cbegin(); it != leaves.cend(); ++it) {
        auto* view = groups_.value(it.key()).data();
        view->setTitlePlace(titleTaken_ ? titlePlace_.data() : nullptr);
        view->setMargins(QMargins(margin_, margin_, margin_, margin_));
        const auto* page = pages_.value(model.group(it.key())->activeTab).data();
        const QSize pageMinimum = page ? page->minimumSize() : QSize{};
        view->setPageMinimum(pageMinimum);
        minima.insert(it.key(), view->minimumSize(pageMinimum));
    }
    for (const auto id : groups_.keys())
        if (!leaves.contains(id)) releaseGroup(id);
    syncEdges();
    // Pages of tabs that left this window or closed release their content.
    for (auto it = pages_.begin(); it != pages_.end();) {
        const auto* group = manager_.model().group(manager_.model().groupForTab(it.key()));
        if (group && group->windowId == window_) { ++it; continue; }
        if (it.value()) it.value()->deleteLater();
        it = pages_.erase(it);
    }
    center_->setLeaves(leaves, minima);
    layoutCenter();
    if (!peek_ || released_) return;
    // A panel closes when its tab is not put away any more, or elsewhere.
    if (!isPutAway(peekTab_) || model.groupForTab(peekTab_) != peekGroup_) return leavePeek();
    peek_->setTitle(model.tab(peekTab_)->title, manager_.tabSymbol(peekTab_));
    if (auto* page = pages_.value(peekTab_).data()) page->sync();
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
                const int hold = it.value() == guestBar_ ? uiPixels(15) : 0;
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
    for (const auto* bar : edges_)
        if (const auto rect = bar->barRectGlobal(); !rect.isEmpty()) {
            const int hold = bar == guestBar_ ? uiPixels(15) : 0;
            result.insert(bar->edge(), rect.adjusted(-hold, -hold, hold, hold));
        }
    return result;
}

TabBarOwner* DockSurfaceItem::barOf(const DropTarget& target) const
{
    if (!target.accepted) return nullptr;
    return target.toEdgeBar ? edges_[size_t(target.edge)] : target.toTabBar ? static_cast<TabBarOwner*>(groups_.value(target.group)) : nullptr;
}

void DockSurfaceItem::showGuest(TabBarOwner* bar, const TabRow& guest, QPoint global)
{
    if (guestBar_ != bar)
        if (const auto previous = std::exchange(guestBar_, bar)) previous->dismissGuest();
    if (!bar) return;
    bar->carryGuest(guest, global);
}

TabSpot DockSurfaceItem::dropGuest(QUuid now)
{
    const auto bar = std::exchange(guestBar_, nullptr);
    Q_ASSERT(bar);
    return bar->dropGuest(now);
}

void DockSurfaceItem::syncBar(const DropTarget& target)
{
    if (target.toEdgeBar) syncEdges();
    else syncTabs(target.group);
}

int DockSurfaceItem::indexOf(const DropTarget& target, const TabSpot& spot, const QVector<TabId>& moving) const
{
    const auto& model = manager_.model();
    const auto tabs = target.toEdgeBar ? model.autoHiddenTabs(window_, target.edge) : model.group(target.group)->tabs;
    int index = 0;
    for (const auto tab : tabs) {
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

void DockSurfaceItem::clearDragPresentation()
{
    showGuest(nullptr, {}, {});
    showContentPreview({}, {});
    clearGuides();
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
    const int along = std::abs(delta.y()) >= std::abs(delta.x()) ? delta.y() : delta.x();
    if (along == 0) return false;
    for (const auto& view : groups_)
        if (view && view->isVisible() && view->scrollBar(global, -along, smooth)) return true;
    for (auto* bar : edges_)
        if (bar->scrollBar(global, -along, smooth)) return true;
    return false;
}

GroupItem* DockSurfaceItem::group(GroupId id) const { return groups_.value(id); }
PeekItem* DockSurfaceItem::peek() const { return peek_; }

QRect DockSurfaceItem::groupRect(GroupId id) const { return center_->leafRect(id).translated(center_->position().toPoint()); }

QSize DockSurfaceItem::minimumSize() const { return center_->minimumSize() + QSize(2 * margin_, 2 * margin_); }

} // namespace window_system::quick
