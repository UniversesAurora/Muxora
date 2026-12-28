#include "layout_model_p.hpp"

#include <window_system/tab_strip_limits.hpp>

#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <utility>

namespace window_system {
namespace {

LayoutTree replaceRatio(LayoutTree tree, QUuid nodeId, double ratio, bool& found)
{
    if (!tree) return {};
    if (tree->id == nodeId && !tree->isLeaf()) {
        auto node = *tree;
        node.ratio = ratio;
        found = true;
        return std::make_shared<LayoutNode>(std::move(node));
    }
    if (tree->isLeaf()) return tree;
    auto first = replaceRatio(tree->first, nodeId, ratio, found);
    auto second = replaceRatio(tree->second, nodeId, ratio, found);
    if (first == tree->first && second == tree->second) return tree;
    auto node = *tree;
    node.first = std::move(first);
    node.second = std::move(second);
    return std::make_shared<LayoutNode>(std::move(node));
}

void collect(const LayoutTree& tree, QVector<QUuid>& items)
{
    if (!tree) return;
    if (tree->isLeaf()) items.append(tree->itemId);
    else {
        collect(tree->first, items);
        collect(tree->second, items);
    }
}

LayoutTree swapLeafItems(LayoutTree tree, QUuid firstId, QUuid secondId)
{
    if (tree->isLeaf()) {
        if (tree->itemId != firstId && tree->itemId != secondId) return tree;
        auto node = *tree;
        node.itemId = node.itemId == firstId ? secondId : firstId;
        return std::make_shared<LayoutNode>(std::move(node));
    }
    const auto first = swapLeafItems(tree->first, firstId, secondId);
    const auto second = swapLeafItems(tree->second, firstId, secondId);
    if (first == tree->first && second == tree->second) return tree;
    auto node = *tree;
    node.first = first;
    node.second = second;
    return std::make_shared<LayoutNode>(std::move(node));
}

} // namespace

const QHash<WindowId, WindowRecord>& LayoutModel::windows() const noexcept { return windows_; }
const QHash<GroupId, GroupRecord>& LayoutModel::groups() const noexcept { return groups_; }
const QHash<TabId, TabRecord>& LayoutModel::tabs() const noexcept { return tabs_; }
const WindowRecord* LayoutModel::window(WindowId id) const noexcept
{
    const auto iterator = windows_.constFind(id);
    return iterator == windows_.cend() ? nullptr : &iterator.value();
}
const GroupRecord* LayoutModel::group(GroupId id) const noexcept
{
    const auto iterator = groups_.constFind(id);
    return iterator == groups_.cend() ? nullptr : &iterator.value();
}
const TabRecord* LayoutModel::tab(TabId id) const noexcept
{
    const auto iterator = tabs_.constFind(id);
    return iterator == tabs_.cend() ? nullptr : &iterator.value();
}
QVector<WindowId> LayoutModel::windowOrder() const { return windowOrder_; }
quint64 LayoutModel::revision() const noexcept { return revision_; }
quint64 LayoutModel::stateId() const noexcept { return stateId_; }
GroupId LayoutModel::groupForTab(TabId id) const
{
    if (indexValid_) return tabGroup_.value(id);
    for (auto iterator = groups_.cbegin(); iterator != groups_.cend(); ++iterator)
        if (iterator->tabs.contains(id)) return iterator.key();
    return {};
}
WindowId LayoutModel::familyRoot(FamilyId id) const
{
    for (auto windowId : windowOrder_) {
        const auto& record = windows_[windowId];
        if (record.familyId == id && record.kind == WindowKind::Workbench) return windowId;
    }
    return {};
}
bool LayoutModel::isIndependent(WindowId id) const
{
    const auto* record = window(id);
    return record && familyRoot(record->familyId).isNull();
}
LayoutModel LayoutModel::withoutIndependentWindows() const
{
    auto rest = *this;
    for (const auto id : windowOrder_) if (isIndependent(id)) rest.closeWindow(id);
    return rest;
}
QVector<GroupId> LayoutModel::centralGroups(WindowId id) const
{
    QVector<GroupId> result;
    if (const auto* record = window(id)) collect(record->central, result);
    return result;
}
GroupId LayoutModel::groupForNewTab(WindowId id) const
{
    const auto* record = window(id);
    if (!record) return {};
    const auto groups = centralGroups(id);
    return groups.contains(record->recentCentralGroup) ? record->recentCentralGroup : groups.value(0);
}
void LayoutModel::rememberCentralGroup(WindowRecord& record) const
{
    if (const auto* active = group(record.activeGroup); active && active->location == GroupLocation::Central)
        record.recentCentralGroup = active->id;
}
QVector<TabId> LayoutModel::orderedTabs(WindowId id) const
{
    QVector<TabId> result;
    const auto* record = window(id);
    if (!record) return result;
    for (auto groupId : centralGroups(id)) result += groups_[groupId].tabs;
    for (auto edge : {Edge::Top, Edge::Right, Edge::Bottom, Edge::Left})
        for (auto location : {GroupLocation::Pinned, GroupLocation::AutoHide})
            for (auto groupId : record->edgeGroups) {
                const auto& groupRecord = groups_[groupId];
                if (groupRecord.edge == edge && groupRecord.location == location)
                    result += groupRecord.tabs;
            }
    return result;
}
QVector<PaneId> LayoutModel::panes(TabId id) const
{
    QVector<PaneId> result;
    if (const auto* record = tab(id)) collect(record->panes, result);
    return result;
}
TabId LayoutModel::tabForPane(PaneId id) const
{
    if (id.isNull()) return {};
    if (indexValid_) return paneTab_.value(id);
    for (auto it = tabs_.cbegin(); it != tabs_.cend(); ++it)
        if (findLeaf(it.value().panes, id)) return it.key();
    return {};
}
std::optional<LayoutModel::NodeOwner> LayoutModel::ownerOfNode(QUuid node) const
{
    if (!indexValid_) {
        // Only a default-constructed model or a test-invalidated copy lacks
        // the index; scan instead of answering from stale lookups.
        QHash<TabId, GroupId> tabGroup;
        QHash<PaneId, TabId> paneTab;
        QHash<QUuid, NodeOwner> nodeOwner;
        scanIndex(tabGroup, paneTab, nodeOwner);
        const auto scanned = nodeOwner.constFind(node);
        if (scanned == nodeOwner.cend()) return std::nullopt;
        return scanned.value();
    }
    const auto iterator = nodeOwner_.constFind(node);
    if (iterator == nodeOwner_.cend()) return std::nullopt;
    return iterator.value();
}
bool LayoutModel::familyHasTabs(FamilyId id) const
{
    for (const auto& record : windows_)
        if (record.familyId == id && !orderedTabs(record.id).isEmpty()) return true;
    return false;
}

void LayoutModel::scanIndex(QHash<TabId, GroupId>& tabGroup, QHash<PaneId, TabId>& paneTab,
                            QHash<QUuid, NodeOwner>& nodeOwner) const
{
    tabGroup.clear();
    paneTab.clear();
    nodeOwner.clear();
    tabGroup.reserve(tabs_.size());
    paneTab.reserve(tabs_.size());
    for (auto iterator = groups_.cbegin(); iterator != groups_.cend(); ++iterator)
        for (const auto tabId : iterator->tabs) tabGroup.insert(tabId, iterator.key());
    const std::function<void(const LayoutTree&, const NodeOwner&)> splits = [&](const LayoutTree& tree,
                                                                                 const NodeOwner& owner) {
        if (!tree || tree->isLeaf()) return;
        nodeOwner.insert(tree->id, owner);
        splits(tree->first, owner);
        splits(tree->second, owner);
    };
    QVector<PaneId> panes;
    for (auto iterator = tabs_.cbegin(); iterator != tabs_.cend(); ++iterator) {
        panes.clear();
        collect(iterator->panes, panes);
        for (const auto pane : std::as_const(panes)) paneTab.insert(pane, iterator.key());
        splits(iterator->panes, {NodeOwner::Kind::Tab, iterator.key()});
    }
    for (auto iterator = windows_.cbegin(); iterator != windows_.cend(); ++iterator) {
        splits(iterator->central, {NodeOwner::Kind::Central, iterator.key()});
        for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom})
            splits(iterator->pinnedLayouts[size_t(edge)], {NodeOwner::Kind::Pinned, iterator.key(), edge});
    }
}
void LayoutModel::rebuildIndex()
{
    scanIndex(tabGroup_, paneTab_, nodeOwner_);
    indexValid_ = true;
}

OperationResult LayoutModel::transact(const std::function<OperationResult(LayoutModel&)>& operation)
{
    LayoutModel candidate = *this;
    // Operations edit the candidate's records directly; lookups scan until
    // the committed state rebuilds the index below.
    candidate.indexValid_ = false;
    auto result = operation(candidate);
    if (!result) return result;
    // Put-away panels have no sticky run, whichever operation put the group
    // away.
    for (auto& group : candidate.groups_)
        if (group.location == GroupLocation::AutoHide) group.stickyTabs = 0;
    // What was in view and is put away is not the current one any more: what
    // is typed or sent must not go where nobody sees it.
    for (auto& window : candidate.windows_) {
        const auto* active = candidate.group(window.activeGroup);
        if (!active || active->location != GroupLocation::AutoHide) continue;
        const auto* before = group(groupForTab(active->activeTab));
        if (before && before->location == GroupLocation::AutoHide) continue;
        const auto central = candidate.centralGroups(window.id);
        if (before && central.contains(before->id)) window.activeGroup = before->id;
        else if (central.contains(window.recentCentralGroup)) window.activeGroup = window.recentCentralGroup;
        else if (!central.isEmpty()) window.activeGroup = central.first();
    }
    candidate.normalizeFoldersUnchecked();
    candidate.synchronizePinnedLayouts();
    candidate.reconcilePinnedRestoreLayouts();
    candidate.rebuildIndex();
    for (auto& window : candidate.windows_) candidate.rememberCentralGroup(window);
    result = candidate.validate();
    if (!result) return result;
    candidate.revision_ = revision_ + 1;
    candidate.stateId_ = nextStateId();
    *this = std::move(candidate);
    return success();
}

WindowId LayoutModel::createWindowUnchecked(WindowKind kind, WindowId ownerWorkbench)
{
    const auto id = QUuid::createUuid();
    const auto familyId = kind == WindowKind::Workbench || ownerWorkbench.isNull()
        ? QUuid::createUuid() : windows_[ownerWorkbench].familyId;
    WindowRecord record;
    record.id = id;
    record.familyId = familyId;
    record.kind = kind;
    windows_.insert(id, std::move(record));
    windowOrder_.append(id);
    return id;
}
WindowId LayoutModel::createDetachedUnchecked(WindowKind kind, WindowId source)
{
    const auto owner = familyRoot(windows_[source].familyId);
    return createWindowUnchecked(owner.isNull() ? WindowKind::Workbench : kind, owner);
}
WindowId LayoutModel::createWindow(WindowKind kind, WindowId ownerWorkbench)
{
    WindowId created;
    const auto result = transact([&](LayoutModel& model) {
        if (kind == WindowKind::Floating && !ownerWorkbench.isNull()) {
            const auto* owner = model.window(ownerWorkbench);
            if (!owner || owner->kind != WindowKind::Workbench)
                return failure(QCoreApplication::translate("WindowSystem", "A floating window needs an existing workbench owner."));
        }
        created = model.createWindowUnchecked(kind, ownerWorkbench);
        return success();
    });
    return result ? created : WindowId{};
}
GroupId LayoutModel::createGroupUnchecked(WindowId windowId)
{
    const auto id = QUuid::createUuid();
    GroupRecord groupRecord;
    groupRecord.id = id;
    groupRecord.windowId = windowId;
    groups_.insert(id, std::move(groupRecord));
    auto& record = windows_[windowId];
    const auto added = leaf(id);
    record.central = record.central ? split(record.central, added, Placement::Right) : added;
    record.activeGroup = id;
    return id;
}
TabId LayoutModel::addTab(WindowId windowId, QString title, GroupId targetGroup, int insertionIndex, FolderId folder)
{
    TabId created;
    const auto result = transact([&](LayoutModel& model) {
        if (!model.window(windowId)) return failure(QCoreApplication::translate("WindowSystem", "The target window does not exist."));
        auto target = targetGroup;
        if (!target.isNull()) {
            const auto* record = model.group(target);
            if (!record || record->windowId != windowId)
                return failure(QCoreApplication::translate("WindowSystem", "The target group does not belong to the window."));
        } else {
            target = model.groupForNewTab(windowId);
            if (target.isNull()) target = model.createGroupUnchecked(windowId);
        }
        created = QUuid::createUuid();
        const auto paneId = QUuid::createUuid();
        TabRecord tabRecord;
        tabRecord.id = created; tabRecord.title = std::move(title);
        tabRecord.panes = leaf(paneId); tabRecord.activePane = paneId;
        tabRecord.openedOrder = tabRecord.visitedOrder = model.nextTabOrder();
        tabRecord.folder = folder;
        model.tabs_.insert(created, std::move(tabRecord));
        auto& record = model.groups_[target];
        if (insertionIndex < -1 || insertionIndex > record.tabs.size()) return failure(QCoreApplication::translate("WindowSystem", "The insertion index is invalid."));
        // New tabs are never sticky; "at the beginning" starts after the run.
        attachTabUnchecked(record, created, insertionIndex < 0 ? -1 : std::max<qsizetype>(insertionIndex, record.stickyTabs), false);
        record.activeTab = created;
        model.windows_[windowId].activeGroup = target;
        return success();
    });
    return result ? created : TabId{};
}
TabId LayoutModel::addTabToNewGroup(WindowId windowId, QString title, GroupId targetGroup, Placement placement)
{
    TabId created;
    const auto result = transact([&](LayoutModel& model) {
        const auto* target = model.group(targetGroup);
        if (!model.window(windowId) || !target || target->windowId != windowId
            || target->location == GroupLocation::AutoHide
            || placement < Placement::Left || placement > Placement::Bottom)
            return failure(QCoreApplication::translate("WindowSystem", "An adjacent group needs a visible target in its window and a split direction."));
        created = QUuid::createUuid();
        const auto pane = QUuid::createUuid();
        TabRecord record;
        record.id = created; record.title = std::move(title);
        record.panes = leaf(pane); record.activePane = pane;
        record.openedOrder = record.visitedOrder = model.nextTabOrder();
        model.tabs_.insert(created, std::move(record));
        // Append only inside the unpublished candidate. Never activate the
        // temporary membership: removing it must not choose a neighboring tab
        // or alter the source group's viewport anchor and visit history.
        model.groups_[targetGroup].tabs.append(created);
        return model.moveTabUnchecked(created, targetGroup, placement, -1);
    });
    return result ? created : TabId{};
}
OperationResult LayoutModel::renameTab(TabId id, QString title)
{
    // Content may change its title many times a second. Nothing else depends
    // on it, so there is no transaction.
    const auto tab = tabs_.find(id);
    if (tab == tabs_.end()) return failure(QCoreApplication::translate("WindowSystem", "The tab does not exist."));
    tab->title = std::move(title);
    ++revision_;
    stateId_ = nextStateId();
    return success();
}
// Activation fast path. It changes only the group's activeTab (a member of
// that group), the window's activeGroup (a group of that window) and a fresh
// visitedOrder below orderCounter_. Membership, trees and identities are
// untouched, so validate() would reach the same verdict and the pinned trees
// need no synchronization. Returns false without changes when the order
// counter must be compacted, which renumbers every tab in a transaction.
// When activation gains new state, update this path and the transaction
// lambdas in activateTab()/activatePane() together.
bool LayoutModel::activateIndexed(TabId tabId, GroupId groupId, PaneId paneId)
{
    auto& group = groups_[groupId];
    const bool visit = group.activeTab != tabId;
    if (visit && orderCounter_ >= maximumTabOrder) return false;
    auto& tab = tabs_[tabId];
    if (!paneId.isNull()) tab.activePane = paneId;
    if (visit) tab.visitedOrder = nextTabOrder();
    group.activeTab = tabId;
    auto& window = windows_[group.windowId];
    window.activeGroup = groupId;
    rememberCentralGroup(window);
    ++revision_;
    stateId_ = nextStateId();
    return true;
}
OperationResult LayoutModel::activateTab(TabId id)
{
    if (indexValid_) {
        const auto groupId = tabGroup_.value(id);
        if (groupId.isNull()) return failure(QCoreApplication::translate("WindowSystem", "The tab does not exist."));
        if (activateIndexed(id, groupId, {})) return success();
    }
    return transact([&](LayoutModel& model) {
        const auto groupId = model.groupForTab(id);
        if (groupId.isNull()) return failure(QCoreApplication::translate("WindowSystem", "The tab does not exist."));
        auto& record = model.groups_[groupId];
        if (record.activeTab != id) model.tabs_[id].visitedOrder = model.nextTabOrder();
        record.activeTab = id;
        model.windows_[record.windowId].activeGroup = groupId;
        return success();
    });
}
OperationResult LayoutModel::activatePane(TabId tabId, PaneId paneId)
{
    if (indexValid_) {
        const auto owner = paneTab_.constFind(paneId);
        if (owner == paneTab_.cend() || owner.value() != tabId)
            return failure(QCoreApplication::translate("WindowSystem", "The pane does not belong to the tab."));
        if (activateIndexed(tabId, tabGroup_.value(tabId), paneId)) return success();
    }
    return transact([&](LayoutModel& model) {
        if (!model.panes(tabId).contains(paneId)) return failure(QCoreApplication::translate("WindowSystem", "The pane does not belong to the tab."));
        model.tabs_[tabId].activePane = paneId;
        const auto groupId = model.groupForTab(tabId);
        if (model.groups_[groupId].activeTab != tabId) model.tabs_[tabId].visitedOrder = model.nextTabOrder();
        model.groups_[groupId].activeTab = tabId;
        model.windows_[model.groups_[groupId].windowId].activeGroup = groupId;
        return success();
    });
}

void LayoutModel::unlinkGroupUnchecked(GroupId groupId)
{
    const auto record = groups_[groupId];
    auto& windowRecord = windows_[record.windowId];
    if (record.location == GroupLocation::Central)
        windowRecord.central = replace(windowRecord.central, groupId, {});
    else {
        windowRecord.edgeGroups.removeAll(groupId);
        if (record.location == GroupLocation::Pinned)
            windowRecord.pinnedLayouts[size_t(record.edge)] = replace(
                windowRecord.pinnedLayouts[size_t(record.edge)], groupId, {});
    }
    if (windowRecord.activeGroup == groupId) {
        const auto central = centralGroups(record.windowId);
        windowRecord.activeGroup = !central.isEmpty() ? central.first()
            : (!windowRecord.edgeGroups.isEmpty() ? windowRecord.edgeGroups.first() : GroupId{});
    }
}
void LayoutModel::eraseEmptyGroup(GroupId id)
{
    if (!groups_.contains(id) || !groups_[id].tabs.isEmpty()) return;
    unlinkGroupUnchecked(id);
    groups_.remove(id);
}
void LayoutModel::eraseEmptyFloatingWindows()
{
    const auto order = windowOrder_;
    for (auto id : order) {
        if (windows_[id].kind == WindowKind::Floating && orderedTabs(id).isEmpty()) {
            windows_.remove(id);
            windowOrder_.removeAll(id);
        }
    }
}
bool LayoutModel::detachTabUnchecked(GroupRecord& group, qsizetype index)
{
    const bool sticky = index < group.stickyTabs;
    group.tabs.removeAt(index);
    if (sticky) --group.stickyTabs;
    return sticky;
}
qsizetype LayoutModel::attachTabUnchecked(GroupRecord& group, TabId tab, qsizetype index, bool sticky)
{
    if (group.location == GroupLocation::AutoHide) sticky = false;
    if (index < 0) index = sticky ? group.stickyTabs : group.tabs.size();
    else {
        index = std::clamp<qsizetype>(index, 0, group.tabs.size());
        sticky = group.location != GroupLocation::AutoHide
            && (index < group.stickyTabs || (sticky && index == group.stickyTabs));
    }
    group.tabs.insert(index, tab);
    if (sticky) ++group.stickyTabs;
    return index;
}
bool LayoutModel::isTabSticky(TabId tabId) const
{
    const auto* record = group(groupForTab(tabId));
    return record && record->tabs.indexOf(tabId) < record->stickyTabs;
}
OperationResult LayoutModel::setGroupTabStrip(GroupId groupId, int width, bool iconsOnly)
{
    const auto* record = group(groupId);
    if (!record) return failure(QCoreApplication::translate("WindowSystem", "Unknown tab group."));
    if (width != 0 && (width < minimumVerticalTabWidth || width > maximumVerticalTabWidth))
        return failure(QCoreApplication::translate("WindowSystem", "The vertical tab bar width must be an integer from 210 to 400 logical pixels"));
    if (record->tabStripWidth == width && record->tabStripIconsOnly == iconsOnly) return success();
    return transact([&](LayoutModel& model) {
        auto& target = model.groups_[groupId];
        target.tabStripWidth = width; target.tabStripIconsOnly = iconsOnly;
        return success();
    });
}
OperationResult LayoutModel::renameGroup(GroupId groupId, QString name)
{
    if (!group(groupId)) return failure(QCoreApplication::translate("WindowSystem", "Unknown tab group."));
    name = name.trimmed();
    if (name.size() > 256) return failure(QCoreApplication::translate("WindowSystem", "A tab group name has at most 256 characters."));
    if (groups_.value(groupId).name == name) return success();
    return transact([&](LayoutModel& model) { model.groups_[groupId].name = name; return success(); });
}
OperationResult LayoutModel::setTabSticky(TabId tabId, bool sticky)
{
    // Asking for the current state is not an edit and keeps the revision.
    if (tab(tabId) && isTabSticky(tabId) == sticky) return success();
    return transact([&](LayoutModel& model) {
        const auto groupId = model.groupForTab(tabId);
        if (groupId.isNull()) return failure(QCoreApplication::translate("WindowSystem", "The tab does not exist."));
        auto& record = model.groups_[groupId];
        if (sticky && record.location == GroupLocation::AutoHide)
            return failure(QCoreApplication::translate("WindowSystem", "Put-away panels cannot be sticky."));
        detachTabUnchecked(record, record.tabs.indexOf(tabId));
        // Sticking appends to the run; unsticking leads the remaining tabs.
        record.tabs.insert(record.stickyTabs, tabId);
        if (sticky) ++record.stickyTabs;
        return success();
    });
}
OperationResult LayoutModel::moveTabUnchecked(TabId tabId, GroupId targetGroup,
                                               Placement placement, int insertionIndex, std::optional<bool> stickyDrop,
                                               std::optional<FolderId> folderDrop)
{
    const auto sourceId = groupForTab(tabId);
    if (sourceId.isNull() || !groups_.contains(targetGroup)
        || placement < Placement::Center || placement > Placement::Bottom)
        return failure(QCoreApplication::translate("WindowSystem", "The source tab or target group no longer exists."));
    auto destinationId = targetGroup;
    const auto targetWindow = groups_[targetGroup].windowId;
    if (placement != Placement::Center) {
        const auto targetRecord = groups_[targetGroup];
        if (targetRecord.location == GroupLocation::AutoHide)
            return failure(QCoreApplication::translate("WindowSystem", "Directional splitting requires a visible target group."));
        synchronizePinnedLayouts();
        destinationId = QUuid::createUuid();
        GroupRecord destination;
        destination.id = destinationId;
        destination.windowId = targetWindow;
        destination.location = targetRecord.location;
        destination.edge = targetRecord.edge;
        destination.edgeExtent = targetRecord.edgeExtent;
        groups_.insert(destinationId, std::move(destination));
        if (targetRecord.location == GroupLocation::Pinned) {
            // They are listed from the edge of the window inwards.
            const bool outside = placement == (targetRecord.edge == Edge::Left ? Placement::Left
                : targetRecord.edge == Edge::Right ? Placement::Right
                : targetRecord.edge == Edge::Top ? Placement::Top : Placement::Bottom);
            auto& listed = windows_[targetWindow].edgeGroups;
            listed.insert(listed.indexOf(targetGroup) + !outside, destinationId);
        }
        auto& tree = targetRecord.location == GroupLocation::Pinned
            ? windows_[targetWindow].pinnedLayouts[size_t(targetRecord.edge)] : windows_[targetWindow].central;
        tree = replace(tree, targetGroup, split(findLeaf(tree, targetGroup), leaf(destinationId), placement));
    }
    auto& source = groups_[sourceId];
    const auto oldIndex = source.tabs.indexOf(tabId);
    const bool sticky = detachTabUnchecked(source, oldIndex);
    if (source.activeTab == tabId)
        source.activeTab = source.tabs.isEmpty() ? TabId{} : source.tabs[std::min(oldIndex, source.tabs.size() - 1)];
    auto& target = groups_[destinationId];
    const auto at = attachTabUnchecked(target, tabId, insertionIndex, stickyDrop.value_or(sticky));
    auto& folder = tabs_[tabId].folder;
    if (folderDrop) folder = *folderDrop;
    else {
        // Between two tabs of one folder it joins that folder; otherwise it
        // keeps its folder only beside another of the folder's tabs.
        const auto before = at > target.stickyTabs ? folderOfTab(target.tabs.at(at - 1)) : FolderId{};
        const auto after = at + 1 < target.tabs.size() ? folderOfTab(target.tabs.at(at + 1)) : FolderId{};
        if (!before.isNull() && before == after) folder = before;
        else if (folder != before && folder != after) folder = FolderId();
    }
    target.activeTab = tabId;
    windows_[targetWindow].activeGroup = destinationId;
    eraseEmptyGroup(sourceId);
    return success();
}
OperationResult LayoutModel::moveTab(TabId tabId, GroupId targetGroup, Placement placement, int insertionIndex,
                                     std::optional<bool> sticky, std::optional<FolderId> folder)
{
    return transact([&](LayoutModel& model) {
        auto result = model.moveTabUnchecked(tabId, targetGroup, placement, insertionIndex, sticky, folder);
        if (result) model.eraseEmptyFloatingWindows();
        return result;
    });
}
OperationResult LayoutModel::moveTabToWindow(TabId tabId, WindowId targetWindow, Placement placement)
{
    return transact([&](LayoutModel& model) {
        if (!model.window(targetWindow)) return failure(QCoreApplication::translate("WindowSystem", "The target window does not exist."));
        auto target = model.windows_[targetWindow].activeGroup;
        auto effectivePlacement = placement;
        if (target.isNull()) {
            target = model.createGroupUnchecked(targetWindow);
            // There is no existing group to split in an empty window.
            effectivePlacement = Placement::Center;
        }
        auto result = model.moveTabUnchecked(tabId, target, effectivePlacement, -1);
        if (result) model.eraseEmptyFloatingWindows();
        return result;
    });
}
WindowId LayoutModel::detachTab(TabId tabId, WindowKind kind)
{
    WindowId created;
    const auto result = transact([&](LayoutModel& model) {
        const auto source = model.groupForTab(tabId);
        if (source.isNull()) return failure(QCoreApplication::translate("WindowSystem", "The tab does not exist."));
        created = model.createDetachedUnchecked(kind, model.groups_[source].windowId);
        const auto target = model.createGroupUnchecked(created);
        auto moved = model.moveTabUnchecked(tabId, target, Placement::Center, -1);
        if (moved) model.eraseEmptyFloatingWindows();
        return moved;
    });
    return result ? created : WindowId{};
}
OperationResult LayoutModel::promoteWindow(WindowId windowId)
{
    return transact([&](LayoutModel& model) {
        const auto* record = model.window(windowId);
        if (!record || record->kind != WindowKind::Floating)
            return failure(QCoreApplication::translate("WindowSystem", "Only a floating window can become a workbench."));
        model.windows_[windowId].kind = WindowKind::Workbench;
        model.windows_[windowId].familyId = QUuid::createUuid();
        return success();
    });
}
OperationResult LayoutModel::demoteWindow(WindowId windowId, WindowId targetWorkbench)
{
    return transact([&](LayoutModel& model) {
        const auto* source = model.window(windowId);
        const auto* target = model.window(targetWorkbench);
        if (!source || source->kind != WindowKind::Workbench || !target
            || target->kind != WindowKind::Workbench || windowId == targetWorkbench)
            return failure(QCoreApplication::translate("WindowSystem", "Demotion requires two different workbench windows."));
        const auto previousFamily = source->familyId;
        const auto nextFamily = target->familyId;
        for (auto& record : model.windows_)
            if (record.familyId == previousFamily) record.familyId = nextFamily;
        model.windows_[windowId].kind = WindowKind::Floating;
        return success();
    });
}
OperationResult LayoutModel::reassignFamily(WindowId windowId, WindowId targetWorkbench)
{
    return transact([&](LayoutModel& model) {
        const auto* source = model.window(windowId);
        const auto* target = model.window(targetWorkbench);
        if (!source || source->kind != WindowKind::Floating || !target || target->kind != WindowKind::Workbench)
            return failure(QCoreApplication::translate("WindowSystem", "Reassignment needs a floating window and a workbench."));
        model.windows_[windowId].familyId = target->familyId;
        return success();
    });
}

OperationResult LayoutModel::moveAllTabs(WindowId sourceWindow, GroupId targetGroup, Placement placement, int insertionIndex,
                                         std::optional<bool> sticky, FolderId asFolder)
{
    if (!asFolder.isNull() && (folder(asFolder) || placement != Placement::Center))
        return failure(QCoreApplication::translate("WindowSystem", "Tabs gathered into a tab folder need a new folder in one group."));
    return transact([&](LayoutModel& model) {
        return model.moveAllTabsUnchecked(sourceWindow, targetGroup, placement, insertionIndex, sticky, asFolder);
    });
}

LayoutTree LayoutModel::takeWindowTreeUnchecked(WindowId sourceWindow, WindowId targetWindow)
{
    synchronizePinnedLayouts();
    auto carried = windows_[sourceWindow].central;
    const auto edgeGroups = windows_[sourceWindow].edgeGroups;
    auto carriedGroups = centralGroups(sourceWindow);
    for (auto edge : {Edge::Top, Edge::Right, Edge::Bottom, Edge::Left}) {
        const auto direction = edge == Edge::Top ? Placement::Top
            : edge == Edge::Right ? Placement::Right
            : edge == Edge::Bottom ? Placement::Bottom : Placement::Left;
        if (const auto tree = windows_[sourceWindow].pinnedLayouts[size_t(edge)]) {
            carried = carried ? split(carried, tree, direction) : tree;
            collect(tree, carriedGroups);
        }
        for (auto location : {GroupLocation::Pinned, GroupLocation::AutoHide}) {
            if (location == GroupLocation::Pinned) continue;
            for (auto groupId : edgeGroups) {
                auto& record = groups_[groupId];
                if (record.edge != edge || record.location != location) continue;
                carried = carried ? split(carried, leaf(groupId), direction) : leaf(groupId);
                carriedGroups.append(groupId);
            }
        }
    }
    for (auto groupId : carriedGroups) {
        auto& record = groups_[groupId];
        record.windowId = targetWindow;
        record.location = GroupLocation::Central;
    }
    auto& sourceRecord = windows_[sourceWindow];
    sourceRecord.central.reset();
    sourceRecord.edgeGroups.clear();
    sourceRecord.pinnedLayouts = {};
    sourceRecord.activeGroup = GroupId{};
    return carried;
}

OperationResult LayoutModel::moveAllTabsUnchecked(WindowId sourceWindow, GroupId targetGroup, Placement placement, int insertionIndex,
                                                   std::optional<bool> sticky, FolderId asFolder)
{
    const auto* source = window(sourceWindow);
    const auto* target = group(targetGroup);
    if (!source || !target || target->windowId == sourceWindow)
        return failure(QCoreApplication::translate("WindowSystem", "Whole-window movement requires a different target window."));
    const auto ordered = orderedTabs(sourceWindow);
    if (ordered.isEmpty()) return failure(QCoreApplication::translate("WindowSystem", "The source window has no tabs."));
    const auto targetWindow = target->windowId;
    const auto destination = *target;
    const auto activeGroup = source->activeGroup;
    const auto activeTab = group(activeGroup) ? groups_[activeGroup].activeTab : ordered.first();
    if (placement == Placement::Center) {
        if (!asFolder.isNull() && destination.location == GroupLocation::AutoHide)
            return failure(QCoreApplication::translate("WindowSystem", "Put-away panels hold no tab folders."));
        QHash<TabId, FolderId> folders;
        QVector<TabFolderRecord> records;
        for (auto tabId : ordered) folders.insert(tabId, asFolder.isNull() ? folderOfTab(tabId) : asFolder);
        if (asFolder.isNull()) {
            for (const auto& group : groups_) if (group.windowId == sourceWindow) records += group.folders;
        } else records.append({.id = asFolder});
        auto index = insertionIndex;
        for (auto tabId : ordered) {
            // A drop decides every carried tab's stickiness, as one block;
            // a folder's tabs are never sticky.
            const auto blockSticky = asFolder.isNull() ? sticky : std::optional<bool>(false);
            auto moved = moveTabUnchecked(tabId, targetGroup, Placement::Center, index, index >= 0 || !asFolder.isNull() ? blockSticky : std::nullopt);
            if (!moved) return moved;
            if (index >= 0) index = groups_[targetGroup].tabs.indexOf(tabId) + 1;
        }
        carryFoldersUnchecked(folders, records, targetGroup);
        groups_[targetGroup].activeTab = activeTab;
        windows_[targetWindow].activeGroup = targetGroup;
    } else {
        if (destination.location == GroupLocation::AutoHide)
            return failure(QCoreApplication::translate("WindowSystem", "Directional whole-window movement needs a visible target group."));
        const auto carried = takeWindowTreeUnchecked(sourceWindow, targetWindow);
        if (destination.location == GroupLocation::Pinned) {
            QVector<QUuid> carriedGroups;
            collect(carried, carriedGroups);
            for (const auto id : carriedGroups) {
                auto& moved = groups_[id];
                moved.location = GroupLocation::Pinned;
                moved.edge = destination.edge;
                moved.edgeExtent = destination.edgeExtent;
                windows_[targetWindow].edgeGroups.append(id);
            }
        }
        auto& targetTree = destination.location == GroupLocation::Pinned
            ? windows_[targetWindow].pinnedLayouts[size_t(destination.edge)] : windows_[targetWindow].central;
        targetTree = replace(targetTree, targetGroup,
                             split(findLeaf(targetTree, targetGroup), carried, placement));
        windows_[targetWindow].activeGroup = activeGroup;
    }
    eraseEmptyFloatingWindows();
    return success();
}

OperationResult LayoutModel::moveAllTabsToWindow(WindowId sourceWindow, WindowId targetWindow, Placement placement)
{
    return transact([&](LayoutModel& model) {
        const auto* source = model.window(sourceWindow);
        const auto* target = model.window(targetWindow);
        if (!source || !target || sourceWindow == targetWindow)
            return failure(QCoreApplication::translate("WindowSystem", "Whole-window movement requires two existing, different windows."));
        if (model.orderedTabs(sourceWindow).isEmpty()) return failure(QCoreApplication::translate("WindowSystem", "The source window has no tabs."));
        if (!target->activeGroup.isNull())
            return model.moveAllTabsUnchecked(sourceWindow, target->activeGroup, placement);
        if (placement == Placement::Center) {
            const auto destination = model.createGroupUnchecked(targetWindow);
            return model.moveAllTabsUnchecked(sourceWindow, destination, Placement::Center);
        }
        const auto activeGroup = source->activeGroup;
        const auto carried = model.takeWindowTreeUnchecked(sourceWindow, targetWindow);
        model.windows_[targetWindow].central = carried;
        model.windows_[targetWindow].activeGroup = activeGroup;
        model.eraseEmptyFloatingWindows();
        return success();
    });
}

void LayoutModel::eraseTabUnchecked(TabId tabId)
{
    const auto groupId = groupForTab(tabId);
    if (groupId.isNull()) return;
    auto& record = groups_[groupId];
    const auto oldIndex = record.tabs.indexOf(tabId);
    detachTabUnchecked(record, oldIndex);
    if (record.activeTab == tabId)
        record.activeTab = record.tabs.isEmpty() ? TabId{}
            : record.tabs[std::min(oldIndex, record.tabs.size() - 1)];
    tabs_.remove(tabId);
    eraseEmptyGroup(groupId);
}
OperationResult LayoutModel::removeTab(TabId tabId)
{
    return transact([&](LayoutModel& model) {
        if (!model.tab(tabId)) return failure(QCoreApplication::translate("WindowSystem", "The tab does not exist."));
        model.eraseTabUnchecked(tabId);
        model.eraseEmptyFloatingWindows();
        return success();
    });
}
OperationResult LayoutModel::closeWindow(WindowId windowId)
{
    return transact([&](LayoutModel& model) {
        const auto* record = model.window(windowId);
        if (!record) return failure(QCoreApplication::translate("WindowSystem", "The window does not exist."));
        QVector<WindowId> closing;
        for (auto id : model.windowOrder_)
            if (id == windowId || (record->kind == WindowKind::Workbench && model.windows_[id].familyId == record->familyId))
                closing.append(id);
        for (auto id : closing) {
            for (auto tabId : model.orderedTabs(id)) model.eraseTabUnchecked(tabId);
            model.windows_.remove(id);
            model.windowOrder_.removeAll(id);
        }
        return success();
    });
}
PaneId LayoutModel::splitPane(TabId tabId, PaneId paneId, Placement placement)
{
    PaneId created;
    const auto result = transact([&](LayoutModel& model) {
        if (placement == Placement::Center || !model.panes(tabId).contains(paneId))
            return failure(QCoreApplication::translate("WindowSystem", "Pane splitting needs a valid pane and a direction."));
        created = QUuid::createUuid();
        auto& record = model.tabs_[tabId];
        record.panes = replace(record.panes, paneId,
                               split(findLeaf(record.panes, paneId), leaf(created), placement));
        record.activePane = created;
        return success();
    });
    return result ? created : PaneId{};
}
OperationResult LayoutModel::removePane(TabId tabId, PaneId paneId)
{
    return transact([&](LayoutModel& model) {
        if (!model.panes(tabId).contains(paneId)) return failure(QCoreApplication::translate("WindowSystem", "The pane does not belong to the tab."));
        auto& record = model.tabs_[tabId];
        record.panes = replace(record.panes, paneId, {});
        if (!record.panes) model.eraseTabUnchecked(tabId);
        else if (record.activePane == paneId) record.activePane = model.panes(tabId).first();
        model.eraseEmptyFloatingWindows();
        return success();
    });
}
OperationResult LayoutModel::movePane(TabId sourceTab, PaneId paneId, TabId targetTab,
                                      PaneId targetPane, Placement placement)
{
    return transact([&](LayoutModel& model) {
        if (sourceTab == targetTab || !model.panes(sourceTab).contains(paneId) || !model.tab(targetTab))
            return failure(QCoreApplication::translate("WindowSystem", "Pane transfer needs different existing source and target tabs."));
        if (placement != Placement::Left && placement != Placement::Right
            && placement != Placement::Top && placement != Placement::Bottom)
            return failure(QCoreApplication::translate("WindowSystem", "Pane transfer needs a split direction."));
        if (targetPane.isNull()) targetPane = model.tabs_[targetTab].activePane;
        if (!model.panes(targetTab).contains(targetPane)) return failure(QCoreApplication::translate("WindowSystem", "The target pane does not belong to the target tab."));
        const auto carried = findLeaf(model.tabs_[sourceTab].panes, paneId);
        auto& destination = model.tabs_[targetTab];
        destination.panes = replace(destination.panes, targetPane,
            split(findLeaf(destination.panes, targetPane), carried, placement));
        destination.activePane = paneId;
        auto& source = model.tabs_[sourceTab];
        source.panes = replace(source.panes, paneId, {});
        if (!source.panes) model.eraseTabUnchecked(sourceTab);
        else if (source.activePane == paneId) source.activePane = model.panes(sourceTab).first();
        const auto targetGroup = model.groupForTab(targetTab);
        model.groups_[targetGroup].activeTab = targetTab;
        model.windows_[model.groups_[targetGroup].windowId].activeGroup = targetGroup;
        model.eraseEmptyFloatingWindows();
        return success();
    });
}
OperationResult LayoutModel::swapPanes(TabId tabId, PaneId first, PaneId second)
{
    return transact([&](LayoutModel& model) {
        const auto panes = model.panes(tabId);
        if (first == second || !panes.contains(first) || !panes.contains(second))
            return failure(QCoreApplication::translate("WindowSystem", "Pane swapping needs two different panes in the same tab."));
        model.tabs_[tabId].panes = swapLeafItems(model.tabs_[tabId].panes, first, second);
        return success();
    });
}
TabId LayoutModel::movePaneToWindow(TabId sourceTab, PaneId paneId, WindowId targetWindow,
                                    Placement placement)
{
    TabId destination;
    const auto result = transact([&](LayoutModel& model) {
        if (!model.panes(sourceTab).contains(paneId) || !model.window(targetWindow))
            return failure(QCoreApplication::translate("WindowSystem", "The source pane or target window does not exist."));
        const auto* sourceGroup = model.group(model.groupForTab(sourceTab));
        if (!sourceGroup || sourceGroup->windowId == targetWindow)
            return failure(QCoreApplication::translate("WindowSystem", "Window transfer needs a different target window."));
        const auto targetGroup = model.windows_[targetWindow].activeGroup;
        if (const auto* group = model.group(targetGroup)) {
            destination = group->activeTab;
            return model.movePane(sourceTab, paneId, destination, {}, placement);
        }
        if (placement != Placement::Left && placement != Placement::Right
            && placement != Placement::Top && placement != Placement::Bottom)
            return failure(QCoreApplication::translate("WindowSystem", "Pane transfer needs a split direction."));
        const auto createdGroup = model.createGroupUnchecked(targetWindow);
        destination = model.extractPane(sourceTab, paneId, createdGroup);
        return destination.isNull() ? failure(QCoreApplication::translate("WindowSystem", "The pane could not be transferred.")) : success();
    });
    return result ? destination : TabId{};
}
TabId LayoutModel::extractPane(TabId sourceTab, PaneId paneId, GroupId targetGroup, Placement placement)
{
    TabId created;
    const auto result = transact([&](LayoutModel& model) {
        if (!model.panes(sourceTab).contains(paneId) || !model.group(targetGroup))
            return failure(QCoreApplication::translate("WindowSystem", "The source pane or target group does not exist."));
        const auto sourceGroup = model.groupForTab(sourceTab);
        // Insert first so extraction of the last pane into its own group cannot
        // invalidate that destination during the transaction.
        created = QUuid::createUuid();
        const auto carried = findLeaf(model.tabs_[sourceTab].panes, paneId);
        const auto title = model.tabs_[sourceTab].title;
        TabRecord added;
        added.id = created; added.title = title; added.panes = carried; added.activePane = paneId;
        added.openedOrder = added.visitedOrder = model.nextTabOrder();
        model.tabs_.insert(created, std::move(added));
        model.groups_[sourceGroup].tabs.append(created);
        auto moved = model.moveTabUnchecked(created, targetGroup, placement, -1);
        if (!moved) return moved;
        auto& source = model.tabs_[sourceTab];
        source.panes = replace(source.panes, paneId, {});
        if (!source.panes) model.eraseTabUnchecked(sourceTab);
        else if (source.activePane == paneId) source.activePane = model.panes(sourceTab).first();
        model.eraseEmptyFloatingWindows();
        return success();
    });
    return result ? created : TabId{};
}
OperationResult LayoutModel::setSplitRatio(QUuid nodeId, double ratio)
{
    if (indexValid_) {
        // Only the owning tree is path-copied. Node identities, membership and
        // the index stay the same, and a bounded ratio keeps the tree valid.
        if (!std::isfinite(ratio) || ratio < 0.05 || ratio > 0.95)
            return failure(QCoreApplication::translate("WindowSystem", "Split ratios must stay between 0.05 and 0.95."));
        const auto owner = ownerOfNode(nodeId);
        if (!owner) return failure(QCoreApplication::translate("WindowSystem", "The split node does not exist."));
        auto& tree = owner->kind == NodeOwner::Kind::Tab ? tabs_[owner->owner].panes
            : owner->kind == NodeOwner::Kind::Central ? windows_[owner->owner].central
            : windows_[owner->owner].pinnedLayouts[size_t(owner->edge)];
        bool found = false;
        tree = replaceRatio(tree, nodeId, ratio, found);
        Q_ASSERT(found);
        ++revision_;
        stateId_ = nextStateId();
        return success();
    }
    return transact([&](LayoutModel& model) {
        if (!std::isfinite(ratio) || ratio < 0.05 || ratio > 0.95)
            return failure(QCoreApplication::translate("WindowSystem", "Split ratios must stay between 0.05 and 0.95."));
        bool found = false;
        for (auto& record : model.windows_) {
            record.central = replaceRatio(record.central, nodeId, ratio, found);
            for (auto& tree : record.pinnedLayouts) tree = replaceRatio(tree, nodeId, ratio, found);
        }
        for (auto& record : model.tabs_) record.panes = replaceRatio(record.panes, nodeId, ratio, found);
        return found ? success() : failure(QCoreApplication::translate("WindowSystem", "The split node does not exist."));
    });
}

} // namespace window_system
